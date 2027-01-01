#include "overlay_ui.h"
#include "plugin_log.h"
#include "ps4_assets.h"
#include "ps4_catalog.h"
#include "ps4_settings.h"

#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace LegoToypadPS4 {

namespace {

// Pad region per slot index (matches LegoToypad / real Toy Pad 3/1/3 layout):
// pad 1 = Center (slot 1), pad 2 = Left (slots 0, 3, 4), pad 3 = Right (slots 2, 5, 6).
constexpr uint8_t kSlotPad[kMaxSlots] = {2, 1, 3, 2, 2, 3, 3};

constexpr const char* kSlotLabel[kMaxSlots] = {
    "Left - Upper", "Center", "Right - Upper",
    "Left - Lower L", "Left - Lower R", "Right - Lower L", "Right - Lower R"
};

// Natural 2D D-pad navigation table for the 7-slot 3/1/3 layout: {Up, Down, Left, Right}
constexpr uint8_t kSlotNav[kMaxSlots][4] = {
    /* 0: Left Top    */ {0, 3, 2, 1},
    /* 1: Center      */ {1, 4, 0, 2},
    /* 2: Right Top   */ {2, 6, 1, 0},
    /* 3: Left Low-L  */ {0, 3, 6, 4},
    /* 4: Left Low-R  */ {0, 4, 3, 5},
    /* 5: Right Low-L */ {2, 5, 4, 6},
    /* 6: Right Low-R */ {2, 6, 5, 3},
};

struct PadCellRect {
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
    bool    isCircle;
};

// Exact 1.18x scaled Windows 900x610 kPadCells centered inside 1280x720.
constexpr PadCellRect kPadCells[kMaxSlots] = {
    {227, 260, 165, 160, false}, // 0 Left - upper
    {529, 122, 222, 217, true},  // 1 Center (circular)
    {888, 260, 165, 160, false}, // 2 Right - upper
    {227, 430, 160, 160, false}, // 3 Left - lower left
    {397, 430, 193, 160, false}, // 4 Left - lower right
    {690, 430, 193, 160, false}, // 5 Right - lower left
    {893, 430, 160, 160, false}, // 6 Right - lower right
};

// Franchise 4x4 grid constants
constexpr int32_t kFranchiseCols = 4;
constexpr int32_t kFranchiseVisibleRows = 4;
constexpr int32_t kFranchiseOriginX = 82;
constexpr int32_t kFranchiseOriginY = 122;
constexpr int32_t kFranchiseTileW = 264;
constexpr int32_t kFranchiseTileH = 116;
constexpr int32_t kFranchiseGapX = 20;
constexpr int32_t kFranchiseGapY = 14;

// Ability 3x3 grid constants (matching Windows DrawAbilityGrid)
constexpr int32_t kAbilityCols = 3;
constexpr int32_t kAbilityVisibleRows = 3;
constexpr int32_t kAbilityOriginX = 82;
constexpr int32_t kAbilityOriginY = 136;
constexpr int32_t kAbilityTileW = 354;
constexpr int32_t kAbilityTileH = 110;
constexpr int32_t kAbilityGapX = 27;
constexpr int32_t kAbilityPitchY = 162;

// Roster / Settings panel geometry
constexpr int32_t kRosterCols = 5;
constexpr int32_t kRosterVisibleRows = 3;
constexpr int32_t kRosterPanelX = 72;
constexpr int32_t kRosterPanelY = 116;
constexpr int32_t kRosterPanelW = 1136;
constexpr int32_t kRosterPanelH = 516;
constexpr int32_t kRosterPitchX = 212;
constexpr int32_t kRosterPitchY = 158;

// Settings table rows (matches Windows categorized settings layout)
enum class SettingRowId : uint8_t {
    HeadAppearance = 0,
    Wallpaper,
    PadSkin,
    LedMirror,
    LedDemo,
    HeadGameplay,
    FastLoading,
    WritableTags,
    ClearAllPads,
    HeadControls,
    ToggleCombo,
    SwapConfirmBack,
    QuickSwapMode,
    QuickSwapNotify,
    HeadSystem,
    ResetDefaults,
    Count,
};

constexpr uint8_t kSettingsRowCount = static_cast<uint8_t>(SettingRowId::Count);
constexpr uint8_t kSettingsVisibleRows = 11;

bool IsSettingsHeading(uint8_t rowIdx) {
    const auto id = static_cast<SettingRowId>(rowIdx);
    return id == SettingRowId::HeadAppearance ||
           id == SettingRowId::HeadGameplay ||
           id == SettingRowId::HeadControls ||
           id == SettingRowId::HeadSystem;
}

const char* AbilitySectionLabel(uint8_t sec) {
    switch (sec) {
    case kAbilitySecCommon:    return "Common";
    case kAbilitySecUncommon:  return "Uncommon";
    case kAbilitySecExclusive: return "Exclusive";
    case kAbilitySecVehicular: return "Vehicular";
    case kAbilitySecOneTimed:  return "One-Timed";
    default:                   return "All";
    }
}

// Exact Windows signature glow & border colors
inline constexpr uint32_t Rgb(uint8_t r, uint8_t g, uint8_t b) {
    return 0xFF000000u | (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

constexpr uint32_t kSelectionGlow   = Rgb(255, 72, 72);   // Windows LEGO red focus glow
constexpr uint32_t kMoveSourceGlow  = Rgb(66, 157, 255);  // Windows portal blue move halo
constexpr uint32_t kAbilityViolet   = Rgb(168, 120, 255); // Windows Abilities violet accent
constexpr uint32_t kGoldStarColor   = Rgb(255, 212, 64);  // Favorites star & headings
constexpr uint32_t kPadBorderIdle   = Rgb(106, 116, 134); // Soft slate edge

// Compact 8x8 ASCII bitmap font (fallback when /data/LegoToypad/assets.pak is not installed).
constexpr uint8_t kFont8x8[95][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, {0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00},
    {0x66,0x66,0x24,0x00,0x00,0x00,0x00,0x00}, {0x6C,0x6C,0xFE,0x6C,0xFE,0x6C,0x6C,0x00},
    {0x18,0x3E,0x60,0x3C,0x06,0x7C,0x18,0x00}, {0x00,0xC6,0xCC,0x18,0x30,0x66,0xC6,0x00},
    {0x38,0x6C,0x38,0x76,0xDC,0xCC,0x76,0x00}, {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00},
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00}, {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00},
    {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00}, {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30}, {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, {0x06,0x0C,0x18,0x30,0x60,0xC0,0x80,0x00},
    {0x7C,0xC6,0xCE,0xDE,0xF6,0xE6,0x7C,0x00}, {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00},
    {0x7C,0xC6,0x06,0x1C,0x30,0x66,0xFE,0x00}, {0x7C,0xC6,0x06,0x3C,0x06,0xC6,0x7C,0x00},
    {0x1C,0x3C,0x6C,0xCC,0xFE,0x0C,0x1E,0x00}, {0xFE,0xC0,0xFC,0x06,0x06,0xC6,0x7C,0x00},
    {0x38,0x60,0xC0,0xFC,0xC6,0xC6,0x7C,0x00}, {0xFE,0xC6,0x0C,0x18,0x30,0x30,0x30,0x00},
    {0x7C,0xC6,0xC6,0x7C,0xC6,0xC6,0x7C,0x00}, {0x7C,0xC6,0xC6,0x7E,0x06,0x0C,0x78,0x00},
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}, {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x30},
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00}, {0x00,0x00,0x7E,0x00,0x00,0x7E,0x00,0x00},
    {0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x00}, {0x7C,0xC6,0x0C,0x18,0x18,0x00,0x18,0x00},
    {0x7C,0xC6,0xDE,0xDE,0xDE,0xC0,0x78,0x00}, {0x38,0x6C,0xC6,0xFE,0xC6,0xC6,0xC6,0x00},
    {0xFC,0x66,0x66,0x7C,0x66,0x66,0xFC,0x00}, {0x3C,0x66,0xC0,0xC0,0xC0,0x66,0x3C,0x00},
    {0xF8,0x6C,0x66,0x66,0x66,0x6C,0xF8,0x00}, {0xFE,0x62,0x68,0x78,0x68,0x62,0xFE,0x00},
    {0xFE,0x62,0x68,0x78,0x68,0x60,0xF0,0x00}, {0x3C,0x66,0xC0,0xC0,0xCE,0x66,0x3E,0x00},
    {0xC6,0xC6,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, {0x7E,0x18,0x18,0x18,0x18,0x18,0x7E,0x00},
    {0x1E,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00}, {0xE6,0x66,0x6C,0x78,0x6C,0x66,0xE6,0x00},
    {0xF0,0x60,0x60,0x60,0x62,0x66,0xFE,0x00}, {0xC6,0xEE,0xFE,0xFE,0xD6,0xC6,0xC6,0x00},
    {0xC6,0xE6,0xF6,0xDE,0xCE,0xC6,0xC6,0x00}, {0x7C,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00},
    {0xFC,0x66,0x66,0x7C,0x60,0x60,0xF0,0x00}, {0x7C,0xC6,0xC6,0xC6,0xD6,0xCC,0x76,0x00},
    {0xFC,0x66,0x66,0x7C,0x6C,0x66,0xE6,0x00}, {0x7C,0xC6,0x60,0x38,0x0C,0xC6,0x7C,0x00},
    {0xFE,0x5A,0x18,0x18,0x18,0x18,0x3C,0x00}, {0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00},
    {0xC6,0xC6,0xC6,0xC6,0x6C,0x38,0x10,0x00}, {0xC6,0xC6,0xC6,0xD6,0xFE,0xEE,0xC6,0x00},
    {0xC6,0x6C,0x38,0x38,0x6C,0xC6,0xC6,0x00}, {0xC6,0xC6,0x6C,0x38,0x18,0x18,0x3C,0x00},
    {0xFE,0xC6,0x0C,0x18,0x30,0x66,0xFE,0x00}, {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00},
    {0xC0,0x60,0x30,0x18,0x0C,0x06,0x02,0x00}, {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00},
    {0x10,0x38,0x6C,0xC6,0x00,0x00,0x00,0x00}, {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF},
    {0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x78,0x0C,0x7C,0xCC,0x76,0x00},
    {0xE0,0x60,0x7C,0x66,0x66,0x66,0xDC,0x00}, {0x00,0x00,0x7C,0xC6,0xC0,0xC6,0x7C,0x00},
    {0x1C,0x0C,0x7C,0xCC,0xCC,0xCC,0x76,0x00}, {0x00,0x00,0x7C,0xC6,0xFE,0xC0,0x7C,0x00},
    {0x38,0x6C,0x60,0xF8,0x60,0x60,0xF0,0x00}, {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x78},
    {0xE0,0x60,0x6C,0x76,0x66,0x66,0xE6,0x00}, {0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00},
    {0x0C,0x00,0x1C,0x0C,0x0C,0xCC,0xCC,0x78}, {0xE0,0x60,0x66,0x6C,0x78,0x6C,0xE6,0x00},
    {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, {0x00,0x00,0xEC,0xFE,0xD6,0xD6,0xC6,0x00},
    {0x00,0x00,0xDC,0x66,0x66,0x66,0x66,0x00}, {0x00,0x00,0x7C,0xC6,0xC6,0xC6,0x7C,0x00},
    {0x00,0x00,0xDC,0x66,0x66,0x7C,0x60,0xF0}, {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x1E},
    {0x00,0x00,0xDC,0x76,0x60,0x60,0xF0,0x00}, {0x00,0x00,0x7C,0xC0,0x7C,0x06,0xFC,0x00},
    {0x30,0x30,0xFC,0x30,0x30,0x36,0x1C,0x00}, {0x00,0x00,0xCC,0xCC,0xCC,0xCC,0x76,0x00},
    {0x00,0x00,0xC6,0xC6,0x6C,0x38,0x10,0x00}, {0x00,0x00,0xC6,0xD6,0xD6,0xFE,0x6C,0x00},
    {0x00,0x00,0xC6,0x6C,0x38,0x6C,0xC6,0x00}, {0x00,0x00,0xC6,0xC6,0xC6,0x7E,0x06,0x7C},
    {0x00,0x00,0xFE,0x0C,0x38,0x60,0xFE,0x00}, {0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0x00},
    {0x18,0x18,0x18,0x00,0x18,0x18,0x18,0x00}, {0x70,0x18,0x18,0x0E,0x18,0x18,0x70,0x00},
    {0x76,0xDC,0x00,0x00,0x00,0x00,0x00,0x00},
};

inline uint32_t BlendColor(uint32_t dst, uint32_t src, uint32_t alpha) {
    if (alpha == 0) return dst;
    if (alpha >= 255u) return 0xFF000000u | (src & 0x00FFFFFFu);
    const uint32_t inv = 255u - alpha;
    const uint32_t dr = (dst >> 16) & 0xFFu;
    const uint32_t dg = (dst >> 8) & 0xFFu;
    const uint32_t db = dst & 0xFFu;
    const uint32_t sr = (src >> 16) & 0xFFu;
    const uint32_t sg = (src >> 8) & 0xFFu;
    const uint32_t sb = src & 0xFFu;
    const uint32_t r = (sr * alpha + dr * inv + 127u) / 255u;
    const uint32_t g = (sg * alpha + dg * inv + 127u) / 255u;
    const uint32_t b = (sb * alpha + db * inv + 127u) / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

inline uint8_t ClampByte(int32_t v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return static_cast<uint8_t>(v);
}

uint32_t CalibrateLedRgb(uint8_t r, uint8_t g, uint8_t b) {
    const uint8_t cr = ClampByte((static_cast<int32_t>(r) * 255) / 255);
    const uint8_t cg = ClampByte((static_cast<int32_t>(g) * 255) / 110);
    const uint8_t cb = ClampByte((static_cast<int32_t>(b) * 255) / 24);
    return Rgb(cr, cg, cb);
}

void FillRect(uint32_t* fb, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
    int32_t x0 = x < 0 ? 0 : x;
    int32_t y0 = y < 0 ? 0 : y;
    int32_t x1 = (x + w) > kOverlayWidth ? kOverlayWidth : (x + w);
    int32_t y1 = (y + h) > kOverlayHeight ? kOverlayHeight : (y + h);
    if (x0 >= x1 || y0 >= y1) return;
    for (int32_t py = y0; py < y1; ++py) {
        uint32_t* row = fb + py * kOverlayWidth + x0;
        for (int32_t px = x0; px < x1; ++px) {
            *row++ = color;
        }
    }
}

void FillRectAlpha(uint32_t* fb, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color, uint8_t alpha) {
    int32_t x0 = x < 0 ? 0 : x;
    int32_t y0 = y < 0 ? 0 : y;
    int32_t x1 = (x + w) > kOverlayWidth ? kOverlayWidth : (x + w);
    int32_t y1 = (y + h) > kOverlayHeight ? kOverlayHeight : (y + h);
    if (x0 >= x1 || y0 >= y1) return;
    for (int32_t py = y0; py < y1; ++py) {
        uint32_t* row = fb + py * kOverlayWidth + x0;
        for (int32_t px = x0; px < x1; ++px) {
            *row = BlendColor(*row, color, alpha);
            ++row;
        }
    }
}

inline float FastAbs(float v) {
    return v < 0.0f ? -v : v;
}

inline float FastSqrt(float x) {
    if (x <= 0.0f) return 0.0f;
    uint32_t bits = 0;
    memcpy(&bits, &x, sizeof(bits));
    bits = (bits >> 1) + 0x1FC00000u;
    float y = 0.0f;
    memcpy(&y, &bits, sizeof(y));
    y = 0.5f * (y + x / y);
    y = 0.5f * (y + x / y);
    y = 0.5f * (y + x / y);
    return y;
}

inline float RoundedRectSdf(float px, float py, float halfW, float halfH, float r) {
    const float qx = FastAbs(px) - (halfW - r);
    const float qy = FastAbs(py) - (halfH - r);
    const float ox = qx > 0.0f ? qx : 0.0f;
    const float oy = qy > 0.0f ? qy : 0.0f;
    const float outside = FastSqrt(ox * ox + oy * oy);
    const float inside = (qx > qy ? qx : qy);
    return outside + (inside < 0.0f ? inside : 0.0f) - r;
}

inline float EllipseSdf(float px, float py, float rx, float ry) {
    const float nx = px / rx;
    const float ny = py / ry;
    const float len = FastSqrt(nx * nx + ny * ny);
    const float avgR = 0.5f * (rx + ry);
    return (len - 1.0f) * avgR;
}

void FillShapeAA(uint32_t* fb, int32_t x, int32_t y, int32_t w, int32_t h,
                 float radius, bool isCircle, uint32_t color, uint8_t alpha) {
    if (alpha == 0 || w <= 0 || h <= 0) return;
    int32_t x0 = x - 1;
    int32_t y0 = y - 1;
    int32_t x1 = x + w + 1;
    int32_t y1 = y + h + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > kOverlayWidth) x1 = kOverlayWidth;
    if (y1 > kOverlayHeight) y1 = kOverlayHeight;
    if (x0 >= x1 || y0 >= y1) return;

    const float cx = x + w * 0.5f;
    const float cy = y + h * 0.5f;
    const float hw = w * 0.5f;
    const float hh = h * 0.5f;

    for (int32_t py = y0; py < y1; ++py) {
        uint32_t* row = fb + py * kOverlayWidth;
        const float dy = (py + 0.5f) - cy;
        for (int32_t px = x0; px < x1; ++px) {
            const float dx = (px + 0.5f) - cx;
            const float d = isCircle ? EllipseSdf(dx, dy, hw, hh)
                                     : RoundedRectSdf(dx, dy, hw, hh, radius);
            if (d <= -0.5f) {
                row[px] = BlendColor(row[px], color, alpha);
            } else if (d < 0.5f) {
                const uint32_t cov = static_cast<uint32_t>((0.5f - d) * alpha);
                if (cov > 0) row[px] = BlendColor(row[px], color, cov);
            }
        }
    }
}

void FillShapeVerticalGradAA(uint32_t* fb, int32_t x, int32_t y, int32_t w, int32_t h,
                             float radius, uint32_t topCol, uint32_t botCol, uint8_t alpha) {
    if (alpha == 0 || w <= 0 || h <= 0) return;
    int32_t x0 = x - 1;
    int32_t y0 = y - 1;
    int32_t x1 = x + w + 1;
    int32_t y1 = y + h + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > kOverlayWidth) x1 = kOverlayWidth;
    if (y1 > kOverlayHeight) y1 = kOverlayHeight;
    if (x0 >= x1 || y0 >= y1) return;

    const float cx = x + w * 0.5f;
    const float cy = y + h * 0.5f;
    const float hw = w * 0.5f;
    const float hh = h * 0.5f;

    for (int32_t py = y0; py < y1; ++py) {
        uint32_t* row = fb + py * kOverlayWidth;
        const float dy = (py + 0.5f) - cy;
        int32_t t255 = ((py - y) * 255) / (h > 1 ? (h - 1) : 1);
        if (t255 < 0) t255 = 0;
        if (t255 > 255) t255 = 255;
        const uint32_t col = BlendColor(topCol, botCol, static_cast<uint32_t>(t255));
        for (int32_t px = x0; px < x1; ++px) {
            const float dx = (px + 0.5f) - cx;
            const float d = RoundedRectSdf(dx, dy, hw, hh, radius);
            if (d <= -0.5f) {
                row[px] = BlendColor(row[px], col, alpha);
            } else if (d < 0.5f) {
                const uint32_t cov = static_cast<uint32_t>((0.5f - d) * alpha);
                if (cov > 0) row[px] = BlendColor(row[px], col, cov);
            }
        }
    }
}

void DrawShapeHalo(uint32_t* fb, int32_t x, int32_t y, int32_t w, int32_t h,
                   float radius, bool isCircle, uint32_t color, float spreadPx, uint8_t maxAlpha) {
    if (maxAlpha == 0 || spreadPx <= 0.5f) return;
    const int32_t pad = static_cast<int32_t>(spreadPx) + 2;
    int32_t x0 = x - pad;
    int32_t y0 = y - pad;
    int32_t x1 = x + w + pad;
    int32_t y1 = y + h + pad;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > kOverlayWidth) x1 = kOverlayWidth;
    if (y1 > kOverlayHeight) y1 = kOverlayHeight;
    if (x0 >= x1 || y0 >= y1) return;

    const float cx = x + w * 0.5f;
    const float cy = y + h * 0.5f;
    const float hw = w * 0.5f;
    const float hh = h * 0.5f;
    const float invSpread = 1.0f / spreadPx;

    for (int32_t py = y0; py < y1; ++py) {
        uint32_t* row = fb + py * kOverlayWidth;
        const float dy = (py + 0.5f) - cy;
        for (int32_t px = x0; px < x1; ++px) {
            const float dx = (px + 0.5f) - cx;
            const float d = isCircle ? EllipseSdf(dx, dy, hw, hh)
                                     : RoundedRectSdf(dx, dy, hw, hh, radius);
            if (d > -2.0f && d < spreadPx) {
                float t = (d <= 0.0f) ? 1.0f : (1.0f - d * invSpread);
                t = t * t;
                const uint32_t a = static_cast<uint32_t>(t * maxAlpha);
                if (a > 0) {
                    row[px] = BlendColor(row[px], color, a);
                }
            }
        }
    }
}

void DrawShapeStroke(uint32_t* fb, int32_t x, int32_t y, int32_t w, int32_t h,
                     float radius, bool isCircle, uint32_t color, float thickness, uint8_t alpha) {
    if (alpha == 0 || thickness <= 0.1f) return;
    const float halfT = thickness * 0.5f;
    const int32_t pad = static_cast<int32_t>(halfT) + 2;
    int32_t x0 = x - pad;
    int32_t y0 = y - pad;
    int32_t x1 = x + w + pad;
    int32_t y1 = y + h + pad;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > kOverlayWidth) x1 = kOverlayWidth;
    if (y1 > kOverlayHeight) y1 = kOverlayHeight;
    if (x0 >= x1 || y0 >= y1) return;

