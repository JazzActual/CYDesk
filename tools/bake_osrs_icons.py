#!/usr/bin/env python3
"""Download OSRS skill / item / boss PNGs and emit RGB565 PROGMEM arrays.

Sources (host-side bake only — never on the ESP32 cadence):
  - Skills: oldschool.runescape.wiki `*_icon.png` (Jagex interface art on wiki)
  - Items: chisel.weirdgloop.org static sprites by id (fallback: Jagex obj_sprite)
  - Bosses: wiki monster / raid icons, mapped to hiscores activity names

    local/venv/bin/python -I tools/bake_osrs_icons.py
"""
from __future__ import annotations

import io
import json
import re
import sys
import urllib.parse
import urllib.request
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
OUT_H = ROOT / "src" / "osrs_icon_data.h"
OUT_CPP = ROOT / "src" / "osrs_icon_data.cpp"
CACHE = ROOT / "local" / "osrs_icon_cache"

UA = {"User-Agent": "CYDesk-icon-bake/0.1 (contact: cydesk.local)"}
BG = (0x0A, 0x10, 0x18)
# RGB565 magenta chroma key — draw code skips these so the vignette shows through.
CHROMA565 = 0xF81F

# SkillId order must match src/osrs_helpers.h
SKILLS = [
    "Attack",
    "Defence",
    "Strength",
    "Hitpoints",
    "Ranged",
    "Prayer",
    "Magic",
    "Cooking",
    "Woodcutting",
    "Fletching",
    "Fishing",
    "Firemaking",
    "Crafting",
    "Smithing",
    "Mining",
    "Herblore",
    "Agility",
    "Thieving",
    "Slayer",
    "Farming",
    "Runecraft",
    "Hunter",
    "Construction",
    "Sailing",
]

# Popular GE ids to bake (watchlist may use any of these; others → letter).
ITEMS = [
    4151,   # Abyssal whip
    11802,  # Armadyl godsword
    11804,  # Bandos godsword
    11806,  # Saradomin godsword
    11808,  # Zamorak godsword
    12924,  # Toxic blowpipe (uncharged naming varies; sprite id still works)
    20997,  # Twisted bow
    21003,  # Elder maul
    21006,  # Kodai wand
    21018,  # Ancestral hat
    22324,  # Ghrazi rapier
    22325,  # Scythe of vitur
    22326,  # Justiciar faceguard
    22978,  # Dragon hunter lance
    24417,  # Inquisitor's mace
    25870,  # Bow of faerdhinen
    26219,  # Osmumten's fang
    27277,  # Tumeken's shadow
]

# Hiscores activity name (or substring) → wiki File title.
BOSSES = [
    ("Zulrah", "File:Zulrah icon.png"),
    ("Vorkath", "File:Vorkath icon.png"),
    ("Callisto", "File:Callisto icon.png"),
    ("Vet'ion", "File:Vet'ion icon.png"),
    ("Vetion", "File:Vet'ion icon.png"),
    ("General Graardor", "File:General Graardor icon.png"),
    ("Kree'arra", "File:Kree'arra icon.png"),
    ("Commander Zilyana", "File:Commander Zilyana icon.png"),
    ("K'ril Tsutsaroth", "File:K'ril Tsutsaroth icon.png"),
    ("Chaos Elemental", "File:Chaos Elemental icon.png"),
    ("King Black Dragon", "File:King Black Dragon icon.png"),
    ("Abyssal Sire", "File:Abyssal Sire icon.png"),
    ("Cerberus", "File:Cerberus icon.png"),
    ("Theatre of Blood", "File:Verzik Vitur icon.png"),
    ("Chambers of Xeric", "File:Great Olm icon.png"),
    ("Tombs of Amascut", "File:Tumeken's Warden icon.png"),
    ("The Nightmare", "File:The Nightmare icon.png"),
    ("Phosani's Nightmare", "File:Phosani's Nightmare icon.png"),
    ("Nex", "File:Nex icon.png"),
    ("Duke Sucellus", "File:Duke Sucellus icon.png"),
    ("The Leviathan", "File:The Leviathan icon.png"),
    ("The Whisperer", "File:The Whisperer icon.png"),
    ("Vardorvis", "File:Vardorvis icon.png"),
]


