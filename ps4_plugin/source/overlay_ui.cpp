#include "overlay_ui.h"
#include "plugin_log.h"
#include "ps4_assets.h"
#include "ps4_catalog.h"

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

// Natural 2D D-pad navigation table for the 7-slot 3/1/3 layout:
// {Up, Down, Left, Right}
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

// Grid layout constants (matching Windows LegoToypad proportions)
constexpr int32_t kFranchiseCols = 4;
constexpr int32_t kFranchiseVisibleRows = 4;
constexpr int32_t kFranchiseOriginX = 82;
constexpr int32_t kFranchiseOriginY = 122;
constexpr int32_t kFranchiseTileW = 264;
constexpr int32_t kFranchiseTileH = 116;
constexpr int32_t kFranchiseGapX = 20;
constexpr int32_t kFranchiseGapY = 14;

constexpr int32_t kRosterCols = 5;
constexpr int32_t kRosterVisibleRows = 3;
constexpr int32_t kRosterPanelX = 72;
constexpr int32_t kRosterPanelY = 116;
constexpr int32_t kRosterPanelW = 1136;
constexpr int32_t kRosterPanelH = 516;
constexpr int32_t kRosterPitchX = 212;
constexpr int32_t kRosterPitchY = 158;

constexpr int32_t kAllCharCols = 6;
constexpr int32_t kAllCharVisibleRows = 3;

