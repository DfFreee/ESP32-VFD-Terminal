#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""FW-18 reproducible generator: real SIL OFL 1-bit PROGMEM fonts for Rhine Theme 1.
Reads ui_preview/fonts/Montserrat-SemiBold.ttf, Montserrat-Bold.ttf,
JetBrainsMono-Medium.ttf and rasterizes compact PROGMEM tables into
firmware/include/fonts_rhine_ofl.h (zero heap, glyph bitmap + metrics + 3x5 micro).
"""
import math
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
FW = HERE.parent
PROJ = FW.parent
FONTDIR = PROJ / 'ui_preview' / 'fonts'
OUT = FW / 'include' / 'fonts_rhine_ofl.h'

FONTS = [
    # symbol, ttf, pixel size, chars, threshold, description
    ('RH_M48',  'Montserrat-SemiBold.ttf', 48, '0123456789:MR ', 128, 'Montserrat SemiBold 48px main clock RL-02/RL-04'),
    ('RH_M40',  'Montserrat-SemiBold.ttf', 40, '0123456789:MR ', 128, 'Montserrat SemiBold 40px RL-01/RL-05A'),
    ('RH_M30',  'Montserrat-SemiBold.ttf', 30, '0123456789:/.-MR ', 128, 'Montserrat SemiBold 30px RL-03/RL-10 climate & AHT temp'),
    ('RH_M28',  'Montserrat-SemiBold.ttf', 28, '0123456789MR ', 128, 'Montserrat SemiBold 28px RL-05B cards'),
    ('RH_MB15', 'Montserrat-Bold.ttf', 15, 'CHRO ', 128, 'Montserrat Bold 15px SECTION dept code'),
    ('RH_MB12', 'Montserrat-Bold.ttf', 12, 'ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789. /:-', 118, 'Montserrat Bold 12px key titles/boot headings + RL-10 index'),
    ('RH_JB22', 'JetBrainsMono-Medium.ttf', 22, '0123456789/: ', 128, 'JetBrains Mono Medium 22px hollow seconds 53'),
    ('RH_JB15', 'JetBrainsMono-Medium.ttf', 15, '0123456789%', 128, 'JetBrains Mono Medium 15px RL-06 ring percentages'),
]

MICRO35_ROWS = {
    'A': ["010","101","111","101","101"],
    'B': ["110","101","110","101","110"],
    'C': ["011","100","100","100","011"],
    'D': ["110","101","101","101","110"],
    'E': ["111","100","110","100","111"],
    'F': ["111","100","110","100","100"],
    'G': ["011","100","101","101","011"],
    'H': ["101","101","111","101","101"],
    'I': ["111","010","010","010","111"],
    'J': ["001","001","001","101","010"],
    'K': ["101","101","110","101","101"],
    'L': ["100","100","100","100","111"],
    'M': ["101","111","111","101","101"],
    'N': ["101","111","111","111","101"],
    'O': ["010","101","101","101","010"],
    'P': ["110","101","110","100","100"],
    'Q': ["010","101","101","111","011"],
    'R': ["110","101","110","101","101"],
    'S': ["011","100","010","001","110"],
    'T': ["111","010","010","010","010"],
    'U': ["101","101","101","101","111"],
    'V': ["101","101","101","101","010"],
    'W': ["101","101","111","111","101"],
    'X': ["101","101","010","101","101"],
    'Y': ["101","101","010","010","010"],
    'Z': ["111","001","010","100","111"],
    '0': ["111","101","101","101","111"],
    '1': ["010","110","010","010","111"],
    '2': ["110","001","010","100","111"],
    '3': ["110","001","010","001","110"],
    '4': ["101","101","111","001","001"],
    '5': ["111","100","110","001","110"],
    '6': ["011","100","111","101","111"],
    '7': ["111","001","010","010","010"],
    '8': ["111","101","111","101","111"],
    '9': ["111","101","111","001","110"],
    ':': ["000","010","000","010","000"],
    '-': ["000","000","111","000","000"],
    '.': ["000","000","000","000","010"],
    '/': ["001","001","010","100","100"],
    '*': ["000","010","010","000","000"],  # middle dot
    ' ': ["000","000","000","000","000"],
}

def c_char(ch):
    if ch == '\\': return "'\\\\'"
    if ch == "'": return "'\\''"
    return "'" + ch + "'"

def build_font(sym, ttf, size, chars, th):
    font = ImageFont.truetype(str(FONTDIR / ttf), size)
    asc, desc = font.getmetrics()
    pad = 12
    ch_h = asc + desc + pad * 2
    glyphs = []
    for ch in chars:
        adv = int(round(font.getlength(ch)))
        img = Image.new('L', (max(8, adv + pad * 2 + 8), ch_h), 0)
        d = ImageDraw.Draw(img)
        d.text((pad, pad + asc), ch, font=font, fill=255, anchor='ls')
        bbox = img.getbbox()
        if bbox is None:
            glyphs.append({'ch': ch, 'w': 0, 'h': 0, 'xoff': 0, 'yoff': 0, 'adv': adv, 'rows': []})
            continue
        x0, y0, x1, y1 = bbox
        w, h = x1 - x0, y1 - y0
        px = img.load()
        rowbytes = (w + 7) // 8
        rows = []
        for yy in range(y0, y1):
            row = []
            for byi in range(rowbytes):
                b = 0
                for bit in range(8):
                    xx = x0 + byi * 8 + bit
                    if xx < x1 and px[xx, yy] >= th:
                        b |= 0x80 >> bit
                row.append(b)
            rows.append(row)
        glyphs.append({'ch': ch, 'w': w, 'h': h, 'xoff': x0 - pad, 'yoff': y0 - (pad + asc), 'adv': adv, 'rows': rows})
    # baseline top: max ascender ink above baseline (positive)
    asc_ink = max((-g['yoff'] for g in glyphs if g['h'] > 0), default=asc)
    # assign offsets in bitmap
    bm = bytearray()
    for g in glyphs:
        g['off'] = len(bm)
        for row in g['rows']:
            bm.extend(row)
    return {'sym': sym, 'name': f'{ttf}@{size}', 'asc': asc_ink, 'glyphs': glyphs, 'bm': bytes(bm)}

def main():
    built = [build_font(*f[:5]) for f in FONTS]
    out = []
    out.append('// ============================================================================')
    out.append('// FW-18 Rhine Lab ANALYSIS OS -- real SIL OFL 1-bit PROGMEM fonts (auto-generated)')
    out.append('// Generator: firmware/tools/gen_rhine_ofl_fonts.py -> firmware/include/fonts_rhine_ofl.h')
    out.append('// DO NOT edit by hand; zero heap, read-only PROGMEM bitmaps.')
    out.append('//')
    out.append('// Open-source font acknowledgements (SIL Open Font License 1.1):')
    out.append('//   Montserrat -- Copyright 2011 The Montserrat Project Authors (Julieta Ulanovsky),')
    out.append('//     https://github.com/JulietaUla/Montserrat -- SIL OFL 1.1.')
    out.append('//   JetBrains Mono -- Copyright 2020 The JetBrains Mono Project Authors (JetBrains),')
    out.append('//     https://github.com/JetBrains/JetBrainsMono -- SIL OFL 1.1.')
    out.append('//   License texts: ui_preview/fonts/LICENSES.md (SIL Open Font License 1.1).')
    out.append('//   3x5 micro glyphs: compact hand-fit pixel set (A-Z 0-9 : - . / * space), 4px advance.')
    out.append('// ============================================================================')
    out.append('#pragma once')
    out.append('#include <stdint.h>')
    out.append('#ifndef PROGMEM')
    out.append('#define PROGMEM')
    out.append('#endif')
    out.append('')
    out.append('struct RhineOflGlyph {')
    out.append('    char ch;')
    out.append('    uint8_t w, h;')
    out.append('    int8_t xoff, yoff;')
    out.append('    uint8_t adv;')
    out.append('    uint16_t off;')
    out.append('};')
    out.append('struct RhineOflFont {')
    out.append('    const char* name;')
    out.append('    uint8_t asc;')
    out.append('    uint8_t glyphCount;')
    out.append('    const RhineOflGlyph* glyphs;')
    out.append('    const uint8_t* bits;')
    out.append('};')
    out.append('')
    for f in built:
        sym = f['sym']
        out.append(f'// {sym} = {f["name"]}  glyphs={len(f["glyphs"])} bitmap={len(f["bm"])}B asc={f["asc"]}')
        out.append(f'static const RhineOflGlyph {sym}_GLYPHS[{len(f["glyphs"])}] PROGMEM = {{')
        for g in f['glyphs']:
            out.append(f'    {{{c_char(g["ch"])}, {g["w"]}, {g["h"]}, {g["xoff"]}, {g["yoff"]}, {g["adv"]}, {g["off"]}}},')
        out.append('};')
        out.append(f'static const uint8_t {sym}_BITS[{max(1, len(f["bm"]))}] PROGMEM = {{')
        bm = f['bm'] if f['bm'] else b'\\x00'
        for i in range(0, len(bm), 16):
            chunk = ', '.join(f'0x{b:02X}' for b in bm[i:i+16])
            out.append('    ' + chunk + ',')
        out.append('};')
        out.append(f'static const RhineOflFont {sym} PROGMEM = {{"{f["name"]}", {f["asc"]}, {len(f["glyphs"])}, {sym}_GLYPHS, {sym}_BITS}};')
        out.append('')
    out.append('// ---- compact 3x5 micro font (rows top..bottom, 3-bit columns 4/2/1), advance 4px ----')
    out.append('struct RhineMicro35Glyph { char ch; uint8_t rows[5]; };')
    order = list('ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:-./* ')
    out.append(f'static const RhineMicro35Glyph RHINE_MICRO35[{len(order)}] PROGMEM = {{')
    for ch in order:
        rows = MICRO35_ROWS[ch]
        vals = []
        for r in rows:
            vals.append(int(r, 2))
        out.append('    {' + c_char(ch) + ', {' + ', '.join(str(v) for v in vals) + '}},')
    out.append('};')
    out.append('')
    out.append('static constexpr uint8_t RHINE_MICRO35_COUNT = ' + str(len(order)) + ';')
    OUT.write_text('\n'.join(out) + '\n', encoding='ascii', newline='\n')
    print('WROTE', OUT, OUT.stat().st_size, 'bytes')
    for f in built:
        print(f"{f['sym']}: glyphs={len(f['glyphs'])} bits={len(f['bm'])} asc={f['asc']} maxAdv={max(g['adv'] for g in f['glyphs'])}")

if __name__ == '__main__':
    main()
