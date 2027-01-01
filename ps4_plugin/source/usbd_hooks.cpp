#include "usbd_hooks.h"
#include "dimensions_toypad.h"
#include "plugin_log.h"
#include "sce_usbd_types.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <orbis/libkernel.h>

#include <Common.h>

// Exact HDE64 ABI from GoldHEN_Plugins_SDK (declared with <stdint.h> so we do
// not depend on <cstdint> / libc++ headers).
namespace {

constexpr uint32_t kHdeModrm    = 0x00000001u;
constexpr uint32_t kHdeRelative = 0x00000200u;
constexpr uint32_t kHdeError    = 0x00001000u;

#pragma pack(push, 1)
struct Hde64State {
    uint8_t len;
    uint8_t p_rep;
    uint8_t p_lock;
    uint8_t p_seg;
    uint8_t p_66;
    uint8_t p_67;
    uint8_t rex;
    uint8_t rex_w;
    uint8_t rex_r;
    uint8_t rex_x;
    uint8_t rex_b;
    uint8_t opcode;
    uint8_t opcode2;
    uint8_t modrm;
    uint8_t modrm_mod;
    uint8_t modrm_reg;
    uint8_t modrm_rm;
    uint8_t sib;
    uint8_t sib_scale;
    uint8_t sib_index;
    uint8_t sib_base;
    union {
        uint8_t  imm8;
        uint16_t imm16;
        uint32_t imm32;
        uint64_t imm64;
    } imm;
    union {
        uint8_t  disp8;
        uint16_t disp16;
        uint32_t disp32;
    } disp;
    uint32_t flags;
};
#pragma pack(pop)

extern "C" unsigned int hde64_disasm(const void* code, Hde64State* hs);

} // namespace

namespace LegoToypadPS4 {

namespace {

// Sentinel objects distinguishing our virtual Toypad from real USB devices.
struct VirtualUsbdDevice {
    uint32_t magic;
};

struct VirtualUsbdHandle {
    uint32_t magic;
    int32_t  activeConfig;
    int32_t  claimedInterface;
    int32_t  kernelDriverDetached;
};

constexpr uint32_t kVirtualDeviceMagic = 0x4C445450u; // 'LDTP'
constexpr uint32_t kVirtualHandleMagic = 0x4C444844u; // 'LDHD'

VirtualUsbdDevice g_virtualDevice = {kVirtualDeviceMagic};
VirtualUsbdHandle g_virtualHandle = {kVirtualHandleMagic, 1, 0, 0};

inline bool IsVirtualDevice(const SceUsbdDevice* dev) {
    return dev == reinterpret_cast<const SceUsbdDevice*>(&g_virtualDevice);
}

inline bool IsVirtualHandle(const SceUsbdDeviceHandle* handle) {
    return handle == reinterpret_cast<const SceUsbdDeviceHandle*>(&g_virtualHandle);
}

// Static USB descriptors matching the real PDP LEGO Dimensions Reader (0x0E6F:0x0241)
// and shadPS4's DimensionsBackend.
constexpr uint8_t kHidExtraDescriptor[9] = {
    0x09, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22, 0x1D, 0x00
};

const SceUsbdEndpointDescriptor g_endpointDescs[2] = {
    {0x07, 0x05, 0x81, 0x03, 0x0020, 0x01, 0x00, 0x00, nullptr, 0},
    {0x07, 0x05, 0x01, 0x03, 0x0020, 0x01, 0x00, 0x00, kHidExtraDescriptor, 9},
};

const SceUsbdInterfaceDescriptor g_interfaceDesc = {
    0x09, 0x04, 0x00, 0x00, 0x02, 0x03, 0x00, 0x00, 0x00,
    g_endpointDescs, kHidExtraDescriptor, 9
};

const SceUsbdInterface g_interface = {
    &g_interfaceDesc, 1
};

SceUsbdConfigDescriptor g_configDesc = {
    0x09, 0x02, 0x0029, 0x01, 0x01, 0x00, 0x80, 0xFA,
    &g_interface, nullptr, 0
};

const SceUsbdDeviceDescriptor g_deviceDesc = {
    0x12, 0x01, 0x0200, 0x00, 0x00, 0x00, 0x20,
    kToypadVid, kToypadPid, 0x0200, 0x01, 0x02, 0x00, 0x01
};

// Tracked wrapped device lists returned by sceUsbdGetDeviceList_hook.
struct WrappedListEntry {
    SceUsbdDevice** wrapped;
    SceUsbdDevice** realList;
};

constexpr size_t kMaxWrappedLists = 16;
WrappedListEntry  g_wrappedLists[kMaxWrappedLists]{};
OrbisPthreadMutex g_listMutex;

// Virtual async transfer queues.
constexpr size_t kMaxTransfers = 32;

struct TransferRing {
    SceUsbdTransfer* items[kMaxTransfers]{};
    size_t head = 0;
    size_t tail = 0;
    size_t count = 0;

    bool Empty() const { return count == 0; }
    void Clear() { head = tail = count = 0; }

    bool Push(SceUsbdTransfer* tx) {
        if (count >= kMaxTransfers) {
            return false;
        }
        items[tail] = tx;
        tail = (tail + 1) % kMaxTransfers;
        ++count;
        return true;
    }

    SceUsbdTransfer* Pop() {
        if (count == 0) {
            return nullptr;
        }
        SceUsbdTransfer* tx = items[head];
        head = (head + 1) % kMaxTransfers;
        --count;
        return tx;
    }

