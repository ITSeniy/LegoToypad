#include "overlay_hooks.h"
#include "overlay_ui.h"
#include "plugin_log.h"
#include "safe_hook.h"

#include <stdint.h>
#include <string.h>
#include <orbis/Pad.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>

#include <Common.h>

namespace LegoToypadPS4 {

namespace {

constexpr size_t kFrameBytes      = static_cast<size_t>(kOverlayWidth) * static_cast<size_t>(kOverlayHeight) * 4u;
constexpr size_t kBufStrideAligned = 0x390000u; // 3,735,552 bytes (64KB-aligned, >= 3,686,400)
constexpr size_t kDirectMemSize   = 0x800000u;  // 8 MB (2MB-aligned, holds 2x 1280x720 linear buffers)
constexpr size_t kDirectMemAlign  = 0x200000u;  // 2 MB alignment required by PS4 DirectMemory
constexpr size_t kCpuBufMapSize   = 0x400000u;  // 4 MB flexible WB memory for fast CPU software rendering

// Dynamic libSceVideoOut function pointers (resolved via sceKernelDlsym).
using SetBufAttrFn   = void (*)(OrbisVideoOutBufferAttribute*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
using RegisterBufsFn = int32_t (*)(int32_t, int32_t, void* const*, int32_t, const OrbisVideoOutBufferAttribute*);
using UnregBufsFn    = int32_t (*)(int32_t, int32_t);

SetBufAttrFn   g_fnSetBufferAttribute = nullptr;
RegisterBufsFn g_fnRegisterBuffers = nullptr;
UnregBufsFn    g_fnUnregisterBuffers = nullptr;

// Hooks
SafeHook g_hookPadRead{};
SafeHook g_hookPadReadState{};
SafeHook g_hookGnmFlip{};
SafeHook g_hookGnmFlipWorkload{};
SafeHook g_hookVideoSubmitFlip{};

volatile bool g_padHooked = false;
volatile bool g_gnmHooked = false;
volatile bool g_videoHooked = false;

// Overlay VideoOut buffer state (lazily allocated on first overlay open).
OrbisPthreadMutex g_voMutex;
bool              g_voMutexReady = false;
bool              g_buffersReady = false;
bool              g_buffersFailed = false;
int32_t           g_videoHandle = -1;
int32_t           g_slotStart = -1;
int32_t           g_attrGroup = -1;
off_t             g_directMemOff = 0;
void*             g_garlicBase = nullptr;
void*             g_garlicBufs[2] = {nullptr, nullptr};
uint32_t*         g_cpuBackbuf = nullptr;
uint32_t          g_flipIdx = 0;

// Pad input tracking
int32_t g_primaryPadHandle = -1;
bool    g_loggedFirstPad = false;
bool    g_loggedFirstFlip = false;

// Background watcher for late-loaded modules
volatile bool g_watcherRunning = false;
OrbisPthread  g_watcherThread{};
bool          g_watcherStarted = false;

void SanitizePadData(OrbisPadData* d) {
    if (!d) return;
    d->buttons = 0;
    d->leftStick.x = 0x80;
    d->leftStick.y = 0x80;
    d->rightStick.x = 0x80;
    d->rightStick.y = 0x80;
    d->analogButtons.l2 = 0;
    d->analogButtons.r2 = 0;
    d->touch.fingers = 0;
}

bool EnsureOverlayBuffersRegistered(int32_t videoOutHandle) {
    if (g_buffersReady) {
        return (g_videoHandle == videoOutHandle);
    }
    if (g_buffersFailed || videoOutHandle < 0) {
        return false;
    }

    scePthreadMutexLock(&g_voMutex);
    if (g_buffersReady) {
        const bool match = (g_videoHandle == videoOutHandle);
        scePthreadMutexUnlock(&g_voMutex);
        return match;
    }
    if (g_buffersFailed) {
        scePthreadMutexUnlock(&g_voMutex);
        return false;
    }

    if (!g_fnSetBufferAttribute || !g_fnRegisterBuffers) {
        LogPrintf("Overlay: VideoOut buffer registration symbols missing\n");
        g_buffersFailed = true;
        scePthreadMutexUnlock(&g_voMutex);
        return false;
    }

    // 1. Allocate 4 MB CPU write-back backbuffer for fast alpha-blended software rendering.
    void* cpuMap = nullptr;
    int32_t rc = sceKernelMmap(0, kCpuBufMapSize, VM_PROT_RW, 0x1000 | 0x2, -1, 0, &cpuMap);
    if (rc < 0 || !cpuMap) {
        LogPrintf("Overlay: CPU backbuffer mmap failed (0x%08x)\n", rc);
        g_buffersFailed = true;
        scePthreadMutexUnlock(&g_voMutex);
        return false;
    }
    g_cpuBackbuf = static_cast<uint32_t*>(cpuMap);

    // 2. Allocate 8 MB WC_GARLIC Direct Memory for 2 linear 1280x720 display buffers.
    const size_t dmemSize = sceKernelGetDirectMemorySize();
    rc = sceKernelAllocateDirectMemory(0, static_cast<off_t>(dmemSize),
                                       kDirectMemSize, kDirectMemAlign,
                                       ORBIS_KERNEL_WC_GARLIC, &g_directMemOff);
    if (rc < 0) {
        LogPrintf("Overlay: sceKernelAllocateDirectMemory(8MB) failed (0x%08x, dmemSize=0x%zx)\n",
                  rc, dmemSize);
        sceKernelMunmap(g_cpuBackbuf, kCpuBufMapSize);
        g_cpuBackbuf = nullptr;
        g_buffersFailed = true;
        scePthreadMutexUnlock(&g_voMutex);
        return false;
    }

    void* garlicPtr = nullptr;
    rc = sceKernelMapDirectMemory(&garlicPtr, kDirectMemSize, 0x33 /* CPU_RW | GPU_RW */,
                                  0, g_directMemOff, kDirectMemAlign);
    if (rc < 0 || !garlicPtr) {
        LogPrintf("Overlay: sceKernelMapDirectMemory failed (0x%08x)\n", rc);
        sceKernelReleaseDirectMemory(g_directMemOff, kDirectMemSize);
        g_directMemOff = 0;
        sceKernelMunmap(g_cpuBackbuf, kCpuBufMapSize);
        g_cpuBackbuf = nullptr;
        g_buffersFailed = true;
        scePthreadMutexUnlock(&g_voMutex);
        return false;
    }

    g_garlicBase = garlicPtr;
    g_garlicBufs[0] = g_garlicBase;
    g_garlicBufs[1] = static_cast<uint8_t*>(g_garlicBase) + kBufStrideAligned;
    memset(g_garlicBase, 0, kDirectMemSize);

    // 3. Register our 2 linear 1280x720 A8R8G8B8_SRGB buffers on unused VideoOut slots.
    OrbisVideoOutBufferAttribute attr{};
    g_fnSetBufferAttribute(&attr, 0x80000000u /* A8R8G8B8_SRGB */,
                           ORBIS_VIDEO_OUT_TILING_MODE_LINEAR,
                           ORBIS_VIDEO_OUT_ASPECT_RATIO_16_9,
                           static_cast<uint32_t>(kOverlayWidth),
                           static_cast<uint32_t>(kOverlayHeight),
                           static_cast<uint32_t>(kOverlayWidth));

    static constexpr int32_t kCandidateSlots[] = {12, 10, 8, 6, 14};
    int32_t regRet = -1;
    int32_t chosenSlot = -1;
    for (int32_t startSlot : kCandidateSlots) {
        regRet = g_fnRegisterBuffers(videoOutHandle, startSlot, g_garlicBufs, 2, &attr);
        if (regRet >= 0) {
            chosenSlot = startSlot;
            break;
        }
        LogPrintf("Overlay: RegisterBuffers(handle=%d, start=%d) -> 0x%08x\n",
                  videoOutHandle, startSlot, regRet);
    }

    if (chosenSlot < 0) {
        LogPrintf("Overlay: failed to register VideoOut buffers on handle=%d\n", videoOutHandle);
        sceKernelMunmap(g_garlicBase, kDirectMemSize);
        sceKernelReleaseDirectMemory(g_directMemOff, kDirectMemSize);
        g_garlicBase = nullptr;
        g_directMemOff = 0;
        sceKernelMunmap(g_cpuBackbuf, kCpuBufMapSize);
        g_cpuBackbuf = nullptr;
        g_buffersFailed = true;
        scePthreadMutexUnlock(&g_voMutex);
        NotifyUser("LegoToypad Overlay: VideoOut alloc failed");
        GetOverlayUI().SetOpen(false);
        return false;
    }

    g_videoHandle = videoOutHandle;
    g_slotStart = chosenSlot;
    g_attrGroup = regRet;
    g_flipIdx = 0;
    g_buffersReady = true;
    LogPrintf("Overlay: registered 2x 1280x720 LINEAR buffers on handle=%d slots=[%d,%d] group=%d garlic=%p\n",
              videoOutHandle, g_slotStart, g_slotStart + 1, g_attrGroup, g_garlicBase);
    scePthreadMutexUnlock(&g_voMutex);
    return true;
}

uint32_t PrepareOverlayFrame(int32_t videoOutHandle, uint32_t origDisplayBufferIndex) {
    if (!GetOverlayUI().IsOpen()) {
        return origDisplayBufferIndex;
    }
    if (!EnsureOverlayBuffersRegistered(videoOutHandle)) {
        return origDisplayBufferIndex;
    }

    const uint32_t idx = g_flipIdx;
    GetOverlayUI().Render(g_cpuBackbuf);
    memcpy(g_garlicBufs[idx], g_cpuBackbuf, kFrameBytes);
    g_flipIdx = idx ^ 1u;
    return static_cast<uint32_t>(g_slotStart) + idx;
}

// -----------------------------------------------------------------------------
// DualShock 4 Pad hooks
// -----------------------------------------------------------------------------

int32_t scePadRead_hook(int32_t handle, OrbisPadData* pData, int32_t count) {
    auto orig = reinterpret_cast<int32_t (*)(int32_t, OrbisPadData*, int32_t)>(g_hookPadRead.stub);
    const int32_t ret = orig ? orig(handle, pData, count) : -1;
    if (ret <= 0 || !pData) {
        return ret;
    }

    if (!g_loggedFirstPad && pData[0].connected) {
        g_loggedFirstPad = true;
        LogPrintf("Overlay: Pad input active via scePadRead (handle=%d)\n", handle);
    }

    bool consumed = GetOverlayUI().IsOpen();
    if (pData[0].connected) {
        if (g_primaryPadHandle < 0) {
            g_primaryPadHandle = handle;
        }
        if (handle == g_primaryPadHandle) {
            consumed = GetOverlayUI().ProcessPadInput(pData[0].buttons, pData[0].leftStick.x, pData[0].leftStick.y);
        }
    }

    if (consumed) {
        for (int32_t i = 0; i < ret; ++i) {
            SanitizePadData(&pData[i]);
        }
    }
    return ret;
}

int32_t scePadReadState_hook(int32_t handle, OrbisPadData* pData) {
    auto orig = reinterpret_cast<int32_t (*)(int32_t, OrbisPadData*)>(g_hookPadReadState.stub);
    const int32_t ret = orig ? orig(handle, pData) : -1;
    if (ret != 0 || !pData) {
        return ret;
    }

    if (!g_loggedFirstPad && pData->connected) {
        g_loggedFirstPad = true;
        LogPrintf("Overlay: Pad input active via scePadReadState (handle=%d)\n", handle);
    }

    bool consumed = GetOverlayUI().IsOpen();
    if (pData->connected) {
        if (g_primaryPadHandle < 0) {
            g_primaryPadHandle = handle;
        }
        if (handle == g_primaryPadHandle) {
            consumed = GetOverlayUI().ProcessPadInput(pData->buttons, pData->leftStick.x, pData->leftStick.y);
        }
    }

    if (consumed) {
        SanitizePadData(pData);
    }
    return ret;
}

// -----------------------------------------------------------------------------
// GNM / VideoOut flip hooks
// -----------------------------------------------------------------------------

int32_t sceGnmSubmitAndFlipCommandBuffers_hook(
    uint32_t count, void* dcbGpuAddrs[], uint32_t* dcbSizesInBytes,
    void* ccbGpuAddrs[], uint32_t* ccbSizesInBytes,
    uint32_t videoOutHandle, uint32_t displayBufferIndex,
    uint32_t flipMode, int64_t flipArg) {
    if (!g_loggedFirstFlip) {
        g_loggedFirstFlip = true;
        LogPrintf("Overlay: Flip active via sceGnmSubmitAndFlipCommandBuffers (handle=%u, buf=%u)\n",
                  videoOutHandle, displayBufferIndex);
    }
    const uint32_t targetBuf = PrepareOverlayFrame(static_cast<int32_t>(videoOutHandle), displayBufferIndex);
    auto orig = reinterpret_cast<int32_t (*)(uint32_t, void**, uint32_t*, void**, uint32_t*,
                                             uint32_t, uint32_t, uint32_t, int64_t)>(g_hookGnmFlip.stub);
    return orig ? orig(count, dcbGpuAddrs, dcbSizesInBytes, ccbGpuAddrs, ccbSizesInBytes,
                       videoOutHandle, targetBuf, flipMode, flipArg) : 0;
}

int32_t sceGnmSubmitAndFlipCommandBuffersForWorkload_hook(
    uint64_t workload, uint32_t count, void* dcbGpuAddrs[], uint32_t* dcbSizesInBytes,
    void* ccbGpuAddrs[], uint32_t* ccbSizesInBytes,
    uint32_t videoOutHandle, uint32_t displayBufferIndex,
    uint32_t flipMode, int64_t flipArg) {
    if (!g_loggedFirstFlip) {
        g_loggedFirstFlip = true;
        LogPrintf("Overlay: Flip active via sceGnmSubmitAndFlipCommandBuffersForWorkload (handle=%u, buf=%u)\n",
                  videoOutHandle, displayBufferIndex);
    }
    const uint32_t targetBuf = PrepareOverlayFrame(static_cast<int32_t>(videoOutHandle), displayBufferIndex);
    auto orig = reinterpret_cast<int32_t (*)(uint64_t, uint32_t, void**, uint32_t*, void**, uint32_t*,
                                             uint32_t, uint32_t, uint32_t, int64_t)>(g_hookGnmFlipWorkload.stub);
    return orig ? orig(workload, count, dcbGpuAddrs, dcbSizesInBytes, ccbGpuAddrs, ccbSizesInBytes,
                       videoOutHandle, targetBuf, flipMode, flipArg) : 0;
}

int32_t sceVideoOutSubmitFlip_hook(int32_t videoOutHandle, int32_t displayBufferIndex,
                                   uint32_t flipMode, int64_t flipArg) {
    if (!g_loggedFirstFlip) {
        g_loggedFirstFlip = true;
        LogPrintf("Overlay: Flip active via sceVideoOutSubmitFlip (handle=%d, buf=%d)\n",
                  videoOutHandle, displayBufferIndex);
    }
    const int32_t targetBuf = static_cast<int32_t>(
        PrepareOverlayFrame(videoOutHandle, static_cast<uint32_t>(displayBufferIndex)));
    auto orig = reinterpret_cast<int32_t (*)(int32_t, int32_t, uint32_t, int64_t)>(g_hookVideoSubmitFlip.stub);
    return orig ? orig(videoOutHandle, targetBuf, flipMode, flipArg) : 0;
}

// -----------------------------------------------------------------------------
// Module hooking helpers
// -----------------------------------------------------------------------------

void TryHookPad() {
    if (g_padHooked) return;
    int32_t padMod = -1;
    if (!FindLoadedModuleHandle("libScePad", &padMod, false)) {
        return;
    }
    LogPrintf("Overlay: Found libScePad (handle=%d)\n", padMod);
    void* addr = nullptr;
    if (sceKernelDlsym(padMod, "scePadRead", &addr) == 0 && addr) {
        LogPrintf("Overlay: dlsym(scePadRead) = %p\n", addr);
        g_hookPadRead.name = "scePadRead";
        g_hookPadRead.hookFn = reinterpret_cast<void*>(&scePadRead_hook);
        InstallSafeHook(&g_hookPadRead, addr);
    }
    addr = nullptr;
    if (sceKernelDlsym(padMod, "scePadReadState", &addr) == 0 && addr) {
        LogPrintf("Overlay: dlsym(scePadReadState) = %p\n", addr);
        g_hookPadReadState.name = "scePadReadState";
        g_hookPadReadState.hookFn = reinterpret_cast<void*>(&scePadReadState_hook);
        InstallSafeHook(&g_hookPadReadState, addr);
    }
    g_padHooked = g_hookPadRead.active || g_hookPadReadState.active;
}

void TryHookVideoAndGnm() {
    if (!g_videoHooked) {
        int32_t voMod = -1;
        if (FindLoadedModuleHandle("libSceVideoOut", &voMod, false)) {
            LogPrintf("Overlay: Found libSceVideoOut (handle=%d)\n", voMod);
            void* fnAttr = nullptr;
            void* fnReg = nullptr;
            void* fnUnreg = nullptr;
            if (sceKernelDlsym(voMod, "sceVideoOutSetBufferAttribute", &fnAttr) == 0) {
                g_fnSetBufferAttribute = reinterpret_cast<SetBufAttrFn>(fnAttr);
            }
            if (sceKernelDlsym(voMod, "sceVideoOutRegisterBuffers", &fnReg) == 0) {
                g_fnRegisterBuffers = reinterpret_cast<RegisterBufsFn>(fnReg);
            }
            if (sceKernelDlsym(voMod, "sceVideoOutUnregisterBuffers", &fnUnreg) == 0) {
                g_fnUnregisterBuffers = reinterpret_cast<UnregBufsFn>(fnUnreg);
            }
            void* fnFlip = nullptr;
            if (sceKernelDlsym(voMod, "sceVideoOutSubmitFlip", &fnFlip) == 0 && fnFlip) {
                g_hookVideoSubmitFlip.name = "sceVideoOutSubmitFlip";
                g_hookVideoSubmitFlip.hookFn = reinterpret_cast<void*>(&sceVideoOutSubmitFlip_hook);
                InstallSafeHook(&g_hookVideoSubmitFlip, fnFlip);
            }
            g_videoHooked = (g_fnSetBufferAttribute != nullptr && g_fnRegisterBuffers != nullptr);
        }
    }

    if (!g_gnmHooked) {
        int32_t gnmMod = -1;
        if (FindLoadedModuleHandle("libSceGnmDriver", &gnmMod, false)) {
            LogPrintf("Overlay: Found libSceGnmDriver (handle=%d)\n", gnmMod);
            void* addr = nullptr;
            if (sceKernelDlsym(gnmMod, "sceGnmSubmitAndFlipCommandBuffers", &addr) == 0 && addr) {
                g_hookGnmFlip.name = "sceGnmSubmitAndFlipCommandBuffers";
                g_hookGnmFlip.hookFn = reinterpret_cast<void*>(&sceGnmSubmitAndFlipCommandBuffers_hook);
                InstallSafeHook(&g_hookGnmFlip, addr);
            }
            addr = nullptr;
            if (sceKernelDlsym(gnmMod, "sceGnmSubmitAndFlipCommandBuffersForWorkload", &addr) == 0 && addr) {
                g_hookGnmFlipWorkload.name = "sceGnmSubmitAndFlipCommandBuffersForWorkload";
                g_hookGnmFlipWorkload.hookFn = reinterpret_cast<void*>(&sceGnmSubmitAndFlipCommandBuffersForWorkload_hook);
                InstallSafeHook(&g_hookGnmFlipWorkload, addr);
            }
            g_gnmHooked = g_hookGnmFlip.active || g_hookGnmFlipWorkload.active;
        }
    }
}

void* OverlayWatcherMain(void* /*arg*/) {
    // Wait until libc _init_env has completely finished before mmap/mprotect/hooking
    // system libraries (Pad / VideoOut / GNM).
    sceKernelUsleep(1200000u); // 1.2 s
    LogPrintf("Overlay watcher starting module hooks...\n");
    for (int i = 0; i < 600 && g_watcherRunning; ++i) {
        TryHookPad();
        TryHookVideoAndGnm();
        if (g_padHooked && g_videoHooked && g_gnmHooked) {
            LogPrintf("Overlay: all Pad + VideoOut + GNM hooks ready! Press L3+R3 in-game.\n");
            NotifyUser("LegoToypad Overlay ready: press L3 + R3");
            break;
        }
        sceKernelUsleep(50000u); // 50 ms
    }
    return nullptr;
}

} // namespace

bool InstallOverlayHooks() {
    if (!g_voMutexReady) {
        scePthreadMutexInit(&g_voMutex, nullptr, "ltp_vo");
        g_voMutexReady = true;
    }

    // Always defer overlay hooking out of plugin_load (_init_env) into the background watcher.
    g_watcherRunning = true;
    if (scePthreadCreate(&g_watcherThread, nullptr, OverlayWatcherMain, nullptr, "ltp_ovw") == 0) {
        g_watcherStarted = true;
        return true;
    }
    g_watcherRunning = false;
    return false;
}

void RemoveOverlayHooks() {
    g_watcherRunning = false;
    if (g_watcherStarted) {
        scePthreadJoin(g_watcherThread, nullptr);
        g_watcherStarted = false;
    }

    GetOverlayUI().SetOpen(false);

    RestoreSafeHook(&g_hookVideoSubmitFlip);
    RestoreSafeHook(&g_hookGnmFlipWorkload);
    RestoreSafeHook(&g_hookGnmFlip);
    RestoreSafeHook(&g_hookPadReadState);
    RestoreSafeHook(&g_hookPadRead);

    if (g_voMutexReady) {
        scePthreadMutexLock(&g_voMutex);
        if (g_buffersReady && g_fnUnregisterBuffers && g_videoHandle >= 0 && g_attrGroup >= 0) {
            g_fnUnregisterBuffers(g_videoHandle, g_attrGroup);
        }
        if (g_garlicBase) {
            sceKernelMunmap(g_garlicBase, kDirectMemSize);
            g_garlicBase = nullptr;
        }
        if (g_directMemOff) {
            sceKernelReleaseDirectMemory(g_directMemOff, kDirectMemSize);
            g_directMemOff = 0;
        }
        if (g_cpuBackbuf) {
            sceKernelMunmap(g_cpuBackbuf, kCpuBufMapSize);
            g_cpuBackbuf = nullptr;
        }
        g_buffersReady = false;
        scePthreadMutexUnlock(&g_voMutex);
        scePthreadMutexDestroy(&g_voMutex);
        g_voMutexReady = false;
    }
}

} // namespace LegoToypadPS4
