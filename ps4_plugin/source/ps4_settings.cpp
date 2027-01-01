#include "ps4_settings.h"
#include "plugin_log.h"
#include "ps4_asset_ids.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <orbis/libkernel.h>

namespace LegoToypadPS4 {

namespace {

Ps4Settings g_ps4Settings;

bool ParseLineValue(const char* buf, const char* key, long* outVal) {
    const size_t klen = strlen(key);
    const char* p = buf;
    while (p && *p) {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            *outVal = strtol(p + klen + 1, nullptr, 10);
            return true;
        }
        const char* nl = strchr(p, '\n');
        if (!nl) break;
        p = nl + 1;
    }
    return false;
}

} // namespace

Ps4Settings& GetPs4Settings() {
    return g_ps4Settings;
}

const char* GetWallpaperName(uint8_t idx) {
    static constexpr const char* kNames[] = {
        "Default", "Background 2", "Background 3", "Background 4",
        "Background 5", "Background 6", "Background 7", "Background 8",
        "Gradient Only"
    };
    if (idx < (sizeof(kNames) / sizeof(kNames[0]))) {
        return kNames[idx];
    }
    return "Default";
}

const char* GetPadSkinName(uint8_t idx) {
    static constexpr const char* kNames[] = {"Default", "Old", "Plain"};
    if (idx < 3) return kNames[idx];
    return "Default";
}

const char* GetToggleComboName(uint8_t idx) {
    static constexpr const char* kNames[] = {
        "L3 + R3",
        "L1 + R1 + Options",
        "TouchPad + Options",
        "L2 + R2 + Options",
    };
    if (idx < 4) return kNames[idx];
    return "L3 + R3";
}

const char* GetQuickSwapModeName(uint8_t idx) {
    static constexpr const char* kNames[] = {
        "L2 + R2 + D-Pad / Square",
        "L1 + R1 + D-Pad / Square",
        "OFF",
    };
    if (idx < 3) return kNames[idx];
    return "L2 + R2 + D-Pad / Square";
}

void Ps4Settings::ResetToDefaults() {
    m_data.wallpaperIndex = 0;
    m_data.padSkinIndex = 0;
    m_data.ledMirror = true;
    m_data.fastLoading = false;
    m_data.writableTags = true;
    m_data.toggleCombo = 0;
    m_data.swapConfirmBack = false;
    m_data.quickSwapMode = 0;
    m_data.quickSwapNotify = true;
    Save();
}

void Ps4Settings::LoadOnce() {
    if (m_loaded) {
        return;
    }
    m_loaded = true;

    const int32_t fd = sceKernelOpen(LEGOTOYPAD_SETTINGS_PATH, O_RDONLY, 0);
    if (fd < 0) {
        return;
    }

    char buf[4096]{};
    const size_t raw = sceKernelRead(fd, buf, sizeof(buf) - 1);
    sceKernelClose(fd);
    const int64_t sraw = static_cast<int64_t>(raw);
    if (sraw <= 0 || raw >= sizeof(buf)) {
        return;
    }
    buf[raw] = '\0';

    long v = 0;
    if (ParseLineValue(buf, "Wallpaper", &v) && v >= 0 && v <= static_cast<long>(kAssetWallpaperCount)) {
        m_data.wallpaperIndex = static_cast<uint8_t>(v);
    }
    if (ParseLineValue(buf, "PadSkin", &v) && v >= 0 && v < static_cast<long>(kAssetPadSkinCount)) {
        m_data.padSkinIndex = static_cast<uint8_t>(v);
    }
    if (ParseLineValue(buf, "LedMirror", &v)) {
        m_data.ledMirror = (v != 0);
    }
    if (ParseLineValue(buf, "FastLoading", &v)) {
        m_data.fastLoading = (v != 0);
    }
    if (ParseLineValue(buf, "WritableTags", &v)) {
        m_data.writableTags = (v != 0);
    }
    if (ParseLineValue(buf, "ToggleCombo", &v) && v >= 0 && v < static_cast<long>(ToggleCombo::Count)) {
        m_data.toggleCombo = static_cast<uint8_t>(v);
    }
    if (ParseLineValue(buf, "SwapConfirmBack", &v)) {
        m_data.swapConfirmBack = (v != 0);
    }
    if (ParseLineValue(buf, "QuickSwapMode", &v) && v >= 0 && v < static_cast<long>(QuickSwapMode::Count)) {
        m_data.quickSwapMode = static_cast<uint8_t>(v);
    }
    if (ParseLineValue(buf, "QuickSwapNotify", &v)) {
        m_data.quickSwapNotify = (v != 0);
    }

    m_data.favoriteCount = 0;
    long favCount = 0;
    if (ParseLineValue(buf, "FavCount", &favCount) && favCount > 0) {
        if (favCount > static_cast<long>(kMaxFavorites)) {
            favCount = static_cast<long>(kMaxFavorites);
        }
        for (long i = 0; i < favCount; ++i) {
            char key[24];
            snprintf(key, sizeof(key), "Fav%ld", i);
            long fid = 0;
            if (ParseLineValue(buf, key, &fid) && fid > 0) {
                const uint32_t id = static_cast<uint32_t>(fid);
                if (!IsFavorite(id) && m_data.favoriteCount < kMaxFavorites) {
                    m_data.favoriteIds[m_data.favoriteCount++] = id;
                }
            }
        }
    }

    LogPrintf("Settings: loaded %s (wp=%u skin=%u led=%u fast=%u favs=%u)\n",
              LEGOTOYPAD_SETTINGS_PATH,
              m_data.wallpaperIndex, m_data.padSkinIndex,
              m_data.ledMirror ? 1u : 0u, m_data.fastLoading ? 1u : 0u,
              m_data.favoriteCount);
}