    const float cx = x + w * 0.5f;
    const float cy = y + h * 0.5f;
    const float hw = w * 0.5f;
    const float hh = h * 0.5f;

    for (int32_t py = y0; py < y1; ++py) {
        uint32_t* row = fb + py * kOverlayWidth;
        const float dy = (py + 0.5f) - cy;
        for (int32_t px = x0; px < x1; ++px) {
            const float dx = (px + 0.5f) - cx;
            const float d = isCircle ? EllipseSdf(dx, dy, hw, hh)
                                     : RoundedRectSdf(dx, dy, hw, hh, radius);
            const float dist = FastAbs(d) - halfT;
            if (dist <= -0.5f) {
                row[px] = BlendColor(row[px], color, alpha);
            } else if (dist < 0.5f) {
                const uint32_t cov = static_cast<uint32_t>((0.5f - dist) * alpha);
                if (cov > 0) row[px] = BlendColor(row[px], color, cov);
            }
        }
    }
}

// Golden star badge for favorited portraits (matches Windows DrawFavoriteStar).
void DrawFavoriteStar(uint32_t* fb, int32_t cx, int32_t cy) {
    // Dark circular backing + bright gold 4-point/diamond star burst
    FillShapeAA(fb, cx - 12, cy - 12, 24, 24, 0.0f, true, Rgb(14, 18, 28), 220);
    DrawShapeStroke(fb, cx - 12, cy - 12, 24, 24, 0.0f, true, kGoldStarColor, 1.8f, 240);
    // Crisp golden star icon inside
    for (int32_t dy = -7; dy <= 7; ++dy) {
        for (int32_t dx = -7; dx <= 7; ++dx) {
            const int32_t ax = dx < 0 ? -dx : dx;
            const int32_t ay = dy < 0 ? -dy : dy;
            if ((ax + ay <= 5) || (ax <= 1 && ay <= 7) || (ay <= 1 && ax <= 7) || (ax == ay && ax <= 4)) {
                const int32_t px = cx + dx;
                const int32_t py = cy + dy;
                if (px >= 0 && px < kOverlayWidth && py >= 0 && py < kOverlayHeight) {
                    fb[py * kOverlayWidth + px] = kGoldStarColor;
                }
            }
        }
    }
}

// Circular "+" tile for multi-build vehicles (matches Windows RenderPlusTile).
void DrawPlusTile(uint32_t* fb, int32_t x, int32_t y, int32_t diam, uint32_t ringCol, bool focused) {
    FillShapeAA(fb, x, y, diam, diam, 0.0f, true, Rgb(30, 36, 48), 235);
    // Subtle top gloss ellipse
    FillShapeAA(fb, x + diam / 8, y + diam / 16, (diam * 3) / 4, diam / 3, 0.0f, true, Rgb(255, 255, 255), 24);
    // Crisp centered "+" cross
    const int32_t bar = (diam * 30) / 100;
    const int32_t thick = 6;
    const int32_t cx = x + diam / 2;
    const int32_t cy = y + diam / 2;
    FillShapeAA(fb, cx - thick / 2, cy - bar / 2, thick, bar, 2.0f, false, Rgb(240, 244, 252), 255);
    FillShapeAA(fb, cx - bar / 2, cy - thick / 2, bar, thick, 2.0f, false, Rgb(240, 244, 252), 255);
    DrawShapeStroke(fb, x, y, diam, diam, 0.0f, true, ringCol, focused ? 3.8f : 2.4f, focused ? 255 : 210);
}

void DrawGlyph8x8(uint32_t* fb, int32_t x, int32_t y, char ch, int32_t scale, uint32_t color) {
    if (ch < 0x20 || ch > 0x7E) ch = '?';
    const uint8_t* glyph = kFont8x8[ch - 0x20];
    for (int32_t row = 0; row < 8; ++row) {
        const uint8_t bits = glyph[row];
        if (bits == 0) continue;
        for (int32_t col = 0; col < 8; ++col) {
            if ((bits & (0x80u >> col)) == 0) continue;
            FillRect(fb, x + col * scale, y + row * scale, scale, scale, color);
        }
    }
}

void DrawFallbackText(uint32_t* fb, int32_t x, int32_t y, const char* text,
                      int32_t scale, uint32_t color, int32_t maxWidthPx) {
    if (!text) return;
    const int32_t adv = 8 * scale;
    int32_t cx = x;
    const int32_t limit = maxWidthPx > 0 ? (x + maxWidthPx) : kOverlayWidth;
    for (const char* p = text; *p != '\0'; ++p) {
        if (cx + adv > limit) break;
        DrawGlyph8x8(fb, cx + 1, y + 1, *p, scale, Rgb(6, 9, 18));
        DrawGlyph8x8(fb, cx, y, *p, scale, color);
        cx += adv;
    }
}

int32_t UiMeasureText(uint8_t fontIdx, const char* text) {
    if (!text) return 0;
    Ps4Assets& assets = GetPs4Assets();
    if (assets.HasFont(fontIdx)) {
        return assets.MeasureText(fontIdx, text);
    }
    const int32_t scale = (fontIdx >= kFontLarge) ? 3 : 2;
    return static_cast<int32_t>(strlen(text)) * 8 * scale;
}

void UiDrawText(uint32_t* fb, uint8_t fontIdx, int32_t x, int32_t y,
                const char* text, uint32_t color, int32_t maxWidthPx = 0) {
    if (!text) return;
    Ps4Assets& assets = GetPs4Assets();
    if (assets.HasFont(fontIdx)) {
        assets.DrawText(fb, kOverlayWidth, kOverlayHeight, fontIdx, x, y, text, color, maxWidthPx, true);
        return;
    }
    const int32_t scale = (fontIdx >= kFontLarge) ? 3 : 2;
    DrawFallbackText(fb, x, y, text, scale, color, maxWidthPx);
}

void UiDrawTextCentered(uint32_t* fb, uint8_t fontIdx, int32_t rectX, int32_t rectW, int32_t y,
                        const char* text, uint32_t color) {
    if (!text) return;
    Ps4Assets& assets = GetPs4Assets();
    if (assets.HasFont(fontIdx)) {
        assets.DrawTextCentered(fb, kOverlayWidth, kOverlayHeight, fontIdx, rectX, rectW, y, text, color, true);
        return;
    }
    const int32_t scale = (fontIdx >= kFontLarge) ? 3 : 2;
    const int32_t tw = static_cast<int32_t>(strlen(text)) * 8 * scale;
    const int32_t drawX = tw < rectW ? (rectX + (rectW - tw) / 2) : (rectX + 4);
    DrawFallbackText(fb, drawX, y, text, scale, color, rectW - 8);
}

void UiDrawTextRight(uint32_t* fb, uint8_t fontIdx, int32_t rightX, int32_t y,
                     const char* text, uint32_t color, int32_t maxWidthPx = 0) {
    if (!text) return;
    Ps4Assets& assets = GetPs4Assets();
    if (assets.HasFont(fontIdx)) {
        assets.DrawTextRight(fb, kOverlayWidth, kOverlayHeight, fontIdx, rightX, y, text, color, maxWidthPx, true);
        return;
    }
    const int32_t scale = (fontIdx >= kFontLarge) ? 3 : 2;
    int32_t tw = static_cast<int32_t>(strlen(text)) * 8 * scale;
    if (maxWidthPx > 0 && tw > maxWidthPx) tw = maxWidthPx;
    DrawFallbackText(fb, rightX - tw, y, text, scale, color, maxWidthPx);
}

void UiDrawTextWrappedCentered(uint32_t* fb, uint8_t fontIdx, int32_t rectX, int32_t rectW,
                               int32_t y, int32_t maxLines, const char* text, uint32_t color) {
    if (!text) return;
    Ps4Assets& assets = GetPs4Assets();
    if (assets.HasFont(fontIdx)) {
        assets.DrawTextWrappedCentered(fb, kOverlayWidth, kOverlayHeight, fontIdx,
                                       rectX, rectW, y, maxLines, text, color, true);
        return;
    }
    UiDrawTextCentered(fb, fontIdx, rectX, rectW, y, text, color);
}

int32_t DrawDs4Hint(uint32_t* fb, int32_t x, int32_t centerY, uint16_t iconAssetId,
                    const char* fallbackKey, const char* label, uint32_t fallbackColor) {
    Ps4Assets& assets = GetPs4Assets();
    AssetImageView icon{};
    int32_t cursorX = x;
    if (iconAssetId != kCatalogAssetNone && assets.GetImage(iconAssetId, &icon)) {
        BlitImage(fb, kOverlayWidth, kOverlayHeight, icon, cursorX, centerY - icon.height / 2);
        cursorX += icon.width + 7;
    } else {
        const int32_t kw = UiMeasureText(kFontSmall, fallbackKey) + 14;
        FillShapeAA(fb, cursorX, centerY - 13, kw, 26, 6.0f, false, fallbackColor, 225);
        UiDrawTextCentered(fb, kFontSmall, cursorX, kw, centerY - 9, fallbackKey, Rgb(12, 16, 28));
        cursorX += kw + 7;
    }
    const int32_t textH = assets.HasFont(kFontSmall) ? assets.FontLineHeight(kFontSmall) : 16;
    UiDrawText(fb, kFontSmall, cursorX, centerY - textH / 2 - 1, label, Rgb(232, 238, 248));
    cursorX += UiMeasureText(kFontSmall, label) + 20;
    return cursorX;
}

void DrawScrollBar(uint32_t* fb, int32_t trackTop, int32_t trackBottom,
                   int32_t totalRows, int32_t visibleRows, int32_t topRow) {
    if (totalRows <= visibleRows || trackBottom <= trackTop) return;
    const int32_t trackH = trackBottom - trackTop;
    int32_t thumbH = (trackH * visibleRows) / totalRows;
    if (thumbH < 28) thumbH = 28;
    const int32_t maxTop = totalRows - visibleRows;
    const int32_t thumbY = trackTop + ((trackH - thumbH) * topRow) / (maxTop > 0 ? maxTop : 1);
    const int32_t x = kOverlayWidth - 28;

    FillShapeAA(fb, x + 2, trackTop, 8, trackH, 4.0f, false, Rgb(16, 22, 38), 110);

    AssetImageView bar{};
    if (GetPs4Assets().GetImage(kAssetScrollBar, &bar)) {
        BlitImageScaled(fb, kOverlayWidth, kOverlayHeight, bar, x, thumbY, 12, thumbH, 235);
    } else {
        FillShapeAA(fb, x, thumbY, 12, thumbH, 6.0f, false, Rgb(110, 195, 255), 220);
    }
}

void DrawPortraitFallback(uint32_t* fb, int32_t x, int32_t y, int32_t diam,
                          char initial, uint32_t ringColor, bool focused) {
    FillShapeAA(fb, x, y, diam, diam, 0.0f, true, Rgb(32, 38, 54), 230);
    DrawShapeStroke(fb, x, y, diam, diam, 0.0f, true, ringColor, focused ? 4.0f : 2.5f, focused ? 255 : 200);
    char s[2] = {initial ? initial : '?', '\0'};
    UiDrawTextCentered(fb, kFontLarge, x, diam, y + diam / 2 - 14, s, Rgb(240, 245, 255));
}

float FocusBreathFactor(uint64_t nowUs) {
    float p = static_cast<float>(nowUs % 2400000ull) / 1200000.0f;
    if (p > 1.0f) p = 2.0f - p;
    const float smooth = p * p * (3.0f - 2.0f * p);
    return 0.74f + 0.26f * smooth;
}

void GetActionButtonRect(uint8_t slotIdx, uint8_t actionIdx, int32_t* outX, int32_t* outY, int32_t* outSize) {
    const PadCellRect& cell = kPadCells[slotIdx];
    const bool upperSide = (slotIdx == 0 || slotIdx == 2);
    const int32_t size = upperSide ? 46 : 50;
    const int32_t gap = 6;
    const int32_t rowW = 3 * size + 2 * gap;
    const int32_t rowX = cell.x + (cell.w - rowW) / 2;
    const int32_t rowY = upperSide ? (cell.y + cell.h - size - 8) : (cell.y + cell.h + 6);
    *outX = rowX + static_cast<int32_t>(actionIdx) * (size + gap);
    *outY = rowY;
    *outSize = size;
}

bool TryLoadPersistedVehicle(const char* ps4Path, uint8_t outTag[kTagSize]) {
    if (!ps4Path || ps4Path[0] == '\0') return false;
    const int32_t fd = sceKernelOpen(ps4Path, O_RDONLY, 0);
    if (fd < 0) return false;
    const size_t got = sceKernelRead(fd, outTag, kTagSize);
    sceKernelClose(fd);
    return got == kTagSize;
}