// Exact Windows signature glow & border colors
inline constexpr uint32_t Rgb(uint8_t r, uint8_t g, uint8_t b) {
    return 0xFF000000u | (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

constexpr uint32_t kSelectionGlow   = Rgb(255, 72, 72);   // Windows LEGO red focus glow
constexpr uint32_t kMoveSourceGlow  = Rgb(66, 157, 255);  // Windows portal blue move halo
constexpr uint32_t kPadBorderIdle   = Rgb(106, 116, 134); // Soft slate edge

// Compact 8x8 ASCII bitmap font (fallback when /data/LegoToypad/assets.pak is not installed).
constexpr uint8_t kFont8x8[95][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // ' '
    {0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00}, // '!'
    {0x66,0x66,0x24,0x00,0x00,0x00,0x00,0x00}, // '"'
    {0x6C,0x6C,0xFE,0x6C,0xFE,0x6C,0x6C,0x00}, // '#'
    {0x18,0x3E,0x60,0x3C,0x06,0x7C,0x18,0x00}, // '$'
    {0x00,0xC6,0xCC,0x18,0x30,0x66,0xC6,0x00}, // '%'
    {0x38,0x6C,0x38,0x76,0xDC,0xCC,0x76,0x00}, // '&'
    {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00}, // '''
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00}, // '('
    {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00}, // ')'
    {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00}, // '*'
    {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00}, // '+'
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30}, // ','
    {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00}, // '-'
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, // '.'
    {0x06,0x0C,0x18,0x30,0x60,0xC0,0x80,0x00}, // '/'
    {0x7C,0xC6,0xCE,0xDE,0xF6,0xE6,0x7C,0x00}, // '0'
    {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00}, // '1'
    {0x7C,0xC6,0x06,0x1C,0x30,0x66,0xFE,0x00}, // '2'
    {0x7C,0xC6,0x06,0x3C,0x06,0xC6,0x7C,0x00}, // '3'
    {0x1C,0x3C,0x6C,0xCC,0xFE,0x0C,0x1E,0x00}, // '4'
    {0xFE,0xC0,0xFC,0x06,0x06,0xC6,0x7C,0x00}, // '5'
    {0x38,0x60,0xC0,0xFC,0xC6,0xC6,0x7C,0x00}, // '6'
    {0xFE,0xC6,0x0C,0x18,0x30,0x30,0x30,0x00}, // '7'
    {0x7C,0xC6,0xC6,0x7C,0xC6,0xC6,0x7C,0x00}, // '8'
    {0x7C,0xC6,0xC6,0x7E,0x06,0x0C,0x78,0x00}, // '9'
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}, // ':'
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x30}, // ';'
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00}, // '<'
    {0x00,0x00,0x7E,0x00,0x00,0x7E,0x00,0x00}, // '='
    {0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x00}, // '>'
    {0x7C,0xC6,0x0C,0x18,0x18,0x00,0x18,0x00}, // '?'
    {0x7C,0xC6,0xDE,0xDE,0xDE,0xC0,0x78,0x00}, // '@'
    {0x38,0x6C,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, // 'A'
    {0xFC,0x66,0x66,0x7C,0x66,0x66,0xFC,0x00}, // 'B'
    {0x3C,0x66,0xC0,0xC0,0xC0,0x66,0x3C,0x00}, // 'C'
    {0xF8,0x6C,0x66,0x66,0x66,0x6C,0xF8,0x00}, // 'D'
    {0xFE,0x62,0x68,0x78,0x68,0x62,0xFE,0x00}, // 'E'
    {0xFE,0x62,0x68,0x78,0x68,0x60,0xF0,0x00}, // 'F'
    {0x3C,0x66,0xC0,0xC0,0xCE,0x66,0x3E,0x00}, // 'G'
    {0xC6,0xC6,0xC6,0xFE,0xC6,0xC6,0xC6,0x00}, // 'H'
    {0x7E,0x18,0x18,0x18,0x18,0x18,0x7E,0x00}, // 'I'
    {0x1E,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00}, // 'J'
    {0xE6,0x66,0x6C,0x78,0x6C,0x66,0xE6,0x00}, // 'K'
    {0xF0,0x60,0x60,0x60,0x62,0x66,0xFE,0x00}, // 'L'
    {0xC6,0xEE,0xFE,0xFE,0xD6,0xC6,0xC6,0x00}, // 'M'
    {0xC6,0xE6,0xF6,0xDE,0xCE,0xC6,0xC6,0x00}, // 'N'
    {0x7C,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, // 'O'
    {0xFC,0x66,0x66,0x7C,0x60,0x60,0xF0,0x00}, // 'P'
    {0x7C,0xC6,0xC6,0xC6,0xD6,0xCC,0x76,0x00}, // 'Q'
    {0xFC,0x66,0x66,0x7C,0x6C,0x66,0xE6,0x00}, // 'R'
    {0x7C,0xC6,0x60,0x38,0x0C,0xC6,0x7C,0x00}, // 'S'
    {0xFE,0x5A,0x18,0x18,0x18,0x18,0x3C,0x00}, // 'T'
    {0xC6,0xC6,0xC6,0xC6,0xC6,0xC6,0x7C,0x00}, // 'U'
    {0xC6,0xC6,0xC6,0xC6,0x6C,0x38,0x10,0x00}, // 'V'
    {0xC6,0xC6,0xC6,0xD6,0xFE,0xEE,0xC6,0x00}, // 'W'
    {0xC6,0x6C,0x38,0x38,0x6C,0xC6,0xC6,0x00}, // 'X'
    {0xC6,0xC6,0x6C,0x38,0x18,0x18,0x3C,0x00}, // 'Y'
    {0xFE,0xC6,0x0C,0x18,0x30,0x66,0xFE,0x00}, // 'Z'
    {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00}, // '['
    {0xC0,0x60,0x30,0x18,0x0C,0x06,0x02,0x00}, // '\'
    {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00}, // ']'
    {0x10,0x38,0x6C,0xC6,0x00,0x00,0x00,0x00}, // '^'
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF}, // '_'
    {0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00}, // '`'
    {0x00,0x00,0x78,0x0C,0x7C,0xCC,0x76,0x00}, // 'a'
    {0xE0,0x60,0x7C,0x66,0x66,0x66,0xDC,0x00}, // 'b'
    {0x00,0x00,0x7C,0xC6,0xC0,0xC6,0x7C,0x00}, // 'c'
    {0x1C,0x0C,0x7C,0xCC,0xCC,0xCC,0x76,0x00}, // 'd'
    {0x00,0x00,0x7C,0xC6,0xFE,0xC0,0x7C,0x00}, // 'e'
    {0x38,0x6C,0x60,0xF8,0x60,0x60,0xF0,0x00}, // 'f'
    {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x78}, // 'g'
    {0xE0,0x60,0x6C,0x76,0x66,0x66,0xE6,0x00}, // 'h'
    {0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00}, // 'i'
    {0x0C,0x00,0x1C,0x0C,0x0C,0xCC,0xCC,0x78}, // 'j'
    {0xE0,0x60,0x66,0x6C,0x78,0x6C,0xE6,0x00}, // 'k'
    {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, // 'l'
    {0x00,0x00,0xEC,0xFE,0xD6,0xD6,0xC6,0x00}, // 'm'
    {0x00,0x00,0xDC,0x66,0x66,0x66,0x66,0x00}, // 'n'
    {0x00,0x00,0x7C,0xC6,0xC6,0xC6,0x7C,0x00}, // 'o'
    {0x00,0x00,0xDC,0x66,0x66,0x7C,0x60,0xF0}, // 'p'
    {0x00,0x00,0x76,0xCC,0xCC,0x7C,0x0C,0x1E}, // 'q'
    {0x00,0x00,0xDC,0x76,0x60,0x60,0xF0,0x00}, // 'r'
    {0x00,0x00,0x7C,0xC0,0x7C,0x06,0xFC,0x00}, // 's'
    {0x30,0x30,0xFC,0x30,0x30,0x36,0x1C,0x00}, // 't'
    {0x00,0x00,0xCC,0xCC,0xCC,0xCC,0x76,0x00}, // 'u'
    {0x00,0x00,0xC6,0xC6,0x6C,0x38,0x10,0x00}, // 'v'
    {0x00,0x00,0xC6,0xD6,0xD6,0xFE,0x6C,0x00}, // 'w'
    {0x00,0x00,0xC6,0x6C,0x38,0x6C,0xC6,0x00}, // 'x'
    {0x00,0x00,0xC6,0xC6,0xC6,0x7E,0x06,0x7C}, // 'y'
    {0x00,0x00,0xFE,0x0C,0x38,0x60,0xFE,0x00}, // 'z'
    {0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0x00}, // '{'
    {0x18,0x18,0x18,0x00,0x18,0x18,0x18,0x00}, // '|'
    {0x70,0x18,0x18,0x0E,0x18,0x18,0x70,0x00}, // '}'
    {0x76,0xDC,0x00,0x00,0x00,0x00,0x00,0x00}, // '~'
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

// Calibrate raw Toy Pad LED RGB against the hardware's (255, 110, 24) white point
// (matching Windows LegoToypad CalibrateLedColor so greens/blues look vivid).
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

inline float FastAbs(float v) {
    return v < 0.0f ? -v : v;
}

// Zero-libm fast float sqrt (accurate to < 1e-6, compiles without external sqrtf call).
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

// Signed distance to a centered rounded rectangle (negative inside, positive outside).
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
    // Approximate radial distance in pixels for nearly-circular ellipses (222x217).
    const float nx = px / rx;
    const float ny = py / ry;
    const float len = FastSqrt(nx * nx + ny * ny);
    const float avgR = 0.5f * (rx + ry);
    return (len - 1.0f) * avgR;
}

// Anti-aliased rounded rectangle fill (or ellipse if isCircle).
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

// Anti-aliased soft outer focus halo (only renders outside the shape edge, zero interior overdraw).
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
                // Smooth quadratic falloff mimics Gaussian bloom
                t = t * t;
                const uint32_t a = static_cast<uint32_t>(t * maxAlpha);
                if (a > 0) {
                    row[px] = BlendColor(row[px], color, a);
                }
            }
        }
    }
}

// Anti-aliased crisp stroke along the perimeter of a rounded rect or circle.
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

// Fallback 8x8 bitmap text helpers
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

// Unified text helpers: use pre-baked smooth SF Pro from assets.pak if loaded, else 8x8 fallback.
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

// Draws a DualShock 4 icon + smooth label hint, returning the next X cursor position.
int32_t DrawDs4Hint(uint32_t* fb, int32_t x, int32_t centerY, uint16_t iconAssetId,
                    const char* fallbackKey, const char* label, uint32_t fallbackColor) {
    Ps4Assets& assets = GetPs4Assets();
    AssetImageView icon{};
    int32_t cursorX = x;
    if (iconAssetId != kCatalogAssetNone && assets.GetImage(iconAssetId, &icon)) {
        BlitImage(fb, kOverlayWidth, kOverlayHeight, icon, cursorX, centerY - icon.height / 2);
        cursorX += icon.width + 8;
    } else {
        const int32_t kw = UiMeasureText(kFontSmall, fallbackKey) + 14;
        FillShapeAA(fb, cursorX, centerY - 13, kw, 26, 6.0f, false, fallbackColor, 225);
        UiDrawTextCentered(fb, kFontSmall, cursorX, kw, centerY - 9, fallbackKey, Rgb(12, 16, 28));
        cursorX += kw + 8;
    }
    const int32_t textH = assets.HasFont(kFontSmall) ? assets.FontLineHeight(kFontSmall) : 16;
    UiDrawText(fb, kFontSmall, cursorX, centerY - textH / 2 - 1, label, Rgb(232, 238, 248));
    cursorX += UiMeasureText(kFontSmall, label) + 22;
    return cursorX;
}

