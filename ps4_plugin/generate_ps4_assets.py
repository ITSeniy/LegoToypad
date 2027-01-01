#!/usr/bin/env python3
"""Build-time visual asset packer for LegoToypad PS4.

Generates:
  - bin/assets.pak              (QOI-compressed ARGB8888 sprites + pre-baked anti-aliased fonts)
  - generated/ps4_asset_ids.h   (fixed asset IDs shared between packer and PS4 overlay)

Requires Pillow (`pip install Pillow`).
"""

import argparse
import struct
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
from generate_ps4_catalog import (  # noqa: E402
    ASSET_ABILITY_ICON_BASE,
    ASSET_NONE,
    ASSET_PORTRAIT_BASE,
    ASSET_WORLD_LOGO_BASE,
    discover_catalog,
)

PAK_MAGIC = 0x4B50544C  # 'LTPK'
PAK_VERSION = 1
CODEC_RAW_ARGB = 0
CODEC_QOI_ARGB = 1

# Exact PS4 1280x720 pad cell sizes (1.18x Windows 900x610 kPadCells)
PAD_CELL_SIZES = [
    ("left_upper.png", 165, 160, False),
    ("Center.png", 222, 217, True),
    ("right_upper.png", 165, 160, False),
    ("left_lower_left.png", 160, 160, False),
    ("left_lower_right.png", 193, 160, False),
    ("right_lower_left.png", 193, 160, False),
    ("right_lower_right.png", 160, 160, False),
]

# Fixed UI asset IDs (0..79 reserved for UI/skins/wallpapers, 80..127 logos, 128..511 portraits, 512.. abilities)
ASSET_IDS = {
    "kAssetWallpaper0": 0,
    "kAssetWallpaper1": 1,
    "kAssetWallpaper2": 2,
    "kAssetWallpaper3": 3,
    "kAssetWallpaper4": 4,
    "kAssetWallpaper5": 5,
    "kAssetWallpaper6": 6,
    "kAssetWallpaper7": 7,
    "kAssetWordmark": 8,
    "kAssetByHarrysof": 9,
    "kAssetWorldTile": 10,
    "kAssetCharactersTile": 11,
    "kAssetSettingsTile": 12,
    "kAssetAbilitiesTile": 13,
    "kAssetBtnLoad": 14,
    "kAssetBtnMove": 15,
    "kAssetBtnClear": 16,
    "kAssetScrollBar": 17,
    "kAssetSortDefault": 18,
    "kAssetSortYear1": 19,
    "kAssetSortYear2": 20,
    "kAssetSortStarter": 21,
    "kAssetSortUser": 22,
    "kAssetSortAbilities": 23,
    "kAssetSettingsText": 24,
    "kAssetCustomBinIcon": 25,
    # DualShock 4 controller icons (26..37)
    "kAssetDs4Cross": 26,
    "kAssetDs4Circle": 27,
    "kAssetDs4Square": 28,
    "kAssetDs4Triangle": 29,
    "kAssetDs4L1": 30,
    "kAssetDs4R1": 31,
    "kAssetDs4L2": 32,
    "kAssetDs4R2": 33,
    "kAssetDs4Options": 34,
    "kAssetDs4Share": 35,
    "kAssetDs4L3": 36,
    "kAssetDs4R3": 37,
    # Pad skins (38..58: 3 skins x 7 pieces)
    "kAssetPadDefaultBase": 38,  # 38..44
    "kAssetPadOldBase": 45,      # 45..51
    "kAssetPadPlainBase": 52,    # 52..58
}


