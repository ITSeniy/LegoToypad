#pragma once

#include <stdint.h>

namespace LegoToypadPS4 {

// Loads libSceUsbd.sprx (if not already loaded) and installs all detours
// required to expose the virtual LEGO Dimensions Toypad (0x0E6F:0x0241).
// Returns true if the core hooks were installed.
bool InstallUsbdHooks();

// Restores all hooked libSceUsbd functions and releases transfer state.
void RemoveUsbdHooks();

} // namespace LegoToypadPS4
