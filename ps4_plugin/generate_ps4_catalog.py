#!/usr/bin/env python3
"""Build-time catalog generator for the LegoToypad PS4 GoldHEN plugin.

Walks:
  - All Bin Files/<Franchise>/{Characters,Vehicules,Logo}
  - vehicles.csv   (multi-build vehicle family grouping)
  - abilities.csv  (character/vehicle abilities)
  - Assets/Abilities/<Section>/*.png (ability icons + section tags)

Emits:
  - generated/ps4_catalog.h
  - generated/ps4_catalog.cpp

Also exports discover_catalog(root) so generate_ps4_assets.py uses the exact
same franchise, entry, and ability ordering and deterministic asset IDs.
"""

import argparse
import csv
import re
import struct
from pathlib import Path

TAG_SIZE = 180

# Fixed asset ID table bases (must match generate_ps4_assets.py).
ASSET_WORLD_LOGO_BASE = 80
ASSET_PORTRAIT_BASE = 128
ASSET_ABILITY_ICON_BASE = 512
ASSET_NONE = 0xFFFF

YEAR1_FRANCHISES = {
    "DC Comics", "The LEGO Movie", "The Lord of the Rings", "Back to the Future",
    "Portal 2", "The Simpsons", "Jurassic World", "Scooby-Doo!",
    "Legends of Chima", "The Wizard of Oz", "Doctor Who", "Ninjago",
    "Ghostbusters", "Midway Arcade",
}

YEAR2_FRANCHISES = {
    "DC Comics", "Ghostbusters 2016", "Adventure Time", "Mission Impossible",
    "Harry Potter", "The A-Team", "Fantastic Beasts and Where to Find Them",
    "Sonic the Hedgehog", "Gremlins", "E.T. the Extra-Terrestrial",
    "The LEGO Batman Movie", "Knight Rider", "The Goonies", "LEGO City Undercover",
    "The Powerpuff Girls", "Teen Titans Go!", "Beetlejuice",
}

ABILITY_SECTION_MAP = {
    "common": 1,
    "uncommon": 2,
    "exclusive": 3,
    "vehicular": 4,
    "one": 5,
}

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

