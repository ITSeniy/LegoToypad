#pragma once

namespace LegoToypadPS4 {

// Installs hooks on libScePad, libSceGnmDriver, and libSceVideoOut
// to drive the native DualShock 4 in-game Toypad overlay (L3 + R3).
bool InstallOverlayHooks();

// Restores all overlay hooks and frees Direct Memory / CPU backbuffers.
void RemoveOverlayHooks();

} // namespace LegoToypadPS4