// Draws the right-edge vertical scroll bar using real Scroll_Bar.png (or smooth rounded fallback).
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

// Draws a circular initial placeholder when a portrait image is unavailable (or assets.pak is absent).
void DrawPortraitFallback(uint32_t* fb, int32_t x, int32_t y, int32_t diam,
                          char initial, uint32_t ringColor, bool focused) {
    FillShapeAA(fb, x, y, diam, diam, 0.0f, true, Rgb(32, 38, 54), 230);
    DrawShapeStroke(fb, x, y, diam, diam, 0.0f, true, ringColor, focused ? 4.0f : 2.5f, focused ? 255 : 200);
    char s[2] = {initial ? initial : '?', '\0'};
    UiDrawTextCentered(fb, kFontLarge, x, diam, y + diam / 2 - 14, s, Rgb(240, 245, 255));
}

// Smooth slow breathing factor (0.74..1.0) matching Windows kFocusPulsePeriodMs = 2400 ms.
float FocusBreathFactor(uint64_t nowUs) {
    float p = static_cast<float>(nowUs % 2400000ull) / 1200000.0f; // 0..2
    if (p > 1.0f) p = 2.0f - p;                                    // triangle 0..1..0
    const float smooth = p * p * (3.0f - 2.0f * p);                // cubic ease
    return 0.74f + 0.26f * smooth;
}

// Action button geometry (exact match to Windows GetActionButtonRect, scaled for 1280x720).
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

    // Build alphabetically sorted list of all character entries for quick browsing.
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

void OverlayUI::SetStatus(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(m_statusText, sizeof(m_statusText), fmt, args);
    va_end(args);
    m_statusStartUs = sceKernelGetProcessTime();
}

void OverlayUI::SetOpen(bool open) {
    scePthreadMutexLock(&m_mutex);
    m_open = open;
    if (open) {
        m_movingActive = false;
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
            if (e.isVehicle && e.saveFileName && e.saveFileName[0] != '\0') {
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
            break;
        }
        case OpType::Remove: {
            GetToypad().RemoveFigure(op.pad, op.slot, true);
            LogPrintf("Overlay CLEAR pad=%u slot=%u\n", op.pad, op.slot);
            break;
        }
        case OpType::Move: {
            sceKernelUsleep(500000u);
            GetToypad().MoveFigure(op.pad, op.slot, op.srcPad, op.srcSlot);
            LogPrintf("Overlay MOVE %u/%u -> %u/%u\n", op.srcPad, op.srcSlot, op.pad, op.slot);
            break;
        }
        default:
            break;
        }
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// Roster visual row helpers (Characters section, separator bar, Vehicles section)
// ---------------------------------------------------------------------------
uint16_t OverlayUI::GetRosterCharRows() const {
    if (m_activeFranchise >= kCatalogFranchiseCount) return 0;
    const Ps4Franchise& fr = kCatalogFranchises[m_activeFranchise];
    return static_cast<uint16_t>((fr.charCount + kRosterCols - 1) / kRosterCols);
}

uint16_t OverlayUI::GetRosterTotalRows() const {
    if (m_activeFranchise >= kCatalogFranchiseCount) return 0;
    const Ps4Franchise& fr = kCatalogFranchises[m_activeFranchise];
    const uint16_t charRows = static_cast<uint16_t>((fr.charCount + kRosterCols - 1) / kRosterCols);
    const uint16_t vehRows = static_cast<uint16_t>((fr.vehicleCount + kRosterCols - 1) / kRosterCols);
    return static_cast<uint16_t>(charRows + vehRows);
}

uint16_t OverlayUI::GetRosterRowItemCount(uint16_t row) const {
    if (m_activeFranchise >= kCatalogFranchiseCount) return 0;
    const Ps4Franchise& fr = kCatalogFranchises[m_activeFranchise];
    const uint16_t charRows = GetRosterCharRows();
    if (row < charRows) {
        const uint16_t rem = static_cast<uint16_t>(fr.charCount - row * kRosterCols);
        return rem < kRosterCols ? rem : static_cast<uint16_t>(kRosterCols);
    }
    const uint16_t vRow = static_cast<uint16_t>(row - charRows);
    const uint16_t start = static_cast<uint16_t>(vRow * kRosterCols);
    if (start >= fr.vehicleCount) return 0;
    const uint16_t rem = static_cast<uint16_t>(fr.vehicleCount - start);
    return rem < kRosterCols ? rem : static_cast<uint16_t>(kRosterCols);
}

uint16_t OverlayUI::GetRosterEntryLocalIndex(uint16_t row, uint16_t col) const {
    if (m_activeFranchise >= kCatalogFranchiseCount) return 0;
    const Ps4Franchise& fr = kCatalogFranchises[m_activeFranchise];
    const uint16_t charRows = GetRosterCharRows();
    if (row < charRows) {
        return static_cast<uint16_t>(row * kRosterCols + col);
    }
    return static_cast<uint16_t>(fr.charCount + (row - charRows) * kRosterCols + col);
}

void OverlayUI::GetRosterVisualPos(uint16_t localIdx, uint16_t* outRow, uint16_t* outCol) const {
    if (m_activeFranchise >= kCatalogFranchiseCount) {
        *outRow = 0;
        *outCol = 0;
        return;
    }
    const Ps4Franchise& fr = kCatalogFranchises[m_activeFranchise];
    const uint16_t charRows = GetRosterCharRows();
    if (localIdx < fr.charCount) {
        *outRow = static_cast<uint16_t>(localIdx / kRosterCols);
        *outCol = static_cast<uint16_t>(localIdx % kRosterCols);
    } else {
        const uint16_t vIdx = static_cast<uint16_t>(localIdx - fr.charCount);
        *outRow = static_cast<uint16_t>(charRows + vIdx / kRosterCols);
        *outCol = static_cast<uint16_t>(vIdx % kRosterCols);
    }
}

void OverlayUI::ClampRosterScroll() {
    uint16_t row = 0, col = 0;
    GetRosterVisualPos(m_rosterCursor, &row, &col);
    if (row < m_rosterScrollRow) {
        m_rosterScrollRow = row;
    }
    if (row >= m_rosterScrollRow + kRosterVisibleRows) {
        m_rosterScrollRow = static_cast<uint16_t>(row - kRosterVisibleRows + 1);
    }
    const uint16_t totalRows = GetRosterTotalRows();
    const uint16_t maxTop = totalRows > kRosterVisibleRows
                                ? static_cast<uint16_t>(totalRows - kRosterVisibleRows)
                                : 0;
    if (m_rosterScrollRow > maxTop) {
        m_rosterScrollRow = maxTop;
    }
}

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
        const int total = static_cast<int>(kCatalogFranchiseCount);
        if (total <= 0) break;
        int cur = static_cast<int>(m_franchiseCursor);
        cur += dx + dy * kFranchiseCols;
        if (cur < 0) cur = 0;
        if (cur >= total) cur = total - 1;
        m_franchiseCursor = static_cast<uint16_t>(cur);
        const int row = cur / kFranchiseCols;
        if (row < m_franchiseScrollRow) m_franchiseScrollRow = static_cast<uint16_t>(row);
        if (row >= m_franchiseScrollRow + kFranchiseVisibleRows) {
            m_franchiseScrollRow = static_cast<uint16_t>(row - kFranchiseVisibleRows + 1);
        }
        break;
    }
    case Screen::Roster: {
        if (m_activeFranchise >= kCatalogFranchiseCount) break;
        const Ps4Franchise& fr = kCatalogFranchises[m_activeFranchise];
        if (fr.entryCount == 0) break;

        uint16_t row = 0, col = 0;
        GetRosterVisualPos(m_rosterCursor, &row, &col);
        const uint16_t totalRows = GetRosterTotalRows();

        if (dy != 0) {
            int newRow = static_cast<int>(row) + dy;
            if (newRow < 0) newRow = 0;
            if (newRow >= static_cast<int>(totalRows)) newRow = static_cast<int>(totalRows) - 1;
            const uint16_t rowCnt = GetRosterRowItemCount(static_cast<uint16_t>(newRow));
            const uint16_t newCol = (col < rowCnt) ? col : static_cast<uint16_t>(rowCnt - 1);
            m_rosterCursor = GetRosterEntryLocalIndex(static_cast<uint16_t>(newRow), newCol);
        } else if (dx != 0) {
            int next = static_cast<int>(m_rosterCursor) + dx;
            if (next < 0) next = 0;
            if (next >= static_cast<int>(fr.entryCount)) next = static_cast<int>(fr.entryCount) - 1;
            m_rosterCursor = static_cast<uint16_t>(next);
        }
        ClampRosterScroll();
        break;
    }
    case Screen::AllCharacters: {
        const int total = static_cast<int>(m_allCharCount);
        if (total <= 0) break;
        int cur = static_cast<int>(m_allCharCursor);
        cur += dx + dy * kAllCharCols;
        if (cur < 0) cur = 0;
        if (cur >= total) cur = total - 1;
        m_allCharCursor = static_cast<uint16_t>(cur);
        const int row = cur / kAllCharCols;
        if (row < m_allCharScrollRow) m_allCharScrollRow = static_cast<uint16_t>(row);
        if (row >= m_allCharScrollRow + kAllCharVisibleRows) {
            m_allCharScrollRow = static_cast<uint16_t>(row - kAllCharVisibleRows + 1);
        }
        break;
    }
    }
}

