#pragma once

#include <stddef.h>
#include <stdint.h>

namespace LegoToypadPS4 {

#define LEGOTOYPAD_SETTINGS_PATH "/data/LegoToypad/settings.ini"

constexpr size_t kMaxFavorites = 64;

enum class ToggleCombo : uint8_t {
    L3R3 = 0,          // L3 + R3 (default)
    L1R1Options = 1,   // L1 + R1 + Options
    TouchOptions = 2,  // TouchPad + Options
    L2R2Options = 3,   // L2 + R2 + Options
    Count = 4,
};

enum class QuickSwapMode : uint8_t {
    L2R2Dpad = 0, // Hold L2 + R2 + D-Pad / Square (default)
    L1R1Dpad = 1, // Hold L1 + R1 + D-Pad / Square
    Off = 2,      // Disabled
    Count = 3,
};

struct Ps4SettingsData {
    // 0..7 = Wallpaper 1..8, 8 = Gradient only
    uint8_t wallpaperIndex = 0;
    // 0 = Default, 1 = Old, 2 = Plain
    uint8_t padSkinIndex = 0;
    // Mirror game's Toy Pad RGB LED commands on the overlay
    bool ledMirror = true;
    // Auto-close overlay after placing/moving a figure
    bool fastLoading = false;
    // Persist in-game vehicle upgrades to /data/LegoToypad/tags/
    bool writableTags = true;
    // Overlay toggle shortcut
    uint8_t toggleCombo = 0;
    // Swap Cross / Circle (Confirm / Back)
    bool swapConfirmBack = false;
    // In-game Quick Swap hotkey mode (without opening overlay)
    uint8_t quickSwapMode = 0;
    // Show PS4 system notification toast on in-game Quick Swap
    bool quickSwapNotify = true;

    // Favorites stored by stable figureId (0 = empty)
    uint32_t favoriteIds[kMaxFavorites]{};
    uint16_t favoriteCount = 0;
};

class Ps4Settings {
public:
    Ps4Settings() = default;
    ~Ps4Settings() = default;

    void LoadOnce();
    bool Save() const;
    void ResetToDefaults();

    Ps4SettingsData& Data() { return m_data; }
    const Ps4SettingsData& Data() const { return m_data; }

    bool IsFavorite(uint32_t figureId) const;
    // Returns true if added, false if removed.
    bool ToggleFavorite(uint32_t figureId);

private:
    Ps4SettingsData m_data{};
    bool            m_loaded = false;
};

Ps4Settings& GetPs4Settings();

const char* GetWallpaperName(uint8_t idx);
const char* GetPadSkinName(uint8_t idx);
const char* GetToggleComboName(uint8_t idx);
const char* GetQuickSwapModeName(uint8_t idx);

} // namespace LegoToypadPS4
