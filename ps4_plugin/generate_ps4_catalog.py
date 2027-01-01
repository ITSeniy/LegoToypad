#!/usr/bin/env python3
"""Build-time catalog generator for the LegoToypad PS4 GoldHEN plugin.

Walks "All Bin Files/<Franchise>/{Characters,Vehicules}/*.bin" and emits:
  - generated/ps4_catalog.h
  - generated/ps4_catalog.cpp

Also exports discover_catalog(root) so generate_ps4_assets.py uses the exact
same franchise and entry ordering and deterministic asset IDs.

All 180-byte NFC tag dumps (~56 KB total) and franchise/character/vehicle
metadata are compiled directly into legotoypad_ps4.prx as plain static C arrays
(zero libc++ runtime dependencies, zero loose files required on the PS4).
"""

import argparse
import re
import struct
from pathlib import Path

TAG_SIZE = 180

# Fixed asset ID table bases (must match generate_ps4_assets.py).
ASSET_WORLD_LOGO_BASE = 64
ASSET_PORTRAIT_BASE = 128
ASSET_NONE = 0xFFFF

NAME_OVERRIDES = {
    # Characters
    "Finn the Human": "Finn",
    "Jake the Dog": "Jake",
    "Marceline the Vampire Queen": "Marceline",
    "Beetle Juice": "Betelgeuse",
    "Twelfth Doctor": "The Doctor",
    "Lord Voldemort": "Voldemort",
    "Owen Grady": "Owen",
    "Gandalf The Grey": "Gandalf",
    "Unkitty": "Unikitty",
    "Wicked Witch of the West": "Wicked Witch",
    # Vehicles / gadgets
    "Phychic Submarine": "Psychic Submarine",
    "Dogmo": "DOGMO",
    "Snakemo": "SNAKEMO",
    "Flyin Time Train": "Flying Time Train",
    "Saturns Sandworm": "Saturn's Sandworm",
    "Bane's Drill Diver": "Drill Driver",
    "Superman's Hover Pod": "Hover Pod",
    "Ktypton Striker": "Krypton Striker",
    "Wonderwoman's Invisible Jet": "Invisible Jet",
    "Ghost Stun 'm' Trap": "Ghost Stun 'n' Trap",
    "Blue Typhon": "Blue Typhoon",
    "One Eyed Willy Pirate Ship": "One-Eyed Willy's Pirate Ship",
    "Benny Spaceship": "Benny's Spaceship",
    "Emmet Excavator": "Emmet's Excavator",
    "Destruct-O-Mech": "Destruct-o-Mech",
    "Taunt-O-Vision": "Taunt-o-Vision",
    "Canon Bike": "Cannon Bike",
    "Bane Dig 'n' Drill": "Bane Dig 'n Drill",
    "Bane Drill 'n' Blast": "Bane Drill 'n Blast",
    "Quinn Mobile": "Quinn-mobile",
    "Gadget-O-Matic": "Gadget-o-Matic",
    "Rainbow Canon": "Rainbow Cannon",
}

CHAR_CONSTANT = bytes([
    0xB7, 0xD5, 0xD7, 0xE6, 0xE7, 0xBA, 0x3C, 0xA8,
    0xD8, 0x75, 0x47, 0x68, 0xCF, 0x23, 0xE9, 0xFE, 0xAA,
])


def rotr32(x: int, r: int) -> int:
    x &= 0xFFFFFFFF
    return ((x >> r) | (x << (32 - r))) & 0xFFFFFFFF


def dimensions_randomize(key: bytes, count: int) -> bytes:
    scrambled = 0
    for i in range(count):
        v4 = rotr32(scrambled, 25)
        v5 = rotr32(scrambled, 10)
        b = struct.unpack_from("<I", key, i * 4)[0]
        scrambled = (b + v4 + v5 - scrambled) & 0xFFFFFFFF
    return struct.pack("<I", scrambled)


def scramble(uid: bytes, count: int) -> int:
    buf = bytearray(uid + CHAR_CONSTANT)
    buf[count * 4 - 1] = 0xAA
    r = dimensions_randomize(bytes(buf), count)
    return (r[0] << 24) | (r[1] << 16) | (r[2] << 8) | r[3]


def generate_figure_key(tag: bytes) -> bytes:
    uid = bytes([tag[0], tag[1], tag[2], tag[4], tag[5], tag[6], tag[7]])
    out = bytearray()
    for n in (3, 4, 5, 6):
        out.extend(struct.pack(">I", scramble(uid, n)))
    return bytes(out)