    bool Remove(SceUsbdTransfer* target) {
        for (size_t i = 0; i < count; ++i) {
            const size_t idx = (head + i) % kMaxTransfers;
            if (items[idx] == target) {
                for (size_t j = i; j + 1 < count; ++j) {
                    const size_t cur = (head + j) % kMaxTransfers;
                    const size_t nxt = (head + j + 1) % kMaxTransfers;
                    items[cur] = items[nxt];
                }
                --count;
                tail = (head + count) % kMaxTransfers;
                return true;
            }
        }
        return false;
    }
};

OrbisPthreadMutex g_transferMutex;
TransferRing      g_pendingIn;
TransferRing      g_completedOut;
TransferRing      g_cancelledTx;
bool              g_mutexesReady = false;
volatile bool     g_usbdHooksInstalled = false;
volatile bool     g_virtualDeviceReady = false;
bool              g_loggedFirstList = false;
bool              g_loggedFirstOutTx = false;
bool              g_loggedFirstInTx = false;
bool              g_loggedFirstHandleEvents = false;
bool              g_loggedFirstOutCb = false;
bool              g_loggedFirstInCb = false;
uint32_t          g_openVidPidCount = 0;
uint32_t          g_resetCount = 0;

// Background watcher thread that waits for the game to load libSceUsbd.sprx
// without touching libSceSysmodule.sprx.
volatile bool g_watcherRunning = false;
OrbisPthread  g_watcherThread{};
bool          g_watcherStarted = false;

// Dedicated dispatch thread for virtual Toypad async callbacks.
// Delivering virtual transfer callbacks from our own serialized thread ensures
// Wake/Seed/Challenge/IN responses always fire even if the game's event thread
// entered real sceUsbdHandleEvents() before our watcher attached.
volatile bool g_cbThreadRunning = false;
OrbisPthread  g_cbThread{};
bool          g_cbThreadStarted = false;

// Shared RWX pool for call-original stubs (one sceKernelMmap allocation).
constexpr size_t kStubPoolSize = 16384;
uint8_t* g_stubPool = nullptr;
size_t   g_stubPoolUsed = 0;

// Function pointer for freeing transfers with SCE_USBD_TRANSFER_FREE_TRANSFER.
using FreeTransferFn = void (*)(SceUsbdTransfer*);
FreeTransferFn g_realFreeTransfer = nullptr;

// Safe 5-byte relative (or 14-byte absolute) prologue hook with RIP-relative guard.
struct SafeHook {
    const char* name;
    void*       hookFn;
    void*       target;
    void*       stub;
    size_t      copiedLen;
    uint8_t     origBytes[32];
    bool        active;
};

#define USBD_HOOK_ID_LIST(X) \
    X(sceUsbdInit) \
    X(sceUsbdExit) \
    X(sceUsbdGetDeviceList) \
    X(sceUsbdFreeDeviceList) \
    X(sceUsbdRefDevice) \
    X(sceUsbdUnrefDevice) \
    X(sceUsbdGetDeviceDescriptor) \
    X(sceUsbdGetActiveConfigDescriptor) \
    X(sceUsbdGetConfigDescriptor) \
    X(sceUsbdGetConfigDescriptorByValue) \
    X(sceUsbdFreeConfigDescriptor) \
    X(sceUsbdGetBusNumber) \
    X(sceUsbdGetDeviceAddress) \
    X(sceUsbdGetDeviceSpeed) \
    X(sceUsbdGetMaxPacketSize) \
    X(sceUsbdOpen) \
    X(sceUsbdOpenDeviceWithVidPid) \
    X(sceUsbdClose) \
    X(sceUsbdGetDevice) \
    X(sceUsbdGetConfiguration) \
    X(sceUsbdSetConfiguration) \
    X(sceUsbdClaimInterface) \
    X(sceUsbdReleaseInterface) \
    X(sceUsbdSetInterfaceAltSetting) \
    X(sceUsbdClearHalt) \
    X(sceUsbdResetDevice) \
    X(sceUsbdKernelDriverActive) \
    X(sceUsbdDetachKernelDriver) \
    X(sceUsbdAttachKernelDriver) \
    X(sceUsbdControlTransfer) \
    X(sceUsbdInterruptTransfer) \
    X(sceUsbdSubmitTransfer) \
    X(sceUsbdCancelTransfer) \
    X(sceUsbdHandleEvents) \
    X(sceUsbdHandleEventsTimeout) \
    X(sceUsbdHandleEventsLocked) \
    X(sceUsbdWaitForEvent) \
    X(sceUsbdCheckConnected) \
    X(sceUsbdGetStringDescriptorAscii)

enum HookIndex {
#define ENUM_ITEM(name) kHook_##name,
    USBD_HOOK_ID_LIST(ENUM_ITEM)
#undef ENUM_ITEM
    kHookCount
};

SafeHook g_hooks[kHookCount]{};

template <typename FnType>
inline FnType OrigFn(HookIndex idx) {
    return reinterpret_cast<FnType>(g_hooks[idx].stub);
}

void WriteAbsJump64(uint8_t* dst, uint64_t targetAddr) {
    dst[0] = 0xFF;
    dst[1] = 0x25;
    dst[2] = 0x00;
    dst[3] = 0x00;
    dst[4] = 0x00;
    dst[5] = 0x00;
    memcpy(dst + 6, &targetAddr, sizeof(targetAddr));
}

void WriteAbsCall64(uint8_t* dst, uint64_t targetAddr) {
    // FF 15 02 00 00 00  call qword ptr [rip + 2]
    // EB 08              jmp  short +8 (skips 8-byte targetAddr)
    // <8-byte targetAddr>
    dst[0] = 0xFF;
    dst[1] = 0x15;
    dst[2] = 0x02;
    dst[3] = 0x00;
    dst[4] = 0x00;
    dst[5] = 0x00;
    dst[6] = 0xEB;
    dst[7] = 0x08;
    memcpy(dst + 8, &targetAddr, sizeof(targetAddr));
}

void FormatFirstBytes(const void* addr, char out[64]) {
    const auto* b = static_cast<const uint8_t*>(addr);
    snprintf(out, 64,
             "%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
             b[0], b[1], b[2], b[3], b[4], b[5], b[6],
             b[7], b[8], b[9], b[10], b[11], b[12], b[13]);
}

bool InstallSafeHook(SafeHook* slot, void* targetFn) {
    if (!slot || !targetFn || !slot->hookFn || !g_stubPool) {
        return false;
    }

    const uint64_t targetAddr = reinterpret_cast<uint64_t>(targetFn);
    const uint64_t hookAddr = reinterpret_cast<uint64_t>(slot->hookFn);
    const int64_t relDiff = static_cast<int64_t>(hookAddr) - static_cast<int64_t>(targetAddr + 5u);
    const bool canRel32 = (relDiff >= -0x7FFF0000LL && relDiff <= 0x7FFF0000LL);
    const size_t minPatch = canRel32 ? 5u : 14u;

    const auto* code = static_cast<const uint8_t*>(targetFn);

    // Special case: function is a 5-byte relative tail-jump (0xE9 rel32).
    if (canRel32 && code[0] == 0xE9) {
        int32_t origDisp = 0;
        memcpy(&origDisp, code + 1, sizeof(origDisp));
        const uint64_t origTarget = static_cast<uint64_t>(static_cast<int64_t>(targetAddr + 5u) + origDisp);

        slot->target = targetFn;
        slot->copiedLen = 5u;
        memcpy(slot->origBytes, code, 5u);
        slot->stub = reinterpret_cast<void*>(origTarget);

        sceKernelMprotect(targetFn, 5u, VM_PROT_ALL);
        uint8_t jmp5[5];
        jmp5[0] = 0xE9;
        const int32_t disp32 = static_cast<int32_t>(relDiff);
        memcpy(jmp5 + 1, &disp32, sizeof(disp32));
        memcpy(targetFn, jmp5, 5u);
        slot->active = true;
        LogPrintf("  Hooked %-34s @ %p (rel32 tail-jmp -> orig %p)\n",
                  slot->name, targetFn, slot->stub);
        return true;
    }

    // Build relocated stub in a local buffer first; relocate E8 (call rel32)
    // and E9 (jmp rel32) cleanly into 64-bit absolute forms so Sony's
    // libSceUsbd wrappers (push rbp; mov rbp, rsp; call libusb_xxx) hook safely.
    uint8_t stubBuf[128];
    size_t stubLen = 0;
    size_t copied = 0;
    bool endedWithUncondJmp = false;
    bool relocatedBranch = false;

    while (copied < minPatch) {
        Hde64State hs{};
        const unsigned int len = hde64_disasm(code + copied, &hs);
        if (len == 0 || (hs.flags & kHdeError) != 0) {
            char hex[64];
            FormatFirstBytes(targetFn, hex);
            LogPrintf("  SKIP %-34s @ %p: disasm error [%s]\n", slot->name, targetFn, hex);
            return false;
        }
        const bool isRipRel = ((hs.flags & kHdeModrm) != 0) && (hs.modrm_mod == 0) && (hs.modrm_rm == 5);
        const bool isRelBranch = (hs.flags & kHdeRelative) != 0;
        const bool isRetOrInt3 = (hs.opcode == 0xC3 || hs.opcode == 0xC2 || hs.opcode == 0xCC);

        if (isRipRel || isRetOrInt3) {
            char hex[64];
            FormatFirstBytes(targetFn, hex);
            LogPrintf("  SKIP %-34s @ %p: unsafe insn at +%zu (rip=%d ret=%d) [%s]\n",
                      slot->name, targetFn, copied, isRipRel ? 1 : 0, isRetOrInt3 ? 1 : 0, hex);
            return false;
        }

        if (isRelBranch) {
            if (hs.opcode == 0xE8 && len == 5u) {
                // Relocate call rel32 -> 16-byte register-clean absolute call.
                int32_t disp = 0;
                memcpy(&disp, code + copied + 1, sizeof(disp));
                const uint64_t callTarget =
                    static_cast<uint64_t>(static_cast<int64_t>(targetAddr + copied + 5u) + disp);
                if (stubLen + 16u + 14u > sizeof(stubBuf)) {
                    return false;
                }
                WriteAbsCall64(stubBuf + stubLen, callTarget);
                stubLen += 16u;
                relocatedBranch = true;
            } else if (hs.opcode == 0xE9 && len == 5u) {
                // Relocate jmp rel32 -> 14-byte absolute jump (ends stub).
                int32_t disp = 0;
                memcpy(&disp, code + copied + 1, sizeof(disp));
                const uint64_t jmpTarget =
                    static_cast<uint64_t>(static_cast<int64_t>(targetAddr + copied + 5u) + disp);
                if (stubLen + 14u > sizeof(stubBuf)) {
                    return false;
                }
                WriteAbsJump64(stubBuf + stubLen, jmpTarget);
                stubLen += 14u;
                endedWithUncondJmp = true;
                relocatedBranch = true;
            } else {
                char hex[64];
                FormatFirstBytes(targetFn, hex);
                LogPrintf("  SKIP %-34s @ %p: unsupported rel branch op=0x%02X at +%zu [%s]\n",
                          slot->name, targetFn, hs.opcode, copied, hex);
                return false;
            }
        } else {
            if (stubLen + len + 14u > sizeof(stubBuf)) {
                return false;
            }
            memcpy(stubBuf + stubLen, code + copied, len);
            stubLen += len;
        }

        copied += len;
        if (copied > sizeof(slot->origBytes)) {
            LogPrintf("  SKIP %-34s @ %p: prologue too wide (%zu)\n", slot->name, targetFn, copied);
            return false;
        }
        if (endedWithUncondJmp) {
            break;
        }
    }

    if (copied < minPatch) {
        char hex[64];
        FormatFirstBytes(targetFn, hex);
        LogPrintf("  SKIP %-34s @ %p: function shorter than %zuB [%s]\n",
                  slot->name, targetFn, minPatch, hex);
        return false;
    }

    if (!endedWithUncondJmp) {
        WriteAbsJump64(stubBuf + stubLen, targetAddr + copied);
        stubLen += 14u;
    }

    const size_t alignedUsed = (g_stubPoolUsed + 15u) & ~static_cast<size_t>(15u);
    if (alignedUsed + stubLen > kStubPoolSize) {
        LogPrintf("  SKIP %-34s: stub pool full\n", slot->name);
        return false;
    }

    uint8_t* stub = g_stubPool + alignedUsed;
    g_stubPoolUsed = alignedUsed + stubLen;
    memcpy(stub, stubBuf, stubLen);

    slot->target = targetFn;
    slot->copiedLen = copied;
    memcpy(slot->origBytes, code, copied);
    slot->stub = stub;

    sceKernelMprotect(targetFn, copied, VM_PROT_ALL);
    if (canRel32) {
        uint8_t patch[32];
        memset(patch, 0x90, copied);
        patch[0] = 0xE9;
        const int32_t disp32 = static_cast<int32_t>(relDiff);
        memcpy(patch + 1, &disp32, sizeof(disp32));
        memcpy(targetFn, patch, copied);
    } else {
        uint8_t patch[32];
        memset(patch, 0x90, copied);
        WriteAbsJump64(patch, hookAddr);
        memcpy(targetFn, patch, copied);
    }

    slot->active = true;
    LogPrintf("  Hooked %-34s @ %p (%s, %zuB%s)\n",
              slot->name, targetFn, canRel32 ? "rel32" : "abs64", copied,
              relocatedBranch ? ", reloc" : "");
    return true;
}

void CompleteTransferNow(SceUsbdTransfer* tx, int32_t status, int32_t actualLen) {
    if (!tx) {
        return;
    }
    const uint8_t flags = tx->flags;
    tx->status = status;
    tx->actual_length = actualLen;
    if (tx->callback) {
        tx->callback(tx);
    }
    if ((flags & SCE_USBD_TRANSFER_FREE_TRANSFER) && g_realFreeTransfer) {
        g_realFreeTransfer(tx);
    }
}

bool ProcessVirtualEvents(uint32_t waitUs) {
    // Capture wakeSeq BEFORE checking queues so a concurrent SubmitTransfer
    // can never slip in between our check and WaitForActivity().
    const uint32_t seenSeq = GetToypad().GetWakeSeq();

    SceUsbdTransfer* cancelledLocal[kMaxTransfers];
    size_t cancelledCount = 0;

    SceUsbdTransfer* completedOutLocal[kMaxTransfers];
    size_t completedOutCount = 0;

    bool hasPendingIn = false;

    scePthreadMutexLock(&g_transferMutex);
    while (auto* tx = g_cancelledTx.Pop()) {
        if (cancelledCount < kMaxTransfers) {
            cancelledLocal[cancelledCount++] = tx;
        }
    }
    while (auto* tx = g_completedOut.Pop()) {
        if (completedOutCount < kMaxTransfers) {
            completedOutLocal[completedOutCount++] = tx;
        }
    }
    hasPendingIn = !g_pendingIn.Empty();
    scePthreadMutexUnlock(&g_transferMutex);

    for (size_t i = 0; i < cancelledCount; ++i) {
        CompleteTransferNow(cancelledLocal[i], SCE_USBD_TRANSFER_CANCELLED, 0);
    }
    for (size_t i = 0; i < completedOutCount; ++i) {
        SceUsbdTransfer* tx = completedOutLocal[i];
        if (!g_loggedFirstOutCb) {
            g_loggedFirstOutCb = true;
            LogPrintf("Delivering first virtual OUT callback (cb=%p, len=%d)\n",
                      reinterpret_cast<void*>(tx->callback), tx->length);
        }
        CompleteTransferNow(tx, SCE_USBD_TRANSFER_COMPLETED, tx->length);
    }

    bool handledAnything = (cancelledCount > 0 || completedOutCount > 0);

    if (hasPendingIn) {
        uint8_t pkt[kPacketSize];
        bool gotPacket = GetToypad().TryPopResponse(pkt);
        if (!gotPacket && !handledAnything && waitUs > 0) {
            const uint32_t capUs = waitUs > 10000u ? 10000u : waitUs;
            gotPacket = GetToypad().PopResponseWait(pkt, capUs);
        }

        if (gotPacket) {
            scePthreadMutexLock(&g_transferMutex);
            SceUsbdTransfer* inTx = g_pendingIn.Pop();
            scePthreadMutexUnlock(&g_transferMutex);

            if (inTx) {
                if (inTx->buffer && inTx->length > 0) {
                    const size_t toCopy = static_cast<size_t>(inTx->length) < kPacketSize
                                              ? static_cast<size_t>(inTx->length)
                                              : kPacketSize;
                    memcpy(inTx->buffer, pkt, toCopy);
                }
                if (!g_loggedFirstInCb) {
                    g_loggedFirstInCb = true;
                    LogPrintf("Delivering first virtual IN callback (cb=%p, pkt[0..3]=%02X %02X %02X %02X)\n",
                              reinterpret_cast<void*>(inTx->callback), pkt[0], pkt[1], pkt[2], pkt[3]);
                }
                CompleteTransferNow(inTx, SCE_USBD_TRANSFER_COMPLETED,
                                    inTx->length < static_cast<int32_t>(kPacketSize)
                                        ? inTx->length
                                        : static_cast<int32_t>(kPacketSize));
                handledAnything = true;
            }
        }
        return true;
    }

    // Even when no virtual transfer is pending YET (e.g., game's event thread
    // enters sceUsbdHandleEvents before submitting its first transfer), NEVER
    // let it block indefinitely inside real libSceUsbd's kernel poll()!
    if (!handledAnything && waitUs > 0 && g_virtualDeviceReady) {
        const uint32_t capUs = waitUs > 10000u ? 10000u : waitUs;
        GetToypad().WaitForActivity(seenSeq, capUs);
    }

    return g_virtualDeviceReady || handledAnything;
}

// -----------------------------------------------------------------------------
// Hooked libSceUsbd functions
// -----------------------------------------------------------------------------

int32_t sceUsbdInit_hook() {
    auto orig = OrigFn<int32_t (*)()>(kHook_sceUsbdInit);
    int32_t ret = orig ? orig() : SCE_USBD_OK;
    LogPrintf("sceUsbdInit() -> 0x%08x\n", ret);
    return ret;
}

void sceUsbdExit_hook() {
    LogPrintf("sceUsbdExit()\n");
    auto orig = OrigFn<void (*)()>(kHook_sceUsbdExit);
    if (orig) {
        orig();
    }
}

int64_t sceUsbdGetDeviceList_hook(SceUsbdDevice*** list) {
    if (!list) {
        return SCE_USBD_ERROR_INVALID_ARG;
    }

    auto origGetList = OrigFn<int64_t (*)(SceUsbdDevice***)>(kHook_sceUsbdGetDeviceList);
    auto origGetDesc = OrigFn<int32_t (*)(SceUsbdDevice*, SceUsbdDeviceDescriptor*)>(kHook_sceUsbdGetDeviceDescriptor);

    SceUsbdDevice** realList = nullptr;
    int64_t realCount = origGetList ? origGetList(&realList) : 0;
    if (realCount < 0) {
        realList = nullptr;
        realCount = 0;
    }

    if (!g_virtualDeviceReady) {
        *list = realList;
        return realCount;
    }

    bool realToypadFound = false;
    if (realList && origGetDesc) {
        for (int64_t i = 0; i < realCount; ++i) {
            SceUsbdDeviceDescriptor d{};
            if (origGetDesc(realList[i], &d) == SCE_USBD_OK &&
                d.idVendor == kToypadVid && d.idProduct == kToypadPid) {
                realToypadFound = true;
                break;
            }
        }
    }

    if (realToypadFound) {
        *list = realList;
        return realCount;
    }

    const size_t totalCount = static_cast<size_t>(realCount) + 1u;
    auto** wrapped = static_cast<SceUsbdDevice**>(calloc(totalCount + 1u, sizeof(SceUsbdDevice*)));
    if (!wrapped) {
        if (realList) {
            auto origFree = OrigFn<void (*)(SceUsbdDevice**, int32_t)>(kHook_sceUsbdFreeDeviceList);
            if (origFree) origFree(realList, 1);
        }
        return SCE_USBD_ERROR_NO_MEM;
    }

    for (int64_t i = 0; i < realCount; ++i) {
        wrapped[i] = realList[i];
    }
    wrapped[realCount] = reinterpret_cast<SceUsbdDevice*>(&g_virtualDevice);
    wrapped[realCount + 1] = nullptr;

    scePthreadMutexLock(&g_listMutex);
    for (size_t i = 0; i < kMaxWrappedLists; ++i) {
        if (g_wrappedLists[i].wrapped == nullptr) {
            g_wrappedLists[i].wrapped = wrapped;
            g_wrappedLists[i].realList = realList;
            break;
        }
    }
    scePthreadMutexUnlock(&g_listMutex);

    if (!g_loggedFirstList) {
        g_loggedFirstList = true;
        LogPrintf("sceUsbdGetDeviceList: injecting virtual Toypad (realCount=%lld)\n",
                  static_cast<long long>(realCount));
    }

    *list = wrapped;
    return static_cast<int64_t>(totalCount);
}

void sceUsbdFreeDeviceList_hook(SceUsbdDevice** list, int32_t unrefDevices) {
    if (!list) {
        return;
    }

    SceUsbdDevice** realList = nullptr;
    bool wasWrapped = false;

    scePthreadMutexLock(&g_listMutex);
    for (size_t i = 0; i < kMaxWrappedLists; ++i) {
        if (g_wrappedLists[i].wrapped == list) {
            realList = g_wrappedLists[i].realList;
            g_wrappedLists[i].wrapped = nullptr;
            g_wrappedLists[i].realList = nullptr;
            wasWrapped = true;
            break;
        }
    }
    scePthreadMutexUnlock(&g_listMutex);

    auto orig = OrigFn<void (*)(SceUsbdDevice**, int32_t)>(kHook_sceUsbdFreeDeviceList);
    if (wasWrapped) {
        free(list);
        if (realList && orig) {
            orig(realList, unrefDevices);
        }
    } else if (orig) {
        orig(list, unrefDevices);
    }
}

SceUsbdDevice* sceUsbdRefDevice_hook(SceUsbdDevice* dev) {
    if (IsVirtualDevice(dev)) {
        return dev;
    }
    auto orig = OrigFn<SceUsbdDevice* (*)(SceUsbdDevice*)>(kHook_sceUsbdRefDevice);
    return orig ? orig(dev) : dev;
}

void sceUsbdUnrefDevice_hook(SceUsbdDevice* dev) {
    if (IsVirtualDevice(dev)) {
        return;
    }
    auto orig = OrigFn<void (*)(SceUsbdDevice*)>(kHook_sceUsbdUnrefDevice);
    if (orig) {
        orig(dev);
    }
}

int32_t sceUsbdGetDeviceDescriptor_hook(SceUsbdDevice* dev, SceUsbdDeviceDescriptor* desc) {
    if (IsVirtualDevice(dev)) {
        if (!desc) return SCE_USBD_ERROR_INVALID_ARG;
        *desc = g_deviceDesc;
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDevice*, SceUsbdDeviceDescriptor*)>(kHook_sceUsbdGetDeviceDescriptor);
    return orig ? orig(dev, desc) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdGetActiveConfigDescriptor_hook(SceUsbdDevice* dev, SceUsbdConfigDescriptor** config) {
    if (IsVirtualDevice(dev)) {
        if (!config) return SCE_USBD_ERROR_INVALID_ARG;
        *config = &g_configDesc;
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDevice*, SceUsbdConfigDescriptor**)>(kHook_sceUsbdGetActiveConfigDescriptor);
    return orig ? orig(dev, config) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdGetConfigDescriptor_hook(SceUsbdDevice* dev, uint8_t configIndex, SceUsbdConfigDescriptor** config) {
    if (IsVirtualDevice(dev)) {
        if (!config) return SCE_USBD_ERROR_INVALID_ARG;
        if (configIndex != 0) return SCE_USBD_ERROR_NOT_FOUND;
        *config = &g_configDesc;
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDevice*, uint8_t, SceUsbdConfigDescriptor**)>(kHook_sceUsbdGetConfigDescriptor);
    return orig ? orig(dev, configIndex, config) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdGetConfigDescriptorByValue_hook(SceUsbdDevice* dev, uint8_t bConfigurationValue, SceUsbdConfigDescriptor** config) {
    if (IsVirtualDevice(dev)) {
        if (!config) return SCE_USBD_ERROR_INVALID_ARG;
        if (bConfigurationValue != 1) return SCE_USBD_ERROR_NOT_FOUND;
        *config = &g_configDesc;
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDevice*, uint8_t, SceUsbdConfigDescriptor**)>(kHook_sceUsbdGetConfigDescriptorByValue);
    return orig ? orig(dev, bConfigurationValue, config) : SCE_USBD_ERROR_NO_DEVICE;
}

void sceUsbdFreeConfigDescriptor_hook(SceUsbdConfigDescriptor* config) {
    if (config == &g_configDesc) {
        return;
    }
    auto orig = OrigFn<void (*)(SceUsbdConfigDescriptor*)>(kHook_sceUsbdFreeConfigDescriptor);
    if (orig) {
        orig(config);
    }
}

uint8_t sceUsbdGetBusNumber_hook(SceUsbdDevice* dev) {
    if (IsVirtualDevice(dev)) {
        return 1;
    }
    auto orig = OrigFn<uint8_t (*)(SceUsbdDevice*)>(kHook_sceUsbdGetBusNumber);
    return orig ? orig(dev) : 0;
}

uint8_t sceUsbdGetDeviceAddress_hook(SceUsbdDevice* dev) {
    if (IsVirtualDevice(dev)) {
        return 1;
    }
    auto orig = OrigFn<uint8_t (*)(SceUsbdDevice*)>(kHook_sceUsbdGetDeviceAddress);
    return orig ? orig(dev) : 0;
}

int32_t sceUsbdGetDeviceSpeed_hook(SceUsbdDevice* dev) {
    if (IsVirtualDevice(dev)) {
        return SCE_USBD_SPEED_FULL;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDevice*)>(kHook_sceUsbdGetDeviceSpeed);
    return orig ? orig(dev) : SCE_USBD_SPEED_UNKNOWN;
}

int32_t sceUsbdGetMaxPacketSize_hook(SceUsbdDevice* dev, uint8_t endpoint) {
    if (IsVirtualDevice(dev)) {
        (void)endpoint;
        return static_cast<int32_t>(kPacketSize);
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDevice*, uint8_t)>(kHook_sceUsbdGetMaxPacketSize);
    return orig ? orig(dev, endpoint) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdOpen_hook(SceUsbdDevice* dev, SceUsbdDeviceHandle** devHandle) {
    if (IsVirtualDevice(dev)) {
        if (!devHandle) return SCE_USBD_ERROR_INVALID_ARG;
        *devHandle = reinterpret_cast<SceUsbdDeviceHandle*>(&g_virtualHandle);
        LogPrintf("sceUsbdOpen(virtual Toypad) -> OK\n");
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDevice*, SceUsbdDeviceHandle**)>(kHook_sceUsbdOpen);
    return orig ? orig(dev, devHandle) : SCE_USBD_ERROR_NO_DEVICE;
}

SceUsbdDeviceHandle* sceUsbdOpenDeviceWithVidPid_hook(uint16_t vid, uint16_t pid) {
    if (vid == kToypadVid && pid == kToypadPid) {
        ++g_openVidPidCount;
        if (g_openVidPidCount <= 5 || (g_openVidPidCount % 500) == 0) {
            LogPrintf("sceUsbdOpenDeviceWithVidPid(0x%04X, 0x%04X) -> virtual handle (#%u)\n",
                      vid, pid, g_openVidPidCount);
        }
        return reinterpret_cast<SceUsbdDeviceHandle*>(&g_virtualHandle);
    }
    auto orig = OrigFn<SceUsbdDeviceHandle* (*)(uint16_t, uint16_t)>(kHook_sceUsbdOpenDeviceWithVidPid);
    return orig ? orig(vid, pid) : nullptr;
}

void sceUsbdClose_hook(SceUsbdDeviceHandle* devHandle) {
    if (IsVirtualHandle(devHandle)) {
        LogPrintf("sceUsbdClose(virtual Toypad)\n");
        scePthreadMutexLock(&g_transferMutex);
        g_pendingIn.Clear();
        g_completedOut.Clear();
        g_cancelledTx.Clear();
        scePthreadMutexUnlock(&g_transferMutex);
        return;
    }
    auto orig = OrigFn<void (*)(SceUsbdDeviceHandle*)>(kHook_sceUsbdClose);
    if (orig) {
        orig(devHandle);
    }
}

SceUsbdDevice* sceUsbdGetDevice_hook(SceUsbdDeviceHandle* devHandle) {
    if (IsVirtualHandle(devHandle)) {
        return reinterpret_cast<SceUsbdDevice*>(&g_virtualDevice);
    }
    auto orig = OrigFn<SceUsbdDevice* (*)(SceUsbdDeviceHandle*)>(kHook_sceUsbdGetDevice);
    return orig ? orig(devHandle) : nullptr;
}

int32_t sceUsbdGetConfiguration_hook(SceUsbdDeviceHandle* devHandle, int32_t* config) {
    if (IsVirtualHandle(devHandle)) {
        if (config) *config = g_virtualHandle.activeConfig;
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDeviceHandle*, int32_t*)>(kHook_sceUsbdGetConfiguration);
    return orig ? orig(devHandle, config) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdSetConfiguration_hook(SceUsbdDeviceHandle* devHandle, int32_t config) {
    if (IsVirtualHandle(devHandle)) {
        g_virtualHandle.activeConfig = config;
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDeviceHandle*, int32_t)>(kHook_sceUsbdSetConfiguration);
    return orig ? orig(devHandle, config) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdClaimInterface_hook(SceUsbdDeviceHandle* devHandle, int32_t iface) {
    if (IsVirtualHandle(devHandle)) {
        g_virtualHandle.claimedInterface = iface;
        LogPrintf("sceUsbdClaimInterface(virtual Toypad, %d) -> OK\n", iface);
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDeviceHandle*, int32_t)>(kHook_sceUsbdClaimInterface);
    return orig ? orig(devHandle, iface) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdReleaseInterface_hook(SceUsbdDeviceHandle* devHandle, int32_t iface) {
    if (IsVirtualHandle(devHandle)) {
        (void)iface;
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDeviceHandle*, int32_t)>(kHook_sceUsbdReleaseInterface);
    return orig ? orig(devHandle, iface) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdSetInterfaceAltSetting_hook(SceUsbdDeviceHandle* devHandle, int32_t iface, int32_t alt) {
    if (IsVirtualHandle(devHandle)) {
        (void)iface;
        (void)alt;
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDeviceHandle*, int32_t, int32_t)>(kHook_sceUsbdSetInterfaceAltSetting);
    return orig ? orig(devHandle, iface, alt) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdClearHalt_hook(SceUsbdDeviceHandle* devHandle, uint8_t endpoint) {
    if (IsVirtualHandle(devHandle)) {
        (void)endpoint;
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDeviceHandle*, uint8_t)>(kHook_sceUsbdClearHalt);
    return orig ? orig(devHandle, endpoint) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdResetDevice_hook(SceUsbdDeviceHandle* devHandle) {
    if (IsVirtualHandle(devHandle)) {
        ++g_resetCount;
        if (g_resetCount <= 5 || (g_resetCount % 500) == 0) {
            LogPrintf("sceUsbdResetDevice(virtual Toypad) -> OK (#%u)\n", g_resetCount);
        }
        scePthreadMutexLock(&g_transferMutex);
        g_pendingIn.Clear();
        g_completedOut.Clear();
        g_cancelledTx.Clear();
        scePthreadMutexUnlock(&g_transferMutex);
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDeviceHandle*)>(kHook_sceUsbdResetDevice);
    return orig ? orig(devHandle) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdKernelDriverActive_hook(SceUsbdDeviceHandle* devHandle, int32_t iface) {
    if (IsVirtualHandle(devHandle)) {
        (void)iface;
        return g_virtualHandle.kernelDriverDetached ? 0 : 1;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDeviceHandle*, int32_t)>(kHook_sceUsbdKernelDriverActive);
    return orig ? orig(devHandle, iface) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdDetachKernelDriver_hook(SceUsbdDeviceHandle* devHandle, int32_t iface) {
    if (IsVirtualHandle(devHandle)) {
        (void)iface;
        g_virtualHandle.kernelDriverDetached = 1;
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDeviceHandle*, int32_t)>(kHook_sceUsbdDetachKernelDriver);
    return orig ? orig(devHandle, iface) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdAttachKernelDriver_hook(SceUsbdDeviceHandle* devHandle, int32_t iface) {
    if (IsVirtualHandle(devHandle)) {
        (void)iface;
        g_virtualHandle.kernelDriverDetached = 0;
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDeviceHandle*, int32_t)>(kHook_sceUsbdAttachKernelDriver);
    return orig ? orig(devHandle, iface) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdCheckConnected_hook(SceUsbdDeviceHandle* devHandle) {
    if (IsVirtualHandle(devHandle)) {
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDeviceHandle*)>(kHook_sceUsbdCheckConnected);
    return orig ? orig(devHandle) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdGetStringDescriptorAscii_hook(SceUsbdDeviceHandle* devHandle, uint8_t descIndex,
                                             uint8_t* data, int32_t length) {
    if (IsVirtualHandle(devHandle)) {
        if (!data || length <= 0) return SCE_USBD_ERROR_INVALID_ARG;
        const char* str = "";
        if (descIndex == 1) str = "PDP";
        else if (descIndex == 2) str = "LEGO READER V2.10";
        const int32_t n = snprintf(reinterpret_cast<char*>(data), static_cast<size_t>(length), "%s", str);
        return n >= 0 ? (n < length ? n : length - 1) : 0;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDeviceHandle*, uint8_t, uint8_t*, int32_t)>(kHook_sceUsbdGetStringDescriptorAscii);
    return orig ? orig(devHandle, descIndex, data, length) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdControlTransfer_hook(SceUsbdDeviceHandle* devHandle, uint8_t requestType, uint8_t bRequest,
                                    uint16_t wValue, uint16_t wIndex, uint8_t* data, uint16_t wLength, uint32_t timeout) {
    if (IsVirtualHandle(devHandle)) {
        if ((requestType == 0x21) && (bRequest == 0x09) && data && wLength >= 4) {
            GetToypad().ProcessCommand(data, wLength);
            return static_cast<int32_t>(wLength);
        }
        LogPrintf("sceUsbdControlTransfer(virtual): rt=0x%02X req=0x%02X val=0x%04X idx=0x%04X len=%u\n",
                  requestType, bRequest, wValue, wIndex, wLength);
        return 0;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDeviceHandle*, uint8_t, uint8_t, uint16_t, uint16_t, uint8_t*, uint16_t, uint32_t)>(kHook_sceUsbdControlTransfer);
    return orig ? orig(devHandle, requestType, bRequest, wValue, wIndex, data, wLength, timeout) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdInterruptTransfer_hook(SceUsbdDeviceHandle* devHandle, uint8_t endpoint, uint8_t* data,
                                      int32_t length, int32_t* actualLength, uint32_t timeoutMs) {
    if (IsVirtualHandle(devHandle)) {
        if (!data || length <= 0) {
            return SCE_USBD_ERROR_INVALID_ARG;
        }
        if (endpoint == 0x01) {
            GetToypad().ProcessCommand(data, static_cast<size_t>(length));
            if (actualLength) *actualLength = length;
            return SCE_USBD_OK;
        }
        if (endpoint == 0x81) {
            uint8_t pkt[kPacketSize];
            const uint32_t waitUs = timeoutMs == 0 ? 50000u : (timeoutMs * 1000u);
            if (GetToypad().PopResponseWait(pkt, waitUs)) {
                const size_t toCopy = static_cast<size_t>(length) < kPacketSize
                                          ? static_cast<size_t>(length)
                                          : kPacketSize;
                memcpy(data, pkt, toCopy);
                if (actualLength) *actualLength = static_cast<int32_t>(toCopy);
                return SCE_USBD_OK;
            }
            if (actualLength) *actualLength = 0;
            return SCE_USBD_ERROR_TIMEOUT;
        }
        return SCE_USBD_ERROR_INVALID_ARG;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdDeviceHandle*, uint8_t, uint8_t*, int32_t, int32_t*, uint32_t)>(kHook_sceUsbdInterruptTransfer);
    return orig ? orig(devHandle, endpoint, data, length, actualLength, timeoutMs) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdSubmitTransfer_hook(SceUsbdTransfer* transfer) {
    if (transfer && IsVirtualHandle(transfer->dev_handle)) {
        if (transfer->endpoint == 0x01) {
            if (!g_loggedFirstOutTx) {
                g_loggedFirstOutTx = true;
                LogPrintf("First virtual OUT transfer (len=%d, flags=0x%02X)\n",
                          transfer->length, transfer->flags);
            }
            if (transfer->buffer && transfer->length > 0) {
                GetToypad().ProcessCommand(transfer->buffer, static_cast<size_t>(transfer->length));
            }
            scePthreadMutexLock(&g_transferMutex);
            const bool pushed = g_completedOut.Push(transfer);
            scePthreadMutexUnlock(&g_transferMutex);
            if (!pushed) {
                return SCE_USBD_ERROR_NO_MEM;
            }
            GetToypad().WakeReaders();
            return SCE_USBD_OK;
        }
        if (transfer->endpoint == 0x81) {
            if (!g_loggedFirstInTx) {
                g_loggedFirstInTx = true;
                LogPrintf("First virtual IN transfer (len=%d, flags=0x%02X, timeout=%u)\n",
                          transfer->length, transfer->flags, transfer->timeout);
            }
            scePthreadMutexLock(&g_transferMutex);
            const bool pushed = g_pendingIn.Push(transfer);
            scePthreadMutexUnlock(&g_transferMutex);
            if (!pushed) {
                return SCE_USBD_ERROR_NO_MEM;
            }
            GetToypad().WakeReaders();
            return SCE_USBD_OK;
        }
        scePthreadMutexLock(&g_transferMutex);
        g_completedOut.Push(transfer);
        scePthreadMutexUnlock(&g_transferMutex);
        GetToypad().WakeReaders();
        return SCE_USBD_OK;
    }

    auto orig = OrigFn<int32_t (*)(SceUsbdTransfer*)>(kHook_sceUsbdSubmitTransfer);
    return orig ? orig(transfer) : SCE_USBD_ERROR_NO_DEVICE;
}

int32_t sceUsbdCancelTransfer_hook(SceUsbdTransfer* transfer) {
    if (transfer && IsVirtualHandle(transfer->dev_handle)) {
        scePthreadMutexLock(&g_transferMutex);
        const bool removed = g_pendingIn.Remove(transfer) || g_completedOut.Remove(transfer);
        if (removed) {
            g_cancelledTx.Push(transfer);
        }
        scePthreadMutexUnlock(&g_transferMutex);
        GetToypad().WakeReaders();
        return removed ? SCE_USBD_OK : SCE_USBD_ERROR_NOT_FOUND;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdTransfer*)>(kHook_sceUsbdCancelTransfer);
    return orig ? orig(transfer) : SCE_USBD_ERROR_NOT_FOUND;
}

int32_t sceUsbdHandleEvents_hook() {
    if (!g_loggedFirstHandleEvents) {
        g_loggedFirstHandleEvents = true;
        LogPrintf("First sceUsbdHandleEvents() call\n");
    }
    if (g_virtualDeviceReady) {
        sceKernelUsleep(10000u);
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)()>(kHook_sceUsbdHandleEvents);
    return orig ? orig() : SCE_USBD_OK;
}

int32_t sceUsbdHandleEventsTimeout_hook(SceUsbdTimeval* tv) {
    if (!g_loggedFirstHandleEvents) {
        g_loggedFirstHandleEvents = true;
        LogPrintf("First sceUsbdHandleEventsTimeout(sec=%lld, usec=%lld) call\n",
                  tv ? static_cast<long long>(tv->tv_sec) : -1LL,
                  tv ? static_cast<long long>(tv->tv_usec) : -1LL);
    }
    if (g_virtualDeviceReady) {
        uint32_t sleepUs = 10000u;
        if (tv) {
            if (tv->tv_sec <= 0 && tv->tv_usec <= 0) {
                sleepUs = 0;
            } else {
                const int64_t totalUs = tv->tv_sec * 1000000LL + tv->tv_usec;
                sleepUs = totalUs > 10000LL ? 10000u : static_cast<uint32_t>(totalUs);
            }
        }
        if (sleepUs > 0) {
            sceKernelUsleep(sleepUs);
        }
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdTimeval*)>(kHook_sceUsbdHandleEventsTimeout);
    return orig ? orig(tv) : SCE_USBD_OK;
}

int32_t sceUsbdHandleEventsLocked_hook(SceUsbdTimeval* tv) {
    if (!g_loggedFirstHandleEvents) {
        g_loggedFirstHandleEvents = true;
        LogPrintf("First sceUsbdHandleEventsLocked() call\n");
    }
    return sceUsbdHandleEventsTimeout_hook(tv);
}

int32_t sceUsbdWaitForEvent_hook(SceUsbdTimeval* tv) {
    if (g_virtualDeviceReady) {
        sceKernelUsleep(10000u);
        return SCE_USBD_OK;
    }
    auto orig = OrigFn<int32_t (*)(SceUsbdTimeval*)>(kHook_sceUsbdWaitForEvent);
    return orig ? orig(tv) : SCE_USBD_OK;
}

void* VirtualCallbackThreadMain(void* /*arg*/) {
    LogPrintf("Virtual USB callback dispatch thread started\n");
    while (g_cbThreadRunning) {
        ProcessVirtualEvents(20000u);
    }
    LogPrintf("Virtual USB callback dispatch thread exiting\n");
    return nullptr;
}

// -----------------------------------------------------------------------------
// Module discovery & background watcher
// -----------------------------------------------------------------------------

bool FindLoadedModuleHandle(const char* nameSubstring, int32_t* outHandle, bool logAll) {
    OrbisKernelModule handles[256]{};
    size_t numModules = 0;
    const int32_t ret = sceKernelGetModuleList(handles, 256, &numModules);
    if (ret != 0) {
        LogPrintf("sceKernelGetModuleList failed: 0x%08x\n", ret);
        return false;
    }
    if (logAll) {
        LogPrintf("Loaded modules count: %zu\n", numModules);
    }

    bool found = false;
    for (size_t i = 0; i < numModules; ++i) {
        OrbisKernelModuleInfo info{};
        info.size = sizeof(info);
        if (sceKernelGetModuleInfo(handles[i], &info) != 0) {
            continue;
        }
        if (logAll) {
            LogPrintf("  mod[%u] %s @ %p\n", handles[i], info.name, info.segmentInfo[0].address);
        }
        if (!found && strstr(info.name, nameSubstring) != nullptr) {
            if (outHandle) {
                *outHandle = static_cast<int32_t>(handles[i]);
            }
            found = true;
        }
    }
    return found;
}

bool HookUsbdModule(int32_t usbdHandle) {
    if (g_usbdHooksInstalled) {
        return true;
    }

    if (!g_stubPool) {
        void* mapped = nullptr;
        const int32_t mres = sceKernelMmap(0, kStubPoolSize, VM_PROT_ALL, 0x1000 | 0x2, -1, 0, &mapped);
        if (mres < 0 || !mapped) {
            LogPrintf("ERROR: sceKernelMmap stub pool failed (0x%08x)\n", mres);
            return false;
        }
        g_stubPool = static_cast<uint8_t*>(mapped);
        g_stubPoolUsed = 0;
    }

    LogPrintf("Hooking libSceUsbd (handle=%d, stubPool=%p)...\n", usbdHandle, g_stubPool);

    void* freeTxAddr = nullptr;
    if (sceKernelDlsym(usbdHandle, "sceUsbdFreeTransfer", &freeTxAddr) == 0 && freeTxAddr) {
        g_realFreeTransfer = reinterpret_cast<FreeTransferFn>(freeTxAddr);
    }

#define REGISTER_HOOK(fn) \
    g_hooks[kHook_##fn].name = #fn; \
    g_hooks[kHook_##fn].hookFn = reinterpret_cast<void*>(&fn##_hook); \
    g_hooks[kHook_##fn].target = nullptr; \
    g_hooks[kHook_##fn].stub = nullptr; \
    g_hooks[kHook_##fn].copiedLen = 0; \
    g_hooks[kHook_##fn].active = false;

    USBD_HOOK_ID_LIST(REGISTER_HOOK)
#undef REGISTER_HOOK

    int hookedCount = 0;
    for (int i = 0; i < kHookCount; ++i) {
        void* symAddr = nullptr;
        if (sceKernelDlsym(usbdHandle, g_hooks[i].name, &symAddr) != 0 || !symAddr) {
            LogPrintf("  dlsym(%s) missing — skipped\n", g_hooks[i].name);
            continue;
        }
        if (InstallSafeHook(&g_hooks[i], symAddr)) {
            ++hookedCount;
        }
    }

    LogPrintf("Installed %d / %d libSceUsbd hooks\n", hookedCount, kHookCount);
    g_usbdHooksInstalled = g_hooks[kHook_sceUsbdGetDeviceList].active &&
                           g_hooks[kHook_sceUsbdFreeDeviceList].active &&
                           g_hooks[kHook_sceUsbdGetDeviceDescriptor].active &&
                           g_hooks[kHook_sceUsbdOpen].active &&
                           (g_hooks[kHook_sceUsbdSubmitTransfer].active || g_hooks[kHook_sceUsbdInterruptTransfer].active);
    g_virtualDeviceReady = g_usbdHooksInstalled;
    if (g_usbdHooksInstalled) {
        if (!g_cbThreadStarted) {
            g_cbThreadRunning = true;
            if (scePthreadCreate(&g_cbThread, nullptr, VirtualCallbackThreadMain, nullptr, "ltp_usb_cb") == 0) {
                g_cbThreadStarted = true;
            } else {
                g_cbThreadRunning = false;
                LogPrintf("ERROR: failed to spawn virtual USB callback thread\n");
            }
        }
        NotifyUser("LegoToypad PS4: USB hooked (%d/%d)", hookedCount, kHookCount);
    } else {
        NotifyUser("LegoToypad PS4: USB hooks incomplete (%d)", hookedCount);
    }
    return g_usbdHooksInstalled;
}

void* UsbdWatcherThreadMain(void* /*arg*/) {
    LogPrintf("USBD watcher thread started (polling for libSceUsbd)...\n");
    int ticks = 0;
    while (g_watcherRunning && !g_usbdHooksInstalled) {
        int32_t usbdHandle = -1;
        if (FindLoadedModuleHandle("Usbd", &usbdHandle, false)) {
            LogPrintf("Watcher detected libSceUsbd (handle=%d) after %d ms!\n", usbdHandle, ticks * 5);
            HookUsbdModule(usbdHandle);
            break;
        }
        sceKernelUsleep(5000u); // 5 ms
        ++ticks;
        if (ticks == 2000) {
            LogPrintf("Watcher: libSceUsbd still not loaded after 10s, dumping modules:\n");
            FindLoadedModuleHandle("Usbd", &usbdHandle, true);
        }
    }
    LogPrintf("USBD watcher thread exiting (hooked=%d)\n", g_usbdHooksInstalled ? 1 : 0);
    return nullptr;
}

} // namespace

bool InstallUsbdHooks() {
    if (!g_mutexesReady) {
        scePthreadMutexInit(&g_listMutex, nullptr, "ltp_list");
        scePthreadMutexInit(&g_transferMutex, nullptr, "ltp_tx");
        g_mutexesReady = true;
    }

    int32_t usbdHandle = -1;
    if (FindLoadedModuleHandle("Usbd", &usbdHandle, false)) {
        LogPrintf("libSceUsbd already loaded at plugin_load (handle=%d)\n", usbdHandle);
        return HookUsbdModule(usbdHandle);
    }

    LogPrintf("libSceUsbd not loaded yet — starting background watcher thread\n");
    g_watcherRunning = true;
    const int32_t res = scePthreadCreate(&g_watcherThread, nullptr, UsbdWatcherThreadMain, nullptr, "ltp_watch");
    if (res != 0) {
        LogPrintf("ERROR: failed to spawn USBD watcher thread (0x%08x)\n", res);
        g_watcherRunning = false;
        return false;
    }
    g_watcherStarted = true;
    return true;
}

void RemoveUsbdHooks() {
    g_virtualDeviceReady = false;
    g_watcherRunning = false;
    g_cbThreadRunning = false;
    GetToypad().WakeReaders();

    if (g_watcherStarted) {
        scePthreadJoin(g_watcherThread, nullptr);
        g_watcherStarted = false;
    }
    if (g_cbThreadStarted) {
        scePthreadJoin(g_cbThread, nullptr);
        g_cbThreadStarted = false;
    }

    for (int i = kHookCount - 1; i >= 0; --i) {
        if (g_hooks[i].active && g_hooks[i].target && g_hooks[i].copiedLen > 0) {
            sceKernelMprotect(g_hooks[i].target, g_hooks[i].copiedLen, VM_PROT_ALL);
            memcpy(g_hooks[i].target, g_hooks[i].origBytes, g_hooks[i].copiedLen);
            g_hooks[i].active = false;
        }
    }
    g_usbdHooksInstalled = false;

    if (g_stubPool) {
        sceKernelMunmap(g_stubPool, kStubPoolSize);
        g_stubPool = nullptr;
        g_stubPoolUsed = 0;
    }

    if (g_mutexesReady) {
        scePthreadMutexDestroy(&g_listMutex);
        scePthreadMutexDestroy(&g_transferMutex);
        g_mutexesReady = false;
    }
}

} // namespace LegoToypadPS4
