#include "safe_hook.h"
#include "plugin_log.h"

#include <stdio.h>
#include <string.h>
#include <orbis/libkernel.h>

#include <Common.h>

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

constexpr size_t kStubPoolSize = 32768;
uint8_t*          g_stubPool = nullptr;
size_t            g_stubPoolUsed = 0;
OrbisPthreadMutex g_poolMutex;
bool              g_poolMutexReady = false;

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

} // namespace

namespace LegoToypadPS4 {

bool InitSafeHookPool() {
    if (!g_poolMutexReady) {
        scePthreadMutexInit(&g_poolMutex, nullptr, "ltp_hook");
        g_poolMutexReady = true;
    }
    scePthreadMutexLock(&g_poolMutex);
    if (!g_stubPool) {
        void* mapped = nullptr;
        const int32_t mres = sceKernelMmap(0, kStubPoolSize, VM_PROT_ALL, 0x1000 | 0x2, -1, 0, &mapped);
        if (mres < 0 || !mapped) {
            scePthreadMutexUnlock(&g_poolMutex);
            LogPrintf("ERROR: sceKernelMmap stub pool failed (0x%08x)\n", mres);
            return false;
        }
        g_stubPool = static_cast<uint8_t*>(mapped);
        g_stubPoolUsed = 0;
    }
    scePthreadMutexUnlock(&g_poolMutex);
    return true;
}

void DestroySafeHookPool() {
    if (!g_poolMutexReady) {
        return;
    }
    scePthreadMutexLock(&g_poolMutex);
    if (g_stubPool) {
        sceKernelMunmap(g_stubPool, kStubPoolSize);
        g_stubPool = nullptr;
        g_stubPoolUsed = 0;
    }
    scePthreadMutexUnlock(&g_poolMutex);
    scePthreadMutexDestroy(&g_poolMutex);
    g_poolMutexReady = false;
}

bool InstallSafeHook(SafeHook* slot, void* targetFn) {
    if (!slot || !targetFn || !slot->hookFn) {
        return false;
    }
    if (!InitSafeHookPool()) {
        return false;
    }

    const uint64_t targetAddr = reinterpret_cast<uint64_t>(targetFn);
    const uint64_t hookAddr = reinterpret_cast<uint64_t>(slot->hookFn);
    const int64_t relDiff = static_cast<int64_t>(hookAddr) - static_cast<int64_t>(targetAddr + 5u);
    const bool canRel32 = (relDiff >= -0x7FFF0000LL && relDiff <= 0x7FFF0000LL);
    const size_t minPatch = canRel32 ? 5u : 14u;
    const auto* code = static_cast<const uint8_t*>(targetFn);

    const uint64_t pageBase = targetAddr & ~static_cast<uint64_t>(0x3FFFull);
    const size_t pageSpan = static_cast<size_t>(((targetAddr + 5u - pageBase) + 0x3FFFull) & ~static_cast<uint64_t>(0x3FFFull));

    // Special case: 5-byte relative tail-jump (0xE9 rel32).
    if (canRel32 && code[0] == 0xE9) {
        int32_t origDisp = 0;
        memcpy(&origDisp, code + 1, sizeof(origDisp));
        const uint64_t origTarget = static_cast<uint64_t>(static_cast<int64_t>(targetAddr + 5u) + origDisp);

        const int32_t mp = sceKernelMprotect(reinterpret_cast<void*>(pageBase), pageSpan, VM_PROT_ALL);
        if (mp < 0) {
            LogPrintf("  SKIP %-34s @ %p: sceKernelMprotect failed (0x%08x)\n", slot->name, targetFn, mp);
            return false;
        }

        slot->target = targetFn;
        slot->copiedLen = 5u;
        memcpy(slot->origBytes, code, 5u);
        slot->stub = reinterpret_cast<void*>(origTarget);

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
        LogPrintf("  SKIP %-34s @ %p: shorter than %zuB [%s]\n", slot->name, targetFn, minPatch, hex);
        return false;
    }

    if (!endedWithUncondJmp) {
        WriteAbsJump64(stubBuf + stubLen, targetAddr + copied);
        stubLen += 14u;
    }

    scePthreadMutexLock(&g_poolMutex);
    const size_t alignedUsed = (g_stubPoolUsed + 15u) & ~static_cast<size_t>(15u);
    if (!g_stubPool || alignedUsed + stubLen > kStubPoolSize) {
        scePthreadMutexUnlock(&g_poolMutex);
        LogPrintf("  SKIP %-34s: stub pool full\n", slot->name);
        return false;
    }
    uint8_t* stub = g_stubPool + alignedUsed;
    g_stubPoolUsed = alignedUsed + stubLen;
    memcpy(stub, stubBuf, stubLen);
    scePthreadMutexUnlock(&g_poolMutex);

    const size_t patchPageSpan = static_cast<size_t>(((targetAddr + copied - pageBase) + 0x3FFFull) & ~static_cast<uint64_t>(0x3FFFull));
    const int32_t mp = sceKernelMprotect(reinterpret_cast<void*>(pageBase), patchPageSpan, VM_PROT_ALL);
    if (mp < 0) {
        LogPrintf("  SKIP %-34s @ %p: sceKernelMprotect failed (0x%08x)\n", slot->name, targetFn, mp);
        return false;
    }

    slot->target = targetFn;
    slot->copiedLen = copied;
    memcpy(slot->origBytes, code, copied);
    slot->stub = stub;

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

void RestoreSafeHook(SafeHook* slot) {
    if (!slot || !slot->active || !slot->target || slot->copiedLen == 0) {
        return;
    }
    sceKernelMprotect(slot->target, slot->copiedLen, VM_PROT_ALL);
    memcpy(slot->target, slot->origBytes, slot->copiedLen);
    slot->active = false;
}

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

} // namespace LegoToypadPS4