void OverlayUI::HandleButtonPress(uint32_t pressed) {
    if (pressed & kPadOptions) {
        m_autoCloseOnLoad = !m_autoCloseOnLoad;
        SetStatus("Auto-close after Load: %s", m_autoCloseOnLoad ? "ON" : "OFF");
        return;
    }

    switch (m_screen) {
    case Screen::ToyPad: {
        if (pressed & kPadCircle) {
            if (m_movingActive) {
                GetToypad().CancelRemoveFigure(m_moveSrcSlot);
                m_movingActive = false;
                SetStatus("Move cancelled");
            } else {
                m_open = false;
            }
            return;
        }
        if (pressed & kPadCross) {
            if (m_movingActive) {
                PendingOp op{};
                op.type = OpType::Move;
                op.pad = kSlotPad[m_selectedSlot];
                op.slot = m_selectedSlot;
                op.srcPad = m_moveSrcPad;
                op.srcSlot = m_moveSrcSlot;
                QueueOp(op);
                m_movingActive = false;
                SetStatus("Moved figure to %s", kSlotLabel[m_selectedSlot]);
                if (m_autoCloseOnLoad) {
                    m_open = false;
                }
            } else {
                // Open the Windows-style floating 3-button action bar (Load / Move / Clear).
                m_padActionCursor = 0;
                m_screen = Screen::PadAction;
            }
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
                    SetStatus("Moving from %s - pick destination & press X", kSlotLabel[m_moveSrcSlot]);
                } else {
                    SetStatus("%s is empty", kSlotLabel[m_selectedSlot]);
                }
            } else {
                GetToypad().CancelRemoveFigure(m_moveSrcSlot);
                m_movingActive = false;
                SetStatus("Move cancelled");
            }
            return;
        }
        if (pressed & kPadTriangle) {
            if (m_movingActive) {
                GetToypad().CancelRemoveFigure(m_moveSrcSlot);
                m_movingActive = false;
            }
            PendingOp op{};
            op.type = OpType::Remove;
            op.pad = kSlotPad[m_selectedSlot];
            op.slot = m_selectedSlot;
            QueueOp(op);
            SetStatus("Cleared %s", kSlotLabel[m_selectedSlot]);
            return;
        }
        if (pressed & kPadR1) {
            if (m_movingActive) {
                GetToypad().CancelRemoveFigure(m_moveSrcSlot);
                m_movingActive = false;
            }
            m_screen = Screen::AllCharacters;
            return;
        }
        if (pressed & kPadL1) {
            // Quick clear (matches Windows buttonQuickClear = LB/L1)
            if (m_movingActive) {
                GetToypad().CancelRemoveFigure(m_moveSrcSlot);
                m_movingActive = false;
            }
            PendingOp op{};
            op.type = OpType::Remove;
            op.pad = kSlotPad[m_selectedSlot];
            op.slot = m_selectedSlot;
            QueueOp(op);
            SetStatus("Cleared %s", kSlotLabel[m_selectedSlot]);
            return;
        }
        break;
    }
    case Screen::PadAction: {
        if (pressed & kPadCircle) {
            m_screen = Screen::ToyPad;
            return;
        }
        if (pressed & kPadCross) {
            if (m_padActionCursor == 0) {
                // Load
                m_screen = Screen::Franchises;
            } else if (m_padActionCursor == 1) {
                // Move
                SlotSnapshot slots[kMaxSlots];
                GetToypad().GetSlotSnapshot(slots);
                m_screen = Screen::ToyPad;
                if (slots[m_selectedSlot].occupied) {
                    m_movingActive = true;
                    m_moveSrcSlot = m_selectedSlot;
                    m_moveSrcPad = kSlotPad[m_selectedSlot];
                    GetToypad().TempRemoveFigure(m_moveSrcSlot);
                    SetStatus("Moving from %s - pick destination & press X", kSlotLabel[m_moveSrcSlot]);
                } else {
                    SetStatus("%s is empty", kSlotLabel[m_selectedSlot]);
                }
            } else {
                // Clear
                PendingOp op{};
                op.type = OpType::Remove;
                op.pad = kSlotPad[m_selectedSlot];
                op.slot = m_selectedSlot;
                QueueOp(op);
                SetStatus("Cleared %s", kSlotLabel[m_selectedSlot]);
                m_screen = Screen::ToyPad;
            }
            return;
        }
        break;
    }
    case Screen::Franchises: {
        if (pressed & kPadCircle) {
            m_screen = Screen::ToyPad;
            return;
        }
        if (pressed & kPadR1) {
            m_screen = Screen::AllCharacters;
            return;
        }
        if (pressed & kPadCross) {
            if (m_franchiseCursor < kCatalogFranchiseCount) {
                m_activeFranchise = m_franchiseCursor;
                m_rosterCursor = 0;
                m_rosterScrollRow = 0;
                m_screen = Screen::Roster;
            }
            return;
        }
        break;
    }
    case Screen::Roster: {
        if (pressed & kPadCircle) {
            m_screen = Screen::Franchises;
            return;
        }
        if (pressed & kPadCross) {
            if (m_activeFranchise < kCatalogFranchiseCount) {
                const Ps4Franchise& fr = kCatalogFranchises[m_activeFranchise];
                if (m_rosterCursor < fr.entryCount) {
                    const uint16_t entryIdx = static_cast<uint16_t>(fr.firstEntry + m_rosterCursor);
                    PendingOp op{};
                    op.type = OpType::Load;
                    op.entryIndex = entryIdx;
                    op.pad = kSlotPad[m_selectedSlot];
                    op.slot = m_selectedSlot;
                    QueueOp(op);
                    SetStatus("Loaded %s -> %s", kCatalogEntries[entryIdx].name, kSlotLabel[m_selectedSlot]);
                    m_screen = Screen::ToyPad;
                    if (m_autoCloseOnLoad) {
                        m_open = false;
                    }
                }
            }
            return;
        }
        break;
    }
    case Screen::AllCharacters: {
        if (pressed & kPadCircle) {
            m_screen = Screen::ToyPad;
            return;
        }
        if (pressed & kPadL1) {
            m_screen = Screen::Franchises;
            return;
        }
        if (pressed & kPadCross) {
            if (m_allCharCursor < m_allCharCount) {
                const uint16_t entryIdx = m_allCharIndices[m_allCharCursor];
                PendingOp op{};
                op.type = OpType::Load;
                op.entryIndex = entryIdx;
                op.pad = kSlotPad[m_selectedSlot];
                op.slot = m_selectedSlot;
                QueueOp(op);
                SetStatus("Loaded %s -> %s", kCatalogEntries[entryIdx].name, kSlotLabel[m_selectedSlot]);
                m_screen = Screen::ToyPad;
                if (m_autoCloseOnLoad) {
                    m_open = false;
                }
            }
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

    scePthreadMutexLock(&m_mutex);

    // Toggle shortcut: L3 + R3 (both stick clicks pressed together).
    const bool toggleChord = ((buttons & (kPadL3 | kPadR3)) == (kPadL3 | kPadR3));
    if (toggleChord && !m_prevToggleChord) {
        m_open = !m_open;
        if (m_open) {
            m_movingActive = false;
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
        m_prevButtons = buttons;
        scePthreadMutexUnlock(&m_mutex);
        return false;
    }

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

void OverlayUI::RenderBackground(uint32_t* fb) {
    AssetImageView wp{};
    const uint16_t wpId = static_cast<uint16_t>(kAssetWallpaper0 + (m_wallpaperIdx % kAssetWallpaperCount));
    if (GetPs4Assets().GetImage(wpId, &wp)) {
        BlitImageOpaque(fb, kOverlayWidth, kOverlayHeight, wp);
        return;
    }

    // Fallback: deep LEGO Dimensions portal gradient.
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

    // Top-left: LEGO TOYPAD wordmark (exact Windows persistent header band).
    AssetImageView wordmark{};
    if (assets.GetImage(kAssetWordmark, &wordmark)) {
        BlitImage(fb, kOverlayWidth, kOverlayHeight, wordmark, 26, 12);
    } else {
        UiDrawText(fb, kFontLarge, 30, 26, "LEGO TOYPAD", Rgb(242, 248, 255));
    }

    // Top-right: "by harrysof" marker vertically aligned with the wordmark band.
    AssetImageView credit{};
    if (assets.GetImage(kAssetByHarrysof, &credit)) {
        BlitImage(fb, kOverlayWidth, kOverlayHeight, credit,
                  kOverlayWidth - 28 - credit.width, 42);
    } else {
        UiDrawTextRight(fb, kFontSmall, kOverlayWidth - 28, 46, "PS4 Edition", Rgb(170, 190, 220));
    }

    // Top-center contextual badge / world logo
    if (m_screen == Screen::Franchises) {
        AssetImageView sortArt{};
        if (assets.GetImage(kAssetSortDefault, &sortArt)) {
            const int32_t pillW = sortArt.width + 44;
            const int32_t pillH = 62;
            const int32_t pillX = (kOverlayWidth - pillW) / 2;
            const int32_t pillY = 24;
            DrawShapeHalo(fb, pillX, pillY, pillW, pillH, 31.0f, false, Rgb(235, 242, 255), 14.0f, 70);
            FillShapeAA(fb, pillX, pillY, pillW, pillH, 31.0f, false, Rgb(14, 18, 28), 200);
            DrawShapeStroke(fb, pillX, pillY, pillW, pillH, 31.0f, false, Rgb(235, 242, 255), 2.0f, 210);
            BlitImage(fb, kOverlayWidth, kOverlayHeight, sortArt,
                      pillX + (pillW - sortArt.width) / 2,
                      pillY + (pillH - sortArt.height) / 2);
        } else {
            UiDrawTextCentered(fb, kFontLarge, 400, 480, 38, "FRANCHISES", Rgb(240, 246, 255));
        }
    } else if (m_screen == Screen::Roster && m_activeFranchise < kCatalogFranchiseCount) {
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
    } else if (m_screen == Screen::AllCharacters) {
        const int32_t pillW = 250;
        const int32_t pillH = 52;
        const int32_t pillX = (kOverlayWidth - pillW) / 2;
        const int32_t pillY = 28;
        DrawShapeHalo(fb, pillX, pillY, pillW, pillH, 26.0f, false, Rgb(96, 200, 255), 14.0f, 80);
        FillShapeAA(fb, pillX, pillY, pillW, pillH, 26.0f, false, Rgb(14, 20, 34), 210);
        DrawShapeStroke(fb, pillX, pillY, pillW, pillH, 26.0f, false, Rgb(96, 200, 255), 2.0f, 210);
        UiDrawTextCentered(fb, kFontMedium, pillX, pillW, pillY + 14, "ALL CHARACTERS", Rgb(240, 248, 255));
    }
}

void OverlayUI::RenderStatusToast(uint32_t* fb, uint64_t nowUs) {
    if (m_statusText[0] == '\0' || m_statusStartUs == 0) {
        return;
    }
    constexpr uint64_t kHoldUs = 2200000ull;
    constexpr uint64_t kFadeUs = 500000ull;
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

    const uint32_t borderCol = m_movingActive ? kMoveSourceGlow : Rgb(96, 200, 255);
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

    // Subtle translucent bottom control bar with real DualShock 4 icons.
    FillShapeAA(fb, 20, 666, kOverlayWidth - 40, 42, 14.0f, false, Rgb(10, 14, 24), 175);

    const int32_t cy = 687;
    int32_t x = 40;

    if (m_screen == Screen::ToyPad) {
        x = DrawDs4Hint(fb, x, cy, kAssetDs4Cross, "X", m_movingActive ? "Place Here" : "Actions", Rgb(88, 180, 255));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4Square, "SQ", m_movingActive ? "Cancel" : "Move", Rgb(235, 130, 215));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4Triangle, "TRI", "Clear", Rgb(95, 225, 175));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4R1, "R1", "All Chars", Rgb(255, 195, 85));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4Circle, "O", m_movingActive ? "Cancel" : "Close", Rgb(255, 110, 110));
    } else if (m_screen == Screen::PadAction) {
        x = DrawDs4Hint(fb, x, cy, kAssetDs4Cross, "X", "Confirm", Rgb(88, 180, 255));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4Circle, "O", "Back", Rgb(255, 110, 110));
    } else if (m_screen == Screen::Franchises) {
        x = DrawDs4Hint(fb, x, cy, kAssetDs4Cross, "X", "Open World", Rgb(88, 180, 255));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4R1, "R1", "All Characters", Rgb(255, 195, 85));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4Circle, "O", "Back to Pad", Rgb(255, 110, 110));
    } else if (m_screen == Screen::Roster) {
        x = DrawDs4Hint(fb, x, cy, kAssetDs4Cross, "X", "Place Figure", Rgb(88, 180, 255));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4Circle, "O", "Franchises", Rgb(255, 110, 110));
    } else {
        x = DrawDs4Hint(fb, x, cy, kAssetDs4Cross, "X", "Place Character", Rgb(88, 180, 255));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4L1, "L1", "Franchises", Rgb(255, 195, 85));
        x = DrawDs4Hint(fb, x, cy, kAssetDs4Circle, "O", "Back to Pad", Rgb(255, 110, 110));
    }

    // Right side: Auto-close toggle indicator + L3+R3 hint
    char autoBuf[32];
    snprintf(autoBuf, sizeof(autoBuf), "Auto-Close: %s", m_autoCloseOnLoad ? "ON" : "OFF");
    int32_t rx = kOverlayWidth - 40 - UiMeasureText(kFontSmall, autoBuf) - 38;
    DrawDs4Hint(fb, rx, cy, kAssetDs4Options, "OPT", autoBuf,
                m_autoCloseOnLoad ? Rgb(110, 235, 155) : Rgb(155, 170, 195));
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

    // Region indices in m_ledAnim: 0 = center (pad 1), 1 = left (pad 2), 2 = right (pad 3).
    bool litRegion[3] = {false, false, false};
    uint32_t colRegion[3] = {
        ComputeRegionLedColor(0, nowUs, &litRegion[0]),
        ComputeRegionLedColor(1, nowUs, &litRegion[1]),
        ComputeRegionLedColor(2, nowUs, &litRegion[2]),
    };

    const float breath = FocusBreathFactor(nowUs);
    const uint16_t skinBase = static_cast<uint16_t>(
        kAssetPadDefaultBase + (m_padSkinIdx % kAssetPadSkinCount) * 7u);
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

        // Selection & move-source glowing halos (matching Windows DrawPad)
        if (selected) {
            DrawShapeHalo(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle, kSelectionGlow,
                          20.0f, static_cast<uint8_t>(175.0f * breath));
        }
        if (moveSrc) {
            DrawShapeHalo(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle, kMoveSourceGlow, 22.0f, 195);
        }

        // Pad glass art (from Assets/Pads/<skin>/) or smooth rounded fallback
        AssetImageView padImg{};
        if (assets.GetImage(static_cast<uint16_t>(skinBase + i), &padImg)) {
            BlitImage(fb, kOverlayWidth, kOverlayHeight, padImg, c.x, c.y);
        } else {
            FillShapeAA(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle, Rgb(22, 32, 56), 215);
        }

        // Subtle occupant tint over glass texture (matching Windows RenderPad alpha=42)
        if (st.occupied) {
            FillShapeAA(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle, occColor, 42);
        }

        // Live LED tint over pad face when that pad region is lit
        const int regIdx = (kSlotPad[i] == 1) ? 0 : (kSlotPad[i] == 2 ? 1 : 2);
        if (litRegion[regIdx]) {
            FillShapeAA(fb, c.x, c.y, c.w, c.h, 18.0f, c.isCircle, colRegion[regIdx], 72);
        }

        // Crisp double border for selected pad, or colored border for occupied/move-source/idle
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

    // Pass 3: Occupant circular portraits drawn on top of LED tint (matching Windows DrawPadOccupant).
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

    // Pass 4: Floating 3-button action bar when in PadAction mode.
    if (m_screen == Screen::PadAction) {
        RenderActionButtons(fb);
    }

    // Pass 5: Focused occupied pad's figure name outside the pad (matching Windows DrawOccupantLabel).
    if (m_selectedSlot < kMaxSlots && slots[m_selectedSlot].occupied) {
        const SlotSnapshot& st = slots[m_selectedSlot];
        const Ps4CatalogEntry* entry = FindCatalogEntryById(st.figureId);
        char fallback[32];
        const char* name = entry ? entry->name
                                 : (snprintf(fallback, sizeof(fallback), "Figure #%u", st.figureId), fallback);
        const PadCellRect& c = kPadCells[m_selectedSlot];
        const uint32_t labelCol = 0xD8ECF2FAu;

        if (m_selectedSlot >= 3) {
            // Centered below the lower pad row (clear of action buttons when open)
            const int32_t ly = (m_screen == Screen::PadAction) ? (c.y + c.h + 62) : (c.y + c.h + 14);
            UiDrawTextCentered(fb, kFontMedium, c.x - 40, c.w + 80, ly, name, labelCol);
        } else if (m_selectedSlot == 2) {
            // Left of Right-Upper pad
            UiDrawTextRight(fb, kFontMedium, c.x - 18, c.y + c.h / 2 - 12, name, labelCol, 240);
        } else {
            // Right of Left-Upper or Center pad
            UiDrawText(fb, kFontMedium, c.x + c.w + 18, c.y + c.h / 2 - 12, name, labelCol, 260);
        }
    }
}