bool Ps4Settings::Save() const {
    sceKernelMkdir(LEGOTOYPAD_DATA_DIR, 0777);
    const int32_t fd = sceKernelOpen(LEGOTOYPAD_SETTINGS_PATH,
                                     O_WRONLY | O_CREAT | O_TRUNC, 0777);
    if (fd < 0) {
        LogPrintf("Settings: failed to open %s for writing (0x%08x)\n",
                  LEGOTOYPAD_SETTINGS_PATH, static_cast<uint32_t>(fd));
        return false;
    }

    char buf[4096];
    int pos = snprintf(
        buf, sizeof(buf),
        "[UI]\n"
        "Wallpaper=%u\n"
        "PadSkin=%u\n"
        "LedMirror=%u\n"
        "FastLoading=%u\n"
        "WritableTags=%u\n"
        "\n[Input]\n"
        "ToggleCombo=%u\n"
        "SwapConfirmBack=%u\n"
        "QuickSwapMode=%u\n"
        "QuickSwapNotify=%u\n"
        "\n[Favorites]\n"
        "FavCount=%u\n",
        static_cast<unsigned>(m_data.wallpaperIndex),
        static_cast<unsigned>(m_data.padSkinIndex),
        m_data.ledMirror ? 1u : 0u,
        m_data.fastLoading ? 1u : 0u,
        m_data.writableTags ? 1u : 0u,
        static_cast<unsigned>(m_data.toggleCombo),
        m_data.swapConfirmBack ? 1u : 0u,
        static_cast<unsigned>(m_data.quickSwapMode),
        m_data.quickSwapNotify ? 1u : 0u,
        static_cast<unsigned>(m_data.favoriteCount));

    for (uint16_t i = 0; i < m_data.favoriteCount && pos > 0 && static_cast<size_t>(pos) < sizeof(buf) - 32; ++i) {
        pos += snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos),
                        "Fav%u=%u\n", static_cast<unsigned>(i), m_data.favoriteIds[i]);
    }

    if (pos > 0) {
        sceKernelWrite(fd, buf, static_cast<size_t>(pos));
        sceKernelFsync(fd);
    }
    sceKernelClose(fd);
    return true;
}

bool Ps4Settings::IsFavorite(uint32_t figureId) const {
    if (figureId == 0) return false;
    for (uint16_t i = 0; i < m_data.favoriteCount; ++i) {
        if (m_data.favoriteIds[i] == figureId) {
            return true;
        }
    }
    return false;
}

bool Ps4Settings::ToggleFavorite(uint32_t figureId) {
    if (figureId == 0) return false;
    for (uint16_t i = 0; i < m_data.favoriteCount; ++i) {
        if (m_data.favoriteIds[i] == figureId) {
            for (uint16_t j = i; j + 1 < m_data.favoriteCount; ++j) {
                m_data.favoriteIds[j] = m_data.favoriteIds[j + 1];
            }
            --m_data.favoriteCount;
            Save();
            return false;
        }
    }
    if (m_data.favoriteCount < kMaxFavorites) {
        m_data.favoriteIds[m_data.favoriteCount++] = figureId;
        Save();
        return true;
    }
    return false;
}

} // namespace LegoToypadPS4