def fetch(url: str) -> bytes:
    req = urllib.request.Request(url, headers=UA)
    with urllib.request.urlopen(req, timeout=30) as resp:
        return resp.read()


def wiki_file_url(title: str) -> str | None:
    q = urllib.parse.urlencode(
        {
            "action": "query",
            "titles": title,
            "prop": "imageinfo",
            "iiprop": "url",
            "format": "json",
        }
    )
    data = json.loads(fetch("https://oldschool.runescape.wiki/api.php?" + q))
    for page in data["query"]["pages"].values():
        if "imageinfo" in page:
            return page["imageinfo"][0]["url"]
    return None


def cached_get(key: str, url: str) -> bytes | None:
    CACHE.mkdir(parents=True, exist_ok=True)
    safe = re.sub(r"[^A-Za-z0-9._-]+", "_", key)
    path = CACHE / safe
    if path.is_file() and path.stat().st_size > 32:
        return path.read_bytes()
    try:
        blob = fetch(url)
    except Exception as e:
        print(f"  download fail {key}: {e}")
        return None
    path.write_bytes(blob)
    return blob


def is_inventory_hole(r: int, g: int, b: int, a: int) -> bool:
    """True for inventory/magenta/near-black BG that should not cover the vignette."""
    if a < 64:
        return True
    # Classic OSRS / GIF magenta key.
    if r >= 200 and b >= 200 and g <= 40:
        return True
    # Leftover opaque inventory black (often 0,0,1 in WeirdGloop sprites).
    if max(r, g, b) <= 8:
        return True
    return False


def to_rgb565(img: Image.Image, size: int, *, punch_bg: bool = False) -> list[int]:
    img = img.convert("RGBA")
    # Nearest after fit into square — keeps interface icons crisp.
    img.thumbnail((size, size), Image.Resampling.LANCZOS)
    # Transparent canvas when punching; navy fill for skill/boss UI icons.
    if punch_bg:
        canvas = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    else:
        canvas = Image.new("RGBA", (size, size), (*BG, 255))
    ox = (size - img.width) // 2
    oy = (size - img.height) // 2
    canvas.alpha_composite(img, (ox, oy))
    out: list[int] = []
    for y in range(size):
        for x in range(size):
            r, g, b, a = canvas.getpixel((x, y))
            if punch_bg and is_inventory_hole(r, g, b, a):
                out.append(CHROMA565)
                continue
            if not punch_bg and a < 255:
                # Composite partial alpha onto navy for skill/boss icons.
                t = a / 255.0
                r = int(BG[0] + (r - BG[0]) * t)
                g = int(BG[1] + (g - BG[1]) * t)
                b = int(BG[2] + (b - BG[2]) * t)
            out.append(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3))
    return out


def c_array(name: str, pixels: list[int], cols: int = 12) -> str:
    lines = [f"static const uint16_t {name}[] PROGMEM = {{"]
    for i in range(0, len(pixels), cols):
        chunk = ", ".join(f"0x{v:04X}" for v in pixels[i : i + cols])
        lines.append(f"  {chunk},")
    lines.append("};")
    return "\n".join(lines)


