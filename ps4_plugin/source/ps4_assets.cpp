#include "ps4_assets.h"
#include "plugin_log.h"

#include <fcntl.h>
#include <string.h>
#include <orbis/libkernel.h>

namespace LegoToypadPS4 {

namespace {

constexpr uint16_t kCodecRawArgb = 0;
constexpr uint16_t kCodecQoiArgb = 1;

bool ReadExactAt(int32_t fd, uint64_t offset, void* dst, size_t size) {
    uint8_t* out = static_cast<uint8_t*>(dst);
    size_t done = 0;
    while (done < size) {
        const size_t remain = size - done;
        const size_t raw = sceKernelPread(fd, out + done, remain,
                                          static_cast<off_t>(offset + done));
        const int64_t sraw = static_cast<int64_t>(raw);
        if (sraw <= 0 || raw > remain) {
            return false;
        }
        done += raw;
    }
    return true;
}

inline uint32_t PackArgb(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (static_cast<uint32_t>(a) << 24) |
           (static_cast<uint32_t>(r) << 16) |
           (static_cast<uint32_t>(g) << 8) |
           static_cast<uint32_t>(b);
}

inline uint32_t BlendArgbPixel(uint32_t dst, uint32_t src, uint32_t alpha) {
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

bool DecodeQoiArgb(const uint8_t* src, size_t srcSize, uint32_t* dst, size_t pixelCount) {
    uint32_t index[64]{};
    uint8_t r = 0, g = 0, b = 0, a = 255;
    size_t p = 0;
    size_t outIdx = 0;

    while (outIdx < pixelCount) {
        if (p >= srcSize) {
            return false;
        }
        const uint8_t b1 = src[p++];
        if (b1 == 0xFEu) {
            if (p + 3 > srcSize) return false;
            r = src[p++];
            g = src[p++];
            b = src[p++];
            const uint32_t px = PackArgb(r, g, b, a);
            index[(r * 3u + g * 5u + b * 7u + a * 11u) & 63u] = px;
            dst[outIdx++] = px;
        } else if (b1 == 0xFFu) {
            if (p + 4 > srcSize) return false;
            r = src[p++];
            g = src[p++];
            b = src[p++];
            a = src[p++];
            const uint32_t px = PackArgb(r, g, b, a);
            index[(r * 3u + g * 5u + b * 7u + a * 11u) & 63u] = px;
            dst[outIdx++] = px;
        } else {
            const uint8_t tag = b1 & 0xC0u;
            if (tag == 0x00u) {
                const uint32_t px = index[b1 & 0x3Fu];
                a = static_cast<uint8_t>((px >> 24) & 0xFFu);
                r = static_cast<uint8_t>((px >> 16) & 0xFFu);
                g = static_cast<uint8_t>((px >> 8) & 0xFFu);
                b = static_cast<uint8_t>(px & 0xFFu);
                dst[outIdx++] = px;
            } else if (tag == 0x40u) {
                r = static_cast<uint8_t>(r + static_cast<int8_t>(((b1 >> 4) & 3u) - 2));
                g = static_cast<uint8_t>(g + static_cast<int8_t>(((b1 >> 2) & 3u) - 2));
                b = static_cast<uint8_t>(b + static_cast<int8_t>((b1 & 3u) - 2));
                const uint32_t px = PackArgb(r, g, b, a);
                index[(r * 3u + g * 5u + b * 7u + a * 11u) & 63u] = px;
                dst[outIdx++] = px;
            } else if (tag == 0x80u) {
                if (p >= srcSize) return false;
                const uint8_t b2 = src[p++];
                const int32_t vg = static_cast<int32_t>(b1 & 0x3Fu) - 32;
                r = static_cast<uint8_t>(r + vg - 8 + static_cast<int32_t>((b2 >> 4) & 0x0Fu));
                g = static_cast<uint8_t>(g + vg);
                b = static_cast<uint8_t>(b + vg - 8 + static_cast<int32_t>(b2 & 0x0Fu));
                const uint32_t px = PackArgb(r, g, b, a);
                index[(r * 3u + g * 5u + b * 7u + a * 11u) & 63u] = px;
                dst[outIdx++] = px;
            } else {
                const uint32_t run = static_cast<uint32_t>(b1 & 0x3Fu) + 1u;
                const uint32_t px = PackArgb(r, g, b, a);
                for (uint32_t k = 0; k < run && outIdx < pixelCount; ++k) {
                    dst[outIdx++] = px;
                }
            }
        }
    }
    return true;
}

Ps4Assets g_ps4Assets;

} // namespace

Ps4Assets& GetPs4Assets() {
    return g_ps4Assets;
}

bool Ps4Assets::EnsureLoaded() {
    if (m_loaded) {
        return true;
    }
    if (m_loadAttempted) {
        return false;
    }
    m_loadAttempted = true;

    m_fd = sceKernelOpen(LEGOTOYPAD_ASSETS_PAK_PATH, O_RDONLY, 0);
    if (m_fd < 0) {
        LogPrintf("Assets: %s not found (err=0x%08x) - using built-in vector fallback\n",
                  LEGOTOYPAD_ASSETS_PAK_PATH, static_cast<uint32_t>(m_fd));
        return false;
    }

    PakHeader hdr{};
    if (!ReadExactAt(m_fd, 0, &hdr, sizeof(hdr))) {
        LogPrintf("Assets: failed to read header\n");
        Shutdown();
        return false;
    }
    if (hdr.magic != kAssetsPakMagic || hdr.version != kAssetsPakVersion) {
        LogPrintf("Assets: invalid header magic=0x%08x ver=%u\n", hdr.magic, hdr.version);
        Shutdown();
        return false;
    }
    if (hdr.imageCount == 0 || hdr.imageCount > kMaxImages || hdr.fontCount > kMaxFonts) {
        LogPrintf("Assets: unsupported counts images=%u fonts=%u\n", hdr.imageCount, hdr.fontCount);
        Shutdown();
        return false;
    }

    m_imageCount = hdr.imageCount;
    if (!ReadExactAt(m_fd, hdr.imageTocOff, m_imageToc, sizeof(PakImageEntry) * m_imageCount)) {
        LogPrintf("Assets: failed to read image TOC\n");
        Shutdown();
        return false;
    }

    // Map single 18 MB WB RAM arena for decoded texture cache + smooth fonts.
    void* arena = nullptr;
    const int32_t mapErr = sceKernelMmap(0, kArenaTotalBytes,
                                         0x3 /* VM_PROT_RW */,
                                         0x1000 | 0x2 /* MAP_ANON | MAP_PRIVATE */,
                                         -1, 0, &arena);
    if (mapErr < 0 || !arena) {
        LogPrintf("Assets: sceKernelMmap(%u MB) failed: 0x%08x\n",
                  static_cast<unsigned>(kArenaTotalBytes / (1024u * 1024u)),
                  static_cast<uint32_t>(mapErr));
        Shutdown();
        return false;
    }
    m_arena = arena;
    m_arenaSize = kArenaTotalBytes;

    // Partition arena cleanly (all offsets 16-byte aligned).
    uint8_t* cursor = static_cast<uint8_t*>(m_arena);
    uint8_t* const arenaEnd = cursor + m_arenaSize;

    m_wallSlot.pixels = reinterpret_cast<uint32_t*>(cursor);
    m_wallSlot.assetId = 0xFFFFu;
    cursor += kWallSlotBytes;

    m_panelSlot.pixels = reinterpret_cast<uint32_t*>(cursor);
    m_panelSlot.assetId = 0xFFFFu;
    cursor += kPanelSlotBytes;

    m_readScratch = cursor;
    cursor += kReadScratchBytes;

    for (uint32_t i = 0; i < kMedSlotCount; ++i) {
        m_medSlots[i].pixels = reinterpret_cast<uint32_t*>(cursor);
        m_medSlots[i].assetId = 0xFFFFu;
        m_medSlots[i].lastUse = 0;
        cursor += kMedSlotBytes;
    }

    for (uint32_t i = 0; i < kSmallSlotCount; ++i) {
        m_smallSlots[i].pixels = reinterpret_cast<uint32_t*>(cursor);
        m_smallSlots[i].assetId = 0xFFFFu;
        m_smallSlots[i].lastUse = 0;
        cursor += kSmallSlotBytes;
    }

    uint8_t* fontCursor = cursor;
    uint8_t* const fontEnd = (fontCursor + kFontPoolBytes <= arenaEnd) ? (fontCursor + kFontPoolBytes) : arenaEnd;

    // Load pre-baked smooth fonts straight into RAM.
    m_fontCount = 0;
    for (uint32_t i = 0; i < hdr.fontCount; ++i) {
        PakFontHeader fh{};
        if (!ReadExactAt(m_fd, hdr.fontTocOff + i * sizeof(PakFontHeader), &fh, sizeof(fh))) {
            break;
        }
        const size_t glyphsBytes = static_cast<size_t>(fh.glyphCount) * sizeof(PakFontGlyph);
        const size_t bmpBytes = fh.bitmapSize;
        const size_t alignedGlyphs = (glyphsBytes + 15u) & ~static_cast<size_t>(15u);
        const size_t alignedBmp = (bmpBytes + 15u) & ~static_cast<size_t>(15u);
        if (fontCursor + alignedGlyphs + alignedBmp > fontEnd) {
            LogPrintf("Assets: font pool exhausted at font %u\n", i);
            break;
        }

        auto* glyphs = reinterpret_cast<PakFontGlyph*>(fontCursor);
        fontCursor += alignedGlyphs;
        uint8_t* bmp = fontCursor;
        fontCursor += alignedBmp;

        if (!ReadExactAt(m_fd, fh.glyphsOffset, glyphs, glyphsBytes) ||
            !ReadExactAt(m_fd, fh.bitmapOffset, bmp, bmpBytes)) {
            break;
        }

        m_fonts[m_fontCount].header = fh;
        m_fonts[m_fontCount].glyphs = glyphs;
        m_fonts[m_fontCount].bitmap = bmp;
        ++m_fontCount;
    }

    m_loaded = true;
    LogPrintf("Assets: loaded %s (%u images, %u smooth fonts, cache=%u MB)\n",
              LEGOTOYPAD_ASSETS_PAK_PATH, m_imageCount, m_fontCount,
              static_cast<unsigned>(m_arenaSize / (1024u * 1024u)));
    return true;
}

void Ps4Assets::Shutdown() {
    m_loaded = false;
    m_imageCount = 0;
    m_fontCount = 0;
    if (m_fd >= 0) {
        sceKernelClose(m_fd);
        m_fd = -1;
    }
    if (m_arena) {
        sceKernelMunmap(m_arena, m_arenaSize);
        m_arena = nullptr;
        m_arenaSize = 0;
    }
    m_readScratch = nullptr;
}

bool Ps4Assets::DecodeEntryInto(const PakImageEntry& entry, uint32_t* dstPixels, size_t dstBytes) {
    if (m_fd < 0 || !m_readScratch || entry.dataSize == 0 || entry.width == 0 || entry.height == 0) {
        return false;
    }
    const size_t pixelCount = static_cast<size_t>(entry.width) * static_cast<size_t>(entry.height);
    if (pixelCount * 4u > dstBytes) {
        return false;
    }
    if (entry.dataSize > kReadScratchBytes) {
        return false;
    }

    if (entry.codec == kCodecRawArgb) {
        if (entry.dataSize != pixelCount * 4u) return false;
        return ReadExactAt(m_fd, entry.dataOffset, dstPixels, entry.dataSize);
    }
    if (entry.codec == kCodecQoiArgb) {
        if (!ReadExactAt(m_fd, entry.dataOffset, m_readScratch, entry.dataSize)) {
            return false;
        }
        return DecodeQoiArgb(m_readScratch, entry.dataSize, dstPixels, pixelCount);
    }
    return false;
}

bool Ps4Assets::FetchFromPool(CacheSlot* pool, uint32_t poolCount, size_t slotBytes,
                              uint16_t assetId, const PakImageEntry& entry, AssetImageView* outView) {
    // 1. Check cache hit
    uint32_t victimIdx = 0;
    uint32_t oldestUse = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < poolCount; ++i) {
        if (pool[i].assetId == assetId) {
            pool[i].lastUse = ++m_useCounter;
            outView->pixels = pool[i].pixels;
            outView->width = pool[i].width;
            outView->height = pool[i].height;
            return true;
        }
        if (pool[i].assetId == 0xFFFFu) {
            victimIdx = i;
            oldestUse = 0;
        } else if (pool[i].lastUse < oldestUse) {
            oldestUse = pool[i].lastUse;
            victimIdx = i;
        }
    }

