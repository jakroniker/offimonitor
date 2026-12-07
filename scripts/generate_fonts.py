#!/usr/bin/env python3
"""
Rasterize Noto Sans TrueType fonts into compact 1-bit UTF-8 bitmap C++ headers
under include/fonts/ for crisp E-Ink rendering on ESP32-S3 and native preview.
"""

import os
from PIL import Image, ImageDraw, ImageFont

FONT_REGULAR = "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf"
FONT_BOLD = "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf"
FALLBACK_REGULAR = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
FALLBACK_BOLD = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"

SYMBOL_FALLBACK_CPS = {0x00D7, 0x2190, 0x2191, 0x2192, 0x2193, 0x21E7, 0x232B, 0x2713}

# Standard ASCII + German umlauts + useful transit/UI symbols
CODEPOINTS = list(range(0x20, 0x7F)) + [
    0x00A7,  # §
    0x00B0,  # °
    0x00B7,  # ·
    0x00C1,  # Á
    0x00C4,  # Ä
    0x00C9,  # É
    0x00CD,  # Í
    0x00D3,  # Ó
    0x00D6,  # Ö
    0x00D7,  # ×
    0x00DA,  # Ú
    0x00DC,  # Ü
    0x00DF,  # ß
    0x00E1,  # á
    0x00E4,  # ä
    0x00E9,  # é
    0x00ED,  # í
    0x00F3,  # ó
    0x00F6,  # ö
    0x00FA,  # ú
    0x00FC,  # ü
    0x2013,  # –
    0x2014,  # —
    0x2022,  # •
    0x2026,  # …
    0x20AC,  # €
    0x2190,  # ←
    0x2191,  # ↑
    0x2192,  # →
    0x2193,  # ↓
    0x21E7,  # ⇧
    0x232B,  # ⌫
    0x2713,  # ✓
]

# Compact glyph set for huge fonts (countdown digits, line numbers, clock times)
BIG_CODEPOINTS = (
    list(range(0x20, 0x7F))
    + [0x00C4, 0x00D6, 0x00DC, 0x00DF, 0x00E4, 0x00F6, 0x00FC, 0x00B7, 0x2013, 0x2192]
)

SPECS = [
    ("font_reg_14", FONT_REGULAR, 14, CODEPOINTS, 138),
    ("font_reg_16", FONT_REGULAR, 16, CODEPOINTS, 136),
    ("font_bold_18", FONT_BOLD, 18, CODEPOINTS, 130),
    ("font_reg_20", FONT_REGULAR, 20, CODEPOINTS, 132),
    ("font_bold_24", FONT_BOLD, 24, CODEPOINTS, 128),
    ("font_bold_32", FONT_BOLD, 32, CODEPOINTS, 126),
    ("font_bold_48", FONT_BOLD, 48, BIG_CODEPOINTS, 124),
    ("font_bold_68", FONT_BOLD, 68, BIG_CODEPOINTS, 124),
]


def rasterize_font(name: str, ttf_path: str, px_size: int, codepoints: list[int], threshold: int):
    font = ImageFont.truetype(ttf_path, px_size)
    fb_path = FALLBACK_BOLD if "Bold" in ttf_path else FALLBACK_REGULAR
    fb_font = ImageFont.truetype(fb_path, px_size)
    ascent, descent = font.getmetrics()
    line_height = ascent + descent

    glyphs = []
    bitmap_bytes = bytearray()

    for cp in sorted(set(codepoints)):
        ch = chr(cp)
        use_font = fb_font if cp in SYMBOL_FALLBACK_CPS else font
        advance = int(round(use_font.getlength(ch)))
        bbox = use_font.getbbox(ch, anchor="ls")
        if bbox is None or bbox[2] <= bbox[0] or bbox[3] <= bbox[1]:
            glyphs.append((cp, 0, 0, 0, 0, advance, 0))
            continue

        x0, y0, x1, y1 = bbox
        w = x1 - x0
        h = y1 - y0
        # Render on grayscale canvas with anchor="ls" (left, baseline) at (-x0, -y0)
        img = Image.new("L", (w, h), 0)
        draw = ImageDraw.Draw(img)
        draw.text((-x0, -y0), ch, fill=255, font=use_font, anchor="ls")

        offset = len(bitmap_bytes)
        row_bytes = (w + 7) // 8
        pixels = img.load()
        for py in range(h):
            for bx in range(row_bytes):
                byte = 0
                for bit in range(8):
                    px = bx * 8 + bit
                    if px < w and pixels[px, py] >= threshold:
                        byte |= 1 << (7 - bit)
                bitmap_bytes.append(byte)

        glyphs.append((cp, w, h, x0, y0, advance, offset))

    return {
        "name": name,
        "px_size": px_size,
        "ascent": ascent,
        "descent": descent,
        "line_height": line_height,
        "glyphs": glyphs,
        "bitmap": bytes(bitmap_bytes),
    }


def write_header(out_dir: str, info: dict):
    name = info["name"]
    guard = f"OFFIMONITOR_{name.upper()}_H"
    path = os.path.join(out_dir, f"{name}.h")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(f"#pragma once\n#ifndef {guard}\n#define {guard}\n\n")
        f.write('#include "ui/BitmapFont.h"\n\n')
        f.write(f"static const uint8_t {name}_bitmap[] PROGMEM = {{\n")
        bm = info["bitmap"]
        for i in range(0, len(bm), 16):
            chunk = ", ".join(f"0x{b:02X}" for b in bm[i : i + 16])
            f.write(f"  {chunk},\n")
        f.write("};\n\n")

        f.write(f"static const ui::Glyph {name}_glyphs[] PROGMEM = {{\n")
        for cp, w, h, xoff, yoff, adv, off in info["glyphs"]:
            f.write(f"  {{0x{cp:04X}, {w}, {h}, {xoff}, {yoff}, {adv}, {off}}},\n")
        f.write("};\n\n")

        f.write(f"static const ui::BitmapFont {name} = {{\n")
        f.write(f"  {info['px_size']}, {info['ascent']}, {info['descent']}, {info['line_height']},\n")
        f.write(f"  {len(info['glyphs'])}, {name}_glyphs, {name}_bitmap\n")
        f.write("};\n\n")
        f.write(f"#endif // {guard}\n")
    return len(bm) + len(info["glyphs"]) * 12


def main():
    out_dir = "include/fonts"
    os.makedirs(out_dir, exist_ok=True)
    total = 0
    for name, ttf, sz, cps, thr in SPECS:
        info = rasterize_font(name, ttf, sz, cps, thr)
        size = write_header(out_dir, info)
        total += size
        print(f"Generated {name}: {len(info['glyphs'])} glyphs, {size / 1024:.1f} KB")
    print(f"Total font flash footprint: {total / 1024:.1f} KB")


if __name__ == "__main__":
    main()