def main() -> int:
    skill_pixels: dict[int, list[int]] = {}
    item_pixels: dict[int, list[int]] = {}
    boss_pixels: dict[str, list[int]] = {}

    print("Skills @16…")
    for i, name in enumerate(SKILLS):
        url = f"https://oldschool.runescape.wiki/images/{urllib.parse.quote(name)}_icon.png"
        blob = cached_get(f"skill_{name}.png", url)
        if not blob:
            print(f"  miss skill {name}")
            continue
        skill_pixels[i] = to_rgb565(Image.open(io.BytesIO(blob)), 16)
        print(f"  ok {name}")

    print("Items @24…")
    for item_id in ITEMS:
        url = f"https://chisel.weirdgloop.org/static/img/osrs-sprite/{item_id}.png"
        blob = cached_get(f"item_{item_id}.png", url)
        if not blob:
            # Jagex GIF fallback
            url2 = f"https://secure.runescape.com/m=itemdb_oldschool/obj_sprite.gif?id={item_id}"
            blob = cached_get(f"item_{item_id}.gif", url2)
        if not blob:
            print(f"  miss item {item_id}")
            continue
        item_pixels[item_id] = to_rgb565(Image.open(io.BytesIO(blob)), 24, punch_bg=True)
        print(f"  ok {item_id}")

    print("Bosses @16…")
    for key, file_title in BOSSES:
        url = wiki_file_url(file_title)
        if not url:
            print(f"  miss boss {key} ({file_title})")
            continue
        blob = cached_get(f"boss_{key}.png", url.split("?")[0] if "?" in url else url)
        # Prefer full URL with query (CDN sometimes needs it)
        if not blob:
            blob = cached_get(f"boss_{key}.png", url)
        if not blob:
            print(f"  miss boss download {key}")
            continue
        # Skip absurdly large non-icon pages (>200 KB usually not a UI icon)
        if len(blob) > 200_000:
            print(f"  skip large {key} ({len(blob)} bytes)")
            continue
        boss_pixels[key] = to_rgb565(Image.open(io.BytesIO(blob)), 16)
        print(f"  ok {key}")

    arrays: list[str] = []
    skill_table: list[str] = []
    for i, name in enumerate(SKILLS):
        if i not in skill_pixels:
            skill_table.append("{ nullptr, 0, 0 }")
            continue
        sym = f"kSkill{i}_{re.sub(r'[^A-Za-z0-9]', '', name)}"
        arrays.append(c_array(sym, skill_pixels[i]))
        skill_table.append(f"{{ {sym}, 16, 16 }}")

    item_entries: list[str] = []
    for item_id, pix in sorted(item_pixels.items()):
        sym = f"kItem{item_id}"
        arrays.append(c_array(sym, pix))
        item_entries.append(f"  {{ {item_id}u, {{ {sym}, 24, 24 }} }},")

    boss_entries: list[str] = []
    for key, pix in boss_pixels.items():
        sym = "kBoss_" + re.sub(r"[^A-Za-z0-9]", "_", key)
        arrays.append(c_array(sym, pix))
        boss_entries.append(f'  {{ "{key}", {{ {sym}, 16, 16 }} }},')

    header = """\
// Auto-generated by tools/bake_osrs_icons.py — do not edit by hand.
// Skill icons: OSRS Wiki interface art. Item sprites: WeirdGloop / Jagex GE.
// Boss icons: OSRS Wiki monster art. Hobby/personal desk display.
#pragma once
#include <Arduino.h>
#include "osrs_icons.h"

namespace osrs {
namespace icons {
namespace data {

extern const Sprite kSkills[];
extern const size_t kSkillCount;

struct ItemEntry {
  uint32_t id;
  Sprite sprite;
};
extern const ItemEntry kItems[];
extern const size_t kItemCount;

struct BossEntry {
  const char* key;
  Sprite sprite;
};
extern const BossEntry kBosses[];
extern const size_t kBossCount;

}  // namespace data
}  // namespace icons
}  // namespace osrs
"""

    cpp = f"""\
// Auto-generated by tools/bake_osrs_icons.py — do not edit by hand.
#include "osrs_icon_data.h"

namespace osrs {{
namespace icons {{
namespace data {{

{chr(10).join(arrays)}

const Sprite kSkills[] = {{
  {", ".join(skill_table)}
}};
const size_t kSkillCount = sizeof(kSkills) / sizeof(kSkills[0]);

const ItemEntry kItems[] = {{
{chr(10).join(item_entries)}
}};
const size_t kItemCount = sizeof(kItems) / sizeof(kItems[0]);

const BossEntry kBosses[] = {{
{chr(10).join(boss_entries)}
}};
const size_t kBossCount = sizeof(kBosses) / sizeof(kBosses[0]);

}}  // namespace data
}}  // namespace icons
}}  // namespace osrs
"""

    OUT_H.write_text(header)
    OUT_CPP.write_text(cpp)
    print(
        f"wrote {OUT_H.name} / {OUT_CPP.name}: "
        f"{sum(1 for s in skill_table if 'nullptr' not in s)} skills, "
        f"{len(item_pixels)} items, {len(boss_pixels)} bosses"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