ABILITY_NAME_OVERRIDES = {
    "8-Legged Stalker": "6-Legged Stalker",
    "Lock 'n' Laser Jet": "The Joker's Lock 'n' Laser Jet",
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


def fold_name(s: str) -> str:
    s = s.strip().lower()
    s = re.sub(r"^the\s+", "", s)
    return re.sub(r"[^a-z0-9]+", "", s)


def c_escape(text: str) -> str:
    return text.replace("\\", "\\\\").replace('"', '\\"')


def split_vehicle_stem(stem: str):
    m = re.match(r"^(.+?)\s*-\s*(\d+)[.\-]\s*(.+)$", stem)
    if m:
        return m.group(1).strip(), int(m.group(2)), m.group(3).strip()
    m2 = re.match(r"^(\d+)[.\-]\s*(.+)$", stem)
    if m2:
        return None, int(m2.group(1)), m2.group(2).strip()
    return None, 1, stem.strip()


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


def load_vehicle_families(csv_path: Path):
    families = {}
    if not csv_path.is_file():
        return families
    with open(csv_path, "r", newline="", encoding="utf-8") as fp:
        reader = csv.reader(fp)
        next(reader, None)
        for row in reader:
            if len(row) < 5:
                continue
            world, character, _build, vehicle, family = row[:5]
            families.setdefault(world.strip().casefold(), {})[vehicle.strip().casefold()] = (
                character.strip(),
                family.strip(),
            )
    return families


def load_abilities_csv(csv_path: Path):
    rows = []
    if not csv_path.is_file():
        return rows
    with open(csv_path, "r", newline="", encoding="utf-8") as fp:
        reader = csv.DictReader(fp)
        for row in reader:
            entity = (row.get("Entity") or "").strip()
            ab_field = (row.get("Abilities") or "").strip()
            if not entity or not ab_field:
                continue
            abs_list = [a.strip() for a in ab_field.split(",") if a.strip()]
            if abs_list:
                rows.append((entity, abs_list))
    return rows


def ability_section_id(folder_name: str) -> int:
    f = folder_name.strip().casefold()
    for prefix, sid in ABILITY_SECTION_MAP.items():
        if f.startswith(prefix):
            return sid
    return 0


def parse_entity_hint(raw: str):
    m = re.match(r"^(.*)\s\(([^)]+)\)\s*$", raw.strip())
    if m:
        return m.group(1).strip(), m.group(2).strip()
    return raw.strip(), None


def ability_short_name(name: str) -> str:
    return clean_ascii(re.sub(r"\s+Ability$", "", name).strip())


def discover_catalog(root: Path):
    bins_root = root / "All Bin Files"
    if not bins_root.is_dir():
        raise SystemExit(f"Missing folder: {bins_root}")

    vehicle_families = load_vehicle_families(root / "vehicles.csv")

    franchises = []
    entries = []
    veh_groups = []
    blob = bytearray()

    for world_dir in sorted([p for p in bins_root.iterdir() if p.is_dir()], key=lambda p: p.name.casefold()):
        world_name = clean_ascii(world_dir.name)
        world_color = accent_color("world:" + world_name)
        fr_idx = len(franchises)
        first_entry = len(entries)
        first_vg = len(veh_groups)
        char_count = 0
        veh_count = 0

        logo_imgs = find_image_files(world_dir / "Logo")
        logo_path = logo_imgs[0] if logo_imgs else None

        # 1. Characters
        chars_dir = world_dir / "Characters"
        if chars_dir.is_dir():
            char_imgs = find_image_files(chars_dir)
            by_stem = {p.stem: p for p in char_imgs}
            by_norm = {}
            for p in char_imgs:
                by_norm.setdefault(normalize_stem(p.stem), []).append(p)

            for bf in sorted(chars_dir.glob("*.bin"), key=lambda p: p.stem.casefold()):
                raw = bf.read_bytes()
                if len(raw) != TAG_SIZE:
                    continue
                disp = clean_ascii(NAME_OVERRIDES.get(bf.stem, bf.stem))
                fig_id = decode_figure_id(raw)
                portrait_path = match_portrait(bf, by_stem, by_norm)
                entry_idx = len(entries)
                entries.append({
                    "name": disp,
                    "raw_name": bf.stem,
                    "world_name": world_name,
                    "save": "",
                    "id": fig_id,
                    "color": accent_color("char:" + world_name + ":" + disp),
                    "franchise": fr_idx,
                    "is_vehicle": 0,
                    "build": 0,
                    "offset": len(blob),
                    "portrait_path": portrait_path,
                    "portrait_asset_id": (ASSET_PORTRAIT_BASE + entry_idx) if portrait_path else ASSET_NONE,
                    "abilities": [],
                })
                blob.extend(raw)
                char_count += 1

        # 2. Vehicles grouped by (owner, family) from vehicles.csv, sorted by build 1..3
        vehs_dir = world_dir / "Vehicules"
        if vehs_dir.is_dir():
            veh_imgs = find_image_files(vehs_dir)
            by_stem = {p.stem: p for p in veh_imgs}
            by_norm = {}
            for p in veh_imgs:
                by_norm.setdefault(normalize_stem(p.stem), []).append(p)

            world_fams = vehicle_families.get(world_dir.name.casefold(), {})
            grouped = {}

            for bf in sorted(vehs_dir.glob("*.bin"), key=lambda p: p.stem.casefold()):
                raw = bf.read_bytes()
                if len(raw) != TAG_SIZE:
                    continue
                owner, build_num, raw_vname = split_vehicle_stem(bf.stem)
                owner_key = owner.casefold() if owner else ""
                family = raw_vname
                owned = world_fams.get(raw_vname.casefold())
                if owned is not None and (not owner_key or owned[0].casefold() == owner_key):
                    family = owned[1]

                gkey = (owner_key, family.casefold())
                if gkey not in grouped:
                    grouped[gkey] = {
                        "base": clean_ascii(NAME_OVERRIDES.get(family, family)),
                        "builds": [],
                    }
                grouped[gkey]["builds"].append({
                    "bf": bf,
                    "raw": raw,
                    "build": min(build_num, 255),
                    "raw_name": raw_vname,
                    "disp": clean_ascii(NAME_OVERRIDES.get(raw_vname, raw_vname)),
                    "portrait_path": match_portrait(bf, by_stem, by_norm),
                })

            for gkey in sorted(grouped.keys()):
                grp = grouped[gkey]
                grp["builds"].sort(key=lambda b: b["build"])
                grp_first_entry = len(entries)
                for b in grp["builds"]:
                    entry_idx = len(entries)
                    fig_id = decode_figure_id(b["raw"])
                    save_name = sanitize_filename(b["bf"].name)
                    entries.append({
                        "name": b["disp"],
                        "raw_name": b["raw_name"],
                        "world_name": world_name,
                        "save": save_name,
                        "id": fig_id,
                        "color": accent_color("veh:" + world_name + ":" + b["disp"]),
                        "franchise": fr_idx,
                        "is_vehicle": 1,
                        "build": b["build"],
                        "offset": len(blob),
                        "portrait_path": b["portrait_path"],
                        "portrait_asset_id": (ASSET_PORTRAIT_BASE + entry_idx) if b["portrait_path"] else ASSET_NONE,
                        "abilities": [],
                    })
                    blob.extend(b["raw"])
                    veh_count += 1
                veh_groups.append({
                    "base": grp["base"],
                    "franchise": fr_idx,
                    "first_entry": grp_first_entry,
                    "build_count": len(grp["builds"]),
                })

        if char_count + veh_count > 0:
            ymask = 0
            if world_dir.name in YEAR1_FRANCHISES or world_name in YEAR1_FRANCHISES:
                ymask |= 1
            if world_dir.name in YEAR2_FRANCHISES or world_name in YEAR2_FRANCHISES:
                ymask |= 2
            franchises.append({
                "name": world_name,
                "color": world_color,
                "first": first_entry,
                "count": char_count + veh_count,
                "chars": char_count,
                "vehs": veh_count,
                "first_vg": first_vg,
                "vg_count": len(veh_groups) - first_vg,
                "year_mask": ymask,
                "logo_path": logo_path,
                "logo_asset_id": (ASSET_WORLD_LOGO_BASE + fr_idx) if logo_path else ASSET_NONE,
            })

    # 3. Match abilities.csv onto entries (same algorithm as Windows generate_assets.py)
    ability_rows = load_abilities_csv(root / "abilities.csv")
    entity_index = {}
    for e in entries:
        for nm in {e["name"], e["raw_name"]}:
            entity_index.setdefault(fold_name(nm), []).append(e)

    def resolve_hint(base: str, hint: str):
        cands = entity_index.get(fold_name(base), [])
        exact = [c for c in cands if fold_name(c["world_name"]) == fold_name(hint)]
        if exact:
            return exact
        return [c for c in cands if fold_name(hint) in fold_name(c["world_name"]) or fold_name(c["world_name"]) in fold_name(hint)]

    claimed = {}
    for entity, _abs in ability_rows:
        aliased = ABILITY_NAME_OVERRIDES.get(entity, entity)
        if fold_name(aliased) in entity_index:
            continue
        base, hint = parse_entity_hint(aliased)
        if hint:
            for c in resolve_hint(base, hint):
                claimed.setdefault(fold_name(base), set()).add(fold_name(c["world_name"]))

    used_ability_names = set()
    for entity, abs_list in ability_rows:
        aliased = ABILITY_NAME_OVERRIDES.get(entity, entity)
        targets = None
        if fold_name(aliased) in entity_index:
            targets = entity_index[fold_name(aliased)]
        else:
            base, hint = parse_entity_hint(aliased)
            cands = entity_index.get(fold_name(base), [])
            if not cands:
                targets = []
            elif hint:
                targets = resolve_hint(base, hint) or None
            else:
                worlds_seen = {c["world_name"] for c in cands}
                if len(worlds_seen) == 1:
                    targets = cands
                else:
                    rem = [c for c in cands if fold_name(c["world_name"]) not in claimed.get(fold_name(base), set())]
                    targets = rem if len({c["world_name"] for c in rem}) == 1 else None
        if not targets:
            continue
        for e in targets:
            e["abilities"] = list(abs_list)
            used_ability_names.update(abs_list)

    # Scan Assets/Abilities/<Section>/*.png
    ab_root = root / "Assets" / "Abilities"
    icon_by_norm = {}
    section_by_norm = {}
    icon_names = []
    if ab_root.is_dir():
        for p in sorted(ab_root.rglob("*"), key=lambda x: str(x).casefold()):
            if p.is_file() and p.suffix.lower() in (".png", ".jpg", ".jpeg") and p.stat().st_size > 0:
                icon_names.append(p.stem)
                nkey = normalize_stem(p.stem)
                icon_by_norm.setdefault(nkey, p)
                sid = ability_section_id(p.parent.name)
                if sid:
                    section_by_norm.setdefault(nkey, sid)

    # Build deduplicated ability catalog (merge "Foo" and "Foo Ability" cleanly by short name)
    by_short = {}
    for raw_ab in sorted(used_ability_names | set(icon_names), key=lambda n: n.casefold()):
        sn = ability_short_name(raw_ab)
        key = sn.casefold()
        if key not in by_short:
            icon_p = icon_by_norm.get(normalize_stem(raw_ab)) or icon_by_norm.get(normalize_stem(sn))
            sec = section_by_norm.get(normalize_stem(raw_ab)) or section_by_norm.get(normalize_stem(sn), 0)
            by_short[key] = {
                "name": sn,
                "section": sec,
                "icon_path": icon_p,
                "color": accent_color("ability:" + sn),
            }
        else:
            if by_short[key]["icon_path"] is None:
                icon_p = icon_by_norm.get(normalize_stem(raw_ab)) or icon_by_norm.get(normalize_stem(sn))
                if icon_p:
                    by_short[key]["icon_path"] = icon_p
            if by_short[key]["section"] == 0:
                sec = section_by_norm.get(normalize_stem(raw_ab)) or section_by_norm.get(normalize_stem(sn), 0)
                if sec:
                    by_short[key]["section"] = sec

    abilities = []
    ab_idx_by_key = {}
    for idx, key in enumerate(sorted(by_short.keys())):
        ab = by_short[key]
        ab["icon_asset_id"] = (ASSET_ABILITY_ICON_BASE + idx) if ab["icon_path"] else ASSET_NONE
        abilities.append(ab)
        ab_idx_by_key[key] = idx

    entry_ab_flat = []
    for e in entries:
        e["ab_offset"] = len(entry_ab_flat)
        seen = set()
        for raw_ab in e["abilities"]:
            k = ability_short_name(raw_ab).casefold()
            if k in ab_idx_by_key and ab_idx_by_key[k] not in seen:
                seen.add(ab_idx_by_key[k])
                entry_ab_flat.append(ab_idx_by_key[k])
        e["ab_count"] = len(entry_ab_flat) - e["ab_offset"]

    return franchises, entries, veh_groups, abilities, entry_ab_flat, blob


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    parser.add_argument("--out", default=str(Path(__file__).resolve().parent / "generated"))
    args = parser.parse_args()

    root = Path(args.root)
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)

    franchises, entries, veh_groups, abilities, entry_ab_flat, blob = discover_catalog(root)

    header_text = """#pragma once

#include <stddef.h>
#include <stdint.h>

namespace LegoToypadPS4 {

constexpr uint16_t kCatalogAssetNone = 0xFFFFu;

constexpr uint8_t kYearMaskYear1 = 0x01u;
constexpr uint8_t kYearMaskYear2 = 0x02u;

// Ability section IDs (0 = Uncategorized / All)
constexpr uint8_t kAbilitySecAll       = 0u;
constexpr uint8_t kAbilitySecCommon    = 1u;
constexpr uint8_t kAbilitySecUncommon  = 2u;
constexpr uint8_t kAbilitySecExclusive = 3u;
constexpr uint8_t kAbilitySecVehicular = 4u;
constexpr uint8_t kAbilitySecOneTimed  = 5u;

struct Ps4CatalogEntry {
    const char* name;
    const char* saveFileName;
    uint32_t    figureId;
    uint32_t    colorRgb;
    uint16_t    franchiseIndex;
    uint16_t    portraitAssetId;
    uint16_t    abilityOffset;
    uint8_t     abilityCount;
    uint8_t     isVehicle;
    uint8_t     buildNum;
    uint32_t    tagOffset;
};

struct Ps4VehicleGroup {
    const char* baseName;
    uint16_t    franchiseIndex;
    uint16_t    firstEntry;
    uint8_t     buildCount;
};

struct Ps4Franchise {
    const char* name;
    uint32_t    colorRgb;
    uint16_t    firstEntry;
    uint16_t    entryCount;
    uint16_t    charCount;
    uint16_t    vehicleCount;
    uint16_t    firstVehGroup;
    uint16_t    vehGroupCount;
    uint16_t    logoAssetId;
    uint8_t     yearMask;
};

struct Ps4Ability {
    const char* name;
    uint32_t    colorRgb;
    uint16_t    iconAssetId;
    uint8_t     sectionId;
};

extern const uint8_t         kCatalogTagBlob[];
extern const size_t          kCatalogTagBlobSize;
extern const Ps4CatalogEntry kCatalogEntries[];
extern const size_t          kCatalogEntryCount;
extern const Ps4VehicleGroup kCatalogVehicleGroups[];
extern const size_t          kCatalogVehicleGroupCount;
extern const Ps4Franchise    kCatalogFranchises[];
extern const size_t          kCatalogFranchiseCount;
extern const Ps4Ability      kCatalogAbilities[];
extern const size_t          kCatalogAbilityCount;
extern const uint16_t        kCatalogEntryAbilities[];
extern const size_t          kCatalogEntryAbilityCount;

const Ps4CatalogEntry* FindCatalogEntryById(uint32_t figureId);
int32_t FindCatalogEntryIndexById(uint32_t figureId);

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
            f'{e["portrait_asset_id"]}u, {e["ab_offset"]}u, {e["ab_count"]}u, '
            f'{e["is_vehicle"]}u, {e["build"]}u, {e["offset"]}u}},'
        )
    cpp_lines.append("};")
    cpp_lines.append(f"const size_t kCatalogEntryCount = {len(entries)}u;")
    cpp_lines.append("")

    cpp_lines.append(f"const Ps4VehicleGroup kCatalogVehicleGroups[{len(veh_groups)}] = {{")
    for g in veh_groups:
        cpp_lines.append(
            f'    {{"{c_escape(g["base"])}", {g["franchise"]}u, {g["first_entry"]}u, {g["build_count"]}u}},'
        )
    cpp_lines.append("};")
    cpp_lines.append(f"const size_t kCatalogVehicleGroupCount = {len(veh_groups)}u;")
    cpp_lines.append("")

    cpp_lines.append(f"const Ps4Franchise kCatalogFranchises[{len(franchises)}] = {{")
    for f in franchises:
        cpp_lines.append(
            f'    {{"{c_escape(f["name"])}", 0x{f["color"]:06X}u, '
            f'{f["first"]}u, {f["count"]}u, {f["chars"]}u, {f["vehs"]}u, '
            f'{f["first_vg"]}u, {f["vg_count"]}u, {f["logo_asset_id"]}u, {f["year_mask"]}u}},'
        )
    cpp_lines.append("};")
    cpp_lines.append(f"const size_t kCatalogFranchiseCount = {len(franchises)}u;")
    cpp_lines.append("")

    cpp_lines.append(f"const Ps4Ability kCatalogAbilities[{len(abilities)}] = {{")
    for a in abilities:
        cpp_lines.append(
            f'    {{"{c_escape(a["name"])}", 0x{a["color"]:06X}u, {a["icon_asset_id"]}u, {a["section"]}u}},'
        )
    cpp_lines.append("};")
    cpp_lines.append(f"const size_t kCatalogAbilityCount = {len(abilities)}u;")
    cpp_lines.append("")

    ab_flat_arr = entry_ab_flat if entry_ab_flat else [0]
    cpp_lines.append(f"const uint16_t kCatalogEntryAbilities[{len(ab_flat_arr)}] = {{")
    for i in range(0, len(ab_flat_arr), 16):
        chunk = ab_flat_arr[i : i + 16]
        cpp_lines.append("    " + ",".join(f"{v}u" for v in chunk) + ",")
    cpp_lines.append("};")
    cpp_lines.append(f"const size_t kCatalogEntryAbilityCount = {len(entry_ab_flat)}u;")
    cpp_lines.append("")

    cpp_lines.extend([
        "int32_t FindCatalogEntryIndexById(uint32_t figureId) {",
        "    if (figureId == 0) {",
        "        return -1;",
        "    }",
        "    for (size_t i = 0; i < kCatalogEntryCount; ++i) {",
        "        if (kCatalogEntries[i].figureId == figureId) {",
        "            return static_cast<int32_t>(i);",
        "        }",
        "    }",
        "    return -1;",
        "}",
        "",
        "const Ps4CatalogEntry* FindCatalogEntryById(uint32_t figureId) {",
        "    const int32_t idx = FindCatalogEntryIndexById(figureId);",
        "    return idx >= 0 ? &kCatalogEntries[idx] : nullptr;",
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

    ab_icons = sum(1 for a in abilities if a["icon_asset_id"] != ASSET_NONE)
    with_ab = sum(1 for e in entries if e["ab_count"] > 0)
    print(
        f"Generated PS4 catalog: {len(franchises)} franchises, {len(entries)} tags, "
        f"{len(veh_groups)} vehicle groups, {len(abilities)} abilities ({ab_icons} icons, {with_ab} entries tagged)"
    )


if __name__ == "__main__":
    main()