def tea_decrypt(block8: bytes, key16: bytes) -> bytes:
    v0, v1 = struct.unpack("<II", block8)
    k0, k1, k2, k3 = struct.unpack("<IIII", key16)
    s = 0xC6EF3720
    delta = 0x9E3779B9
    for _ in range(32):
        v1 = (v1 - (((((v0 << 4) & 0xFFFFFFFF) + k2) ^ (v0 + s) ^ ((v0 >> 5) + k3)) & 0xFFFFFFFF)) & 0xFFFFFFFF
        v0 = (v0 - (((((v1 << 4) & 0xFFFFFFFF) + k0) ^ (v1 + s) ^ ((v1 >> 5) + k1)) & 0xFFFFFFFF)) & 0xFFFFFFFF
        s = (s - delta) & 0xFFFFFFFF
    return struct.pack("<II", v0, v1)


def decode_figure_id(tag: bytes) -> int:
    if len(tag) < TAG_SIZE:
        return 0
    key = generate_figure_key(tag)
    dec = tea_decrypt(tag[36 * 4 : 38 * 4], key)
    fig_num = struct.unpack("<I", dec[:4])[0]
    if fig_num < 1000:
        return fig_num
    return struct.unpack("<I", tag[36 * 4 : 37 * 4])[0]


def fnv1a(text: str) -> int:
    h = 0x811C9DC5
    for b in text.encode("utf-8"):
        h ^= b
        h = (h * 0x01000193) & 0xFFFFFFFF
    return h


def hsv_to_rgb(h: float, s: float, v: float) -> int:
    c = v * s
    x = c * (1.0 - abs((h / 60.0) % 2.0 - 1.0))
    m = v - c
    if h < 60:
        r, g, b = c, x, 0.0
    elif h < 120:
        r, g, b = x, c, 0.0
    elif h < 180:
        r, g, b = 0.0, c, x
    elif h < 240:
        r, g, b = 0.0, x, c
    elif h < 300:
        r, g, b = x, 0.0, c
    else:
        r, g, b = c, 0.0, x
    return (round((r + m) * 255) << 16) | (round((g + m) * 255) << 8) | round((b + m) * 255)


def accent_color(key: str) -> int:
    h = (((fnv1a(key) & 0xFFFFFFFF) / 4294967296.0) * 0.6180339887498949 % 1.0) * 360.0
    return hsv_to_rgb(h, 0.62, 0.96)


def clean_ascii(text: str) -> str:
    replacements = {
        "\u2019": "'",
        "\u2018": "'",
        "\u201c": '"',
        "\u201d": '"',
        "\u2013": "-",
        "\u2014": "-",
        "\u00e9": "e",
        "\u00e8": "e",
        "\u00fc": "u",
        "\u00f6": "o",
        "\u00e4": "a",
    }
    for k, v in replacements.items():
        text = text.replace(k, v)
    return "".join(ch if 0x20 <= ord(ch) <= 0x7E else " " for ch in text).strip()


def sanitize_filename(name: str) -> str:
    out = []
    for ch in clean_ascii(name):
        if ch.isalnum() or ch in "._- ":
            out.append(ch)
        else:
            out.append("_")
    return "".join(out).strip()


def normalize_stem(stem: str) -> str:
    return "".join(ch for ch in stem.lower() if ch.isalnum())


def c_escape(text: str) -> str:
    return text.replace("\\", "\\\\").replace('"', '\\"')


def parse_vehicle_stem(stem: str):
    # Expected format: "<Owner> - <1|2|3>. <Vehicle Name>"
    m = re.match(r"^.+?\s*-\s*(\d+)[.\-]\s*(.+)$", stem)
    if m:
        build_num = int(m.group(1))
        vname = m.group(2).strip()
        vname = NAME_OVERRIDES.get(vname, vname)
        return build_num, clean_ascii(vname)
    m2 = re.match(r"^(\d+)[.\-]\s*(.+)$", stem)
    if m2:
        build_num = int(m2.group(1))
        vname = m2.group(2).strip()
        vname = NAME_OVERRIDES.get(vname, vname)
        return build_num, clean_ascii(vname)
    return 1, clean_ascii(NAME_OVERRIDES.get(stem, stem))


def find_image_files(directory: Path):
    out = []
    if directory and directory.is_dir():
        for child in directory.iterdir():
            if child.is_file() and child.suffix.lower() in (".png", ".jpg", ".jpeg"):
                if child.stat().st_size > 0:
                    out.append(child)
    return sorted(out, key=lambda p: p.name.casefold())


