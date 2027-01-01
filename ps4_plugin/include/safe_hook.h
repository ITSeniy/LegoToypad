#pragma once

#include <stddef.h>
#include <stdint.h>

namespace LegoToypadPS4 {

struct SafeHook {
    const char* name = nullptr;
    void*       hookFn = nullptr;
    void*       target = nullptr;
    void*       stub = nullptr;
    size_t      copiedLen = 0;
    uint8_t     origBytes[32]{};
    bool        active = false;
};

bool InitSafeHookPool();
void DestroySafeHookPool();

// Installs a 5-byte rel32 (or 14-byte abs64) hook with HDE64 disassembly and
// E8/E9 relocation into a shared RWX stub pool.
bool InstallSafeHook(SafeHook* slot, void* targetFn);
void RestoreSafeHook(SafeHook* slot);

// Searches currently loaded OrbisOS PRX/SPRX modules by name substring.
bool FindLoadedModuleHandle(const char* nameSubstring, int32_t* outHandle, bool logAll = false);

} // namespace LegoToypadPS4