void OverlayUI::RenderFranchiseScreen(uint32_t* fb, uint64_t nowUs) {
    Ps4Assets& assets = GetPs4Assets();
    AssetImageView worldTile{};
    const bool hasWorldTile = assets.GetImage(kAssetWorldTile, &worldTile);
    const float breath = FocusBreathFactor(nowUs);

    for (int32_t r = 0; r < kFranchiseVisibleRows; ++r) {
        const int32_t rowIdx = static_cast<int32_t>(m_franchiseScrollRow) + r;
        for (int32_t c = 0; c < kFranchiseCols; ++c) {
            const size_t idx = static_cast<size_t>(rowIdx * kFranchiseCols + c);
            if (idx >= kCatalogFranchiseCount) continue;

            const Ps4Franchise& fr = kCatalogFranchises[idx];
            const bool focused = (idx == m_franchiseCursor);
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

            // World logo centered inside tile
            AssetImageView logo{};
            if (fr.logoAssetId != kCatalogAssetNone && assets.GetImage(fr.logoAssetId, &logo)) {
                const int32_t lx = x + (kFranchiseTileW - logo.width) / 2;
                const int32_t ly = y + (kFranchiseTileH - logo.height) / 2;
                BlitImage(fb, kOverlayWidth, kOverlayHeight, logo, lx, ly);
            } else {
                UiDrawTextWrappedCentered(fb, kFontMedium, x + 12, kFranchiseTileW - 24,
                                          y + 38, 2, fr.name, Rgb(238, 244, 255));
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

    const int32_t totalRows = (static_cast<int32_t>(kCatalogFranchiseCount) + kFranchiseCols - 1) / kFranchiseCols;
    const int32_t trackBottom = kFranchiseOriginY +
        (kFranchiseVisibleRows - 1) * (kFranchiseTileH + kFranchiseGapY) + kFranchiseTileH;
    DrawScrollBar(fb, kFranchiseOriginY, trackBottom, totalRows, kFranchiseVisibleRows, m_franchiseScrollRow);
}

void OverlayUI::RenderRosterScreen(uint32_t* fb, uint64_t nowUs) {
    if (m_activeFranchise >= kCatalogFranchiseCount) return;
    const Ps4Franchise& fr = kCatalogFranchises[m_activeFranchise];
    Ps4Assets& assets = GetPs4Assets();

    // Large translucent panel behind the portrait grid (exact Windows characters_tile.png).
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

    const uint16_t charRows = GetRosterCharRows();
    const uint16_t totalRows = GetRosterTotalRows();
    const bool showSep = (fr.charCount > 0 && fr.vehicleCount > 0 &&
                          charRows > m_rosterScrollRow &&
                          charRows < m_rosterScrollRow + kRosterVisibleRows);
    const int32_t sepExtraGap = showSep ? 22 : 0;

    // Vertically center the visible rows inside the panel when fewer than 3 rows exist.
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

    // Draw Windows-style rounded white separator bar between Characters and Vehicles
    if (showSep) {
        const int32_t sepRowOffset = static_cast<int32_t>(charRows - m_rosterScrollRow);
        const int32_t sepY = originY + sepRowOffset * kRosterPitchY + 4;
        const int32_t sepW = 240;
        const int32_t sepX = (kOverlayWidth - sepW) / 2;
        FillShapeAA(fb, sepX, sepY, sepW, 6, 3.0f, false, Rgb(240, 245, 255), 185);
    }

    for (int32_t r = 0; r < kRosterVisibleRows; ++r) {
        const uint16_t visualRow = static_cast<uint16_t>(m_rosterScrollRow + r);
        if (visualRow >= totalRows) break;

        const uint16_t rowCnt = GetRosterRowItemCount(visualRow);
        // Center incomplete rows cleanly (matching Windows GetRosterRowColumnOffset)
        const int32_t rowOffsetX = ((kRosterCols - static_cast<int32_t>(rowCnt)) * kRosterPitchX) / 2;
        int32_t y = originY + r * kRosterPitchY;
        if (showSep && visualRow >= charRows) {
            y += sepExtraGap;
        }

        for (uint16_t col = 0; col < rowCnt; ++col) {
            const uint16_t localIdx = GetRosterEntryLocalIndex(visualRow, col);
            const Ps4CatalogEntry& e = kCatalogEntries[fr.firstEntry + localIdx];
            const bool focused = (localIdx == m_rosterCursor);
            const uint32_t ringCol = 0xFF000000u | e.colorRgb;

            const int32_t cellX = originX + rowOffsetX + static_cast<int32_t>(col) * kRosterPitchX;
            const int32_t cx = cellX + (kRosterPitchX - diam) / 2;
            const int32_t cy = y;

            if (focused) {
                DrawShapeHalo(fb, cx, cy, diam, diam, 0.0f, true, ringCol,
                              16.0f, static_cast<uint8_t>(205.0f * breath));
            }

            AssetImageView portrait{};
            if (e.portraitAssetId != kCatalogAssetNone && assets.GetImage(e.portraitAssetId, &portrait)) {
                BlitImageScaled(fb, kOverlayWidth, kOverlayHeight, portrait, cx, cy, diam, diam);
            } else {
                DrawPortraitFallback(fb, cx, cy, diam, e.name[0], ringCol, focused);
            }

            if (focused) {
                DrawShapeStroke(fb, cx, cy, diam, diam, 0.0f, true, ringCol, 3.6f, 255);
            }

            // Build badge for vehicles (V1/V2/V3) in top-right of portrait
            if (e.isVehicle && e.buildNum > 0) {
                char bStr[8];
                snprintf(bStr, sizeof(bStr), "B%u", static_cast<unsigned>(e.buildNum));
                FillShapeAA(fb, cx + diam - 28, cy + 2, 28, 20, 9.0f, false, Rgb(18, 24, 38), 220);
                DrawShapeStroke(fb, cx + diam - 28, cy + 2, 28, 20, 9.0f, false, ringCol, 1.4f, 220);
                UiDrawTextCentered(fb, kFontSmall, cx + diam - 28, 28, cy + 2, bStr, Rgb(245, 248, 255));
            }

            UiDrawTextWrappedCentered(fb, kFontSmall, cellX + 8, kRosterPitchX - 16,
                                      cy + diam + 6, 2, e.name,
                                      focused ? Rgb(255, 238, 192) : Rgb(218, 226, 238));
        }
    }

    DrawScrollBar(fb, kRosterPanelY + 18, kRosterPanelY + kRosterPanelH - 18,
                  totalRows, kRosterVisibleRows, m_rosterScrollRow);
}

void OverlayUI::RenderAllCharsScreen(uint32_t* fb, uint64_t nowUs) {
    Ps4Assets& assets = GetPs4Assets();

    AssetImageView panel{};
    if (assets.GetImage(kAssetCharactersTile, &panel)) {
        BlitImageScaled(fb, kOverlayWidth, kOverlayHeight, panel,
                        kRosterPanelX, kRosterPanelY, kRosterPanelW, kRosterPanelH);
    } else {
        FillShapeAA(fb, kRosterPanelX, kRosterPanelY, kRosterPanelW, kRosterPanelH,
                    18.0f, false, Rgb(14, 20, 36), 195);
    }

    const int32_t pitchX = 180;
    const int32_t pitchY = 160;
    const int32_t gridW = kAllCharCols * pitchX;
    const int32_t originX = kRosterPanelX + (kRosterPanelW - gridW) / 2;
    const int32_t originY = kRosterPanelY + 24;
    const int32_t diam = 96;
    const float breath = FocusBreathFactor(nowUs);

    for (int32_t r = 0; r < kAllCharVisibleRows; ++r) {
        const int32_t rowIdx = static_cast<int32_t>(m_allCharScrollRow) + r;
        for (int32_t c = 0; c < kAllCharCols; ++c) {
            const uint16_t idx = static_cast<uint16_t>(rowIdx * kAllCharCols + c);
            if (idx >= m_allCharCount) continue;

            const Ps4CatalogEntry& e = kCatalogEntries[m_allCharIndices[idx]];
            const bool focused = (idx == m_allCharCursor);
            const uint32_t ringCol = 0xFF000000u | e.colorRgb;

            const int32_t cellX = originX + c * pitchX;
            const int32_t cx = cellX + (pitchX - diam) / 2;
            const int32_t cy = originY + r * pitchY;

            if (focused) {
                DrawShapeHalo(fb, cx, cy, diam, diam, 0.0f, true, ringCol,
                              15.0f, static_cast<uint8_t>(200.0f * breath));
            }

            AssetImageView portrait{};
            if (e.portraitAssetId != kCatalogAssetNone && assets.GetImage(e.portraitAssetId, &portrait)) {
                BlitImageScaled(fb, kOverlayWidth, kOverlayHeight, portrait, cx, cy, diam, diam);
            } else {
                DrawPortraitFallback(fb, cx, cy, diam, e.name[0], ringCol, focused);
            }

            if (focused) {
                DrawShapeStroke(fb, cx, cy, diam, diam, 0.0f, true, ringCol, 3.4f, 255);
            }

            UiDrawTextWrappedCentered(fb, kFontSmall, cellX + 6, pitchX - 12,
                                      cy + diam + 6, 2, e.name,
                                      focused ? Rgb(255, 238, 192) : Rgb(220, 228, 240));
        }
    }

    const int32_t totalRows = (static_cast<int32_t>(m_allCharCount) + kAllCharCols - 1) / kAllCharCols;
    DrawScrollBar(fb, kRosterPanelY + 18, kRosterPanelY + kRosterPanelH - 18,
                  totalRows, kAllCharVisibleRows, m_allCharScrollRow);
}

void OverlayUI::Render(uint32_t* framebuffer) {
    if (!framebuffer || !m_initialized) {
        return;
    }

    // Lazily open /data/LegoToypad/assets.pak on first overlay render (never inside plugin_load).
    GetPs4Assets().EnsureLoaded();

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
    case Screen::AllCharacters:
        RenderAllCharsScreen(framebuffer, nowUs);
        break;
    }
    RenderFooter(framebuffer, nowUs);
    scePthreadMutexUnlock(&m_mutex);
}

} // namespace LegoToypadPS4
