#pragma once

#include <stddef.h>
#include <stdint.h>

#include "ps4_asset_ids.h"

namespace LegoToypadPS4 {

#define LEGOTOYPAD_ASSETS_PAK_PATH "/data/LegoToypad/assets.pak"

struct AssetImageView {
    const uint32_t* pixels; // 0xAARRGGBB
    uint16_t        width;
    uint16_t        height;
};

class Ps4Assets {
public:
    Ps4Assets() = default;
    ~Ps4Assets() = default;

    // Lazily opens /data/LegoToypad/assets.pak and maps the decode cache arena.
    // Safe to call repeatedly; returns true if assets.pak is ready.
    bool EnsureLoaded();

    // Closes file descriptor and releases the cache mmap arena.
    void Shutdown();

    bool IsLoaded() const { return m_loaded; }

    // Returns a cached ARGB8888 image for assetId, decoding from assets.pak on miss.
    // Returns false if assets.pak is not loaded or assetId is unavailable.
    bool GetImage(uint16_t assetId, AssetImageView* outView);

    // Smooth anti-aliased text rendering from pre-baked font atlases (kFontSmall/Medium/Large).
    bool HasFont(uint8_t fontIdx) const;
    int32_t FontLineHeight(uint8_t fontIdx) const;
    int32_t MeasureText(uint8_t fontIdx, const char* text) const;
    void DrawText(uint32_t* fb, int32_t fbW, int32_t fbH, uint8_t fontIdx,
                  int32_t x, int32_t y, const char* text, uint32_t color,
                  int32_t maxWidthPx = 0, bool shadow = true) const;
    void DrawTextCentered(uint32_t* fb, int32_t fbW, int32_t fbH, uint8_t fontIdx,
                          int32_t rectX, int32_t rectW, int32_t y,
                          const char* text, uint32_t color, bool shadow = true) const;
    void DrawTextRight(uint32_t* fb, int32_t fbW, int32_t fbH, uint8_t fontIdx,
                       int32_t rightX, int32_t y, const char* text, uint32_t color,
                       int32_t maxWidthPx = 0, bool shadow = true) const;
    void DrawTextWrappedCentered(uint32_t* fb, int32_t fbW, int32_t fbH, uint8_t fontIdx,
                                 int32_t rectX, int32_t rectW, int32_t y, int32_t maxLines,
                                 const char* text, uint32_t color, bool shadow = true) const;

private:
    struct PakHeader {
        uint32_t magic;
        uint32_t version;
        uint32_t imageCount;
        uint32_t fontCount;
        uint32_t imageTocOff;
        uint32_t fontTocOff;
        uint32_t reserved0;
        uint32_t reserved1;
    };

    struct PakImageEntry {
        uint32_t dataOffset;
        uint32_t dataSize;
        uint16_t width;
        uint16_t height;
        uint16_t codec;
        uint16_t flags;
        uint32_t reserved;
    };

    struct PakFontHeader {
        uint16_t pixelSize;
        uint16_t lineHeight;
        uint16_t ascent;
        uint16_t firstChar;
        uint16_t glyphCount;
        uint16_t reserved;
        uint32_t glyphsOffset;
        uint32_t bitmapOffset;
        uint32_t bitmapSize;
    };

    struct PakFontGlyph {
        int16_t  offX;
        int16_t  offY;
        uint16_t width;
        uint16_t height;
        uint16_t advance;
        uint16_t pad;
        uint32_t bmpOffset;
    };

    struct CacheSlot {
        uint16_t  assetId = 0xFFFFu;
        uint16_t  width = 0;
        uint16_t  height = 0;
        uint32_t  lastUse = 0;
        uint32_t* pixels = nullptr;
    };

    struct LoadedFont {
        PakFontHeader header{};
        PakFontGlyph* glyphs = nullptr;
        uint8_t*      bitmap = nullptr;
    };

    static constexpr uint32_t kMaxImages = 768;
    static constexpr uint32_t kMaxFonts = 4;
    static constexpr uint32_t kSmallSlotCount = 48;
    static constexpr size_t   kSmallSlotBytes = 64u * 1024u;   // up to 128x128 ARGB
    static constexpr uint32_t kMedSlotCount = 24;
    static constexpr size_t   kMedSlotBytes = 208u * 1024u;    // up to 222x217 / 264x116 ARGB
    static constexpr size_t   kPanelSlotBytes = 2400u * 1024u; // up to 1136x512 ARGB
    static constexpr size_t   kWallSlotBytes = 1280u * 720u * 4u;
    static constexpr size_t   kReadScratchBytes = 2560u * 1024u;
    static constexpr size_t   kFontPoolBytes = 256u * 1024u;
    static constexpr size_t   kArenaTotalBytes = 18u * 1024u * 1024u;

    bool DecodeEntryInto(const PakImageEntry& entry, uint32_t* dstPixels, size_t dstBytes);
    bool FetchFromPool(CacheSlot* pool, uint32_t poolCount, size_t slotBytes,
                       uint16_t assetId, const PakImageEntry& entry, AssetImageView* outView);

    int32_t        m_fd = -1;
    bool           m_loadAttempted = false;
    bool           m_loaded = false;
    void*          m_arena = nullptr;
    size_t         m_arenaSize = 0;

    PakImageEntry  m_imageToc[kMaxImages]{};
    uint32_t       m_imageCount = 0;

    LoadedFont     m_fonts[kMaxFonts]{};
    uint32_t       m_fontCount = 0;

    uint8_t*       m_readScratch = nullptr;
    CacheSlot      m_wallSlot{};
    CacheSlot      m_panelSlot{};
    CacheSlot      m_medSlots[kMedSlotCount]{};
    CacheSlot      m_smallSlots[kSmallSlotCount]{};
    uint32_t       m_useCounter = 1;
};

// Fast ARGB8888 blitting helpers for 1280x720 framebuffer.
void BlitImageOpaque(uint32_t* fb, int32_t fbW, int32_t fbH, const AssetImageView& img);
void BlitImage(uint32_t* fb, int32_t fbW, int32_t fbH, const AssetImageView& img,
               int32_t dstX, int32_t dstY, uint8_t opacity = 255);
void BlitImageScaled(uint32_t* fb, int32_t fbW, int32_t fbH, const AssetImageView& img,
                     int32_t dstX, int32_t dstY, int32_t dstW, int32_t dstH,
                     uint8_t opacity = 255);

Ps4Assets& GetPs4Assets();

} // namespace LegoToypadPS4