def match_portrait(bin_file: Path, png_by_stem: dict, png_by_norm: dict):
    p = png_by_stem.get(bin_file.stem)
    if p is not None:
        return p
    cands = png_by_norm.get(normalize_stem(bin_file.stem), [])
    if len(cands) == 1:
        return cands[0]
    return None


def discover_catalog(root: Path):
    bins_root = root / "All Bin Files"
    if not bins_root.is_dir():
        raise SystemExit(f"Missing folder: {bins_root}")

    franchises = []
    entries = []
    blob = bytearray()

    for world_dir in sorted([p for p in bins_root.iterdir() if p.is_dir()], key=lambda p: p.name.lower()):
        world_name = clean_ascii(world_dir.name)
        world_color = accent_color("world:" + world_name)
        first_entry = len(entries)
        char_count = 0
        veh_count = 0

        logo_imgs = find_image_files(world_dir / "Logo")
        logo_path = logo_imgs[0] if logo_imgs else None

        chars_dir = world_dir / "Characters"
        if chars_dir.is_dir():
            char_imgs = find_image_files(chars_dir)
            by_stem = {p.stem: p for p in char_imgs}
            by_norm = {}
            for p in char_imgs:
                by_norm.setdefault(normalize_stem(p.stem), []).append(p)

            for bf in sorted(chars_dir.glob("*.bin"), key=lambda p: p.stem.lower()):
                raw = bf.read_bytes()
                if len(raw) != TAG_SIZE:
                    continue
                disp = clean_ascii(NAME_OVERRIDES.get(bf.stem, bf.stem))
                fig_id = decode_figure_id(raw)
                portrait_path = match_portrait(bf, by_stem, by_norm)
                entry_idx = len(entries)
                entries.append({
                    "name": disp,
                    "save": "",
                    "id": fig_id,
                    "color": accent_color("char:" + world_name + ":" + disp),
                    "franchise": len(franchises),
                    "is_vehicle": 0,
                    "build": 0,
                    "offset": len(blob),
                    "portrait_path": portrait_path,
                    "portrait_asset_id": (ASSET_PORTRAIT_BASE + entry_idx) if portrait_path else ASSET_NONE,
                })
                blob.extend(raw)
                char_count += 1

        vehs_dir = world_dir / "Vehicules"
        if vehs_dir.is_dir():
            veh_imgs = find_image_files(vehs_dir)
            by_stem = {p.stem: p for p in veh_imgs}
            by_norm = {}
            for p in veh_imgs:
                by_norm.setdefault(normalize_stem(p.stem), []).append(p)

            for bf in sorted(vehs_dir.glob("*.bin"), key=lambda p: p.stem.lower()):
                raw = bf.read_bytes()
                if len(raw) != TAG_SIZE:
                    continue
                build_num, disp = parse_vehicle_stem(bf.stem)
                fig_id = decode_figure_id(raw)
                save_name = sanitize_filename(bf.name)
                portrait_path = match_portrait(bf, by_stem, by_norm)
                entry_idx = len(entries)
                entries.append({
                    "name": disp,
                    "save": save_name,
                    "id": fig_id,
                    "color": accent_color("veh:" + world_name + ":" + disp),
                    "franchise": len(franchises),
                    "is_vehicle": 1,
                    "build": min(build_num, 255),
                    "offset": len(blob),
                    "portrait_path": portrait_path,
                    "portrait_asset_id": (ASSET_PORTRAIT_BASE + entry_idx) if portrait_path else ASSET_NONE,
                })
                blob.extend(raw)
                veh_count += 1

        if char_count + veh_count > 0:
            fr_idx = len(franchises)
            franchises.append({
                "name": world_name,
                "color": world_color,
                "first": first_entry,
                "count": char_count + veh_count,
                "chars": char_count,
                "vehs": veh_count,
                "logo_path": logo_path,
                "logo_asset_id": (ASSET_WORLD_LOGO_BASE + fr_idx) if logo_path else ASSET_NONE,
            })

    return franchises, entries, blob


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    parser.add_argument("--out", default=str(Path(__file__).resolve().parent / "generated"))
    args = parser.parse_args()

    root = Path(args.root)
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)

    franchises, entries, blob = discover_catalog(root)

    header_text = """#pragma once

#include <stddef.h>
#include <stdint.h>

namespace LegoToypadPS4 {

constexpr uint16_t kCatalogAssetNone = 0xFFFFu;

struct Ps4CatalogEntry {
    const char* name;
    const char* saveFileName;
    uint32_t    figureId;
    uint32_t    colorRgb;
    uint16_t    franchiseIndex;
    uint16_t    portraitAssetId;
    uint8_t     isVehicle;
    uint8_t     buildNum;
    uint32_t    tagOffset;
};

struct Ps4Franchise {
    const char* name;
    uint32_t    colorRgb;
    uint16_t    firstEntry;
    uint16_t    entryCount;
    uint16_t    charCount;
    uint16_t    vehicleCount;
    uint16_t    logoAssetId;
};

extern const uint8_t         kCatalogTagBlob[];
extern const size_t          kCatalogTagBlobSize;
extern const Ps4CatalogEntry kCatalogEntries[];
extern const size_t          kCatalogEntryCount;
extern const Ps4Franchise    kCatalogFranchises[];
extern const size_t          kCatalogFranchiseCount;

const Ps4CatalogEntry* FindCatalogEntryById(uint32_t figureId);

} // namespace LegoToypadPS4
"""

    cpp_lines = [
        '#include "ps4_catalog.h"',
        "",
        "namespace LegoToypadPS4 {",
        "",
        f"const uint8_t kCatalogTagBlob[{len(blob)}] = {{",
    ]

    for i in range(0, len(blob), 18):
        chunk = blob[i : i + 18]
        cpp_lines.append("    " + ",".join(f"0x{b:02X}" for b in chunk) + ",")
    cpp_lines.append("};")
    cpp_lines.append(f"const size_t kCatalogTagBlobSize = {len(blob)}u;")
    cpp_lines.append("")

    cpp_lines.append(f"const Ps4CatalogEntry kCatalogEntries[{len(entries)}] = {{")
    for e in entries:
        cpp_lines.append(
            f'    {{"{c_escape(e["name"])}", "{c_escape(e["save"])}", '
            f'{e["id"]}u, 0x{e["color"]:06X}u, {e["franchise"]}u, '
            f'{e["portrait_asset_id"]}u, {e["is_vehicle"]}u, '
            f'{e["build"]}u, {e["offset"]}u}},'
        )
    cpp_lines.append("};")
    cpp_lines.append(f"const size_t kCatalogEntryCount = {len(entries)}u;")
    cpp_lines.append("")

    cpp_lines.append(f"const Ps4Franchise kCatalogFranchises[{len(franchises)}] = {{")
    for f in franchises:
        cpp_lines.append(
            f'    {{"{c_escape(f["name"])}", 0x{f["color"]:06X}u, '
            f'{f["first"]}u, {f["count"]}u, {f["chars"]}u, '
            f'{f["vehs"]}u, {f["logo_asset_id"]}u}},'
        )
    cpp_lines.append("};")
    cpp_lines.append(f"const size_t kCatalogFranchiseCount = {len(franchises)}u;")
    cpp_lines.append("")

    cpp_lines.extend([
        "const Ps4CatalogEntry* FindCatalogEntryById(uint32_t figureId) {",
        "    if (figureId == 0) {",
        "        return nullptr;",
        "    }",
        "    for (size_t i = 0; i < kCatalogEntryCount; ++i) {",
        "        if (kCatalogEntries[i].figureId == figureId) {",
        "            return &kCatalogEntries[i];",
        "        }",
        "    }",
        "    return nullptr;",
        "}",
        "",
        "} // namespace LegoToypadPS4",
        "",
    ])

    header_path = out_dir / "ps4_catalog.h"
    cpp_path = out_dir / "ps4_catalog.cpp"
    cpp_text = "\n".join(cpp_lines)

    if not header_path.exists() or header_path.read_text(encoding="utf-8") != header_text:
        header_path.write_text(header_text, encoding="utf-8")
    if not cpp_path.exists() or cpp_path.read_text(encoding="utf-8") != cpp_text:
        cpp_path.write_text(cpp_text, encoding="utf-8")

    missing_portraits = sum(1 for e in entries if e["portrait_asset_id"] == ASSET_NONE)
    missing_logos = sum(1 for f in franchises if f["logo_asset_id"] == ASSET_NONE)
    print(
        f"Generated PS4 catalog: {len(franchises)} franchises ({missing_logos} missing logos), "
        f"{len(entries)} tags ({missing_portraits} missing portraits, {len(blob)} bytes)"
    )


if __name__ == "__main__":
    main()
