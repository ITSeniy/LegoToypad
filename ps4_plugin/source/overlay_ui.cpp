#include "overlay_ui.h"
#include "plugin_log.h"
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
    "LEFT TOP", "CENTER", "RIGHT TOP",
    "LEFT L", "LEFT R", "RIGHT L", "RIGHT R"
};

// Natural 2D D-pad navigation table for the 7-slot 3/1/3 layout:
// {Up, Down, Left, Right}
constexpr uint8_t kSlotNav[kMaxSlots][4] = {
    /* 0: Left Top    */ {0, 3, 2, 1},
    /* 1: Center      */ {1, 1, 0, 2},
    /* 2: Right Top   */ {2, 5, 1, 0},
    /* 3: Left Low-L  */ {0, 3, 6, 4},
    /* 4: Left Low-R  */ {0, 4, 3, 1},
    /* 5: Right Low-L */ {2, 5, 1, 6},
    /* 6: Right Low-R */ {2, 6, 5, 3},
};

// Compact 8x8 ASCII bitmap font (0x20..0x7E, MSB = leftmost pixel).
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

inline uint32_t Rgb(uint8_t r, uint8_t g, uint8_t b) {
    return 0xFF000000u | (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

inline uint32_t BlendColor(uint32_t dst, uint32_t src, uint8_t alpha) {
    const uint32_t inv = 255u - alpha;
    const uint32_t dr = (dst >> 16) & 0xFFu;
    const uint32_t dg = (dst >> 8) & 0xFFu;
    const uint32_t db = dst & 0xFFu;
    const uint32_t sr = (src >> 16) & 0xFFu;
    const uint32_t sg = (src >> 8) & 0xFFu;
    const uint32_t sb = src & 0xFFu;
    const uint32_t r = (sr * alpha + dr * inv) / 255u;
    const uint32_t g = (sg * alpha + dg * inv) / 255u;
    const uint32_t b = (sb * alpha + db * inv) / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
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

void DrawRectOutline(uint32_t* fb, int32_t x, int32_t y, int32_t w, int32_t h, int32_t thick, uint32_t color) {
    FillRect(fb, x, y, w, thick, color);
    FillRect(fb, x, y + h - thick, w, thick, color);
    FillRect(fb, x, y + thick, thick, h - 2 * thick, color);
    FillRect(fb, x + w - thick, y + thick, thick, h - 2 * thick, color);
}

void DrawGlyph(uint32_t* fb, int32_t x, int32_t y, char ch, int32_t scale, uint32_t color) {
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

void DrawTextClipped(uint32_t* fb, int32_t x, int32_t y, const char* text,
                     int32_t scale, uint32_t color, int32_t maxWidthPx) {
    if (!text) return;
    const int32_t adv = 8 * scale;
    int32_t cx = x;
    const int32_t limit = maxWidthPx > 0 ? (x + maxWidthPx) : kOverlayWidth;
    for (const char* p = text; *p != '\0'; ++p) {
        if (cx + adv > limit) {
            if (cx + adv <= limit + adv && p[1] != '\0') {
                // Draw ellipsis if truncated
                DrawGlyph(fb, cx - adv, y, '.', scale, color);
            }
            break;
        }
        DrawGlyph(fb, cx + 1, y + 1, *p, scale, Rgb(6, 9, 18));
        DrawGlyph(fb, cx, y, *p, scale, color);
        cx += adv;
    }
}

void DrawTextCentered(uint32_t* fb, int32_t rectX, int32_t rectW, int32_t y,
                      const char* text, int32_t scale, uint32_t color) {
    if (!text) return;
    const int32_t len = static_cast<int32_t>(strlen(text));
    const int32_t textW = len * 8 * scale;
    const int32_t drawX = textW < rectW ? (rectX + (rectW - textW) / 2) : (rectX + 8);
    DrawTextClipped(fb, drawX, y, text, scale, color, rectW - 12);
}

void DrawBadge(uint32_t* fb, int32_t x, int32_t y, const char* key, const char* label, uint32_t keyColor) {
    const int32_t keyW = static_cast<int32_t>(strlen(key)) * 16 + 16;
    FillRect(fb, x, y, keyW, 28, keyColor);
    DrawRectOutline(fb, x, y, keyW, 28, 1, Rgb(230, 240, 255));
    DrawTextClipped(fb, x + 8, y + 6, key, 2, Rgb(10, 14, 24), keyW - 8);
    DrawTextClipped(fb, x + keyW + 8, y + 6, label, 2, Rgb(220, 232, 248), 260);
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

    SetStatus("Ready - %u franchises, %u tags embedded (L3+R3 toggles overlay)",
              static_cast<unsigned>(kCatalogFranchiseCount),
              static_cast<unsigned>(kCatalogEntryCount));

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
}

void OverlayUI::SetOpen(bool open) {
    scePthreadMutexLock(&m_mutex);
    m_open = open;
    if (open) {
        m_movingActive = false;
        m_prevButtons = 0xFFFFFFFFu; // require fresh press after opening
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
            sceKernelUsleep(100000u); // 100 ms so the game observes eviction before arrival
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
            sceKernelUsleep(500000u); // 500 ms pickup window for keystone puzzles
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
    case Screen::Franchises: {
        constexpr int cols = 3;
        constexpr int visibleRows = 6;
        const int total = static_cast<int>(kCatalogFranchiseCount);
        if (total <= 0) break;
        int cur = static_cast<int>(m_franchiseCursor);
        cur += dx + dy * cols;
        if (cur < 0) cur = 0;
        if (cur >= total) cur = total - 1;
        m_franchiseCursor = static_cast<uint16_t>(cur);
        const int row = cur / cols;
        if (row < m_franchiseScrollRow) m_franchiseScrollRow = static_cast<uint16_t>(row);
        if (row >= m_franchiseScrollRow + visibleRows) {
            m_franchiseScrollRow = static_cast<uint16_t>(row - visibleRows + 1);
        }
        break;
    }
    case Screen::Roster: {
        constexpr int cols = 2;
        constexpr int visibleRows = 7;
        if (m_activeFranchise >= kCatalogFranchiseCount) break;
        const int total = static_cast<int>(kCatalogFranchises[m_activeFranchise].entryCount);
        if (total <= 0) break;
        int cur = static_cast<int>(m_rosterCursor);
        cur += dx + dy * cols;
        if (cur < 0) cur = 0;
        if (cur >= total) cur = total - 1;
        m_rosterCursor = static_cast<uint16_t>(cur);
        const int row = cur / cols;
        if (row < m_rosterScrollRow) m_rosterScrollRow = static_cast<uint16_t>(row);
        if (row >= m_rosterScrollRow + visibleRows) {
            m_rosterScrollRow = static_cast<uint16_t>(row - visibleRows + 1);
        }
        break;
    }
    case Screen::AllCharacters: {
        constexpr int cols = 3;
        constexpr int visibleRows = 7;
        const int total = static_cast<int>(m_allCharCount);
        if (total <= 0) break;
        int cur = static_cast<int>(m_allCharCursor);
        cur += dx + dy * cols;
        if (cur < 0) cur = 0;
        if (cur >= total) cur = total - 1;
        m_allCharCursor = static_cast<uint16_t>(cur);
        const int row = cur / cols;
        if (row < m_allCharScrollRow) m_allCharScrollRow = static_cast<uint16_t>(row);
        if (row >= m_allCharScrollRow + visibleRows) {
            m_allCharScrollRow = static_cast<uint16_t>(row - visibleRows + 1);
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
                m_screen = Screen::Franchises;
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
                    SetStatus("MOVING from %s -> pick destination & press X (O cancels)",
                              kSlotLabel[m_moveSrcSlot]);
                } else {
                    SetStatus("Slot %s is empty", kSlotLabel[m_selectedSlot]);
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
                    SetStatus("Loading %s -> %s", kCatalogEntries[entryIdx].name, kSlotLabel[m_selectedSlot]);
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
                SetStatus("Loading %s -> %s", kCatalogEntries[entryIdx].name, kSlotLabel[m_selectedSlot]);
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

    // Build directional mask from D-pad + Left Analog Stick.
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
            m_dirRepeatNextUs = nowUs + 300000u; // 300 ms initial delay
        } else if (nowUs >= m_dirRepeatNextUs) {
            fireDir = dirMask;
            m_dirRepeatNextUs = nowUs + 95000u; // 95 ms repeat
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

    constexpr uint64_t kUsPerTick = 40000u; // 40 ms per Toy Pad tick
    const uint64_t elapsed = nowUs >= anim.startUs ? (nowUs - anim.startUs) : 0;

    if (anim.wire.mode == 1) { // Solid
        if (outLit) *outLit = (anim.wire.r | anim.wire.g | anim.wire.b) != 0;
        return Rgb(anim.wire.r, anim.wire.g, anim.wire.b);
    }

    if (anim.wire.mode == 2) { // Flash
        const uint64_t onUs = static_cast<uint64_t>(anim.wire.onTicks ? anim.wire.onTicks : 1) * kUsPerTick;
        const uint64_t offUs = static_cast<uint64_t>(anim.wire.offTicks ? anim.wire.offTicks : 1) * kUsPerTick;
        const uint64_t period = onUs + offUs;
        if (anim.wire.count > 0 && elapsed >= period * anim.wire.count) {
            if (outLit) *outLit = false;
            return Rgb(38, 52, 82);
        }
        const bool isOn = (elapsed % period) < onUs;
        if (outLit) *outLit = isOn;
        return isOn ? Rgb(anim.wire.r, anim.wire.g, anim.wire.b) : Rgb(38, 52, 82);
    }

    // Mode 3: Alternating two-color crossfade (from <-> to)
    const uint64_t stepUs = static_cast<uint64_t>(anim.wire.speedTicks ? anim.wire.speedTicks : 1) * kUsPerTick;
    uint64_t stepIdx = elapsed / stepUs;
    uint32_t t255 = static_cast<uint32_t>(((elapsed % stepUs) * 255u) / stepUs);
    if (anim.wire.count > 0 && stepIdx >= anim.wire.count) {
        stepIdx = static_cast<uint64_t>(anim.wire.count - 1);
        t255 = 255u;
    }
    const bool forward = (stepIdx & 1u) == 0;
    const uint32_t c0 = forward ? Rgb(anim.wire.fromR, anim.wire.fromG, anim.wire.fromB)
                                : Rgb(anim.wire.r, anim.wire.g, anim.wire.b);
    const uint32_t c1 = forward ? Rgb(anim.wire.r, anim.wire.g, anim.wire.b)
                                : Rgb(anim.wire.fromR, anim.wire.fromG, anim.wire.fromB);
    if (outLit) *outLit = true;
    return BlendColor(c0, c1, static_cast<uint8_t>(t255));
}

void OverlayUI::RenderBackground(uint32_t* fb) {
    // Deep LEGO Dimensions portal gradient (dark indigo -> midnight blue).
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
    FillRect(fb, 0, 0, kOverlayWidth, 72, Rgb(12, 18, 36));
    FillRect(fb, 0, 70, kOverlayWidth, 3, Rgb(38, 198, 218));

    DrawTextClipped(fb, 32, 22, "LEGO DIMENSIONS TOYPAD", 3, Rgb(240, 248, 255), 600);

    const char* tabName = "TOY PAD";
    if (m_screen == Screen::Franchises) tabName = "FRANCHISES";
    else if (m_screen == Screen::Roster && m_activeFranchise < kCatalogFranchiseCount)
        tabName = kCatalogFranchises[m_activeFranchise].name;
    else if (m_screen == Screen::AllCharacters) tabName = "ALL CHARACTERS";

    FillRect(fb, 620, 18, 310, 36, Rgb(22, 34, 62));
    DrawRectOutline(fb, 620, 18, 310, 36, 2, Rgb(56, 189, 248));
    DrawTextCentered(fb, 620, 310, 28, tabName, 2, Rgb(125, 225, 255));

    char autoStr[32];
    snprintf(autoStr, sizeof(autoStr), "AUTO-CLOSE: %s", m_autoCloseOnLoad ? "ON" : "OFF");
    DrawTextClipped(fb, 955, 28, autoStr, 2,
                    m_autoCloseOnLoad ? Rgb(110, 245, 165) : Rgb(170, 185, 210), 300);
}

void OverlayUI::RenderFooter(uint32_t* fb) {
    // Status strip
    FillRect(fb, 0, 616, kOverlayWidth, 34, Rgb(16, 24, 46));
    FillRect(fb, 0, 616, kOverlayWidth, 1, Rgb(44, 64, 102));
    DrawTextClipped(fb, 32, 625, m_statusText, 2,
                    m_movingActive ? Rgb(255, 215, 90) : Rgb(175, 205, 235), kOverlayWidth - 64);

    // Button bar
    FillRect(fb, 0, 650, kOverlayWidth, 70, Rgb(10, 15, 30));
    FillRect(fb, 0, 650, kOverlayWidth, 2, Rgb(38, 198, 218));

    if (m_screen == Screen::ToyPad) {
        DrawBadge(fb, 32,  672, "X",   m_movingActive ? "Place" : "Load",  Rgb(88, 180, 255));
        DrawBadge(fb, 205, 672, "SQ",  m_movingActive ? "Cancel" : "Move", Rgb(235, 130, 215));
        DrawBadge(fb, 390, 672, "TRI", "Clear",                            Rgb(95, 225, 175));
        DrawBadge(fb, 575, 672, "R1",  "All Chars",                        Rgb(255, 195, 85));
        DrawBadge(fb, 815, 672, "OPT", "AutoClose",                        Rgb(185, 195, 220));
        DrawBadge(fb, 1055,672, "O",   "Close",                            Rgb(255, 110, 110));
    } else if (m_screen == Screen::Franchises) {
        DrawBadge(fb, 32,  672, "X",  "Open World",  Rgb(88, 180, 255));
        DrawBadge(fb, 280, 672, "R1", "All Chars",   Rgb(255, 195, 85));
        DrawBadge(fb, 520, 672, "O",  "Back to Pad", Rgb(255, 110, 110));
        DrawBadge(fb, 830, 672, "L3+R3", "Close",    Rgb(185, 195, 220));
    } else if (m_screen == Screen::Roster) {
        DrawBadge(fb, 32,  672, "X",  "Place Figure", Rgb(88, 180, 255));
        DrawBadge(fb, 320, 672, "O",  "Back",         Rgb(255, 110, 110));
        DrawBadge(fb, 540, 672, "OPT","AutoClose",    Rgb(185, 195, 220));
        DrawBadge(fb, 830, 672, "L3+R3", "Close",     Rgb(185, 195, 220));
    } else {
        DrawBadge(fb, 32,  672, "X",  "Place Char",   Rgb(88, 180, 255));
        DrawBadge(fb, 290, 672, "L1", "Franchises",   Rgb(255, 195, 85));
        DrawBadge(fb, 555, 672, "O",  "Back to Pad",  Rgb(255, 110, 110));
        DrawBadge(fb, 855, 672, "L3+R3", "Close",     Rgb(185, 195, 220));
    }
}

void OverlayUI::RenderToyPadScreen(uint32_t* fb, uint64_t nowUs) {
    UpdateLedAnimations(nowUs);

    SlotSnapshot slots[kMaxSlots];
    GetToypad().GetSlotSnapshot(slots);

    // Region indices in m_ledAnim: 0 = center (pad 1), 1 = left (pad 2), 2 = right (pad 3).
    bool litCenter = false, litLeft = false, litRight = false;
    const uint32_t colCenter = ComputeRegionLedColor(0, nowUs, &litCenter);
    const uint32_t colLeft   = ComputeRegionLedColor(1, nowUs, &litLeft);
    const uint32_t colRight  = ComputeRegionLedColor(2, nowUs, &litRight);

    auto drawZone = [&](int32_t x, int32_t y, int32_t w, int32_t h, const char* title,
                        uint32_t ledColor, bool lit) {
        FillRect(fb, x, y, w, h, Rgb(18, 25, 48));
        if (lit) {
            FillRectAlpha(fb, x + 4, y + 4, w - 8, h - 8, ledColor, 38);
            DrawRectOutline(fb, x - 3, y - 3, w + 6, h + 6, 3, BlendColor(Rgb(16, 24, 46), ledColor, 140));
        }
        DrawRectOutline(fb, x, y, w, h, 3, lit ? ledColor : Rgb(54, 74, 114));
        FillRect(fb, x + 3, y + 3, w - 6, 38, lit ? BlendColor(Rgb(20, 28, 52), ledColor, 85) : Rgb(24, 34, 64));
        DrawTextCentered(fb, x, w, y + 14, title, 2, Rgb(235, 245, 255));
    };

    drawZone(36,  98, 384, 492, "LEFT PAD",   colLeft,   litLeft);
    drawZone(448, 98, 384, 492, "CENTER PAD", colCenter, litCenter);
    drawZone(860, 98, 384, 492, "RIGHT PAD",  colRight,  litRight);

    auto drawSlotCard = [&](uint8_t slotIdx, int32_t x, int32_t y, int32_t w, int32_t h) {
        const bool selected = (m_selectedSlot == slotIdx);
        const bool movingSrc = (m_movingActive && m_moveSrcSlot == slotIdx);
        const SlotSnapshot& st = slots[slotIdx];
        const Ps4CatalogEntry* entry = st.occupied ? FindCatalogEntryById(st.figureId) : nullptr;

        uint32_t bg = selected ? Rgb(34, 52, 94) : Rgb(24, 34, 62);
        if (movingSrc) bg = Rgb(62, 52, 24);
        FillRect(fb, x, y, w, h, bg);

        uint32_t accent = Rgb(70, 92, 138);
        if (entry) {
            accent = 0xFF000000u | entry->colorRgb;
            FillRect(fb, x + 3, y + 3, w - 6, 8, accent);
        }

        const uint32_t border = selected ? Rgb(64, 224, 255) : (movingSrc ? Rgb(255, 210, 80) : Rgb(60, 80, 120));
        DrawRectOutline(fb, x, y, w, h, selected ? 4 : 2, border);

        DrawTextCentered(fb, x, w, y + 20, kSlotLabel[slotIdx], 2,
                         selected ? Rgb(140, 235, 255) : Rgb(145, 165, 200));

        if (movingSrc) {
            DrawTextCentered(fb, x, w, y + h / 2 - 8, "[PICKED UP]", 2, Rgb(255, 220, 95));
        } else if (st.occupied) {
            char fallback[32];
            const char* name = entry ? entry->name : (snprintf(fallback, sizeof(fallback), "ID #%u", st.figureId), fallback);
            DrawTextCentered(fb, x, w, y + h / 2 - 14, name, 2, Rgb(250, 252, 255));
            const char* kind = entry ? (entry->isVehicle ? "VEHICLE" : "CHARACTER") : "CUSTOM TAG";
            DrawTextCentered(fb, x, w, y + h / 2 + 20, kind, 2, accent);
        } else {
            DrawTextCentered(fb, x, w, y + h / 2 - 8, "- EMPTY -", 2, Rgb(105, 122, 158));
        }
    };

    // Left pad slots (0 top, 3 bottom-left, 4 bottom-right)
    drawSlotCard(0, 56,  156, 344, 194);
    drawSlotCard(3, 56,  368, 164, 202);
    drawSlotCard(4, 236, 368, 164, 202);

    // Center pad slot (1)
    drawSlotCard(1, 476, 196, 328, 286);
    DrawTextCentered(fb, 448, 384, 512, "WRITE / VEHICLE PORTAL", 2, Rgb(130, 155, 195));

    // Right pad slots (2 top, 5 bottom-left, 6 bottom-right)
    drawSlotCard(2, 880,  156, 344, 194);
    drawSlotCard(5, 880,  368, 164, 202);
    drawSlotCard(6, 1060, 368, 164, 202);
}

void OverlayUI::RenderFranchiseScreen(uint32_t* fb) {
    constexpr int cols = 3;
    constexpr int visibleRows = 6;
    constexpr int32_t startX = 36;
    constexpr int32_t startY = 92;
    constexpr int32_t cardW = 388;
    constexpr int32_t cardH = 76;
    constexpr int32_t gapX = 16;
    constexpr int32_t gapY = 10;

    for (int r = 0; r < visibleRows; ++r) {
        const int rowIdx = static_cast<int>(m_franchiseScrollRow) + r;
        for (int c = 0; c < cols; ++c) {
            const size_t idx = static_cast<size_t>(rowIdx * cols + c);
            if (idx >= kCatalogFranchiseCount) continue;

            const Ps4Franchise& fr = kCatalogFranchises[idx];
            const bool selected = (idx == m_franchiseCursor);
            const int32_t x = startX + c * (cardW + gapX);
            const int32_t y = startY + r * (cardH + gapY);

            FillRect(fb, x, y, cardW, cardH, selected ? Rgb(36, 56, 100) : Rgb(20, 30, 56));
            FillRect(fb, x + 2, y + 2, 10, cardH - 4, 0xFF000000u | fr.colorRgb);
            DrawRectOutline(fb, x, y, cardW, cardH, selected ? 3 : 1,
                            selected ? Rgb(64, 224, 255) : Rgb(52, 72, 110));

            DrawTextClipped(fb, x + 22, y + 14, fr.name, 2,
                            selected ? Rgb(255, 255, 255) : Rgb(215, 228, 248), cardW - 32);

            char meta[48];
            snprintf(meta, sizeof(meta), "%u Chars   %u Vehicles",
                     static_cast<unsigned>(fr.charCount),
                     static_cast<unsigned>(fr.vehicleCount));
            DrawTextClipped(fb, x + 22, y + 44, meta, 2, Rgb(140, 170, 210), cardW - 32);
        }
    }

    // Simple scrollbar on right edge
    const int totalRows = (static_cast<int>(kCatalogFranchiseCount) + cols - 1) / cols;
    if (totalRows > visibleRows) {
        const int32_t trackY = startY;
        const int32_t trackH = visibleRows * (cardH + gapY) - gapY;
        FillRect(fb, 1254, trackY, 10, trackH, Rgb(24, 34, 62));
        const int32_t thumbH = (trackH * visibleRows) / totalRows;
        const int32_t thumbY = trackY + ((trackH - thumbH) * m_franchiseScrollRow) / (totalRows - visibleRows);
        FillRect(fb, 1254, thumbY, 10, thumbH, Rgb(56, 189, 248));
    }
}

void OverlayUI::RenderRosterScreen(uint32_t* fb) {
    if (m_activeFranchise >= kCatalogFranchiseCount) return;
    const Ps4Franchise& fr = kCatalogFranchises[m_activeFranchise];

    constexpr int cols = 2;
    constexpr int visibleRows = 7;
    constexpr int32_t startX = 36;
    constexpr int32_t startY = 92;
    constexpr int32_t cardW = 590;
    constexpr int32_t cardH = 64;
    constexpr int32_t gapX = 20;
    constexpr int32_t gapY = 10;

    for (int r = 0; r < visibleRows; ++r) {
        const int rowIdx = static_cast<int>(m_rosterScrollRow) + r;
        for (int c = 0; c < cols; ++c) {
            const uint16_t localIdx = static_cast<uint16_t>(rowIdx * cols + c);
            if (localIdx >= fr.entryCount) continue;

            const Ps4CatalogEntry& e = kCatalogEntries[fr.firstEntry + localIdx];
            const bool selected = (localIdx == m_rosterCursor);
            const int32_t x = startX + c * (cardW + gapX);
            const int32_t y = startY + r * (cardH + gapY);

            FillRect(fb, x, y, cardW, cardH, selected ? Rgb(36, 56, 100) : Rgb(20, 30, 56));
            FillRect(fb, x + 2, y + 2, 10, cardH - 4, 0xFF000000u | e.colorRgb);
            DrawRectOutline(fb, x, y, cardW, cardH, selected ? 3 : 1,
                            selected ? Rgb(64, 224, 255) : Rgb(52, 72, 110));

            char tagPill[16];
            uint32_t pillCol = Rgb(56, 189, 248);
            if (!e.isVehicle) {
                snprintf(tagPill, sizeof(tagPill), "CHAR");
            } else {
                snprintf(tagPill, sizeof(tagPill), "V-%u", static_cast<unsigned>(e.buildNum));
                pillCol = Rgb(255, 175, 65);
            }
            FillRect(fb, x + 22, y + 18, 84, 28, pillCol);
            DrawTextCentered(fb, x + 22, 84, y + 24, tagPill, 2, Rgb(12, 16, 28));

            DrawTextClipped(fb, x + 118, y + 24, e.name, 2,
                            selected ? Rgb(255, 255, 255) : Rgb(220, 232, 250), cardW - 130);
        }
    }

    const int totalRows = (static_cast<int>(fr.entryCount) + cols - 1) / cols;
    if (totalRows > visibleRows) {
        const int32_t trackY = startY;
        const int32_t trackH = visibleRows * (cardH + gapY) - gapY;
        FillRect(fb, 1254, trackY, 10, trackH, Rgb(24, 34, 62));
        const int32_t thumbH = (trackH * visibleRows) / totalRows;
        const int32_t thumbY = trackY + ((trackH - thumbH) * m_rosterScrollRow) / (totalRows - visibleRows);
        FillRect(fb, 1254, thumbY, 10, thumbH, Rgb(56, 189, 248));
    }
}

void OverlayUI::RenderAllCharsScreen(uint32_t* fb) {
    constexpr int cols = 3;
    constexpr int visibleRows = 7;
    constexpr int32_t startX = 36;
    constexpr int32_t startY = 92;
    constexpr int32_t cardW = 388;
    constexpr int32_t cardH = 64;
    constexpr int32_t gapX = 16;
    constexpr int32_t gapY = 10;

    for (int r = 0; r < visibleRows; ++r) {
        const int rowIdx = static_cast<int>(m_allCharScrollRow) + r;
        for (int c = 0; c < cols; ++c) {
            const uint16_t idx = static_cast<uint16_t>(rowIdx * cols + c);
            if (idx >= m_allCharCount) continue;

            const Ps4CatalogEntry& e = kCatalogEntries[m_allCharIndices[idx]];
            const bool selected = (idx == m_allCharCursor);
            const int32_t x = startX + c * (cardW + gapX);
            const int32_t y = startY + r * (cardH + gapY);

            FillRect(fb, x, y, cardW, cardH, selected ? Rgb(36, 56, 100) : Rgb(20, 30, 56));
            FillRect(fb, x + 2, y + 2, 10, cardH - 4, 0xFF000000u | e.colorRgb);
            DrawRectOutline(fb, x, y, cardW, cardH, selected ? 3 : 1,
                            selected ? Rgb(64, 224, 255) : Rgb(52, 72, 110));

            DrawTextClipped(fb, x + 22, y + 12, e.name, 2,
                            selected ? Rgb(255, 255, 255) : Rgb(225, 236, 252), cardW - 32);
            const char* world = e.franchiseIndex < kCatalogFranchiseCount
                                    ? kCatalogFranchises[e.franchiseIndex].name
                                    : "";
            DrawTextClipped(fb, x + 22, y + 38, world, 2, Rgb(130, 160, 200), cardW - 32);
        }
    }

    const int totalRows = (static_cast<int>(m_allCharCount) + cols - 1) / cols;
    if (totalRows > visibleRows) {
        const int32_t trackY = startY;
        const int32_t trackH = visibleRows * (cardH + gapY) - gapY;
        FillRect(fb, 1254, trackY, 10, trackH, Rgb(24, 34, 62));
        const int32_t thumbH = (trackH * visibleRows) / totalRows;
        const int32_t thumbY = trackY + ((trackH - thumbH) * m_allCharScrollRow) / (totalRows - visibleRows);
        FillRect(fb, 1254, thumbY, 10, thumbH, Rgb(56, 189, 248));
    }
}

void OverlayUI::Render(uint32_t* framebuffer) {
    if (!framebuffer || !m_initialized) {
        return;
    }

    scePthreadMutexLock(&m_mutex);
    const uint64_t nowUs = sceKernelGetProcessTime();
    RenderBackground(framebuffer);
    RenderHeader(framebuffer);
    switch (m_screen) {
    case Screen::ToyPad:
        RenderToyPadScreen(framebuffer, nowUs);
        break;
    case Screen::Franchises:
        RenderFranchiseScreen(framebuffer);
        break;
    case Screen::Roster:
        RenderRosterScreen(framebuffer);
        break;
    case Screen::AllCharacters:
        RenderAllCharsScreen(framebuffer);
        break;
    }
    RenderFooter(framebuffer);
    scePthreadMutexUnlock(&m_mutex);
}

} // namespace LegoToypadPS4