    // 2. Decode into LRU victim slot
    CacheSlot& slot = pool[victimIdx];
    slot.assetId = 0xFFFFu;
    if (!DecodeEntryInto(entry, slot.pixels, slotBytes)) {
        return false;
    }
    slot.assetId = assetId;
    slot.width = entry.width;
    slot.height = entry.height;
    slot.lastUse = ++m_useCounter;
    outView->pixels = slot.pixels;
    outView->width = slot.width;
    outView->height = slot.height;
    return true;
}

bool Ps4Assets::GetImage(uint16_t assetId, AssetImageView* outView) {
    if (!m_loaded || !outView || assetId >= m_imageCount) {
        return false;
    }
    const PakImageEntry& entry = m_imageToc[assetId];
    if (entry.dataSize == 0 || entry.width == 0 || entry.height == 0) {
        return false;
    }

    const size_t rawBytes = static_cast<size_t>(entry.width) * static_cast<size_t>(entry.height) * 4u;

    // Wallpapers use dedicated wallpaper slot
    if (assetId < kAssetWallpaperCount) {
        return FetchFromPool(&m_wallSlot, 1, kWallSlotBytes, assetId, entry, outView);
    }
    if (rawBytes <= kSmallSlotBytes) {
        return FetchFromPool(m_smallSlots, kSmallSlotCount, kSmallSlotBytes, assetId, entry, outView);
    }
    if (rawBytes <= kMedSlotBytes) {
        return FetchFromPool(m_medSlots, kMedSlotCount, kMedSlotBytes, assetId, entry, outView);
    }
    if (rawBytes <= kPanelSlotBytes) {
        return FetchFromPool(&m_panelSlot, 1, kPanelSlotBytes, assetId, entry, outView);
    }
    return false;
}

bool Ps4Assets::HasFont(uint8_t fontIdx) const {
    return m_loaded && fontIdx < m_fontCount && m_fonts[fontIdx].glyphs != nullptr;
}

int32_t Ps4Assets::FontLineHeight(uint8_t fontIdx) const {
    if (!HasFont(fontIdx)) return 18;
    return static_cast<int32_t>(m_fonts[fontIdx].header.lineHeight);
}

int32_t Ps4Assets::MeasureText(uint8_t fontIdx, const char* text) const {
    if (!HasFont(fontIdx) || !text) return 0;
    const LoadedFont& font = m_fonts[fontIdx];
    const uint16_t first = font.header.firstChar;
    const uint16_t count = font.header.glyphCount;
    int32_t total = 0;
    for (const char* p = text; *p != '\0'; ++p) {
        unsigned char c = static_cast<unsigned char>(*p);
        if (c < first || c >= first + count) c = '?';
        total += font.glyphs[c - first].advance;
    }
    return total;
}

void Ps4Assets::DrawText(uint32_t* fb, int32_t fbW, int32_t fbH, uint8_t fontIdx,
                         int32_t x, int32_t y, const char* text, uint32_t color,
                         int32_t maxWidthPx, bool shadow) const {
    if (!fb || !text || !HasFont(fontIdx)) return;
    const LoadedFont& font = m_fonts[fontIdx];
    const uint16_t first = font.header.firstChar;
    const uint16_t count = font.header.glyphCount;
    const int32_t limitX = (maxWidthPx > 0) ? (x + maxWidthPx) : fbW;

    auto drawPass = [&](int32_t ox, int32_t oy, uint32_t col, uint32_t colAlpha) {
        int32_t penX = x + ox;
        for (const char* p = text; *p != '\0'; ++p) {
            unsigned char c = static_cast<unsigned char>(*p);
            if (c < first || c >= first + count) c = '?';
            const PakFontGlyph& g = font.glyphs[c - first];
            if (penX + g.advance > limitX) {
                break;
            }
            if (g.width > 0 && g.height > 0) {
                const int32_t gx0 = penX + g.offX;
                const int32_t gy0 = y + oy + g.offY;
                const uint8_t* src = font.bitmap + g.bmpOffset;
                for (int32_t row = 0; row < g.height; ++row) {
                    const int32_t py = gy0 + row;
                    if (py < 0 || py >= fbH) continue;
                    uint32_t* dstRow = fb + py * fbW;
                    const uint8_t* srcRow = src + row * g.width;
                    for (int32_t colX = 0; colX < g.width; ++colX) {
                        const int32_t px = gx0 + colX;
                        if (px < 0 || px >= fbW) continue;
                        const uint32_t a = (static_cast<uint32_t>(srcRow[colX]) * colAlpha) / 255u;
                        if (a > 0) {
                            dstRow[px] = BlendArgbPixel(dstRow[px], col, a);
                        }
                    }
                }
            }
            penX += g.advance;
        }
    };

    const uint32_t baseAlpha = (color >> 24) ? (color >> 24) : 255u;
    if (shadow) {
        drawPass(1, 2, 0xFF060910u, (baseAlpha * 175u) / 255u);
    }
    drawPass(0, 0, color, baseAlpha);
}

void Ps4Assets::DrawTextCentered(uint32_t* fb, int32_t fbW, int32_t fbH, uint8_t fontIdx,
                                 int32_t rectX, int32_t rectW, int32_t y,
                                 const char* text, uint32_t color, bool shadow) const {
    if (!text) return;
    const int32_t tw = MeasureText(fontIdx, text);
    const int32_t drawX = (tw < rectW) ? (rectX + (rectW - tw) / 2) : (rectX + 4);
    DrawText(fb, fbW, fbH, fontIdx, drawX, y, text, color, rectW - 4, shadow);
}

void Ps4Assets::DrawTextRight(uint32_t* fb, int32_t fbW, int32_t fbH, uint8_t fontIdx,
                              int32_t rightX, int32_t y, const char* text, uint32_t color,
                              int32_t maxWidthPx, bool shadow) const {
    if (!text) return;
    int32_t tw = MeasureText(fontIdx, text);
    if (maxWidthPx > 0 && tw > maxWidthPx) tw = maxWidthPx;
    DrawText(fb, fbW, fbH, fontIdx, rightX - tw, y, text, color, maxWidthPx, shadow);
}

void Ps4Assets::DrawTextWrappedCentered(uint32_t* fb, int32_t fbW, int32_t fbH, uint8_t fontIdx,
                                        int32_t rectX, int32_t rectW, int32_t y, int32_t maxLines,
                                        const char* text, uint32_t color, bool shadow) const {
    if (!text || maxLines <= 0) return;
    const int32_t lineH = FontLineHeight(fontIdx) + 1;
    char lineBuf[96];
    const char* p = text;

    for (int32_t line = 0; line < maxLines && *p != '\0'; ++line) {
        while (*p == ' ') ++p;
        if (*p == '\0') break;

        size_t len = 0;
        size_t lastSpaceLen = 0;
        const char* cur = p;

        while (*cur != '\0' && len + 1 < sizeof(lineBuf)) {
            lineBuf[len] = *cur;
            lineBuf[len + 1] = '\0';
            if (MeasureText(fontIdx, lineBuf) > rectW) {
                break;
            }
            if (*cur == ' ') {
                lastSpaceLen = len;
            }
            ++len;
            ++cur;
        }

        if (*cur != '\0' && line + 1 < maxLines && lastSpaceLen > 0) {
            len = lastSpaceLen;
            cur = p + len;
        }
        if (len == 0 && *cur != '\0') {
            len = 1;
            cur = p + 1;
        }
        while (len > 0 && lineBuf[len - 1] == ' ') {
            --len;
        }
        lineBuf[len] = '\0';

        DrawTextCentered(fb, fbW, fbH, fontIdx, rectX, rectW, y + line * lineH, lineBuf, color, shadow);
        p = cur;
    }
}

void BlitImageOpaque(uint32_t* fb, int32_t fbW, int32_t fbH, const AssetImageView& img) {
    if (!fb || !img.pixels) return;
    if (img.width == fbW && img.height == fbH) {
        memcpy(fb, img.pixels, static_cast<size_t>(fbW) * static_cast<size_t>(fbH) * 4u);
        return;
    }
    BlitImageScaled(fb, fbW, fbH, img, 0, 0, fbW, fbH, 255);
}

void BlitImage(uint32_t* fb, int32_t fbW, int32_t fbH, const AssetImageView& img,
               int32_t dstX, int32_t dstY, uint8_t opacity) {
    if (!fb || !img.pixels || opacity == 0) return;

    int32_t x0 = dstX < 0 ? 0 : dstX;
    int32_t y0 = dstY < 0 ? 0 : dstY;
    int32_t x1 = (dstX + img.width) > fbW ? fbW : (dstX + img.width);
    int32_t y1 = (dstY + img.height) > fbH ? fbH : (dstY + img.height);
    if (x0 >= x1 || y0 >= y1) return;

    for (int32_t py = y0; py < y1; ++py) {
        const uint32_t* srcRow = img.pixels + (py - dstY) * img.width + (x0 - dstX);
        uint32_t* dstRow = fb + py * fbW + x0;
        const int32_t span = x1 - x0;
        if (opacity == 255) {
            for (int32_t i = 0; i < span; ++i) {
                const uint32_t sp = srcRow[i];
                const uint32_t a = sp >> 24;
                if (a == 0) continue;
                if (a == 255u) {
                    dstRow[i] = sp;
                } else {
                    dstRow[i] = BlendArgbPixel(dstRow[i], sp, a);
                }
            }
        } else {
            for (int32_t i = 0; i < span; ++i) {
                const uint32_t sp = srcRow[i];
                const uint32_t a = ((sp >> 24) * opacity) / 255u;
                if (a == 0) continue;
                dstRow[i] = BlendArgbPixel(dstRow[i], sp, a);
            }
        }
    }
}

void BlitImageScaled(uint32_t* fb, int32_t fbW, int32_t fbH, const AssetImageView& img,
                     int32_t dstX, int32_t dstY, int32_t dstW, int32_t dstH,
                     uint8_t opacity) {
    if (!fb || !img.pixels || dstW <= 0 || dstH <= 0 || opacity == 0) return;
    if (dstW == img.width && dstH == img.height) {
        BlitImage(fb, fbW, fbH, img, dstX, dstY, opacity);
        return;
    }

    int32_t x0 = dstX < 0 ? 0 : dstX;
    int32_t y0 = dstY < 0 ? 0 : dstY;
    int32_t x1 = (dstX + dstW) > fbW ? fbW : (dstX + dstW);
    int32_t y1 = (dstY + dstH) > fbH ? fbH : (dstY + dstH);
    if (x0 >= x1 || y0 >= y1) return;

    const uint32_t stepX = (static_cast<uint32_t>(img.width) << 16) / static_cast<uint32_t>(dstW);
    const uint32_t stepY = (static_cast<uint32_t>(img.height) << 16) / static_cast<uint32_t>(dstH);
    const uint32_t maxSX = static_cast<uint32_t>(img.width - 1);
    const uint32_t maxSY = static_cast<uint32_t>(img.height - 1);

    for (int32_t py = y0; py < y1; ++py) {
        const uint32_t fy = static_cast<uint32_t>(py - dstY) * stepY;
        const uint32_t sy0 = fy >> 16;
        const uint32_t sy1 = (sy0 < maxSY) ? (sy0 + 1u) : maxSY;
        const uint32_t wy = (fy >> 8) & 0xFFu;
        const uint32_t iwy = 256u - wy;
        const uint32_t* row0 = img.pixels + sy0 * img.width;
        const uint32_t* row1 = img.pixels + sy1 * img.width;
        uint32_t* dstRow = fb + py * fbW;

        uint32_t fx = static_cast<uint32_t>(x0 - dstX) * stepX;
        for (int32_t px = x0; px < x1; ++px, fx += stepX) {
            const uint32_t sx0 = fx >> 16;
            const uint32_t sx1 = (sx0 < maxSX) ? (sx0 + 1u) : maxSX;
            const uint32_t wx = (fx >> 8) & 0xFFu;
            const uint32_t iwx = 256u - wx;

            const uint32_t c00 = row0[sx0];
            const uint32_t c10 = row0[sx1];
            const uint32_t c01 = row1[sx0];
            const uint32_t c11 = row1[sx1];

            const uint32_t w00 = (iwx * iwy) >> 8;
            const uint32_t w10 = (wx * iwy) >> 8;
            const uint32_t w01 = (iwx * wy) >> 8;
            const uint32_t w11 = (wx * wy) >> 8;

            const uint32_t a = (((c00 >> 24) * w00 + (c10 >> 24) * w10 +
                                 (c01 >> 24) * w01 + (c11 >> 24) * w11) >> 8);
            const uint32_t effA = (opacity == 255) ? a : ((a * opacity) / 255u);
            if (effA == 0) continue;

            const uint32_t r = ((((c00 >> 16) & 0xFFu) * w00 + ((c10 >> 16) & 0xFFu) * w10 +
                                 ((c01 >> 16) & 0xFFu) * w01 + ((c11 >> 16) & 0xFFu) * w11) >> 8);
            const uint32_t g = ((((c00 >> 8) & 0xFFu) * w00 + ((c10 >> 8) & 0xFFu) * w10 +
                                 ((c01 >> 8) & 0xFFu) * w01 + ((c11 >> 8) & 0xFFu) * w11) >> 8);
            const uint32_t b = (((c00 & 0xFFu) * w00 + (c10 & 0xFFu) * w10 +
                                 (c01 & 0xFFu) * w01 + (c11 & 0xFFu) * w11) >> 8);
            dstRow[px] = BlendArgbPixel(dstRow[px], PackArgb(static_cast<uint8_t>(r),
                                                             static_cast<uint8_t>(g),
                                                             static_cast<uint8_t>(b), 255u), effA);
        }
    }
}

} // namespace LegoToypadPS4