def qoi_encode_image(img: Image.Image) -> bytes:
    rgba = img.convert("RGBA")
    raw = rgba.tobytes()
    total = len(raw) // 4
    out = bytearray()
    index_r = [0] * 64
    index_g = [0] * 64
    index_b = [0] * 64
    index_a = [0] * 64
    pr, pg, pb, pa = 0, 0, 0, 255
    run = 0

    for i in range(0, len(raw), 4):
        r = raw[i]
        g = raw[i + 1]
        b = raw[i + 2]
        a = raw[i + 3]

        if r == pr and g == pg and b == pb and a == pa:
            run += 1
            if run == 62 or (i // 4) == total - 1:
                out.append(0xC0 | (run - 1))
                run = 0
        else:
            if run > 0:
                out.append(0xC0 | (run - 1))
                run = 0

            hidx = (r * 3 + g * 5 + b * 7 + a * 11) & 63
            if (index_r[hidx] == r and index_g[hidx] == g and
                    index_b[hidx] == b and index_a[hidx] == a):
                out.append(hidx)
            else:
                index_r[hidx] = r
                index_g[hidx] = g
                index_b[hidx] = b
                index_a[hidx] = a
                if a == pa:
                    vr = r - pr
                    vg = g - pg
                    vb = b - pb
                    if vr > 127:
                        vr -= 256
                    elif vr < -128:
                        vr += 256
                    if vg > 127:
                        vg -= 256
                    elif vg < -128:
                        vg += 256
                    if vb > 127:
                        vb -= 256
                    elif vb < -128:
                        vb += 256

                    vg_r = vr - vg
                    vg_b = vb - vg
                    if -2 <= vr <= 1 and -2 <= vg <= 1 and -2 <= vb <= 1:
                        out.append(0x40 | ((vr + 2) << 4) | ((vg + 2) << 2) | (vb + 2))
                    elif -32 <= vg <= 31 and -8 <= vg_r <= 7 and -8 <= vg_b <= 7:
                        out.append(0x80 | (vg + 32))
                        out.append(((vg_r + 8) << 4) | (vg_b + 8))
                    else:
                        out.append(0xFE)
                        out.append(r)
                        out.append(g)
                        out.append(b)
                else:
                    out.append(0xFF)
                    out.append(r)
                    out.append(g)
                    out.append(b)
                    out.append(a)
            pr, pg, pb, pa = r, g, b, a

    return bytes(out)


def cover_fit(img: Image.Image, target_w: int, target_h: int) -> Image.Image:
    src = img.convert("RGBA")
    scale = max(target_w / src.width, target_h / src.height)
    nw = max(target_w, int(round(src.width * scale)))
    nh = max(target_h, int(round(src.height * scale)))
    resized = src.resize((nw, nh), Image.Resampling.LANCZOS)
    left = (nw - target_w) // 2
    top = (nh - target_h) // 2
    return resized.crop((left, top, left + target_w, top + target_h))


def contain_fit(img: Image.Image, box_w: int, box_h: int) -> Image.Image:
    src = img.convert("RGBA")
    scale = min(box_w / src.width, box_h / src.height)
    nw = max(1, int(round(src.width * scale)))
    nh = max(1, int(round(src.height * scale)))
    return src.resize((nw, nh), Image.Resampling.LANCZOS)


def make_rounded_mask(w: int, h: int, radius: int, is_ellipse: bool = False) -> Image.Image:
    ss = 4
    mask = Image.new("L", (w * ss, h * ss), 0)
    draw = ImageDraw.Draw(mask)
    if is_ellipse:
        draw.ellipse((0, 0, w * ss - 1, h * ss - 1), fill=255)
    else:
        draw.rounded_rectangle((0, 0, w * ss - 1, h * ss - 1), radius=radius * ss, fill=255)
    return mask.resize((w, h), Image.Resampling.LANCZOS)


def apply_alpha_mask(img: Image.Image, mask: Image.Image) -> Image.Image:
    rgba = img.convert("RGBA")
    r, g, b, a = rgba.split()
    a_bytes = a.tobytes()
    m_bytes = mask.tobytes()
    out_a = bytes((a_bytes[i] * m_bytes[i]) // 255 for i in range(len(a_bytes)))
    rgba.putalpha(Image.frombytes("L", rgba.size, out_a))
    return rgba


def build_wallpaper(path: Path) -> Image.Image:
    im = cover_fit(Image.open(path), 1280, 720)
    scrim = Image.new("RGBA", (1280, 720), (8, 10, 16, 40))
    return Image.alpha_composite(im, scrim)


def build_pad_piece(path: Path, w: int, h: int, is_circle: bool) -> Image.Image:
    im = Image.open(path).convert("RGBA").resize((w, h), Image.Resampling.LANCZOS)
    mask = make_rounded_mask(w, h, radius=18, is_ellipse=is_circle)
    return apply_alpha_mask(im, mask)


def build_world_logo(path: Path, world_name: str) -> Image.Image:
    src = Image.open(path).convert("RGBA")
    bbox = src.getbbox()
    if bbox:
        src = src.crop(bbox)
    grow = 1.0
    low = world_name.lower()
    if "ghostbusters" in low or "scooby" in low:
        grow = 1.12
    elif "simpsons" in low:
        grow = 1.20
    box_w = min(244, int(round(224 * grow)))
    box_h = min(98, int(round(88 * grow)))
    return contain_fit(src, box_w, box_h)


def build_circular_portrait(path: Path, ring_rgb: int, diameter: int = 112) -> Image.Image:
    src = Image.open(path).convert("RGBA")
    bbox = src.getbbox()
    if bbox:
        src = src.crop(bbox)

    canvas = Image.new("RGBA", (diameter, diameter), (0, 0, 0, 0))
    bg = Image.new("RGBA", (diameter, diameter), (24, 30, 44, 210))
    circle_mask = make_rounded_mask(diameter, diameter, 0, is_ellipse=True)
    bg = apply_alpha_mask(bg, circle_mask)
    canvas = Image.alpha_composite(canvas, bg)

    target_d = int(round(diameter * 0.92))
    fitted = contain_fit(src, target_d, target_d)
    px = (diameter - fitted.width) // 2
    py = (diameter - fitted.height) // 2
    layer = Image.new("RGBA", (diameter, diameter), (0, 0, 0, 0))
    layer.paste(fitted, (px, py), fitted)
    layer = apply_alpha_mask(layer, circle_mask)
    canvas = Image.alpha_composite(canvas, layer)

    ss = 4
    gloss = Image.new("RGBA", (diameter * ss, diameter * ss), (0, 0, 0, 0))
    gdraw = ImageDraw.Draw(gloss)
    gdraw.ellipse(
        (int(diameter * ss * 0.12), int(diameter * ss * 0.05),
         int(diameter * ss * 0.88), int(diameter * ss * 0.44)),
        fill=(255, 255, 255, 36),
    )
    gloss = gloss.resize((diameter, diameter), Image.Resampling.LANCZOS)
    gloss = apply_alpha_mask(gloss, circle_mask)
    canvas = Image.alpha_composite(canvas, gloss)

    ring_img = Image.new("RGBA", (diameter * ss, diameter * ss), (0, 0, 0, 0))
    rdraw = ImageDraw.Draw(ring_img)
    rr = (ring_rgb >> 16) & 0xFF
    rg = (ring_rgb >> 8) & 0xFF
    rb = ring_rgb & 0xFF
    rdraw.ellipse((2, 2, diameter * ss - 3, diameter * ss - 3),
                  outline=(rr, rg, rb, 225), width=3 * ss)
    rdraw.ellipse((3 * ss + 1, 3 * ss + 1, diameter * ss - 3 * ss - 2, diameter * ss - 3 * ss - 2),
                  outline=(0, 0, 0, 80), width=1 * ss)
    ring_img = ring_img.resize((diameter, diameter), Image.Resampling.LANCZOS)
    canvas = Image.alpha_composite(canvas, ring_img)

    return canvas


def build_ability_icon(path: Path, box_size: int = 80) -> Image.Image:
    src = Image.open(path).convert("RGBA")
    bbox = src.getbbox()
    if bbox:
        src = src.crop(bbox)
    return contain_fit(src, box_size, box_size)


def bake_font(font_path: Path, pixel_size: int):
    font = ImageFont.truetype(str(font_path), pixel_size)
    ascent, descent = font.getmetrics()
    line_height = ascent + descent

    glyphs = []
    bitmap_blob = bytearray()
    for code in range(0x20, 0x7F):
        ch = chr(code)
        adv = max(1, int(round(font.getlength(ch))))
        bbox = font.getbbox(ch, anchor="ls")
        if bbox is None:
            glyphs.append((0, 0, 0, 0, adv, 0))
            continue
        x0, y0, x1, y1 = bbox
        gw = max(0, x1 - x0)
        gh = max(0, y1 - y0)
        if gw == 0 or gh == 0:
            glyphs.append((0, 0, 0, 0, adv, 0))
            continue

        pad = 2
        img = Image.new("L", (gw + pad * 2, gh + pad * 2), 0)
        draw = ImageDraw.Draw(img)
        draw.text((pad - x0, pad - y0), ch, fill=255, font=font, anchor="ls")
        cropped = img.crop((pad, pad, pad + gw, pad + gh))
        bmp_off = len(bitmap_blob)
        bitmap_blob.extend(cropped.tobytes())
        glyphs.append((x0, ascent + y0, gw, gh, adv, bmp_off))

    return {
        "pixel_size": pixel_size,
        "line_height": line_height,
        "ascent": ascent,
        "first_char": 0x20,
        "glyph_count": len(glyphs),
        "glyphs": glyphs,
        "bitmap": bytes(bitmap_blob),
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    parser.add_argument("--out-pak", default=str(Path(__file__).resolve().parent / "bin" / "assets.pak"))
    parser.add_argument("--out-header", default=str(Path(__file__).resolve().parent / "generated" / "ps4_asset_ids.h"))
    args = parser.parse_args()

    root = Path(args.root)
    assets_dir = root / "Assets"
    out_pak = Path(args.out_pak)
    out_header = Path(args.out_header)
    out_pak.parent.mkdir(parents=True, exist_ok=True)
    out_header.parent.mkdir(parents=True, exist_ok=True)

    franchises, entries, _veh_groups, abilities, _ab_flat, _blob = discover_catalog(root)

    max_id = max(
        max(ASSET_IDS.values()) + 7,
        ASSET_WORLD_LOGO_BASE + len(franchises),
        ASSET_PORTRAIT_BASE + len(entries),
        ASSET_ABILITY_ICON_BASE + len(abilities),
    )
    images = [None] * max_id

    def put_image(asset_id: int, img: Image.Image):
        if img is None:
            return
        qoi = qoi_encode_image(img)
        images[asset_id] = (img.width, img.height, CODEC_QOI_ARGB, qoi)

    # 1. Wallpapers (8 curated wallpapers)
    wp_candidates = [
        assets_dir / "Wallpapers" / "Background.jpg",
        assets_dir / "Wallpapers" / "Background_2.jpeg",
        assets_dir / "Wallpapers" / "Background_3.jpg",
        assets_dir / "Wallpapers" / "Background_4.jpg",
        assets_dir / "Wallpapers" / "Background_5.jpg",
        assets_dir / "Wallpapers" / "Background_6.jpg",
        assets_dir / "Wallpapers" / "Background_7.jpg",
        assets_dir / "Wallpapers" / "Background_8.jpg",
    ]
    for i, wp in enumerate(wp_candidates):
        if wp.is_file():
            put_image(ASSET_IDS[f"kAssetWallpaper{i}"], build_wallpaper(wp))

    # 2. Branding & sort badges
    if (assets_dir / "Branding" / "Lego_Toypad_Wordmark.png").is_file():
        put_image(ASSET_IDS["kAssetWordmark"],
                  contain_fit(Image.open(assets_dir / "Branding" / "Lego_Toypad_Wordmark.png"), 240, 100))
    if (assets_dir / "Branding" / "by_harrysof.png").is_file():
        put_image(ASSET_IDS["kAssetByHarrysof"],
                  contain_fit(Image.open(assets_dir / "Branding" / "by_harrysof.png"), 130, 36))

    sort_map = {
        "kAssetSortDefault": "Default_sort.png",
        "kAssetSortYear1": "Year1_sort.png",
        "kAssetSortYear2": "Year2_sort.png",
        "kAssetSortStarter": "Starter_sort.png",
        "kAssetSortUser": "User_sort.png",
        "kAssetSortAbilities": "Abilities_sort.png",
    }
    for key, fname in sort_map.items():
        p = assets_dir / "Branding" / fname
        if p.is_file():
            put_image(ASSET_IDS[key], contain_fit(Image.open(p), 170, 56))

    if (assets_dir / "custombins" / "custom_bin.png").is_file():
        put_image(ASSET_IDS["kAssetCustomBinIcon"],
                  contain_fit(Image.open(assets_dir / "custombins" / "custom_bin.png"), 84, 72))

    # 3. Tiles & Buttons
    if (assets_dir / "Tiles" / "world_tile.png").is_file():
        wt = cover_fit(Image.open(assets_dir / "Tiles" / "world_tile.png"), 264, 116)
        wt = apply_alpha_mask(wt, make_rounded_mask(264, 116, radius=14))
        put_image(ASSET_IDS["kAssetWorldTile"], wt)

    if (assets_dir / "Tiles" / "Abilities.png").is_file():
        at = cover_fit(Image.open(assets_dir / "Tiles" / "Abilities.png"), 354, 110)
        at = apply_alpha_mask(at, make_rounded_mask(354, 110, radius=14))
        put_image(ASSET_IDS["kAssetAbilitiesTile"], at)

    if (assets_dir / "Tiles" / "characters_tile.png").is_file():
        ct = Image.open(assets_dir / "Tiles" / "characters_tile.png").convert("RGBA").resize(
            (1136, 512), Image.Resampling.LANCZOS)
        ct = apply_alpha_mask(ct, make_rounded_mask(1136, 512, radius=18))
        put_image(ASSET_IDS["kAssetCharactersTile"], ct)

    if (assets_dir / "Tiles" / "Settings_tile.png").is_file():
        st = Image.open(assets_dir / "Tiles" / "Settings_tile.png").convert("RGBA").resize(
            (1136, 512), Image.Resampling.LANCZOS)
        st = apply_alpha_mask(st, make_rounded_mask(1136, 512, radius=18))
        put_image(ASSET_IDS["kAssetSettingsTile"], st)

    for key, fname in (("kAssetBtnLoad", "load.png"), ("kAssetBtnMove", "move.png"), ("kAssetBtnClear", "clear.png")):
        p = assets_dir / "Buttons" / fname
        if p.is_file():
            put_image(ASSET_IDS[key], contain_fit(Image.open(p), 50, 50))

    if (assets_dir / "Buttons" / "Scroll_Bar.png").is_file():
        sb = Image.open(assets_dir / "Buttons" / "Scroll_Bar.png").convert("RGBA").resize(
            (12, 160), Image.Resampling.LANCZOS)
        put_image(ASSET_IDS["kAssetScrollBar"], sb)

    if (assets_dir / "Buttons" / "Settings_text.png").is_file():
        put_image(ASSET_IDS["kAssetSettingsText"],
                  contain_fit(Image.open(assets_dir / "Buttons" / "Settings_text.png"), 120, 34))

    # 4. DualShock 4 Controller Icons
    ds4_dir = assets_dir / "ControllerIcons" / "DualShock4"
    ds4_map = {
        "kAssetDs4Cross": "A.png",
        "kAssetDs4Circle": "B.png",
        "kAssetDs4Square": "X.png",
        "kAssetDs4Triangle": "Y.png",
        "kAssetDs4L1": "LB.png",
        "kAssetDs4R1": "RB.png",
        "kAssetDs4L2": "LT.png",
        "kAssetDs4R2": "RT.png",
        "kAssetDs4Options": "Start.png",
        "kAssetDs4Share": "Back.png",
        "kAssetDs4L3": "LeftStickClick.png",
        "kAssetDs4R3": "RightStickClick.png",
    }
    for key, fname in ds4_map.items():
        p = ds4_dir / fname
        if p.is_file():
            put_image(ASSET_IDS[key], contain_fit(Image.open(p), 30, 30))

    # 5. Pad skins (default, Old, Plain)
    skin_bases = [
        ("default", ASSET_IDS["kAssetPadDefaultBase"]),
        ("Old", ASSET_IDS["kAssetPadOldBase"]),
        ("Plain", ASSET_IDS["kAssetPadPlainBase"]),
    ]
    for skin_name, base_id in skin_bases:
        skin_dir = assets_dir / "Pads" / skin_name
        if not skin_dir.is_dir():
            continue
        for slot_idx, (fname, w, h, is_circle) in enumerate(PAD_CELL_SIZES):
            p = skin_dir / fname
            if p.is_file():
                put_image(base_id + slot_idx, build_pad_piece(p, w, h, is_circle))

    # 6. Franchise Logos (30)
    for fr in franchises:
        if fr["logo_asset_id"] != ASSET_NONE and fr["logo_path"]:
            put_image(fr["logo_asset_id"], build_world_logo(fr["logo_path"], fr["name"]))

    # 7. Character & Vehicle Circular Portraits (315)
    for e in entries:
        if e["portrait_asset_id"] != ASSET_NONE and e["portrait_path"]:
            put_image(e["portrait_asset_id"], build_circular_portrait(e["portrait_path"], e["color"], diameter=112))

    # 8. Ability Icons (~101)
    for ab in abilities:
        if ab["icon_asset_id"] != ASSET_NONE and ab["icon_path"]:
            put_image(ab["icon_asset_id"], build_ability_icon(ab["icon_path"], box_size=80))

    # 9. Smooth Anti-Aliased Fonts (16px, 20px, 26px)
    font_path = assets_dir / "Fonts" / "sfpro.ttf"
    if not font_path.is_file():
        raise SystemExit(f"Missing font: {font_path}")
    fonts = [bake_font(font_path, sz) for sz in (16, 20, 26)]

    # Assemble binary assets.pak
    header_size = 32
    image_toc_size = len(images) * 20
    font_toc_size = len(fonts) * 24

    image_toc_off = header_size
    font_toc_off = image_toc_off + image_toc_size
    payload_cursor = font_toc_off + font_toc_size

    image_toc_bytes = bytearray()
    font_toc_bytes = bytearray()
    payload_bytes = bytearray()

    packed_images = 0
    for item in images:
        if item is None:
            image_toc_bytes.extend(struct.pack("<IIHHHHI", 0, 0, 0, 0, 0, 0, 0))
        else:
            w, h, codec, data = item
            off = payload_cursor
            payload_bytes.extend(data)
            payload_cursor += len(data)
            pad = (-payload_cursor) & 3
            if pad:
                payload_bytes.extend(b"\x00" * pad)
                payload_cursor += pad
            image_toc_bytes.extend(struct.pack("<IIHHHHI", off, len(data), w, h, codec, 0, 0))
            packed_images += 1

    for f in fonts:
        glyphs_off = payload_cursor
        for (ox, oy, gw, gh, adv, boff) in f["glyphs"]:
            payload_bytes.extend(struct.pack("<hhHHHHI", ox, oy, gw, gh, adv, 0, boff))
        payload_cursor += len(f["glyphs"]) * 16

        bmp_off = payload_cursor
        payload_bytes.extend(f["bitmap"])
        payload_cursor += len(f["bitmap"])
        pad = (-payload_cursor) & 3
        if pad:
            payload_bytes.extend(b"\x00" * pad)
            payload_cursor += pad

        font_toc_bytes.extend(struct.pack(
            "<HHHHHHIII",
            f["pixel_size"],
            f["line_height"],
            f["ascent"],
            f["first_char"],
            f["glyph_count"],
            0,
            glyphs_off,
            bmp_off,
            len(f["bitmap"]),
        ))

    header_bytes = struct.pack(
        "<IIIIIIII",
        PAK_MAGIC,
        PAK_VERSION,
        len(images),
        len(fonts),
        image_toc_off,
        font_toc_off,
        0,
        0,
    )

    pak_blob = bytes(header_bytes + image_toc_bytes + font_toc_bytes + payload_bytes)
    out_pak.write_bytes(pak_blob)

    h_lines = [
        "#pragma once",
        "",
        "#include <stdint.h>",
        "",
        "namespace LegoToypadPS4 {",
        "",
        f"constexpr uint32_t kAssetsPakMagic   = 0x{PAK_MAGIC:08X}u;",
        f"constexpr uint32_t kAssetsPakVersion = {PAK_VERSION}u;",
        "constexpr uint16_t kAssetWallpaperCount    = 8u;",
        "constexpr uint16_t kAssetPadSkinCount      = 3u;",
        f"constexpr uint16_t kAssetWorldLogoBase     = {ASSET_WORLD_LOGO_BASE}u;",
        f"constexpr uint16_t kAssetPortraitBase      = {ASSET_PORTRAIT_BASE}u;",
        f"constexpr uint16_t kAssetAbilityIconBase   = {ASSET_ABILITY_ICON_BASE}u;",
        "",
    ]
    for name, aid in ASSET_IDS.items():
        h_lines.append(f"constexpr uint16_t {name} = {aid}u;")
    h_lines.extend([
        "",
        "constexpr uint8_t kFontSmall  = 0u; // 16 px",
        "constexpr uint8_t kFontMedium = 1u; // 20 px",
        "constexpr uint8_t kFontLarge  = 2u; // 26 px",
        "",
        "} // namespace LegoToypadPS4",
        "",
    ])
    header_text = "\n".join(h_lines)
    if not out_header.exists() or out_header.read_text(encoding="utf-8") != header_text:
        out_header.write_text(header_text, encoding="utf-8")

    print(
        f"Packed {out_pak}: {packed_images} images (max_id={len(images)}) + {len(fonts)} smooth fonts = "
        f"{len(pak_blob) / (1024 * 1024):.2f} MB ({len(pak_blob)} bytes)"
    )


if __name__ == "__main__":
    main()
