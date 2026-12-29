#!/usr/bin/env python3
"""ps2p_glyphs.py — rasterise Press Start 2P (fonts/PressStart2P-Regular.ttf,
OFL) at its native 8 px into 8x8 bitmaps for every character the localised
Lost Vikings strings use and cache them in tools/assets/ps2p_glyphs.json as
{char: [8 row bitmasks, bit 7 = left]}.

The characters come from the repository itself — no Blizzard files needed:
  - the existing tools/assets/ps2p_glyphs.json cache, if present: every entry
    is kept, so the glyphs of the other languages are never lost;
  - locale/*.json — the repository's own translations: every string of "pc"
    and of "extra", when a file carries one;
  - a base Latin/punctuation set, plus Ё and ё explicitly;
  - tools/assets/bac_lv_locale.json (the BAC extraction) when it happens to
    exist — an optional extra source, never a requirement.
Pillow is needed only to refresh the cache; the mod build just reads the JSON
(build_locale.py), so it runs without Pillow:
  python3 tools/assets/ps2p_glyphs.py"""
import glob
import json
import os
from PIL import Image, ImageFont, ImageDraw
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
ASSETS = os.path.join(ROOT, "tools", "assets")
CACHE = os.path.join(ASSETS, "ps2p_glyphs.json")
BASE = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .,!?'-:;()/"
# the BAC table's Latin codes worth picking up (CJK goes through the
# unifont cache, not this 8x8 one)
LATIN = ["de", "en", "es", "es-MX", "fr", "it", "pl", "pt-BR", "ru"]


def strings_of(node):
    """Every string inside a JSON value (dicts and lists recursed)."""
    if isinstance(node, str):
        yield node
    elif isinstance(node, dict):
        for v in node.values():
            yield from strings_of(v)
    elif isinstance(node, list):
        for v in node:
            yield from strings_of(v)


chars = set()
if os.path.exists(CACHE):                       # keep every cached glyph
    chars |= set(json.load(open(CACHE, encoding="utf-8")))
for path in sorted(glob.glob(os.path.join(ROOT, "locale", "*.json"))):
    L = json.load(open(path, encoding="utf-8"))
    for key in ("pc", "extra"):
        if key in L:
            chars |= {c for s in strings_of(L[key]) for c in s}
chars |= set(BASE) | set("Ёё")
bac = os.path.join(ASSETS, "bac_lv_locale.json")
if os.path.exists(bac):                         # optional, never required
    B = json.load(open(bac, encoding="utf-8"))
    for code in LATIN:
        if code in B.get("pc", {}):
            chars |= {c for s in strings_of(B["pc"][code]) for c in s}
chars = {c for c in chars if c not in "\n\r"}
font = ImageFont.truetype(os.path.join(ROOT, "fonts/PressStart2P-Regular.ttf"), 8)
out, missing = {}, []
for c in sorted(chars):
    im = Image.new("L", (16, 16), 0)
    ImageDraw.Draw(im).text((0, 0), c, font=font, fill=255)
    rows = []
    for y in range(8):
        v = 0
        for x in range(8):
            if im.getpixel((x, y)) > 127:
                v |= 0x80 >> x
        rows.append(v)
    if any(im.getpixel((x, y)) > 127 for y in range(16) for x in range(16) if x >= 8 or y >= 8):
        missing.append(c)            # spills the 8x8 cell
    if not any(rows) and c != " " and c != "\xa0":
        missing.append(c)
    out[c] = rows
with open(CACHE, "w", encoding="utf-8") as f:
    json.dump(out, f, ensure_ascii=False, indent=0)
print(f"{len(out)} glyphs cached; empty or spilling: {missing}")
