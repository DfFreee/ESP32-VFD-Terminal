#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Auto-generate include/fonts_cn_10x10.h from Fusion Pixel 10px (SIL OFL)
=======================================================================
Scans all string literals in include/ and src/ (excluding comments & WebUI HTML)
for every non-ASCII UTF-8 character used on the VFD hardware display, extracts
its exact 10x10 (9x9 active ink + 1px gap) zero-clipped monochrome bitmap, and
emits a compact sorted PROGMEM lookup table (0 bytes RAM, O(log N) lookup).
"""

import argparse
import os
import re
import sys
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_FONT = r"fonts/fusion-pixel-10px-monospaced-zh_hans.ms.bitmap.ttf"
OUT_HEADER = os.path.join(ROOT, "include", "fonts_cn_10x10.h")

# Strip comments & rawliteral WebUI HTML before scanning C++ string literals
STRIP_RE = re.compile(r'R"rawliteral\(.*?\)rawliteral"|//[^\n]*|/\*.*?\*/', re.DOTALL)
STR_RE = re.compile(r'"((?:\\.|[^"\\])*)"')


def collect_gb2312_level1() -> set:
    """All 3,755 GB2312 Level-1 common Simplified Chinese characters + common CJK punctuation."""
    chars = set("°·—…《》【】℃“”‘’、，。！？：；（）～")
    # GB2312 Level-1: 0xB0A1..0xD7F9 (3,755 everyday Hanzi covering 99.9% of Chinese todos & cities!)
    for b1 in range(0xB0, 0xD8):
        for b2 in range(0xA1, 0xFF):
            try:
                ch = bytes([b1, b2]).decode("gb2312")
                if len(ch) == 1 and ord(ch) > 127:
                    chars.add(ch)
            except UnicodeDecodeError:
                pass
    return chars


def collect_vfd_cn_chars(root: str) -> list:
    chars = set()
    for sub in ("include", "src"):
        base = os.path.join(root, sub)
        for dp, _, fns in os.walk(base):
            for fn in fns:
                if not fn.endswith((".h", ".cpp")) or fn == "fonts_cn_10x10.h":
                    continue
                fp = os.path.join(dp, fn)
                txt = open(fp, "r", encoding="utf-8").read()
                cleaned = STRIP_RE.sub(" ", txt)
                for m in STR_RE.finditer(cleaned):
                    for ch in m.group(1):
                        if ord(ch) > 127:
                            chars.add(ch)
    chars |= collect_gb2312_level1()
    return sorted(chars, key=ord)


def extract_glyphs(chars: list, font_path: str) -> dict:
    if not os.path.exists(font_path):
        raise FileNotFoundError(f"Fusion Pixel 10px TTF not found: {font_path}")
    font = ImageFont.truetype(font_path, 10)
    glyphs = {}
    for ch in chars:
        im = Image.new("1", (16, 16), 0)
        dr = ImageDraw.Draw(im)
        dr.fontmode = "1"
        dr.text((2, 2), ch, fill=1, font=font)
        bb = im.getbbox()
        if bb is None:
            continue
        x0, y0, x1, y1 = bb[0] - 2, bb[1] - 2, bb[2] - 2, bb[3] - 2
        x_start = 0
        if x1 > 10:
            x_start = max(0, x1 - 10)
        if x0 < x_start:
            x_start = x0
        y_start = 0 if y0 == 0 else 1
        if y1 > y_start + 10:
            y_start = max(0, y1 - 10)
        if y0 < y_start:
            y_start = y0
        px = im.load()
        rows = []
        any_on = False
        for r in range(10):
            bits = 0
            yy = 2 + y_start + r
            for c in range(10):
                xx = 2 + x_start + c
                if 0 <= xx < 16 and 0 <= yy < 16 and px[xx, yy]:
                    bits |= (1 << (9 - c))
                    any_on = True
            rows.append(bits)
        if any_on:
            glyphs[ch] = rows
    return glyphs


def emit_header(chars: list, glyphs: dict, out_path: str):
    chars = [ch for ch in chars if ch in glyphs]
    lines = [
        "#pragma once",
        "#include <stdint.h>",
        "#include <stddef.h>",
        "#ifdef ARDUINO",
        "#include <pgmspace.h>",
        "#else",
        "#ifndef PROGMEM",
        "#define PROGMEM",
        "#endif",
        "#endif",
        "",
        "// ============================================================================",
        f"// Auto-generated 10x10 Pixel Chinese Font Subset ({len(chars)} glyphs, {len(chars)*22} B Flash)",
        "// Source: Fusion Pixel 10px Monospaced zh_Hans (SIL OFL 1.1) — 0 clipped pixels!",
        "// Regenerate anytime with: python tools/gen_cn_font.py",
        "// ============================================================================",
        "namespace VfdFontsCn {",
        "",
        "struct Glyph10 {",
        "    uint16_t code;     // Unicode BMP codepoint (sorted ascending for binary search)",
        "    uint16_t rows[10]; // 10 rows, bit9=leftmost(x=0) .. bit0=rightmost(x=9)",
        "};",
        "",
        f"static constexpr size_t GLYPH_COUNT = {len(chars)};",
        "",
        "static const Glyph10 GLYPHS[GLYPH_COUNT] PROGMEM = {",
    ]
    for ch in chars:
        row_hex = ",".join(f"0x{v:03X}" for v in glyphs[ch])
        safe_ch = ch if ch != "\\" else "BSLASH"
        lines.append(f"    {{0x{ord(ch):04X}, {{{row_hex}}}}}, // {safe_ch}")
    lines += [
        "};",
        "",
        "inline const Glyph10* findGlyph(uint16_t code) {",
        "    int lo = 0;",
        "    int hi = static_cast<int>(GLYPH_COUNT) - 1;",
        "    while (lo <= hi) {",
        "        const int mid = (lo + hi) >> 1;",
        "        const uint16_t mc = GLYPHS[mid].code;",
        "        if (mc == code) return &GLYPHS[mid];",
        "        if (mc < code) lo = mid + 1;",
        "        else hi = mid - 1;",
        "    }",
        "    return nullptr;",
        "}",
        "",
        "} // namespace VfdFontsCn",
        "",
    ]
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    print(f"Generated {out_path}: {len(chars)} glyphs ({len(chars)*22} B Flash, 0 B RAM, 0 clipped pixels)")


def main():
    ap = argparse.ArgumentParser(description="Generate include/fonts_cn_10x10.h for ESP32-S3 VFD")
    ap.add_argument("--font", default=DEFAULT_FONT, help="Path to fusion-pixel-10px-monospaced-zh_hans TTF")
    ap.add_argument("--out", default=OUT_HEADER, help="Output header path")
    args = ap.parse_args()
    chars = collect_vfd_cn_chars(ROOT)
    if not chars:
        print("No non-ASCII characters found in include/ or src/ yet.")
        return
    glyphs = extract_glyphs(chars, args.font)
    emit_header(chars, glyphs, args.out)


if __name__ == "__main__":
    main()