int AsciiCaseCmp(const char* a, const char* b) {
    while (*a && *b) {
        char ca = (*a >= 'A' && *a <= 'Z') ? static_cast<char>(*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? static_cast<char>(*b + 32) : *b;
        if (ca != cb) return static_cast<int>(ca) - static_cast<int>(cb);
        ++a;
        ++b;
    }
    return static_cast<int>(static_cast<unsigned char>(*a)) -
           static_cast<int>(static_cast<unsigned char>(*b));
}

int32_t FindEntryByWorldAndName(const char* world, const char* name, bool isVehicle) {
    for (size_t i = 0; i < kCatalogEntryCount; ++i) {
        const Ps4CatalogEntry& e = kCatalogEntries[i];
        if ((e.isVehicle != 0) != isVehicle) continue;
        if (e.franchiseIndex >= kCatalogFranchiseCount) continue;
        if (AsciiCaseCmp(kCatalogFranchises[e.franchiseIndex].name, world) == 0 &&
            AsciiCaseCmp(e.name, name) == 0) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

int32_t FindVehicleGroupForEntry(uint16_t entryIdx) {
    for (size_t i = 0; i < kCatalogVehicleGroupCount; ++i) {
        const Ps4VehicleGroup& g = kCatalogVehicleGroups[i];
        if (entryIdx >= g.firstEntry && entryIdx < g.firstEntry + g.buildCount) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

bool CheckToggleCombo(uint32_t buttons, uint8_t comboIdx) {
    switch (static_cast<ToggleCombo>(comboIdx)) {
    case ToggleCombo::L1R1Options:
        return (buttons & (kPadL1 | kPadR1 | kPadOptions)) == (kPadL1 | kPadR1 | kPadOptions);
    case ToggleCombo::TouchOptions:
        return (buttons & (kPadTouchPad | kPadOptions)) == (kPadTouchPad | kPadOptions);
    case ToggleCombo::L2R2Options:
        return (buttons & (kPadL2 | kPadR2 | kPadOptions)) == (kPadL2 | kPadR2 | kPadOptions);
    case ToggleCombo::L3R3:
    default:
        return (buttons & (kPadL3 | kPadR3)) == (kPadL3 | kPadR3);
    }
}

OverlayUI g_overlayUi;

} // namespace

OverlayUI& GetOverlayUI() {
    return g_overlayUi;
}

void OverlayUI::Init() {
    if (m_initialized) {
        return;
    }
    scePthreadMutexInit(&m_mutex, nullptr, "ltp_ui");
    scePthreadMutexInit(&m_opMutex, nullptr, "ltp_opm");
    scePthreadCondInit(&m_opCond, nullptr, "ltp_opc");

    // Build alphabetically sorted list of all character entries.
    m_allCharCount = 0;
    for (size_t i = 0; i < kCatalogEntryCount && m_allCharCount < 128; ++i) {
        if (!kCatalogEntries[i].isVehicle) {
            m_allCharIndices[m_allCharCount++] = static_cast<uint16_t>(i);
        }
    }
    for (uint16_t i = 1; i < m_allCharCount; ++i) {
        const uint16_t key = m_allCharIndices[i];
        int j = static_cast<int>(i) - 1;
        while (j >= 0 && AsciiCaseCmp(kCatalogEntries[m_allCharIndices[j]].name,
                                      kCatalogEntries[key].name) > 0) {
            m_allCharIndices[j + 1] = m_allCharIndices[j];
            --j;
        }
        m_allCharIndices[j + 1] = key;
    }

    RebuildFranchiseList();
    RebuildAbilityFilter();

    m_statusText[0] = '\0';
    m_statusStartUs = 0;

    m_opRunning = true;
    if (scePthreadCreate(&m_opThread, nullptr, OpWorkerMain, this, "ltp_op") == 0) {
        m_opThreadStarted = true;
    } else {
        m_opRunning = false;
    }

    m_initialized = true;
}

void OverlayUI::Shutdown() {
    if (!m_initialized) {
        return;
    }
    m_open = false;
    m_opRunning = false;
    scePthreadMutexLock(&m_opMutex);
    scePthreadCondBroadcast(&m_opCond);
    scePthreadMutexUnlock(&m_opMutex);
    if (m_opThreadStarted) {
        scePthreadJoin(m_opThread, nullptr);
        m_opThreadStarted = false;
    }
    GetPs4Assets().Shutdown();
    scePthreadCondDestroy(&m_opCond);
    scePthreadMutexDestroy(&m_opMutex);
    scePthreadMutexDestroy(&m_mutex);
    m_initialized = false;
}

void OverlayUI::SetStatus(ToastTone tone, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(m_statusText, sizeof(m_statusText), fmt, args);
    va_end(args);
    m_statusTone = tone;
    m_statusStartUs = sceKernelGetProcessTime();
}

void OverlayUI::SetOpen(bool open) {
    scePthreadMutexLock(&m_mutex);
    m_open = open;
    if (open) {
        m_movingActive = false;
        m_abilitiesPeekHeld = false;
        if (m_screen == Screen::PadAction) {
            m_screen = Screen::ToyPad;
        }
        m_prevButtons = 0xFFFFFFFFu;
    }
    scePthreadMutexUnlock(&m_mutex);
}

void OverlayUI::ToggleOpen() {
    SetOpen(!m_open);
}

void OverlayUI::QueueOp(const PendingOp& op) {
    scePthreadMutexLock(&m_opMutex);
    if (m_opCount < kOpQueueCap) {
        m_opQueue[m_opTail] = op;
        m_opTail = (m_opTail + 1) % kOpQueueCap;
        ++m_opCount;
        scePthreadCondBroadcast(&m_opCond);
    }
    scePthreadMutexUnlock(&m_opMutex);
}

void* OverlayUI::OpWorkerMain(void* arg) {
    auto* self = static_cast<OverlayUI*>(arg);
    while (self->m_opRunning) {
        PendingOp op{};
        bool hasOp = false;

        scePthreadMutexLock(&self->m_opMutex);
        if (self->m_opCount == 0 && self->m_opRunning) {
            scePthreadCondTimedwait(&self->m_opCond, &self->m_opMutex, 50000u);
        }
        if (self->m_opCount > 0) {
            op = self->m_opQueue[self->m_opHead];
            self->m_opHead = (self->m_opHead + 1) % kOpQueueCap;
            --self->m_opCount;
            hasOp = true;
        }
        scePthreadMutexUnlock(&self->m_opMutex);

        if (!hasOp) {
            continue;
        }

        switch (op.type) {
        case OpType::Load: {
            if (op.entryIndex >= kCatalogEntryCount) break;
            const Ps4CatalogEntry& e = kCatalogEntries[op.entryIndex];
            uint8_t tag[kTagSize];
            memcpy(tag, kCatalogTagBlob + e.tagOffset, kTagSize);

            char savePath[kMaxPathLen]{};
            if (op.writable && e.isVehicle && e.saveFileName && e.saveFileName[0] != '\0') {
                snprintf(savePath, sizeof(savePath), "%s/%s", LEGOTOYPAD_TAGS_DIR, e.saveFileName);
                uint8_t saved[kTagSize];
                if (TryLoadPersistedVehicle(savePath, saved)) {
                    memcpy(tag, saved, kTagSize);
                }
            }

            GetToypad().RemoveFigure(op.pad, op.slot, true);
            sceKernelUsleep(100000u);
            GetToypad().LoadFigure(tag, savePath, op.pad, op.slot);
            LogPrintf("Overlay LOAD '%s' -> pad=%u slot=%u\n", e.name, op.pad, op.slot);
            if (op.notify) {
                NotifyUser("Quick Swap: %s -> %s", e.name, kSlotLabel[op.slot]);
            }
            break;
        }
        case OpType::Remove: {
            GetToypad().RemoveFigure(op.pad, op.slot, true);
            LogPrintf("Overlay CLEAR pad=%u slot=%u\n", op.pad, op.slot);
            break;
        }
        case OpType::Move: {
            // If destination is occupied, lift it too so both figures trade slots cleanly.
            SlotSnapshot snap[kMaxSlots];
            GetToypad().GetSlotSnapshot(snap);
            if (op.slot < kMaxSlots && op.slot != op.srcSlot && snap[op.slot].occupied) {
                GetToypad().TempRemoveFigure(op.slot);
            }
            sceKernelUsleep(500000u);
            GetToypad().MoveFigure(op.pad, op.slot, op.srcPad, op.srcSlot);
            LogPrintf("Overlay MOVE/SWAP %u/%u -> %u/%u\n", op.srcPad, op.srcSlot, op.pad, op.slot);
            break;
        }
        case OpType::QuickMoveZone: {
            // Move/swap op.srcSlot -> op.slot from live gameplay (neither lifted yet).
            if (op.srcSlot >= kMaxSlots || op.slot >= kMaxSlots || op.srcSlot == op.slot) break;
            SlotSnapshot snap[kMaxSlots];
            GetToypad().GetSlotSnapshot(snap);
            if (!snap[op.srcSlot].occupied) break;

            const Ps4CatalogEntry* srcEntry = FindCatalogEntryById(snap[op.srcSlot].figureId);
            const Ps4CatalogEntry* dstEntry = snap[op.slot].occupied ? FindCatalogEntryById(snap[op.slot].figureId) : nullptr;
            const char* srcName = srcEntry ? srcEntry->name : "Figure";
            const char* zoneName = (op.pad == 1) ? "Center Pad" : (op.pad == 2 ? "Left Pad" : "Right Pad");

            GetToypad().TempRemoveFigure(op.srcSlot);
            if (snap[op.slot].occupied) {
                GetToypad().TempRemoveFigure(op.slot);
            }
            sceKernelUsleep(450000u);
            GetToypad().MoveFigure(op.pad, op.slot, op.srcPad, op.srcSlot);
            LogPrintf("QuickMove %s (%u -> %u, swap=%u)\n", srcName, op.srcSlot, op.slot,
                      snap[op.slot].occupied ? 1u : 0u);
            if (op.notify) {
                if (snap[op.slot].occupied) {
                    NotifyUser("Quick Swap: %s <-> %s", srcName, dstEntry ? dstEntry->name : "Figure");
                } else {
                    NotifyUser("Quick Move: %s -> %s", srcName, zoneName);
                }
            }
            break;
        }
        case OpType::QuickRotateZones: {
            // Rotate primary occupied figure per zone clockwise: Left -> Center -> Right -> Left.
            static constexpr uint8_t kLeftSlots[3]  = {0, 3, 4};
            static constexpr uint8_t kRightSlots[3] = {2, 5, 6};
            SlotSnapshot snap[kMaxSlots];
            GetToypad().GetSlotSnapshot(snap);

            int8_t zoneSlot[3] = {-1, -1, -1}; // 0=Left, 1=Center, 2=Right
            for (uint8_t s : kLeftSlots)  { if (snap[s].occupied) { zoneSlot[0] = static_cast<int8_t>(s); break; } }
            if (snap[1].occupied) zoneSlot[1] = 1;
            for (uint8_t s : kRightSlots) { if (snap[s].occupied) { zoneSlot[2] = static_cast<int8_t>(s); break; } }

            int occupiedZones = 0;
            for (int z = 0; z < 3; ++z) if (zoneSlot[z] >= 0) ++occupiedZones;
            if (occupiedZones == 0) {
                if (op.notify) NotifyUser("Quick Rotate: Toy Pad is empty");
                break;
            }

            uint8_t savedTags[3][kTagSize]{};
            char savedPaths[3][kMaxPathLen]{};
            bool hasTag[3] = {false, false, false};

            for (int z = 0; z < 3; ++z) {
                if (zoneSlot[z] >= 0) {
                    hasTag[z] = GetToypad().CopySlotData(static_cast<uint8_t>(zoneSlot[z]),
                                                         savedTags[z], savedPaths[z], nullptr);
                    if (hasTag[z]) {
                        GetToypad().TempRemoveFigure(static_cast<uint8_t>(zoneSlot[z]));
                    }
                }
            }
            sceKernelUsleep(450000u);
            for (int z = 0; z < 3; ++z) {
                if (hasTag[z]) {
                    const uint8_t s = static_cast<uint8_t>(zoneSlot[z]);
                    GetToypad().RemoveFigure(kSlotPad[s], s, false);
                }
            }
            // Place clockwise: Left(0)->Center(1), Center(1)->Right(2), Right(2)->Left(0)
            static constexpr uint8_t kPrimarySlot[3] = {0, 1, 2};
            static constexpr uint8_t kZonePad[3]     = {2, 1, 3};
            for (int z = 0; z < 3; ++z) {
                if (!hasTag[z]) continue;
                const int dstZ = (z + 1) % 3;
                const uint8_t dstSlot = kPrimarySlot[dstZ];
                GetToypad().LoadFigure(savedTags[z], savedPaths[z], kZonePad[dstZ], dstSlot);
            }
            LogPrintf("QuickRotate: rotated %d Toy Pad zone(s)\n", occupiedZones);
            if (op.notify) {
                NotifyUser("Quick Rotate: Left -> Center -> Right");
            }
            break;
        }
        case OpType::ClearAll: {
            for (uint8_t s = 0; s < kMaxSlots; ++s) {
                GetToypad().RemoveFigure(kSlotPad[s], s, true);
            }
            LogPrintf("Overlay CLEAR ALL 7 PADS\n");
            break;
        }
        default:
            break;
        }
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// Sort / Browse / Roster builders
// ---------------------------------------------------------------------------
void OverlayUI::RebuildFranchiseList() {
    m_franchiseListCount = 0;
    m_showFavoritesTile = false;

    if (m_sortMode == SortMode::Default) {
        m_showFavoritesTile = (GetPs4Settings().Data().favoriteCount > 0);
        for (size_t i = 0; i < kCatalogFranchiseCount && m_franchiseListCount < 40; ++i) {
            m_franchiseList[m_franchiseListCount++] = static_cast<uint16_t>(i);
        }
    } else if (m_sortMode == SortMode::Year1) {
        for (size_t i = 0; i < kCatalogFranchiseCount && m_franchiseListCount < 40; ++i) {
            if (kCatalogFranchises[i].yearMask & kYearMaskYear1) {
                m_franchiseList[m_franchiseListCount++] = static_cast<uint16_t>(i);
            }
        }
    } else if (m_sortMode == SortMode::Year2) {
        for (size_t i = 0; i < kCatalogFranchiseCount && m_franchiseListCount < 40; ++i) {
            if (kCatalogFranchises[i].yearMask & kYearMaskYear2) {
                m_franchiseList[m_franchiseListCount++] = static_cast<uint16_t>(i);
            }
        }
    }

    const uint16_t totalTiles = static_cast<uint16_t>(m_franchiseListCount + (m_showFavoritesTile ? 1u : 0u));
    if (totalTiles == 0) {
        m_franchiseCursor = 0;
        m_franchiseScrollRow = 0;
    } else if (m_franchiseCursor >= totalTiles) {
        m_franchiseCursor = static_cast<uint16_t>(totalTiles - 1);
    }
    const uint16_t row = static_cast<uint16_t>(m_franchiseCursor / kFranchiseCols);
    if (row < m_franchiseScrollRow) m_franchiseScrollRow = row;
    if (row >= m_franchiseScrollRow + kFranchiseVisibleRows) {
        m_franchiseScrollRow = static_cast<uint16_t>(row - kFranchiseVisibleRows + 1);
    }
}

void OverlayUI::RebuildAbilityFilter() {
    m_abilityListCount = 0;
    for (size_t i = 0; i < kCatalogAbilityCount && m_abilityListCount < 128; ++i) {
        if (m_abilitySectionFilter == kAbilitySecAll ||
            kCatalogAbilities[i].sectionId == m_abilitySectionFilter) {
            m_abilityList[m_abilityListCount++] = static_cast<uint16_t>(i);
        }
    }
    m_abilityCursor = 0;
    m_abilityScrollRow = 0;
}

void OverlayUI::OpenFranchiseRoster(uint16_t franchiseIdx) {
    if (franchiseIdx >= kCatalogFranchiseCount) return;
    const Ps4Franchise& fr = kCatalogFranchises[franchiseIdx];
    m_activeFranchise = franchiseIdx;
    m_rosterSource = RosterSource::Franchise;
    m_rosterCount = 0;

    // 1. Characters
    for (uint16_t i = 0; i < fr.charCount && m_rosterCount < kMaxRosterSlots; ++i) {
        RosterSlot& s = m_rosterSlots[m_rosterCount++];
        s.kind = RosterSlotKind::Character;
        s.entryIndex = static_cast<uint16_t>(fr.firstEntry + i);
        s.groupIndex = 0;
    }

    // 2. Vehicle groups: Build 1 + optional "+" multi-build tile (exact Windows model!)
    for (uint16_t g = 0; g < fr.vehGroupCount && m_rosterCount < kMaxRosterSlots; ++g) {
        const uint16_t gIdx = static_cast<uint16_t>(fr.firstVehGroup + g);
        const Ps4VehicleGroup& vg = kCatalogVehicleGroups[gIdx];
        if (vg.buildCount == 0) continue;

        RosterSlot& v = m_rosterSlots[m_rosterCount++];
        v.kind = RosterSlotKind::Vehicle;
        v.entryIndex = vg.firstEntry;
        v.groupIndex = gIdx;

        if (vg.buildCount > 1 && m_rosterCount < kMaxRosterSlots) {
            RosterSlot& plus = m_rosterSlots[m_rosterCount++];
            plus.kind = RosterSlotKind::Plus;
            plus.entryIndex = vg.firstEntry;
            plus.groupIndex = gIdx;
        }
    }

    m_rosterCursor = 0;
    m_rosterScrollRow = 0;
    m_screen = Screen::Roster;
}

void OverlayUI::OpenStarterRoster() {
    m_rosterSource = RosterSource::Starter;
    m_rosterCount = 0;

    static constexpr struct { const char* world; const char* name; bool veh; } kStarter[] = {
        {"DC Comics", "Batman", false},
        {"The Lord of the Rings", "Gandalf", false},
        {"The LEGO Movie", "Wyldstyle", false},
        {"DC Comics", "Batmobile", true},
    };
    for (size_t i = 0; i < 4; ++i) {
        const int32_t idx = FindEntryByWorldAndName(kStarter[i].world, kStarter[i].name, kStarter[i].veh);
        if (idx >= 0 && m_rosterCount < kMaxRosterSlots) {
            RosterSlot& s = m_rosterSlots[m_rosterCount++];
            s.kind = kStarter[i].veh ? RosterSlotKind::Vehicle : RosterSlotKind::Character;
            s.entryIndex = static_cast<uint16_t>(idx);
            const int32_t vg = kStarter[i].veh ? FindVehicleGroupForEntry(s.entryIndex) : -1;
            s.groupIndex = vg >= 0 ? static_cast<uint16_t>(vg) : 0;
            if (kStarter[i].veh && vg >= 0 && kCatalogVehicleGroups[vg].buildCount > 1 &&
                m_rosterCount < kMaxRosterSlots) {
                RosterSlot& p = m_rosterSlots[m_rosterCount++];
                p.kind = RosterSlotKind::Plus;
                p.entryIndex = s.entryIndex;
                p.groupIndex = static_cast<uint16_t>(vg);
            }
        }
    }

    m_rosterCursor = 0;
    m_rosterScrollRow = 0;
    m_screen = Screen::Roster;
}

void OverlayUI::OpenFavoritesRoster() {
    m_rosterSource = RosterSource::Favorites;
    m_rosterCount = 0;
    const Ps4SettingsData& cfg = GetPs4Settings().Data();

    // Characters first, then vehicles (matches Windows sectioning)
    for (int pass = 0; pass < 2; ++pass) {
        const bool wantVeh = (pass == 1);
        for (uint16_t i = 0; i < cfg.favoriteCount && m_rosterCount < kMaxRosterSlots; ++i) {
            const int32_t idx = FindCatalogEntryIndexById(cfg.favoriteIds[i]);
            if (idx < 0) continue;
            const Ps4CatalogEntry& e = kCatalogEntries[idx];
            if ((e.isVehicle != 0) != wantVeh) continue;
            RosterSlot& s = m_rosterSlots[m_rosterCount++];
            s.kind = wantVeh ? RosterSlotKind::Vehicle : RosterSlotKind::Character;
            s.entryIndex = static_cast<uint16_t>(idx);
            const int32_t vg = wantVeh ? FindVehicleGroupForEntry(s.entryIndex) : -1;
            s.groupIndex = vg >= 0 ? static_cast<uint16_t>(vg) : 0;
        }
    }

    m_rosterCursor = 0;
    m_rosterScrollRow = 0;
    m_screen = Screen::Roster;
}

void OverlayUI::OpenAbilityRoster(uint16_t abilityIdx) {
    if (abilityIdx >= kCatalogAbilityCount) return;
    m_activeAbility = abilityIdx;
    m_rosterSource = RosterSource::Ability;
    m_rosterCount = 0;

    // Characters first, then vehicles that have abilityIdx
    for (int pass = 0; pass < 2; ++pass) {
        const bool wantVeh = (pass == 1);
        for (size_t i = 0; i < kCatalogEntryCount && m_rosterCount < kMaxRosterSlots; ++i) {
            const Ps4CatalogEntry& e = kCatalogEntries[i];
            if ((e.isVehicle != 0) != wantVeh) continue;
            bool hasAb = false;
            for (uint8_t a = 0; a < e.abilityCount; ++a) {
                if (kCatalogEntryAbilities[e.abilityOffset + a] == abilityIdx) {
                    hasAb = true;
                    break;
                }
            }
            if (!hasAb) continue;
            RosterSlot& s = m_rosterSlots[m_rosterCount++];
            s.kind = wantVeh ? RosterSlotKind::Vehicle : RosterSlotKind::Character;
            s.entryIndex = static_cast<uint16_t>(i);
            s.groupIndex = 0;
        }
    }

    m_rosterCursor = 0;
    m_rosterScrollRow = 0;
    m_screen = Screen::Roster;
}

void OverlayUI::OpenAllCharsRoster() {
    m_rosterSource = RosterSource::AllChars;
    m_rosterCount = 0;
    for (uint16_t i = 0; i < m_allCharCount && m_rosterCount < kMaxRosterSlots; ++i) {
        RosterSlot& s = m_rosterSlots[m_rosterCount++];
        s.kind = RosterSlotKind::Character;
        s.entryIndex = m_allCharIndices[i];
        s.groupIndex = 0;
    }
    m_rosterCursor = 0;
    m_rosterScrollRow = 0;
    m_screen = Screen::Roster;
}

void OverlayUI::OpenBrowseScreen() {
    switch (m_sortMode) {
    case SortMode::Starter:
        OpenStarterRoster();
        break;
    case SortMode::Favorites:
        OpenFavoritesRoster();
        break;
    case SortMode::AllChars:
        OpenAllCharsRoster();
        break;
    case SortMode::Abilities:
        RebuildAbilityFilter();
        m_screen = Screen::Franchises;
        break;
    case SortMode::Default:
    case SortMode::Year1:
    case SortMode::Year2:
    default:
        RebuildFranchiseList();
        m_screen = Screen::Franchises;
        break;
    }
}

void OverlayUI::CycleSortMode(int delta) {
    const int count = static_cast<int>(SortMode::Count);
    int next = (static_cast<int>(m_sortMode) + delta + count) % count;
    m_sortMode = static_cast<SortMode>(next);
    m_franchiseCursor = 0;
    m_franchiseScrollRow = 0;
    OpenBrowseScreen();
}

void OverlayUI::OpenPlusPicker(uint16_t groupIdx) {
    if (groupIdx >= kCatalogVehicleGroupCount) return;
    m_plusGroupIndex = groupIdx;
    m_plusBuildCursor = 0;
    m_rosterCursorBeforePlus = m_rosterCursor;
    m_screen = Screen::PlusPicker;
}

void OverlayUI::PlaceEntryOnSelectedSlot(uint16_t entryIdx) {
    if (entryIdx >= kCatalogEntryCount) return;
    PendingOp op{};
    op.type = OpType::Load;
    op.entryIndex = entryIdx;
    op.pad = kSlotPad[m_selectedSlot];
    op.slot = m_selectedSlot;
    op.writable = GetPs4Settings().Data().writableTags;
    op.notify = false;
    QueueOp(op);
    SetStatus(ToastTone::Added, "Loaded %s -> %s", kCatalogEntries[entryIdx].name, kSlotLabel[m_selectedSlot]);
    m_screen = Screen::ToyPad;
    if (GetPs4Settings().Data().fastLoading) {
        m_open = false;
    }
}

void OverlayUI::QuickSwapFavoriteOnSlot(uint8_t slotIdx, bool fromInGame) {
    if (slotIdx >= kMaxSlots) return;
    const Ps4SettingsData& cfg = GetPs4Settings().Data();

    // Build candidate list from saved Favorites, or fall back to Starter Pack characters.
    uint16_t cands[kMaxFavorites]{};
    uint16_t candCount = 0;
    for (uint16_t i = 0; i < cfg.favoriteCount && candCount < kMaxFavorites; ++i) {
        const int32_t idx = FindCatalogEntryIndexById(cfg.favoriteIds[i]);
        if (idx >= 0) {
            cands[candCount++] = static_cast<uint16_t>(idx);
        }
    }
    if (candCount == 0) {
        static constexpr struct { const char* world; const char* name; } kStarterChars[3] = {
            {"DC Comics", "Batman"},
            {"The Lord of the Rings", "Gandalf"},
            {"The LEGO Movie", "Wyldstyle"},
        };
        for (size_t i = 0; i < 3; ++i) {
            const int32_t idx = FindEntryByWorldAndName(kStarterChars[i].world, kStarterChars[i].name, false);
            if (idx >= 0) {
                cands[candCount++] = static_cast<uint16_t>(idx);
            }
        }
    }
    if (candCount == 0) return;

    SlotSnapshot snap[kMaxSlots];
    GetToypad().GetSlotSnapshot(snap);
    uint16_t nextPos = 0;
    if (snap[slotIdx].occupied) {
        for (uint16_t i = 0; i < candCount; ++i) {
            if (kCatalogEntries[cands[i]].figureId == snap[slotIdx].figureId) {
                nextPos = static_cast<uint16_t>((i + 1) % candCount);
                break;
            }
        }
    }

    const uint16_t entryIdx = cands[nextPos];
    PendingOp op{};
    op.type = OpType::Load;
    op.entryIndex = entryIdx;
    op.pad = kSlotPad[slotIdx];
    op.slot = slotIdx;
    op.writable = cfg.writableTags;
    op.notify = fromInGame && cfg.quickSwapNotify;
    QueueOp(op);

    if (!fromInGame) {
        SetStatus(ToastTone::Added, "Quick Swap: %s -> %s",
                  kCatalogEntries[entryIdx].name, kSlotLabel[slotIdx]);
    }
}

void OverlayUI::HandleInGameQuickSwap(uint32_t buttons, uint32_t pressed) {
    const Ps4SettingsData& cfg = GetPs4Settings().Data();
    if (cfg.quickSwapMode == static_cast<uint8_t>(QuickSwapMode::Off)) {
        return;
    }

    const uint32_t modMask = (cfg.quickSwapMode == static_cast<uint8_t>(QuickSwapMode::L1R1Dpad))
                                 ? (kPadL1 | kPadR1)
                                 : (kPadL2 | kPadR2);
    if ((buttons & modMask) != modMask) {
        return;
    }

    // D-Pad Left / Up / Right -> Quick Move active figure to Left / Center / Right Pad
    uint8_t targetPad = 0;
    if (pressed & kPadLeft)       targetPad = 2; // Left
    else if (pressed & kPadUp)    targetPad = 1; // Center
    else if (pressed & kPadRight) targetPad = 3; // Right

    if (targetPad != 0) {
        SlotSnapshot snap[kMaxSlots];
        GetToypad().GetSlotSnapshot(snap);

        // Pick source slot: prefer m_selectedSlot if occupied and on another zone;
        // else first occupied character on another zone; else any occupied slot on another zone.
        int8_t srcSlot = -1;
        if (m_selectedSlot < kMaxSlots && snap[m_selectedSlot].occupied && kSlotPad[m_selectedSlot] != targetPad) {
            srcSlot = static_cast<int8_t>(m_selectedSlot);
        }
        if (srcSlot < 0) {
            for (uint8_t s = 0; s < kMaxSlots; ++s) {
                if (!snap[s].occupied || kSlotPad[s] == targetPad) continue;
                const Ps4CatalogEntry* e = FindCatalogEntryById(snap[s].figureId);
                if (e && !e->isVehicle) {
                    srcSlot = static_cast<int8_t>(s);
                    break;
                }
            }
        }
        if (srcSlot < 0) {
            for (uint8_t s = 0; s < kMaxSlots; ++s) {
                if (snap[s].occupied && kSlotPad[s] != targetPad) {
                    srcSlot = static_cast<int8_t>(s);
                    break;
                }
            }
        }
        if (srcSlot < 0) {
            if (cfg.quickSwapNotify) {
                NotifyUser("Quick Move: no figure on another zone");
            }
            return;
        }

        // Pick destination slot on targetPad: first free slot, else primary slot (triggers Swap!).
        uint8_t dstSlot = 1;
        if (targetPad == 1) {
            dstSlot = 1;
        } else if (targetPad == 2) {
            dstSlot = !snap[0].occupied ? 0 : (!snap[3].occupied ? 3 : (!snap[4].occupied ? 4 : 0));
        } else {
            dstSlot = !snap[2].occupied ? 2 : (!snap[5].occupied ? 5 : (!snap[6].occupied ? 6 : 2));
        }

        m_selectedSlot = dstSlot;
        PendingOp op{};
        op.type = OpType::QuickMoveZone;
        op.srcSlot = static_cast<uint8_t>(srcSlot);
        op.srcPad = kSlotPad[srcSlot];
        op.slot = dstSlot;
        op.pad = targetPad;
        op.notify = cfg.quickSwapNotify;
        QueueOp(op);
        return;
    }

    // D-Pad Down -> Quick Swap next Favorite onto active slot
    if (pressed & kPadDown) {
        QuickSwapFavoriteOnSlot(m_selectedSlot, true);
        return;
    }

    // Square -> Rotate all 3 zones clockwise (Left -> Center -> Right -> Left)
    if (pressed & kPadSquare) {
        PendingOp op{};
        op.type = OpType::QuickRotateZones;
        op.notify = cfg.quickSwapNotify;
        QueueOp(op);
        return;
    }
}

// ---------------------------------------------------------------------------
// Roster visual row helpers (Characters section -> separator -> Vehicles section)
// ---------------------------------------------------------------------------
uint16_t OverlayUI::GetRosterCharCount() const {
    uint16_t count = 0;
    while (count < m_rosterCount && m_rosterSlots[count].kind == RosterSlotKind::Character) {
        ++count;
    }
    return count;
}

uint16_t OverlayUI::GetRosterCharRows() const {
    const uint16_t c = GetRosterCharCount();
    return static_cast<uint16_t>((c + kRosterCols - 1) / kRosterCols);
}

uint16_t OverlayUI::GetRosterTotalRows() const {
    const uint16_t c = GetRosterCharCount();
    const uint16_t v = static_cast<uint16_t>(m_rosterCount - c);
    return static_cast<uint16_t>(((c + kRosterCols - 1) / kRosterCols) +
                                 ((v + kRosterCols - 1) / kRosterCols));
}

uint16_t OverlayUI::GetRosterRowItemCount(uint16_t row) const {
    const uint16_t charCnt = GetRosterCharCount();
    const uint16_t charRows = GetRosterCharRows();
    if (row < charRows) {
        const uint16_t rem = static_cast<uint16_t>(charCnt - row * kRosterCols);
        return rem < kRosterCols ? rem : static_cast<uint16_t>(kRosterCols);
    }
    const uint16_t vRow = static_cast<uint16_t>(row - charRows);
    const uint16_t vehCnt = static_cast<uint16_t>(m_rosterCount - charCnt);
    const uint16_t start = static_cast<uint16_t>(vRow * kRosterCols);
    if (start >= vehCnt) return 0;
    const uint16_t rem = static_cast<uint16_t>(vehCnt - start);
    return rem < kRosterCols ? rem : static_cast<uint16_t>(kRosterCols);
}

uint16_t OverlayUI::GetRosterSlotIndex(uint16_t row, uint16_t col) const {
    const uint16_t charCnt = GetRosterCharCount();
    const uint16_t charRows = GetRosterCharRows();
    if (row < charRows) {
        return static_cast<uint16_t>(row * kRosterCols + col);
    }
    return static_cast<uint16_t>(charCnt + (row - charRows) * kRosterCols + col);
}

void OverlayUI::GetRosterVisualPos(uint16_t slotIdx, uint16_t* outRow, uint16_t* outCol) const {
    const uint16_t charCnt = GetRosterCharCount();
    const uint16_t charRows = GetRosterCharRows();
    if (slotIdx < charCnt) {
        *outRow = static_cast<uint16_t>(slotIdx / kRosterCols);
        *outCol = static_cast<uint16_t>(slotIdx % kRosterCols);
    } else {
        const uint16_t vIdx = static_cast<uint16_t>(slotIdx - charCnt);
        *outRow = static_cast<uint16_t>(charRows + vIdx / kRosterCols);
        *outCol = static_cast<uint16_t>(vIdx % kRosterCols);
    }
}

void OverlayUI::ClampRosterScroll() {
    if (m_rosterCount == 0) {
        m_rosterCursor = 0;
        m_rosterScrollRow = 0;
        return;
    }
    if (m_rosterCursor >= m_rosterCount) {
        m_rosterCursor = static_cast<uint16_t>(m_rosterCount - 1);
    }
    uint16_t row = 0, col = 0;
    GetRosterVisualPos(m_rosterCursor, &row, &col);
    if (row < m_rosterScrollRow) m_rosterScrollRow = row;
    if (row >= m_rosterScrollRow + kRosterVisibleRows) {
        m_rosterScrollRow = static_cast<uint16_t>(row - kRosterVisibleRows + 1);
    }
    const uint16_t totalRows = GetRosterTotalRows();
    const uint16_t maxTop = totalRows > kRosterVisibleRows
                                ? static_cast<uint16_t>(totalRows - kRosterVisibleRows)
                                : 0;
    if (m_rosterScrollRow > maxTop) m_rosterScrollRow = maxTop;
}

// ---------------------------------------------------------------------------
// Settings navigation & actions
// ---------------------------------------------------------------------------
void OverlayUI::ClampSettingsScroll() {
    const int focused = static_cast<int>(m_settingsCursor);
    if (focused - 1 < static_cast<int>(m_settingsScrollRow)) {
        m_settingsScrollRow = static_cast<uint8_t>(focused > 0 ? focused - 1 : 0);
    }
    while (focused >= static_cast<int>(m_settingsScrollRow) + kSettingsVisibleRows) {
        ++m_settingsScrollRow;
    }
    const int maxTop = kSettingsRowCount > kSettingsVisibleRows
                           ? (kSettingsRowCount - kSettingsVisibleRows)
                           : 0;
    if (static_cast<int>(m_settingsScrollRow) > maxTop) {
        m_settingsScrollRow = static_cast<uint8_t>(maxTop);
    }
}

void OverlayUI::MoveSettingsCursor(int delta) {
    int idx = static_cast<int>(m_settingsCursor);
    const int step = delta < 0 ? -1 : 1;
    for (int guard = 0; guard < kSettingsRowCount; ++guard) {
        idx = (idx + step + kSettingsRowCount) % kSettingsRowCount;
        if (!IsSettingsHeading(static_cast<uint8_t>(idx))) break;
    }
    m_settingsCursor = static_cast<uint8_t>(idx);
    ClampSettingsScroll();
}

void OverlayUI::AdjustSettingsRow(int delta, bool allowAction) {
    Ps4Settings& store = GetPs4Settings();
    Ps4SettingsData& cfg = store.Data();
    const int step = delta < 0 ? -1 : 1;

    switch (static_cast<SettingRowId>(m_settingsCursor)) {
    case SettingRowId::Wallpaper: {
        const int total = static_cast<int>(kAssetWallpaperCount) + 1; // +1 for Gradient Only
        cfg.wallpaperIndex = static_cast<uint8_t>((static_cast<int>(cfg.wallpaperIndex) + step + total) % total);
        store.Save();
        break;
    }
    case SettingRowId::PadSkin: {
        const int total = static_cast<int>(kAssetPadSkinCount);
        cfg.padSkinIndex = static_cast<uint8_t>((static_cast<int>(cfg.padSkinIndex) + step + total) % total);
        store.Save();
        break;
    }
    case SettingRowId::LedMirror:
        cfg.ledMirror = !cfg.ledMirror;
        store.Save();
        break;
    case SettingRowId::LedDemo:
        if (allowAction) {
            cfg.ledMirror = true;
            m_ledDemoEndUs = sceKernelGetProcessTime() + 6000000ull; // 6s rainbow demo
            m_screen = Screen::ToyPad;
            SetStatus(ToastTone::Neutral, "LED Demo running (6s)");
        }
        break;
    case SettingRowId::FastLoading:
        cfg.fastLoading = !cfg.fastLoading;
        store.Save();
        break;
    case SettingRowId::WritableTags:
        cfg.writableTags = !cfg.writableTags;
        store.Save();
        break;
    case SettingRowId::ClearAllPads:
        if (allowAction) {
            PendingOp op{};
            op.type = OpType::ClearAll;
            QueueOp(op);
            m_movingActive = false;
            SetStatus(ToastTone::Removed, "Cleared all 7 Toy Pad slots");
        }
        break;
    case SettingRowId::ToggleCombo: {
        const int total = static_cast<int>(ToggleCombo::Count);
        cfg.toggleCombo = static_cast<uint8_t>((static_cast<int>(cfg.toggleCombo) + step + total) % total);
        store.Save();
        break;
    }
    case SettingRowId::SwapConfirmBack:
        cfg.swapConfirmBack = !cfg.swapConfirmBack;
        store.Save();
        break;
    case SettingRowId::QuickSwapMode: {
        const int total = static_cast<int>(QuickSwapMode::Count);
        cfg.quickSwapMode = static_cast<uint8_t>((static_cast<int>(cfg.quickSwapMode) + step + total) % total);
        store.Save();
        break;
    }
    case SettingRowId::QuickSwapNotify:
        cfg.quickSwapNotify = !cfg.quickSwapNotify;
        store.Save();
        break;
    case SettingRowId::ResetDefaults:
        if (allowAction) {
            store.ResetToDefaults();
            SetStatus(ToastTone::Neutral, "Settings reset to defaults");
        }
        break;
    default:
        break;
    }
}

int32_t OverlayUI::ResolveAbilitiesPeekEntryIndex() const {
    if (m_screen == Screen::ToyPad && !m_movingActive && m_selectedSlot < kMaxSlots) {
        SlotSnapshot slots[kMaxSlots];
        GetToypad().GetSlotSnapshot(slots);
        if (slots[m_selectedSlot].occupied) {
            return FindCatalogEntryIndexById(slots[m_selectedSlot].figureId);
        }
        return -1;
    }
    if (m_screen == Screen::Roster && m_rosterCursor < m_rosterCount) {
        const RosterSlot& s = m_rosterSlots[m_rosterCursor];
        if (s.kind != RosterSlotKind::Plus) {
            return static_cast<int32_t>(s.entryIndex);
        }
        return -1;
    }
    if (m_screen == Screen::PlusPicker && m_plusGroupIndex < kCatalogVehicleGroupCount) {
        const Ps4VehicleGroup& vg = kCatalogVehicleGroups[m_plusGroupIndex];
        if (m_plusBuildCursor < vg.buildCount) {
            return static_cast<int32_t>(vg.firstEntry + m_plusBuildCursor);
        }
    }
    return -1;
}

// ---------------------------------------------------------------------------
// Input handling
// ---------------------------------------------------------------------------
void OverlayUI::HandleDirection(int dx, int dy) {
    switch (m_screen) {
    case Screen::ToyPad: {
        int dirIdx = -1;
        if (dy < 0) dirIdx = 0;
        else if (dy > 0) dirIdx = 1;
        else if (dx < 0) dirIdx = 2;
        else if (dx > 0) dirIdx = 3;
        if (dirIdx >= 0 && m_selectedSlot < kMaxSlots) {
            m_selectedSlot = kSlotNav[m_selectedSlot][dirIdx];
        }
        break;
    }
    case Screen::PadAction: {
        if (dx != 0) {
            m_padActionCursor = static_cast<uint8_t>((m_padActionCursor + 3 + (dx > 0 ? 1 : -1)) % 3);
        }
        break;
    }
    case Screen::Franchises: {
        if (m_sortMode == SortMode::Abilities) {
            const int total = static_cast<int>(m_abilityListCount);
            if (total <= 0) break;
            int cur = static_cast<int>(m_abilityCursor) + dx + dy * kAbilityCols;
            if (cur < 0) cur = 0;
            if (cur >= total) cur = total - 1;
            m_abilityCursor = static_cast<uint16_t>(cur);
            const int row = cur / kAbilityCols;
            if (row < m_abilityScrollRow) m_abilityScrollRow = static_cast<uint16_t>(row);
            if (row >= m_abilityScrollRow + kAbilityVisibleRows) {
                m_abilityScrollRow = static_cast<uint16_t>(row - kAbilityVisibleRows + 1);
            }
        } else {
            const int total = static_cast<int>(m_franchiseListCount) + (m_showFavoritesTile ? 1 : 0);
            if (total <= 0) break;
            int cur = static_cast<int>(m_franchiseCursor) + dx + dy * kFranchiseCols;
            if (cur < 0) cur = 0;
            if (cur >= total) cur = total - 1;
            m_franchiseCursor = static_cast<uint16_t>(cur);
            const int row = cur / kFranchiseCols;
            if (row < m_franchiseScrollRow) m_franchiseScrollRow = static_cast<uint16_t>(row);
            if (row >= m_franchiseScrollRow + kFranchiseVisibleRows) {
                m_franchiseScrollRow = static_cast<uint16_t>(row - kFranchiseVisibleRows + 1);
            }
        }
        break;
    }
    case Screen::Roster: {
        if (m_rosterCount == 0) break;
        uint16_t row = 0, col = 0;
        GetRosterVisualPos(m_rosterCursor, &row, &col);
        const uint16_t totalRows = GetRosterTotalRows();

        if (dy != 0) {
            int newRow = static_cast<int>(row) + dy;
            if (newRow < 0) newRow = 0;
            if (newRow >= static_cast<int>(totalRows)) newRow = static_cast<int>(totalRows) - 1;
            const uint16_t rowCnt = GetRosterRowItemCount(static_cast<uint16_t>(newRow));
            const uint16_t newCol = (col < rowCnt) ? col : static_cast<uint16_t>(rowCnt - 1);
            m_rosterCursor = GetRosterSlotIndex(static_cast<uint16_t>(newRow), newCol);
        } else if (dx != 0) {
            int next = static_cast<int>(m_rosterCursor) + dx;
            if (next < 0) next = 0;
            if (next >= static_cast<int>(m_rosterCount)) next = static_cast<int>(m_rosterCount) - 1;
            m_rosterCursor = static_cast<uint16_t>(next);
        }
        ClampRosterScroll();
        break;
    }
    case Screen::PlusPicker: {
        if (m_plusGroupIndex >= kCatalogVehicleGroupCount) break;
        const uint8_t cnt = kCatalogVehicleGroups[m_plusGroupIndex].buildCount;
        if (cnt > 0 && dx != 0) {
            m_plusBuildCursor = static_cast<uint8_t>((m_plusBuildCursor + cnt + (dx > 0 ? 1 : -1)) % cnt);
        }
        break;
    }
    case Screen::Settings: {
        if (dy != 0) {
            MoveSettingsCursor(dy);
        } else if (dx != 0) {
            AdjustSettingsRow(dx, false);
        }
        break;
    }
    }
}

void OverlayUI::HandleButtonPress(uint32_t pressed) {
    const Ps4SettingsData& cfg = GetPs4Settings().Data();
    const uint32_t confirmBtn = cfg.swapConfirmBack ? kPadCircle : kPadCross;
    const uint32_t backBtn = cfg.swapConfirmBack ? kPadCross : kPadCircle;

    switch (m_screen) {
    case Screen::ToyPad: {
        if (pressed & backBtn) {
            if (m_movingActive) {
                GetToypad().CancelRemoveFigure(m_moveSrcSlot);
                m_movingActive = false;
                SetStatus(ToastTone::Neutral, "Move cancelled");
            } else {
                m_open = false;
            }
            return;
        }
        if (pressed & confirmBtn) {
            if (m_movingActive) {
                SlotSnapshot snap[kMaxSlots];
                GetToypad().GetSlotSnapshot(snap);
                const bool isSwap = (m_selectedSlot != m_moveSrcSlot && snap[m_selectedSlot].occupied);
                const Ps4CatalogEntry* srcE = FindCatalogEntryById(snap[m_moveSrcSlot].figureId);
                const Ps4CatalogEntry* dstE = isSwap ? FindCatalogEntryById(snap[m_selectedSlot].figureId) : nullptr;

                PendingOp op{};
                op.type = OpType::Move;
                op.pad = kSlotPad[m_selectedSlot];
                op.slot = m_selectedSlot;
                op.srcPad = m_moveSrcPad;
                op.srcSlot = m_moveSrcSlot;
                QueueOp(op);
                m_movingActive = false;
                if (isSwap) {
                    SetStatus(ToastTone::Move, "Swapped %s <-> %s",
                              srcE ? srcE->name : "Figure",
                              dstE ? dstE->name : "Figure");
                } else {
                    SetStatus(ToastTone::Move, "Moved figure to %s", kSlotLabel[m_selectedSlot]);
                }
                if (cfg.fastLoading) {
                    m_open = false;
                }
            } else {
                m_padActionCursor = 0;
                m_screen = Screen::PadAction;
            }
            return;
        }
        if (pressed & kPadL2) {
            if (m_movingActive) {
                GetToypad().CancelRemoveFigure(m_moveSrcSlot);
                m_movingActive = false;
            }
            QuickSwapFavoriteOnSlot(m_selectedSlot, false);
            return;
        }
        if (pressed & kPadSquare) {
            SlotSnapshot slots[kMaxSlots];
            GetToypad().GetSlotSnapshot(slots);
            if (!m_movingActive) {
                if (slots[m_selectedSlot].occupied) {
                    m_movingActive = true;
                    m_moveSrcSlot = m_selectedSlot;
                    m_moveSrcPad = kSlotPad[m_selectedSlot];
                    GetToypad().TempRemoveFigure(m_moveSrcSlot);
                    SetStatus(ToastTone::Move, "Moving from %s - pick destination & confirm", kSlotLabel[m_moveSrcSlot]);
                } else {
                    SetStatus(ToastTone::Neutral, "%s is empty", kSlotLabel[m_selectedSlot]);
                }
            } else {
                GetToypad().CancelRemoveFigure(m_moveSrcSlot);
                m_movingActive = false;
                SetStatus(ToastTone::Neutral, "Move cancelled");
            }
            return;
        }
        if (pressed & kPadL1) {
            if (m_movingActive) {
                GetToypad().CancelRemoveFigure(m_moveSrcSlot);
                m_movingActive = false;
            }
            PendingOp op{};
            op.type = OpType::Remove;
            op.pad = kSlotPad[m_selectedSlot];
            op.slot = m_selectedSlot;
            QueueOp(op);
            SetStatus(ToastTone::Removed, "Cleared %s", kSlotLabel[m_selectedSlot]);
            return;
        }
        if (pressed & kPadR1) {
            if (m_movingActive) {
                GetToypad().CancelRemoveFigure(m_moveSrcSlot);
                m_movingActive = false;
            }
            OpenBrowseScreen();
            return;
        }
        if (pressed & kPadTriangle) {
            if (m_movingActive) {
                GetToypad().CancelRemoveFigure(m_moveSrcSlot);
                m_movingActive = false;
            }
            m_settingsCursor = 1;
            m_settingsScrollRow = 0;
            m_screen = Screen::Settings;
            return;
        }
        break;
    }
    case Screen::PadAction: {
        if (pressed & backBtn) {
            m_screen = Screen::ToyPad;
            return;
        }
        if (pressed & confirmBtn) {
            if (m_padActionCursor == 0) {
                OpenBrowseScreen();
            } else if (m_padActionCursor == 1) {
                SlotSnapshot slots[kMaxSlots];
                GetToypad().GetSlotSnapshot(slots);
                m_screen = Screen::ToyPad;
                if (slots[m_selectedSlot].occupied) {
                    m_movingActive = true;
                    m_moveSrcSlot = m_selectedSlot;
                    m_moveSrcPad = kSlotPad[m_selectedSlot];
                    GetToypad().TempRemoveFigure(m_moveSrcSlot);
                    SetStatus(ToastTone::Move, "Moving from %s - pick destination & confirm", kSlotLabel[m_moveSrcSlot]);
                } else {
                    SetStatus(ToastTone::Neutral, "%s is empty", kSlotLabel[m_selectedSlot]);
                }
            } else {
                PendingOp op{};
                op.type = OpType::Remove;
                op.pad = kSlotPad[m_selectedSlot];
                op.slot = m_selectedSlot;
                QueueOp(op);
                SetStatus(ToastTone::Removed, "Cleared %s", kSlotLabel[m_selectedSlot]);
                m_screen = Screen::ToyPad;
            }
            return;
        }
        break;
    }
    case Screen::Franchises: {
        if (pressed & backBtn) {
            m_screen = Screen::ToyPad;
            return;
        }
        if (pressed & kPadL1) {
            CycleSortMode(-1);
            return;
        }
        if (pressed & kPadR1) {
            CycleSortMode(1);
            return;
        }
        if (m_sortMode == SortMode::Abilities) {
            if (pressed & kPadTriangle) {
                m_abilitySectionFilter = static_cast<uint8_t>((m_abilitySectionFilter + 1) % 6);
                RebuildAbilityFilter();
                SetStatus(ToastTone::Neutral, "Filter: %s (%u abilities)",
                          AbilitySectionLabel(m_abilitySectionFilter),
                          static_cast<unsigned>(m_abilityListCount));
                return;
            }
            if (pressed & confirmBtn) {
                if (m_abilityCursor < m_abilityListCount) {
                    OpenAbilityRoster(m_abilityList[m_abilityCursor]);
                }
                return;
            }
        } else {
            if (pressed & confirmBtn) {
                if (m_showFavoritesTile && m_franchiseCursor == 0) {
                    OpenFavoritesRoster();
                } else {
                    const uint16_t idx = m_showFavoritesTile
                                             ? static_cast<uint16_t>(m_franchiseCursor - 1)
                                             : m_franchiseCursor;
                    if (idx < m_franchiseListCount) {
                        OpenFranchiseRoster(m_franchiseList[idx]);
                    }
                }
                return;
            }
        }
        break;
    }
    case Screen::Roster: {
        // Allow cycling sort modes directly when in top-level sort rosters (Starter / Favorites / AllChars)
        if (m_rosterSource == RosterSource::Starter ||
            m_rosterSource == RosterSource::Favorites ||
            m_rosterSource == RosterSource::AllChars) {
            if (pressed & kPadL1) {
                CycleSortMode(-1);
                return;
            }
            if (pressed & kPadR1) {
                CycleSortMode(1);
                return;
            }
        }
        if (pressed & backBtn) {
            if (m_rosterSource == RosterSource::Franchise || m_rosterSource == RosterSource::Ability) {
                RebuildFranchiseList();
                m_screen = Screen::Franchises;
            } else {
                m_screen = Screen::ToyPad;
            }
            return;
        }
        if (pressed & kPadTriangle) {
            if (m_rosterCursor < m_rosterCount) {
                const RosterSlot& s = m_rosterSlots[m_rosterCursor];
                if (s.kind != RosterSlotKind::Plus && s.entryIndex < kCatalogEntryCount) {
                    const Ps4CatalogEntry& e = kCatalogEntries[s.entryIndex];
                    const bool added = GetPs4Settings().ToggleFavorite(e.figureId);
                    SetStatus(added ? ToastTone::Added : ToastTone::Removed,
                              added ? "Added to favorites: %s" : "Removed from favorites: %s", e.name);
                    if (m_rosterSource == RosterSource::Favorites) {
                        const uint16_t prev = m_rosterCursor;
                        OpenFavoritesRoster();
                        if (m_rosterCount > 0) {
                            m_rosterCursor = prev < m_rosterCount ? prev : static_cast<uint16_t>(m_rosterCount - 1);
                            ClampRosterScroll();
                        }
                    }
                }
            }
            return;
        }
        if (pressed & confirmBtn) {
            if (m_rosterCursor < m_rosterCount) {
                const RosterSlot& s = m_rosterSlots[m_rosterCursor];
                if (s.kind == RosterSlotKind::Plus) {
                    OpenPlusPicker(s.groupIndex);
                } else {
                    PlaceEntryOnSelectedSlot(s.entryIndex);
                }
            }
            return;
        }
        break;
    }
    case Screen::PlusPicker: {
        if (pressed & backBtn) {
            m_rosterCursor = m_rosterCursorBeforePlus;
            ClampRosterScroll();
            m_screen = Screen::Roster;
            return;
        }
        if (pressed & kPadTriangle) {
            if (m_plusGroupIndex < kCatalogVehicleGroupCount) {
                const Ps4VehicleGroup& vg = kCatalogVehicleGroups[m_plusGroupIndex];
                if (m_plusBuildCursor < vg.buildCount) {
                    const Ps4CatalogEntry& e = kCatalogEntries[vg.firstEntry + m_plusBuildCursor];
                    const bool added = GetPs4Settings().ToggleFavorite(e.figureId);
                    SetStatus(added ? ToastTone::Added : ToastTone::Removed,
                              added ? "Added to favorites: %s" : "Removed from favorites: %s", e.name);
                }
            }
            return;
        }
        if (pressed & confirmBtn) {
            if (m_plusGroupIndex < kCatalogVehicleGroupCount) {
                const Ps4VehicleGroup& vg = kCatalogVehicleGroups[m_plusGroupIndex];
                if (m_plusBuildCursor < vg.buildCount) {
                    PlaceEntryOnSelectedSlot(static_cast<uint16_t>(vg.firstEntry + m_plusBuildCursor));
                }
            }
            return;
        }
        break;
    }
    case Screen::Settings: {
        if (pressed & backBtn) {
            m_screen = Screen::ToyPad;
            return;
        }
        if (pressed & confirmBtn) {
            AdjustSettingsRow(1, true);
            return;
        }
        break;
    }
    }
}

bool OverlayUI::ProcessPadInput(uint32_t buttons, uint8_t lx, uint8_t ly) {
    if (!m_initialized) {
        return false;
    }

    // Load saved settings (including custom ToggleCombo) once during normal game execution.
    GetPs4Settings().LoadOnce();

    scePthreadMutexLock(&m_mutex);

    const uint8_t comboIdx = GetPs4Settings().Data().toggleCombo;
    const bool toggleChord = CheckToggleCombo(buttons, comboIdx);
    if (toggleChord && !m_prevToggleChord) {
        m_open = !m_open;
        if (m_open) {
            m_movingActive = false;
            m_abilitiesPeekHeld = false;
            if (m_screen == Screen::PadAction) {
                m_screen = Screen::ToyPad;
            }
            m_prevButtons = buttons;
            m_prevDirMask = 0;
        }
        m_prevToggleChord = true;
        const bool nowOpen = m_open;
        scePthreadMutexUnlock(&m_mutex);
        return nowOpen;
    }
    m_prevToggleChord = toggleChord;

    if (!m_open) {
        m_abilitiesPeekHeld = false;
        const uint32_t pressedInGame = buttons & ~m_prevButtons;
        m_prevButtons = buttons;
        if (pressedInGame != 0) {
            HandleInGameQuickSwap(buttons, pressedInGame);
        }
        scePthreadMutexUnlock(&m_mutex);
        return false;
    }

    // Hold R2 to peek abilities on ToyPad / Roster / PlusPicker
    m_abilitiesPeekHeld = ((buttons & kPadR2) != 0);

    uint32_t dirMask = buttons & (kPadUp | kPadDown | kPadLeft | kPadRight);
    if (lx < 0x48) dirMask |= kPadLeft;
    else if (lx > 0xB8) dirMask |= kPadRight;
    if (ly < 0x48) dirMask |= kPadUp;
    else if (ly > 0xB8) dirMask |= kPadDown;

    const uint64_t nowUs = sceKernelGetProcessTime();
    uint32_t fireDir = 0;
    if (dirMask != 0) {
        if (dirMask != m_prevDirMask) {
            fireDir = dirMask;
            m_dirRepeatNextUs = nowUs + 300000u;
        } else if (nowUs >= m_dirRepeatNextUs) {
            fireDir = dirMask;
            m_dirRepeatNextUs = nowUs + 95000u;
        }
    }
    m_prevDirMask = dirMask;

    if (fireDir != 0) {
        int dx = 0, dy = 0;
        if (fireDir & kPadLeft) dx = -1;
        else if (fireDir & kPadRight) dx = 1;
        if (fireDir & kPadUp) dy = -1;
        else if (fireDir & kPadDown) dy = 1;
        HandleDirection(dx, dy);
    }

    const uint32_t pressed = buttons & ~m_prevButtons;
    m_prevButtons = buttons;
    if (pressed != 0) {
        HandleButtonPress(pressed);
    }

    const bool stillOpen = m_open;
    scePthreadMutexUnlock(&m_mutex);
    return stillOpen;
}

// ---------------------------------------------------------------------------
// LED state & demo
// ---------------------------------------------------------------------------
void OverlayUI::UpdateLedAnimations(uint64_t nowUs) {
    LedPadState snap[3];
    uint8_t serial = 0;
    GetToypad().GetLedSnapshot(snap, &serial);
    if (serial == m_lastLedSerial) {
        return;
    }
    m_lastLedSerial = serial;
    for (int i = 0; i < 3; ++i) {
        LedAnimRegion& anim = m_ledAnim[i];
        const bool same = anim.valid &&
            anim.wire.mode == snap[i].mode &&
            anim.wire.r == snap[i].r && anim.wire.g == snap[i].g && anim.wire.b == snap[i].b &&
            anim.wire.fromR == snap[i].fromR && anim.wire.fromG == snap[i].fromG && anim.wire.fromB == snap[i].fromB &&
            anim.wire.onTicks == snap[i].onTicks && anim.wire.offTicks == snap[i].offTicks &&
            anim.wire.count == snap[i].count && anim.wire.speedTicks == snap[i].speedTicks;
        if (!same) {
            anim.wire = snap[i];
            anim.valid = true;
            anim.startUs = nowUs;
        }
    }
}

uint32_t OverlayUI::ComputeRegionLedColor(int regionIdx, uint64_t nowUs, bool* outLit) const {
    if (!GetPs4Settings().Data().ledMirror) {
        if (outLit) *outLit = false;
        return Rgb(38, 52, 82);
    }

    // Active 6-second LED Demo mode triggered from Settings
    if (m_ledDemoEndUs > nowUs) {
        static constexpr uint32_t kDemoPalette[6] = {
            Rgb(255, 45, 70), Rgb(255, 195, 30), Rgb(40, 235, 115),
            Rgb(40, 195, 255), Rgb(140, 85, 255), Rgb(255, 70, 210),
        };
        const uint64_t step = (nowUs / 500000ull) + static_cast<uint64_t>(regionIdx * 2);
        const uint32_t c0 = kDemoPalette[step % 6];
        const uint32_t c1 = kDemoPalette[(step + 1) % 6];
        const uint32_t t = static_cast<uint32_t>(((nowUs % 500000ull) * 255ull) / 500000ull);
        if (outLit) *outLit = true;
        return BlendColor(c0, c1, t);
    }

    const LedAnimRegion& anim = m_ledAnim[regionIdx];
    if (!anim.valid || anim.wire.mode == 0) {
        if (outLit) *outLit = false;
        return Rgb(38, 52, 82);
    }

    constexpr uint64_t kUsPerTick = 40000u;
    const uint64_t elapsed = nowUs >= anim.startUs ? (nowUs - anim.startUs) : 0;

    if (anim.wire.mode == 1) {
        if (outLit) *outLit = (anim.wire.r | anim.wire.g | anim.wire.b) != 0;
        return CalibrateLedRgb(anim.wire.r, anim.wire.g, anim.wire.b);
    }

    if (anim.wire.mode == 2) {
        const uint64_t onUs = static_cast<uint64_t>(anim.wire.onTicks ? anim.wire.onTicks : 1) * kUsPerTick;
        const uint64_t offUs = static_cast<uint64_t>(anim.wire.offTicks ? anim.wire.offTicks : 1) * kUsPerTick;
        const uint64_t period = onUs + offUs;
        if (anim.wire.count > 0 && elapsed >= period * anim.wire.count) {
            if (outLit) *outLit = false;
            return Rgb(38, 52, 82);
        }
        const bool isOn = (elapsed % period) < onUs;
        if (outLit) *outLit = isOn;
        return isOn ? CalibrateLedRgb(anim.wire.r, anim.wire.g, anim.wire.b) : Rgb(38, 52, 82);
    }

    const uint64_t stepUs = static_cast<uint64_t>(anim.wire.speedTicks ? anim.wire.speedTicks : 1) * kUsPerTick;
    uint64_t stepIdx = elapsed / stepUs;
    uint32_t t255 = static_cast<uint32_t>(((elapsed % stepUs) * 255u) / stepUs);
    if (anim.wire.count > 0 && stepIdx >= anim.wire.count) {
        stepIdx = static_cast<uint64_t>(anim.wire.count - 1);
        t255 = 255u;
    }
    const bool forward = (stepIdx & 1u) == 0;
    const uint32_t c0 = forward ? CalibrateLedRgb(anim.wire.fromR, anim.wire.fromG, anim.wire.fromB)
                                : CalibrateLedRgb(anim.wire.r, anim.wire.g, anim.wire.b);
    const uint32_t c1 = forward ? CalibrateLedRgb(anim.wire.r, anim.wire.g, anim.wire.b)
                                : CalibrateLedRgb(anim.wire.fromR, anim.wire.fromG, anim.wire.fromB);
    if (outLit) *outLit = true;
    return BlendColor(c0, c1, t255);
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------
void OverlayUI::RenderBackground(uint32_t* fb) {
    const uint8_t wpIdx = GetPs4Settings().Data().wallpaperIndex;
    if (wpIdx < kAssetWallpaperCount) {
        AssetImageView wp{};
        if (GetPs4Assets().GetImage(static_cast<uint16_t>(kAssetWallpaper0 + wpIdx), &wp)) {
            BlitImageOpaque(fb, kOverlayWidth, kOverlayHeight, wp);
            return;
        }
    }

    for (int32_t y = 0; y < kOverlayHeight; ++y) {
        const uint8_t r = static_cast<uint8_t>(10 + (y * 8) / kOverlayHeight);
        const uint8_t g = static_cast<uint8_t>(14 + (y * 14) / kOverlayHeight);
        const uint8_t b = static_cast<uint8_t>(30 + (y * 28) / kOverlayHeight);
        const uint32_t col = Rgb(r, g, b);
        uint32_t* row = fb + y * kOverlayWidth;
        for (int32_t x = 0; x < kOverlayWidth; ++x) {
            row[x] = col;
        }
    }
}

void OverlayUI::RenderHeader(uint32_t* fb) {
    Ps4Assets& assets = GetPs4Assets();

    // Persistent top-left wordmark
    AssetImageView wordmark{};
    if (assets.GetImage(kAssetWordmark, &wordmark)) {
        BlitImage(fb, kOverlayWidth, kOverlayHeight, wordmark, 26, 12);
    } else {
        UiDrawText(fb, kFontLarge, 30, 26, "LEGO TOYPAD", Rgb(242, 248, 255));
    }

    // Persistent top-right "by harrysof" mark
    AssetImageView credit{};
    if (assets.GetImage(kAssetByHarrysof, &credit)) {
        BlitImage(fb, kOverlayWidth, kOverlayHeight, credit,
                  kOverlayWidth - 28 - credit.width, 42);
    } else {
        UiDrawTextRight(fb, kFontSmall, kOverlayWidth - 28, 46, "PS4 Edition", Rgb(170, 190, 220));
    }

    auto drawSortPill = [&](uint16_t badgeAssetId, const char* fallbackText, uint32_t accentCol) {
        AssetImageView art{};
        if (badgeAssetId != kCatalogAssetNone && assets.GetImage(badgeAssetId, &art)) {
            const int32_t pillW = art.width + 44;
            const int32_t pillH = 60;
            const int32_t pillX = (kOverlayWidth - pillW) / 2;
            const int32_t pillY = 22;
            DrawShapeHalo(fb, pillX, pillY, pillW, pillH, 30.0f, false, accentCol, 14.0f, 80);
            FillShapeAA(fb, pillX, pillY, pillW, pillH, 30.0f, false, Rgb(14, 18, 28), 205);
            DrawShapeStroke(fb, pillX, pillY, pillW, pillH, 30.0f, false, accentCol, 2.0f, 215);
            BlitImage(fb, kOverlayWidth, kOverlayHeight, art,
                      pillX + (pillW - art.width) / 2,
                      pillY + (pillH - art.height) / 2);
        } else {
            const int32_t pillW = UiMeasureText(kFontMedium, fallbackText) + 54;
            const int32_t pillH = 50;
            const int32_t pillX = (kOverlayWidth - pillW) / 2;
            const int32_t pillY = 26;
            DrawShapeHalo(fb, pillX, pillY, pillW, pillH, 25.0f, false, accentCol, 14.0f, 80);
            FillShapeAA(fb, pillX, pillY, pillW, pillH, 25.0f, false, Rgb(14, 18, 28), 205);
            DrawShapeStroke(fb, pillX, pillY, pillW, pillH, 25.0f, false, accentCol, 2.0f, 215);
            UiDrawTextCentered(fb, kFontMedium, pillX, pillW, pillY + 13, fallbackText, Rgb(245, 248, 255));
        }
    };

    if (m_screen == Screen::Franchises) {
        switch (m_sortMode) {
        case SortMode::Year1:
            drawSortPill(kAssetSortYear1, "YEAR 1", Rgb(80, 195, 255));
            break;
        case SortMode::Year2:
            drawSortPill(kAssetSortYear2, "YEAR 2", Rgb(255, 190, 75));
            break;
        case SortMode::Abilities:
            drawSortPill(kAssetSortAbilities, "ABILITIES", kAbilityViolet);
            {
                char flt[48];
                snprintf(flt, sizeof(flt), "Filter: %s", AbilitySectionLabel(m_abilitySectionFilter));
                UiDrawTextCentered(fb, kFontSmall, 440, 400, 92, flt, Rgb(208, 184, 255));
            }
            break;
        default:
            drawSortPill(kAssetSortDefault, "DEFAULT", Rgb(235, 242, 255));
            break;
        }
    } else if (m_screen == Screen::Roster || m_screen == Screen::PlusPicker) {
        if (m_rosterSource == RosterSource::Starter && m_screen == Screen::Roster) {
            drawSortPill(kAssetSortStarter, "STARTER", Rgb(80, 180, 255));
        } else if (m_rosterSource == RosterSource::Favorites && m_screen == Screen::Roster) {
            AssetImageView favIcon{};
            if (assets.GetImage(kAssetCustomBinIcon, &favIcon)) {
                BlitImage(fb, kOverlayWidth, kOverlayHeight, favIcon,
                          (kOverlayWidth - favIcon.width) / 2, 18);
            } else {
                drawSortPill(kCatalogAssetNone, "FAVORITES", kGoldStarColor);
            }
        } else if (m_rosterSource == RosterSource::AllChars && m_screen == Screen::Roster) {
            drawSortPill(kCatalogAssetNone, "ALL CHARACTERS", Rgb(96, 200, 255));
        } else if (m_rosterSource == RosterSource::Ability && m_activeAbility < kCatalogAbilityCount) {
            const Ps4Ability& ab = kCatalogAbilities[m_activeAbility];
            AssetImageView icon{};
            if (ab.iconAssetId != kCatalogAssetNone && assets.GetImage(ab.iconAssetId, &icon)) {
                BlitImageScaled(fb, kOverlayWidth, kOverlayHeight, icon,
                                (kOverlayWidth - 58) / 2, 14, 58, 58);
            }
            UiDrawTextCentered(fb, kFontMedium, 340, 600, 78, ab.name, Rgb(225, 208, 255));
        } else if (m_activeFranchise < kCatalogFranchiseCount) {
            const Ps4Franchise& fr = kCatalogFranchises[m_activeFranchise];
            AssetImageView logo{};
            if (fr.logoAssetId != kCatalogAssetNone && assets.GetImage(fr.logoAssetId, &logo)) {
                const int32_t maxH = 74;
                const int32_t maxW = 340;
                int32_t dw = logo.width;
                int32_t dh = logo.height;
                if (dh > maxH) {
                    dw = (dw * maxH) / dh;
                    dh = maxH;
                }
                if (dw > maxW) {
                    dh = (dh * maxW) / dw;
                    dw = maxW;
                }
                BlitImageScaled(fb, kOverlayWidth, kOverlayHeight, logo,
                                (kOverlayWidth - dw) / 2, 20 + (maxH - dh) / 2, dw, dh);
            } else {
                UiDrawTextCentered(fb, kFontLarge, 340, 600, 38, fr.name, Rgb(245, 248, 255));
            }
        }
    } else if (m_screen == Screen::Settings) {
        drawSortPill(kCatalogAssetNone, "SETTINGS", kGoldStarColor);
    }
}

void OverlayUI::RenderStatusToast(uint32_t* fb, uint64_t nowUs) {
    if (m_statusText[0] == '\0' || m_statusStartUs == 0) {
        return;
    }
    constexpr uint64_t kHoldUs = 2000000ull;
    constexpr uint64_t kFadeUs = 450000ull;
    const uint64_t elapsed = nowUs >= m_statusStartUs ? (nowUs - m_statusStartUs) : 0;
    if (elapsed >= kHoldUs + kFadeUs && !m_movingActive) {
        return;
    }

    float alphaF = 1.0f;
    if (!m_movingActive && elapsed > kHoldUs) {
        alphaF = 1.0f - static_cast<float>(elapsed - kHoldUs) / static_cast<float>(kFadeUs);
        if (alphaF <= 0.01f) return;
    }

    const int32_t textW = UiMeasureText(kFontMedium, m_statusText);
    int32_t boxW = textW + 48;
    if (boxW > 760) boxW = 760;
    if (boxW < 220) boxW = 220;
    const int32_t boxH = 44;
    const int32_t boxX = (kOverlayWidth - boxW) / 2;
    const int32_t boxY = 614;

    uint32_t borderCol = Rgb(96, 200, 255);
    if (m_movingActive || m_statusTone == ToastTone::Move) borderCol = Rgb(235, 195, 65);
    else if (m_statusTone == ToastTone::Removed) borderCol = Rgb(235, 72, 72);
    else if (m_statusTone == ToastTone::Added) borderCol = Rgb(92, 224, 132);

    DrawShapeHalo(fb, boxX, boxY, boxW, boxH, 22.0f, false, borderCol, 12.0f,
                  static_cast<uint8_t>(95.0f * alphaF));
    FillShapeAA(fb, boxX, boxY, boxW, boxH, 22.0f, false, Rgb(14, 20, 30),
                static_cast<uint8_t>(224.0f * alphaF));
    DrawShapeStroke(fb, boxX, boxY, boxW, boxH, 22.0f, false, borderCol, 1.8f,
                    static_cast<uint8_t>(195.0f * alphaF));

    const uint32_t textCol = (static_cast<uint32_t>(static_cast<uint8_t>(255.0f * alphaF)) << 24) | 0x00FFFFFFu;
    UiDrawTextCentered(fb, kFontMedium, boxX + 12, boxW - 24, boxY + 10, m_statusText, textCol);
}

void OverlayUI::RenderFooter(uint32_t* fb, uint64_t nowUs) {
    RenderStatusToast(fb, nowUs);

    FillShapeAA(fb, 20, 666, kOverlayWidth - 40, 42, 14.0f, false, Rgb(10, 14, 24), 175);

    const bool swapped = GetPs4Settings().Data().swapConfirmBack;
    const uint16_t icConfirm = swapped ? kAssetDs4Circle : kAssetDs4Cross;
    const uint16_t icBack    = swapped ? kAssetDs4Cross  : kAssetDs4Circle;
    const char* fkConfirm    = swapped ? "O" : "X";
    const char* fkBack       = swapped ? "X" : "O";

    const int32_t cy = 687;
    int32_t x = 38;

    if (m_screen == Screen::ToyPad) {
        x = DrawDs4Hint(fb, x, cy, icConfirm, fkConfirm, m_movingActive ? "Place / Swap" : "Actions", Rgb(88, 180, 255));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4Square, "SQ", m_movingActive ? "Cancel" : "Move", Rgb(235, 130, 215));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4L2, "L2", "Fav Swap", kGoldStarColor);
        x = DrawDs4Hint(fb, x, cy, kAssetDs4L1, "L1", "Clear", Rgb(255, 120, 120));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4R1, "R1", "Load", Rgb(255, 195, 85));
        x = DrawDs4Hint(fb, x, cy, icBack, fkBack, m_movingActive ? "Cancel" : "Close", Rgb(255, 110, 110));

        // Bottom-right Windows-style Triangle + Settings_text + optional R2 Abilities peek hint
        Ps4Assets& assets = GetPs4Assets();
        int32_t rx = kOverlayWidth - 36;
        AssetImageView stText{};
        AssetImageView triIcon{};
        if (assets.GetImage(kAssetSettingsText, &stText) && assets.GetImage(kAssetDs4Triangle, &triIcon)) {
            rx -= stText.width;
            BlitImage(fb, kOverlayWidth, kOverlayHeight, stText, rx, cy - stText.height / 2);
            rx -= (triIcon.width + 6);
            BlitImage(fb, kOverlayWidth, kOverlayHeight, triIcon, rx, cy - triIcon.height / 2);
            rx -= 18;
        } else {
            rx -= 115;
            DrawDs4Hint(fb, rx, cy, kAssetDs4Triangle, "TRI", "Settings", Rgb(95, 225, 175));
            rx -= 12;
        }

        const int32_t peekIdx = ResolveAbilitiesPeekEntryIndex();
        if (peekIdx >= 0 && kCatalogEntries[peekIdx].abilityCount > 0) {
            const int32_t abW = UiMeasureText(kFontSmall, "Abilities") + 42;
            DrawDs4Hint(fb, rx - abW, cy, kAssetDs4R2, "R2", "Abilities", kAbilityViolet);
        }
    } else if (m_screen == Screen::PadAction) {
        x = DrawDs4Hint(fb, x, cy, icConfirm, fkConfirm, "Confirm", Rgb(88, 180, 255));
        x = DrawDs4Hint(fb, x, cy, icBack, fkBack, "Back", Rgb(255, 110, 110));
    } else if (m_screen == Screen::Franchises) {
        x = DrawDs4Hint(fb, x, cy, icConfirm, fkConfirm,
                        m_sortMode == SortMode::Abilities ? "Filter Roster" : "Open World", Rgb(88, 180, 255));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4L1, "L1", "Prev Sort", Rgb(255, 195, 85));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4R1, "R1", "Next Sort", Rgb(255, 195, 85));
        if (m_sortMode == SortMode::Abilities) {
            x = DrawDs4Hint(fb, x, cy, kAssetDs4Triangle, "TRI", "Filter Category", kAbilityViolet);
        }
        x = DrawDs4Hint(fb, x, cy, icBack, fkBack, "Pad", Rgb(255, 110, 110));
    } else if (m_screen == Screen::Roster || m_screen == Screen::PlusPicker) {
        x = DrawDs4Hint(fb, x, cy, icConfirm, fkConfirm, "Select", Rgb(88, 180, 255));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4Triangle, "TRI", "Favorite", kGoldStarColor);
        x = DrawDs4Hint(fb, x, cy, kAssetDs4R2, "R2", "Abilities (Hold)", kAbilityViolet);
        if (m_screen == Screen::Roster &&
            (m_rosterSource == RosterSource::Starter ||
             m_rosterSource == RosterSource::Favorites ||
             m_rosterSource == RosterSource::AllChars)) {
            x = DrawDs4Hint(fb, x, cy, kAssetDs4L1, "L1", "Sort", Rgb(255, 195, 85));
            x = DrawDs4Hint(fb, x, cy, kAssetDs4R1, "R1", "Sort", Rgb(255, 195, 85));
        }
        x = DrawDs4Hint(fb, x, cy, icBack, fkBack, "Back", Rgb(255, 110, 110));
    } else if (m_screen == Screen::Settings) {
        x = DrawDs4Hint(fb, x, cy, icConfirm, fkConfirm, "Toggle / Apply", Rgb(88, 180, 255));
        x = DrawDs4Hint(fb, x, cy, icBack, fkBack, "Back to Pad", Rgb(255, 110, 110));
        UiDrawTextRight(fb, kFontSmall, kOverlayWidth - 40, cy - 9, "Saved automatically to settings.ini",
                        Rgb(175, 195, 225));
    }
}

void OverlayUI::RenderActionButtons(uint32_t* fb) {
    Ps4Assets& assets = GetPs4Assets();
    constexpr uint16_t kBtnAssets[3] = {kAssetBtnLoad, kAssetBtnMove, kAssetBtnClear};
    constexpr const char* kBtnLabels[3] = {"Load", "Move", "Clear"};
    constexpr uint32_t kBtnColors[3] = {Rgb(72, 185, 255), Rgb(255, 190, 72), Rgb(255, 92, 92)};

    for (uint8_t i = 0; i < 3; ++i) {
        int32_t bx = 0, by = 0, size = 0;
        GetActionButtonRect(m_selectedSlot, i, &bx, &by, &size);
        const bool focused = (i == m_padActionCursor);
        const int32_t grow = focused ? 6 : 0;
        const int32_t drawX = bx - grow / 2;
        const int32_t drawY = by - grow / 2;
        const int32_t drawS = size + grow;

        if (focused) {
            DrawShapeHalo(fb, drawX, drawY, drawS, drawS, 0.0f, true, Rgb(230, 240, 255), 10.0f, 150);
        }

        AssetImageView btnImg{};
        if (assets.GetImage(kBtnAssets[i], &btnImg)) {
            BlitImageScaled(fb, kOverlayWidth, kOverlayHeight, btnImg, drawX, drawY, drawS, drawS);
        } else {
            FillShapeAA(fb, drawX, drawY, drawS, drawS, 0.0f, true, kBtnColors[i], 235);
            DrawShapeStroke(fb, drawX, drawY, drawS, drawS, 0.0f, true, Rgb(245, 248, 255), focused ? 2.5f : 1.5f, 230);
            UiDrawTextCentered(fb, kFontSmall, drawX, drawS, drawY + drawS / 2 - 9, kBtnLabels[i], Rgb(12, 16, 26));
        }
    }
}

void OverlayUI::RenderToyPadScreen(uint32_t* fb, uint64_t nowUs) {
    UpdateLedAnimations(nowUs);

    SlotSnapshot slots[kMaxSlots];
    GetToypad().GetSlotSnapshot(slots);

    bool litRegion[3] = {false, false, false};
    uint32_t colRegion[3] = {
        ComputeRegionLedColor(0, nowUs, &litRegion[0]),
        ComputeRegionLedColor(1, nowUs, &litRegion[1]),
        ComputeRegionLedColor(2, nowUs, &litRegion[2]),
    };

    const float breath = FocusBreathFactor(nowUs);
    const uint8_t skinIdx = GetPs4Settings().Data().padSkinIndex;
    const uint16_t skinBase = static_cast<uint16_t>(
        kAssetPadDefaultBase + (skinIdx % kAssetPadSkinCount) * 7u);
    Ps4Assets& assets = GetPs4Assets();

    // Pass 1: Soft Toy Pad LED halos behind lit regions.
    for (uint8_t i = 0; i < kMaxSlots; ++i) {
        const int regIdx = (kSlotPad[i] == 1) ? 0 : (kSlotPad[i] == 2 ? 1 : 2);
        if (litRegion[regIdx]) {
            const PadCellRect& c = kPadCells[i];
            DrawShapeHalo(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle, colRegion[regIdx], 22.0f, 155);
        }
    }

    // Pass 2: Pad surfaces + selection/move halos + LED tint.
    for (uint8_t i = 0; i < kMaxSlots; ++i) {
        const PadCellRect& c = kPadCells[i];
        const bool selected = (i == m_selectedSlot);
        const bool moveSrc = (m_movingActive && i == m_moveSrcSlot);
        const SlotSnapshot& st = slots[i];
        const Ps4CatalogEntry* entry = st.occupied ? FindCatalogEntryById(st.figureId) : nullptr;
        const uint32_t occColor = entry ? (0xFF000000u | entry->colorRgb) : Rgb(96, 180, 118);

        if (selected) {
            DrawShapeHalo(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle, kSelectionGlow,
                          20.0f, static_cast<uint8_t>(175.0f * breath));
        }
        if (moveSrc) {
            DrawShapeHalo(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle, kMoveSourceGlow, 22.0f, 195);
        }

        AssetImageView padImg{};
        if (assets.GetImage(static_cast<uint16_t>(skinBase + i), &padImg)) {
            BlitImage(fb, kOverlayWidth, kOverlayHeight, padImg, c.x, c.y);
        } else {
            FillShapeAA(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle, Rgb(22, 32, 56), 215);
        }

        if (st.occupied) {
            FillShapeAA(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle, occColor, 42);
        }

        const int regIdx = (kSlotPad[i] == 1) ? 0 : (kSlotPad[i] == 2 ? 1 : 2);
        if (litRegion[regIdx]) {
            FillShapeAA(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle, colRegion[regIdx], 72);
        }

        if (selected) {
            DrawShapeStroke(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle, kSelectionGlow, 6.5f, 85);
            DrawShapeStroke(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle, kSelectionGlow, 2.6f, 235);
        } else if (moveSrc) {
            DrawShapeStroke(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle, kMoveSourceGlow, 3.0f, 245);
        } else {
            DrawShapeStroke(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle,
                            st.occupied ? occColor : kPadBorderIdle, 2.2f, st.occupied ? 235 : 185);
        }
    }

    // Pass 3: Occupant circular portraits
    for (uint8_t i = 0; i < kMaxSlots; ++i) {
        const SlotSnapshot& st = slots[i];
        if (!st.occupied) continue;

        const PadCellRect& c = kPadCells[i];
        const Ps4CatalogEntry* entry = FindCatalogEntryById(st.figureId);
        const uint32_t occColor = entry ? (0xFF000000u | entry->colorRgb) : Rgb(96, 180, 118);

        const int32_t shorter = (c.w < c.h) ? c.w : c.h;
        int32_t diam = (shorter * 80) / 100;
        if (diam < 100) diam = 100;
        if (diam > 168) diam = 168;
        const int32_t px = c.x + (c.w - diam) / 2;
        const int32_t py = c.y + (c.h - diam) / 2;

        AssetImageView portrait{};
        if (entry && entry->portraitAssetId != kCatalogAssetNone &&
            assets.GetImage(entry->portraitAssetId, &portrait)) {
            BlitImageScaled(fb, kOverlayWidth, kOverlayHeight, portrait, px, py, diam, diam);
        } else {
            const char ch = (entry && entry->name[0]) ? entry->name[0] : '?';
            DrawPortraitFallback(fb, px, py, diam, ch, occColor, i == m_selectedSlot);
        }
    }

    // Pass 4: Floating 3-button action bar when in PadAction mode
    if (m_screen == Screen::PadAction) {
        RenderActionButtons(fb);
    }

    // Pass 5: Focused occupied pad's figure name outside the pad
    if (m_selectedSlot < kMaxSlots && slots[m_selectedSlot].occupied) {
        const SlotSnapshot& st = slots[m_selectedSlot];
        const Ps4CatalogEntry* entry = FindCatalogEntryById(st.figureId);
        char fallback[32];
        const char* name = entry ? entry->name
                                 : (snprintf(fallback, sizeof(fallback), "Figure #%u", st.figureId), fallback);
        const PadCellRect& c = kPadCells[m_selectedSlot];
        const uint32_t labelCol = 0xD8ECF2FAu;

        if (m_selectedSlot >= 3) {
            const int32_t ly = (m_screen == Screen::PadAction) ? (c.y + c.h + 62) : (c.y + c.h + 14);
            UiDrawTextCentered(fb, kFontMedium, c.x - 40, c.w + 80, ly, name, labelCol);
        } else if (m_selectedSlot == 2) {
            UiDrawTextRight(fb, kFontMedium, c.x - 18, c.y + c.h / 2 - 12, name, labelCol, 240);
        } else {
            UiDrawText(fb, kFontMedium, c.x + c.w + 18, c.y + c.h / 2 - 12, name, labelCol, 260);
        }
    }
}

void OverlayUI::RenderFranchiseScreen(uint32_t* fb, uint64_t nowUs) {
    if (m_sortMode == SortMode::Abilities) {
        RenderAbilityGrid(fb, nowUs);
        return;
    }

    Ps4Assets& assets = GetPs4Assets();
    AssetImageView worldTile{};
    const bool hasWorldTile = assets.GetImage(kAssetWorldTile, &worldTile);
    const float breath = FocusBreathFactor(nowUs);
    const size_t totalTiles = static_cast<size_t>(m_franchiseListCount) + (m_showFavoritesTile ? 1u : 0u);

    for (int32_t r = 0; r < kFranchiseVisibleRows; ++r) {
        const int32_t rowIdx = static_cast<int32_t>(m_franchiseScrollRow) + r;
        for (int32_t c = 0; c < kFranchiseCols; ++c) {
            const size_t tileIdx = static_cast<size_t>(rowIdx * kFranchiseCols + c);
            if (tileIdx >= totalTiles) continue;

            const bool isFavTile = (m_showFavoritesTile && tileIdx == 0);
            const bool focused = (tileIdx == m_franchiseCursor);
            const int32_t x = kFranchiseOriginX + c * (kFranchiseTileW + kFranchiseGapX);
            const int32_t y = kFranchiseOriginY + r * (kFranchiseTileH + kFranchiseGapY);

            if (focused) {
                DrawShapeHalo(fb, x, y, kFranchiseTileW, kFranchiseTileH, 14.0f, false,
                              kSelectionGlow, 16.0f, static_cast<uint8_t>(180.0f * breath));
            }

            if (hasWorldTile) {
                BlitImage(fb, kOverlayWidth, kOverlayHeight, worldTile, x, y);
            } else {
                FillShapeAA(fb, x, y, kFranchiseTileW, kFranchiseTileH, 14.0f, false,
                            focused ? Rgb(36, 52, 90) : Rgb(20, 28, 52), 220);
            }

            if (isFavTile) {
                AssetImageView favIcon{};
                if (assets.GetImage(kAssetCustomBinIcon, &favIcon)) {
                    BlitImage(fb, kOverlayWidth, kOverlayHeight, favIcon,
                              x + (kFranchiseTileW - favIcon.width) / 2,
                              y + (kFranchiseTileH - favIcon.height) / 2 - 8);
                    UiDrawTextCentered(fb, kFontSmall, x, kFranchiseTileW, y + kFranchiseTileH - 26,
                                       "Favorites", kGoldStarColor);
                } else {
                    UiDrawTextCentered(fb, kFontMedium, x, kFranchiseTileW, y + 44, "FAVORITES", kGoldStarColor);
                }
            } else {
                const uint16_t frIdx = m_franchiseList[m_showFavoritesTile ? (tileIdx - 1) : tileIdx];
                const Ps4Franchise& fr = kCatalogFranchises[frIdx];
                AssetImageView logo{};
                if (fr.logoAssetId != kCatalogAssetNone && assets.GetImage(fr.logoAssetId, &logo)) {
                    const int32_t lx = x + (kFranchiseTileW - logo.width) / 2;
                    const int32_t ly = y + (kFranchiseTileH - logo.height) / 2;
                    BlitImage(fb, kOverlayWidth, kOverlayHeight, logo, lx, ly);
                } else {
                    UiDrawTextWrappedCentered(fb, kFontMedium, x + 12, kFranchiseTileW - 24,
                                              y + 38, 2, fr.name, Rgb(238, 244, 255));
                }
            }

            if (focused) {
                DrawShapeStroke(fb, x, y, kFranchiseTileW, kFranchiseTileH, 14.0f, false,
                                kSelectionGlow, 5.5f, 90);
                DrawShapeStroke(fb, x, y, kFranchiseTileW, kFranchiseTileH, 14.0f, false,
                                kSelectionGlow, 2.4f, 240);
            } else {
                DrawShapeStroke(fb, x, y, kFranchiseTileW, kFranchiseTileH, 14.0f, false,
                                Rgb(140, 160, 195), 1.2f, 90);
            }
        }
    }

    const int32_t totalRows = (static_cast<int32_t>(totalTiles) + kFranchiseCols - 1) / kFranchiseCols;
    const int32_t trackBottom = kFranchiseOriginY +
        (kFranchiseVisibleRows - 1) * (kFranchiseTileH + kFranchiseGapY) + kFranchiseTileH;
    DrawScrollBar(fb, kFranchiseOriginY, trackBottom, totalRows, kFranchiseVisibleRows, m_franchiseScrollRow);
}

void OverlayUI::RenderAbilityGrid(uint32_t* fb, uint64_t nowUs) {
    Ps4Assets& assets = GetPs4Assets();
    AssetImageView abTile{};
    const bool hasAbTile = assets.GetImage(kAssetAbilitiesTile, &abTile);
    const float breath = FocusBreathFactor(nowUs);

    for (int32_t r = 0; r < kAbilityVisibleRows; ++r) {
        const int32_t rowIdx = static_cast<int32_t>(m_abilityScrollRow) + r;
        for (int32_t c = 0; c < kAbilityCols; ++c) {
            const uint16_t idx = static_cast<uint16_t>(rowIdx * kAbilityCols + c);
            if (idx >= m_abilityListCount) continue;

            const Ps4Ability& ab = kCatalogAbilities[m_abilityList[idx]];
            const bool focused = (idx == m_abilityCursor);
            const int32_t x = kAbilityOriginX + c * (kAbilityTileW + kAbilityGapX);
            const int32_t y = kAbilityOriginY + r * kAbilityPitchY;

            if (focused) {
                DrawShapeHalo(fb, x, y, kAbilityTileW, kAbilityTileH, 14.0f, false,
                              kSelectionGlow, 16.0f, static_cast<uint8_t>(180.0f * breath));
            }

            if (hasAbTile) {
                BlitImage(fb, kOverlayWidth, kOverlayHeight, abTile, x, y);
            } else {
                FillShapeAA(fb, x, y, kAbilityTileW, kAbilityTileH, 14.0f, false,
                            focused ? Rgb(44, 34, 78) : Rgb(22, 24, 44), 220);
            }

            AssetImageView icon{};
            if (ab.iconAssetId != kCatalogAssetNone && assets.GetImage(ab.iconAssetId, &icon)) {
                BlitImage(fb, kOverlayWidth, kOverlayHeight, icon,
                          x + (kAbilityTileW - icon.width) / 2,
                          y + (kAbilityTileH - icon.height) / 2);
            } else {
                DrawPortraitFallback(fb, x + (kAbilityTileW - 76) / 2, y + 17, 76,
                                     ab.name[0], 0xFF000000u | ab.colorRgb, focused);
            }

            if (focused) {
                DrawShapeStroke(fb, x, y, kAbilityTileW, kAbilityTileH, 14.0f, false, kSelectionGlow, 5.5f, 90);
                DrawShapeStroke(fb, x, y, kAbilityTileW, kAbilityTileH, 14.0f, false, kSelectionGlow, 2.4f, 240);
            } else {
                DrawShapeStroke(fb, x, y, kAbilityTileW, kAbilityTileH, 14.0f, false, kAbilityViolet, 1.2f, 95);
            }

            UiDrawTextWrappedCentered(fb, kFontSmall, x + 8, kAbilityTileW - 16,
                                      y + kAbilityTileH + 6, 2, ab.name,
                                      focused ? Rgb(255, 240, 195) : Rgb(220, 226, 240));
        }
    }

    const int32_t totalRows = (static_cast<int32_t>(m_abilityListCount) + kAbilityCols - 1) / kAbilityCols;
    const int32_t trackBottom = kAbilityOriginY + (kAbilityVisibleRows - 1) * kAbilityPitchY + kAbilityTileH + 34;
    DrawScrollBar(fb, kAbilityOriginY, trackBottom, totalRows, kAbilityVisibleRows, m_abilityScrollRow);
}

void OverlayUI::RenderRosterScreen(uint32_t* fb, uint64_t nowUs) {
    Ps4Assets& assets = GetPs4Assets();

    AssetImageView panel{};
    if (assets.GetImage(kAssetCharactersTile, &panel)) {
        BlitImageScaled(fb, kOverlayWidth, kOverlayHeight, panel,
                        kRosterPanelX, kRosterPanelY, kRosterPanelW, kRosterPanelH);
    } else {
        FillShapeAA(fb, kRosterPanelX, kRosterPanelY, kRosterPanelW, kRosterPanelH,
                    18.0f, false, Rgb(14, 20, 36), 195);
        DrawShapeStroke(fb, kRosterPanelX, kRosterPanelY, kRosterPanelW, kRosterPanelH,
                        18.0f, false, Rgb(90, 115, 160), 1.5f, 120);
    }

    if (m_rosterCount == 0) {
        const char* emptyMsg = (m_rosterSource == RosterSource::Favorites)
                                   ? "No favorites yet - press Triangle on any figure to add one!"
                                   : "No figures match this filter.";
        UiDrawTextCentered(fb, kFontMedium, kRosterPanelX, kRosterPanelW, kRosterPanelY + 236,
                           emptyMsg, Rgb(215, 226, 242));
        return;
    }

    const uint16_t charCnt = GetRosterCharCount();
    const uint16_t charRows = GetRosterCharRows();
    const uint16_t totalRows = GetRosterTotalRows();
    const bool hasVeh = (m_rosterCount > charCnt);
    const bool showSep = (charCnt > 0 && hasVeh &&
                          charRows > m_rosterScrollRow &&
                          charRows < m_rosterScrollRow + kRosterVisibleRows);
    const int32_t sepExtraGap = showSep ? 22 : 0;

    const int32_t visibleCount = (totalRows - m_rosterScrollRow) < kRosterVisibleRows
                                     ? static_cast<int32_t>(totalRows - m_rosterScrollRow)
                                     : kRosterVisibleRows;
    const int32_t contentH = visibleCount * kRosterPitchY + sepExtraGap;
    int32_t originY = kRosterPanelY + (kRosterPanelH - contentH) / 2 + 8;
    if (originY < kRosterPanelY + 20) originY = kRosterPanelY + 20;

    const int32_t gridW = kRosterCols * kRosterPitchX;
    const int32_t originX = kRosterPanelX + (kRosterPanelW - gridW) / 2;
    const int32_t diam = 104;
    const float breath = FocusBreathFactor(nowUs);
    const Ps4Settings& settings = GetPs4Settings();

    if (showSep) {
        const int32_t sepRowOffset = static_cast<int32_t>(charRows - m_rosterScrollRow);
        const int32_t sepY = originY + sepRowOffset * kRosterPitchY + 4;
        FillShapeAA(fb, (kOverlayWidth - 240) / 2, sepY, 240, 6, 3.0f, false, Rgb(240, 245, 255), 185);
    }

    for (int32_t r = 0; r < kRosterVisibleRows; ++r) {
        const uint16_t visualRow = static_cast<uint16_t>(m_rosterScrollRow + r);
        if (visualRow >= totalRows) break;

        const uint16_t rowCnt = GetRosterRowItemCount(visualRow);
        const int32_t rowOffsetX = ((kRosterCols - static_cast<int32_t>(rowCnt)) * kRosterPitchX) / 2;
        int32_t y = originY + r * kRosterPitchY;
        if (showSep && visualRow >= charRows) {
            y += sepExtraGap;
        }

        for (uint16_t col = 0; col < rowCnt; ++col) {
            const uint16_t slotIdx = GetRosterSlotIndex(visualRow, col);
            const RosterSlot& slot = m_rosterSlots[slotIdx];
            const Ps4CatalogEntry& e = kCatalogEntries[slot.entryIndex];
            const bool focused = (slotIdx == m_rosterCursor);
            const uint32_t ringCol = 0xFF000000u | e.colorRgb;

            const int32_t cellX = originX + rowOffsetX + static_cast<int32_t>(col) * kRosterPitchX;
            const int32_t cx = cellX + (kRosterPitchX - diam) / 2;
            const int32_t cy = y;

            if (focused) {
                DrawShapeHalo(fb, cx, cy, diam, diam, 0.0f, true, ringCol,
                              16.0f, static_cast<uint8_t>(205.0f * breath));
            }

            if (slot.kind == RosterSlotKind::Plus) {
                DrawPlusTile(fb, cx, cy, diam, ringCol, focused);
                UiDrawTextCentered(fb, kFontSmall, cellX + 8, kRosterPitchX - 16, cy + diam + 6,
                                   "Builds (+)", focused ? Rgb(255, 238, 192) : Rgb(200, 212, 230));
            } else {
                AssetImageView portrait{};
                if (e.portraitAssetId != kCatalogAssetNone && assets.GetImage(e.portraitAssetId, &portrait)) {
                    BlitImageScaled(fb, kOverlayWidth, kOverlayHeight, portrait, cx, cy, diam, diam);
                } else {
                    DrawPortraitFallback(fb, cx, cy, diam, e.name[0], ringCol, focused);
                }

                if (focused) {
                    DrawShapeStroke(fb, cx, cy, diam, diam, 0.0f, true, ringCol, 3.6f, 255);
                }

                if (m_rosterSource != RosterSource::Favorites && settings.IsFavorite(e.figureId)) {
                    DrawFavoriteStar(fb, cx + diam - 10, cy + 10);
                }

                UiDrawTextWrappedCentered(fb, kFontSmall, cellX + 8, kRosterPitchX - 16,
                                          cy + diam + 6, 2, e.name,
                                          focused ? Rgb(255, 238, 192) : Rgb(218, 226, 238));
            }
        }
    }

    DrawScrollBar(fb, kRosterPanelY + 18, kRosterPanelY + kRosterPanelH - 18,
                  totalRows, kRosterVisibleRows, m_rosterScrollRow);
}

void OverlayUI::RenderPlusPickerScreen(uint32_t* fb, uint64_t nowUs) {
    if (m_plusGroupIndex >= kCatalogVehicleGroupCount) return;
    const Ps4VehicleGroup& vg = kCatalogVehicleGroups[m_plusGroupIndex];
    if (vg.buildCount == 0) return;

    Ps4Assets& assets = GetPs4Assets();
    const Ps4Settings& settings = GetPs4Settings();
    const float breath = FocusBreathFactor(nowUs);

    const int32_t diam = 120;
    const int32_t stepX = 230;
    const int32_t panelW = static_cast<int32_t>(vg.buildCount) * stepX + 80;
    const int32_t panelH = 290;
    const int32_t panelX = (kOverlayWidth - panelW) / 2;
    const int32_t panelY = 195;

    AssetImageView panel{};
    if (assets.GetImage(kAssetCharactersTile, &panel)) {
        BlitImageScaled(fb, kOverlayWidth, kOverlayHeight, panel, panelX, panelY, panelW, panelH);
    } else {
        FillShapeAA(fb, panelX, panelY, panelW, panelH, 18.0f, false, Rgb(14, 20, 36), 210);
    }
    DrawShapeStroke(fb, panelX, panelY, panelW, panelH, 18.0f, false, Rgb(130, 155, 195), 1.6f, 130);

    UiDrawTextCentered(fb, kFontMedium, panelX, panelW, panelY + 18, vg.baseName, Rgb(240, 246, 255));

    const int32_t startX = panelX + (panelW - static_cast<int32_t>(vg.buildCount) * stepX) / 2;
    const int32_t circleY = panelY + 64;

    for (uint8_t b = 0; b < vg.buildCount; ++b) {
        const Ps4CatalogEntry& e = kCatalogEntries[vg.firstEntry + b];
        const bool focused = (b == m_plusBuildCursor);
        const uint32_t ringCol = 0xFF000000u | e.colorRgb;
        const int32_t cellX = startX + static_cast<int32_t>(b) * stepX;
        const int32_t cx = cellX + (stepX - diam) / 2;

        if (focused) {
            DrawShapeHalo(fb, cx, circleY, diam, diam, 0.0f, true, ringCol,
                          18.0f, static_cast<uint8_t>(215.0f * breath));
        }

        AssetImageView portrait{};
        if (e.portraitAssetId != kCatalogAssetNone && assets.GetImage(e.portraitAssetId, &portrait)) {
            BlitImageScaled(fb, kOverlayWidth, kOverlayHeight, portrait, cx, circleY, diam, diam);
        } else {
            DrawPortraitFallback(fb, cx, circleY, diam, e.name[0], ringCol, focused);
        }

        if (focused) {
            DrawShapeStroke(fb, cx, circleY, diam, diam, 0.0f, true, ringCol, 4.0f, 255);
        }

        if (settings.IsFavorite(e.figureId)) {
            DrawFavoriteStar(fb, cx + diam - 10, circleY + 10);
        }

        char bTag[16];
        snprintf(bTag, sizeof(bTag), "Build %u", static_cast<unsigned>(e.buildNum ? e.buildNum : (b + 1)));
        UiDrawTextCentered(fb, kFontSmall, cellX + 8, stepX - 16, circleY + diam + 10,
                           bTag, Rgb(165, 185, 215));
        UiDrawTextWrappedCentered(fb, kFontMedium, cellX + 8, stepX - 16, circleY + diam + 32, 2,
                                  e.name, focused ? Rgb(255, 238, 192) : Rgb(225, 232, 245));
    }
}

void OverlayUI::RenderSettingsScreen(uint32_t* fb) {
    Ps4Assets& assets = GetPs4Assets();
    const Ps4SettingsData& cfg = GetPs4Settings().Data();

    AssetImageView panel{};
    if (assets.GetImage(kAssetSettingsTile, &panel) || assets.GetImage(kAssetCharactersTile, &panel)) {
        BlitImageScaled(fb, kOverlayWidth, kOverlayHeight, panel,
                        kRosterPanelX, kRosterPanelY, kRosterPanelW, kRosterPanelH);
    } else {
        FillShapeAA(fb, kRosterPanelX, kRosterPanelY, kRosterPanelW, kRosterPanelH,
                    18.0f, false, Rgb(14, 20, 36), 210);
    }

    const int32_t rowH = 42;
    const int32_t topY = kRosterPanelY + 24;

    for (uint8_t vis = 0; vis < kSettingsVisibleRows; ++vis) {
        const uint8_t idx = static_cast<uint8_t>(m_settingsScrollRow + vis);
        if (idx >= kSettingsRowCount) break;

        const int32_t y = topY + static_cast<int32_t>(vis) * rowH;
        const auto id = static_cast<SettingRowId>(idx);

        if (IsSettingsHeading(idx)) {
            const char* heading = "";
            if (id == SettingRowId::HeadAppearance) heading = "APPEARANCE";
            else if (id == SettingRowId::HeadGameplay) heading = "GAMEPLAY";
            else if (id == SettingRowId::HeadControls) heading = "CONTROLS";
            else if (id == SettingRowId::HeadSystem) heading = "SYSTEM";

            UiDrawTextCentered(fb, kFontMedium, kRosterPanelX, kRosterPanelW, y + 9, heading, kGoldStarColor);
            const int32_t tw = UiMeasureText(kFontMedium, heading);
            const int32_t center = kRosterPanelX + kRosterPanelW / 2;
            const int32_t gap = tw / 2 + 18;
            const int32_t leftEdge = kRosterPanelX + 34;
            const int32_t rightEdge = kRosterPanelX + kRosterPanelW - 34;
            if (center - gap > leftEdge) {
                FillRectAlpha(fb, leftEdge, y + rowH / 2, center - gap - leftEdge, 2, kGoldStarColor, 95);
            }
            if (rightEdge > center + gap) {
                FillRectAlpha(fb, center + gap, y + rowH / 2, rightEdge - (center + gap), 2, kGoldStarColor, 95);
            }
            continue;
        }

        const bool selected = (idx == m_settingsCursor);
        if (selected) {
            FillShapeVerticalGradAA(fb, kRosterPanelX + 20, y + 2, kRosterPanelW - 40, rowH - 4,
                                    9.0f, Rgb(58, 110, 176), Rgb(32, 74, 130), 235);
            DrawShapeStroke(fb, kRosterPanelX + 20, y + 2, kRosterPanelW - 40, rowH - 4,
                            9.0f, false, Rgb(135, 195, 255), 1.4f, 160);
        }

        const char* label = "";
        const char* val = "";
        uint32_t valCol = Rgb(255, 214, 140);

        switch (id) {
        case SettingRowId::Wallpaper:
            label = "Background Wallpaper: ";
            val = GetWallpaperName(cfg.wallpaperIndex);
            break;
        case SettingRowId::PadSkin:
            label = "Toy Pad Skin: ";
            val = GetPadSkinName(cfg.padSkinIndex);
            break;
        case SettingRowId::LedMirror:
            label = "Toy Pad LED Mirror: ";
            val = cfg.ledMirror ? "ON" : "OFF";
            valCol = cfg.ledMirror ? Rgb(126, 226, 142) : Rgb(255, 108, 108);
            break;
        case SettingRowId::LedDemo:
            label = "Test LED Rainbow Demo";
            val = "[Press Confirm]";
            valCol = Rgb(140, 215, 255);
            break;
        case SettingRowId::FastLoading:
            label = "Fast Loading (Auto-Close after Load): ";
            val = cfg.fastLoading ? "ON" : "OFF";
            valCol = cfg.fastLoading ? Rgb(126, 226, 142) : Rgb(255, 108, 108);
            break;
        case SettingRowId::WritableTags:
            label = "Writable Vehicle Tags (/data/LegoToypad/tags): ";
            val = cfg.writableTags ? "ON" : "OFF";
            valCol = cfg.writableTags ? Rgb(126, 226, 142) : Rgb(255, 108, 108);
            break;
        case SettingRowId::ClearAllPads:
            label = "Clear All 7 Pads Now";
            val = "[Press Confirm]";
            valCol = Rgb(255, 130, 130);
            break;
        case SettingRowId::ToggleCombo:
            label = "Overlay Toggle Shortcut: ";
            val = GetToggleComboName(cfg.toggleCombo);
            break;
        case SettingRowId::SwapConfirmBack:
            label = "Confirm / Back Buttons: ";
            val = cfg.swapConfirmBack ? "Circle / Cross (JP/Asia)" : "Cross / Circle (Default)";
            break;
        case SettingRowId::QuickSwapMode:
            label = "In-Game Quick Swap Hotkeys: ";
            val = GetQuickSwapModeName(cfg.quickSwapMode);
            break;
        case SettingRowId::QuickSwapNotify:
            label = "Quick Swap PS4 Notifications: ";
            val = cfg.quickSwapNotify ? "ON" : "OFF";
            valCol = cfg.quickSwapNotify ? Rgb(126, 226, 142) : Rgb(255, 108, 108);
            break;
        case SettingRowId::ResetDefaults:
            label = "Reset Settings to Defaults";
            val = "[Press Confirm]";
            valCol = Rgb(255, 175, 110);
            break;
        default:
            break;
        }

        const int32_t labelX = kRosterPanelX + 42;
        UiDrawText(fb, kFontMedium, labelX, y + 9, label,
                   selected ? Rgb(255, 255, 255) : Rgb(228, 234, 244));
        if (val[0] != '\0') {
            const int32_t lw = UiMeasureText(kFontMedium, label);
            UiDrawText(fb, kFontMedium, labelX + lw + 6, y + 9, val, valCol);
        }
    }

    DrawScrollBar(fb, topY, topY + kSettingsVisibleRows * rowH,
                  kSettingsRowCount, kSettingsVisibleRows, m_settingsScrollRow);
}

void OverlayUI::RenderAbilitiesPeekPanel(uint32_t* fb, int32_t entryIdx) {
    if (entryIdx < 0 || static_cast<size_t>(entryIdx) >= kCatalogEntryCount) return;
    const Ps4CatalogEntry& e = kCatalogEntries[entryIdx];
    if (e.abilityCount == 0) return;

    Ps4Assets& assets = GetPs4Assets();
    const uint8_t count = e.abilityCount;

    int32_t cols = count < 2 ? count : 2;
    if (count > 4) cols = 3;
    if (count > 9) cols = 4;
    if (count > 12) cols = 5;
    const int32_t rows = (static_cast<int32_t>(count) + cols - 1) / cols;

    const int32_t iconSize = (rows >= 4) ? 74 : 84;
    const int32_t gap = 16;
    const int32_t pad = 24;
    const int32_t headerH = 38;

    const int32_t boxW = cols * iconSize + (cols - 1) * gap + pad * 2;
    const int32_t boxH = headerH + rows * iconSize + (rows - 1) * gap + pad * 2;
    const int32_t boxX = (kOverlayWidth - boxW) / 2;
    const int32_t boxY = (kOverlayHeight - boxH) / 2;

    DrawShapeHalo(fb, boxX, boxY, boxW, boxH, 20.0f, false, kAbilityViolet, 20.0f, 185);
    FillShapeAA(fb, boxX, boxY, boxW, boxH, 20.0f, false, Rgb(10, 12, 20), 244);
    DrawShapeStroke(fb, boxX, boxY, boxW, boxH, 20.0f, false, kAbilityViolet, 2.2f, 240);

    UiDrawTextCentered(fb, kFontMedium, boxX + 12, boxW - 24, boxY + 14, e.name, Rgb(232, 218, 255));

    for (uint8_t i = 0; i < count; ++i) {
        const uint16_t abIdx = kCatalogEntryAbilities[e.abilityOffset + i];
        if (abIdx >= kCatalogAbilityCount) continue;
        const Ps4Ability& ab = kCatalogAbilities[abIdx];
        const int32_t col = i % cols;
        const int32_t row = i / cols;
        const int32_t ix = boxX + pad + col * (iconSize + gap);
        const int32_t iy = boxY + pad + headerH + row * (iconSize + gap);

        AssetImageView icon{};
        if (ab.iconAssetId != kCatalogAssetNone && assets.GetImage(ab.iconAssetId, &icon)) {
            BlitImageScaled(fb, kOverlayWidth, kOverlayHeight, icon, ix, iy, iconSize, iconSize);
        } else {
            DrawPortraitFallback(fb, ix, iy, iconSize, ab.name[0], 0xFF000000u | ab.colorRgb, false);
        }
    }
}

void OverlayUI::Render(uint32_t* framebuffer) {
    if (!framebuffer || !m_initialized) {
        return;
    }

    // Lazily load assets.pak and settings.ini on first overlay render (never inside plugin_load).
    GetPs4Assets().EnsureLoaded();
    GetPs4Settings().LoadOnce();

    scePthreadMutexLock(&m_mutex);
    const uint64_t nowUs = sceKernelGetProcessTime();
    RenderBackground(framebuffer);
    RenderHeader(framebuffer);
    switch (m_screen) {
    case Screen::ToyPad:
    case Screen::PadAction:
        RenderToyPadScreen(framebuffer, nowUs);
        break;
    case Screen::Franchises:
        RenderFranchiseScreen(framebuffer, nowUs);
        break;
    case Screen::Roster:
        RenderRosterScreen(framebuffer, nowUs);
        break;
    case Screen::PlusPicker:
        RenderPlusPickerScreen(framebuffer, nowUs);
        break;
    case Screen::Settings:
        RenderSettingsScreen(framebuffer);
        break;
    }
    RenderFooter(framebuffer, nowUs);

    // Floating violet Abilities Peek card while holding R2
    if (m_abilitiesPeekHeld) {
        const int32_t peekIdx = ResolveAbilitiesPeekEntryIndex();
        if (peekIdx >= 0) {
            RenderAbilitiesPeekPanel(framebuffer, peekIdx);
        }
    }
    scePthreadMutexUnlock(&m_mutex);
}

} // namespace LegoToypadPS4
