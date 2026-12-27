"""Generate full multilingual offline 10x10 binary font for ESP32-S3 SD NAND
(/fonts/cn10_gb2312.bin).

Coverage (all <= 30,000 glyphs and <= 700 KB firmware upload limit):
  1. Primary: ALL BMP non-ASCII glyphs in Fusion Pixel 10px (~25,108 glyphs):
     - Simplified & Traditional Chinese + Japanese Kanji (10,687 CJK ideographs)
     - Full Japanese Hiragana (93) & Katakana (96, incl. 'ー', '・', '〜')
     - Full Korean Hangul Syllables (11,172)
     - Latin-1 & Latin Extended-A (221: French, Spanish, German, Portuguese, etc.)
     - Music & UI symbols, arrows, box-drawing, fullwidth punctuation (~1,180)
  2. Fallback (Tahoma 10px, centered in 10x10):
     - Full Cyrillic (Russian + extended U+0400..U+045F)
     - Full Greek & math symbols (U+0384..U+03CE: α β π Ω etc.)
  3. Fallback (Microsoft YaHei 10px):
     - Remaining rare GB2312 Level-2 characters not present in Fusion Pixel cmap
       (eliminates .notdef tofu boxes completely!)

Binary format ("F10B"):
  [0..3]  magic = b"F10B"
  [4..7]  uint32 LE count
  [8..]   count records of 22 bytes sorted ascending by uint16 LE Unicode codepoint:
            uint16 LE cp
            uint16 LE rows[10]  (bit 9 = left x=0 .. bit 0 = right x=9, exact GfxCanvas match!)
"""
import os
import struct
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TTF_CANDIDATES = [
    r"fonts/fusion-pixel-10px-monospaced-zh_hans.ms.bitmap.ttf",
    os.path.join(ROOT, "tools", "fusion-pixel-10px-monospaced-zh_hans.ms.bitmap.ttf"),
]
TAHOMA_CANDIDATES = [
    r"C:\Windows\Fonts\tahoma.ttf",
    r"C:\Windows\Fonts\consola.ttf",
    r"C:\Windows\Fonts\arial.ttf",
]
CJK_FALLBACK_CANDIDATES = [
    r"C:\Windows\Fonts\msyh.ttc",
    r"C:\Windows\Fonts\simhei.ttf",
    r"C:\Windows\Fonts\simsun.ttc",
]
OUT_BIN = os.path.join(ROOT, "release", "cn10_gb2312.bin")
MAX_GLYPHS = 30000
MAX_FILE_BYTES = 700 * 1024


def read_ttf_bmp_cmap(path):
    """Return the set of non-ASCII BMP codepoints (0x0080..0xFFFF) with non-zero glyph ID."""
    with open(path, "rb") as f:
        data = f.read()
    tbl_off = struct.unpack(">I", data[12:16])[0] if data[:4] == b"ttcf" else 0
    num_tables = struct.unpack(">H", data[tbl_off + 4 : tbl_off + 6])[0]
    cmap_off = None
    for i in range(num_tables):
        off = tbl_off + 12 + i * 16
        if data[off : off + 4] == b"cmap":
            cmap_off = struct.unpack(">I", data[off + 8 : off + 12])[0]
            break
    cps = set()
    if cmap_off is None:
        return cps
    num_sub = struct.unpack(">H", data[cmap_off + 2 : cmap_off + 4])[0]
    for i in range(num_sub):
        sub_off = cmap_off + 4 + i * 8
        _, _, rel = struct.unpack(">HHI", data[sub_off : sub_off + 8])
        t = cmap_off + rel
        fmt = struct.unpack(">H", data[t : t + 2])[0]
        if fmt == 4:
            seg_count = struct.unpack(">H", data[t + 6 : t + 8])[0] // 2
            end_codes = struct.unpack(f">{seg_count}H", data[t + 14 : t + 14 + 2 * seg_count])
            start_codes = struct.unpack(
                f">{seg_count}H", data[t + 16 + 2 * seg_count : t + 16 + 4 * seg_count]
            )
            id_delta = struct.unpack(
                f">{seg_count}h", data[t + 16 + 4 * seg_count : t + 16 + 6 * seg_count]
            )
            id_range_off = struct.unpack(
                f">{seg_count}H", data[t + 16 + 6 * seg_count : t + 16 + 8 * seg_count]
            )
            for idx, (s, e, d, ro) in enumerate(zip(start_codes, end_codes, id_delta, id_range_off)):
                if s == 0xFFFF and e == 0xFFFF:
                    continue
                for cp in range(s, e + 1):
                    if ro == 0:
                        gid = (cp + d) & 0xFFFF
                    else:
                        ro_pos = t + 16 + 6 * seg_count + idx * 2 + ro + (cp - s) * 2
                        gid = struct.unpack(">H", data[ro_pos : ro_pos + 2])[0]
                        if gid != 0:
                            gid = (gid + d) & 0xFFFF
                    if gid != 0 and 0x80 <= cp <= 0xFFFF:
                        cps.add(cp)
        elif fmt == 12:
            n_groups = struct.unpack(">I", data[t + 12 : t + 16])[0]
            for g in range(n_groups):
                go = t + 16 + g * 12
                s, e, _ = struct.unpack(">III", data[go : go + 12])
                for cp in range(s, min(e, 0xFFFF) + 1):
                    if 0x80 <= cp <= 0xFFFF:
                        cps.add(cp)
    return cps


def collect_gb2312_codepoints():
    cps = set()
    for b1 in range(0xA1, 0xF8):
        for b2 in range(0xA1, 0xFF):
            try:
                ch = bytes([b1, b2]).decode("gb2312")
                if len(ch) == 1 and 0x80 <= ord(ch) <= 0xFFFF:
                    cps.add(ord(ch))
            except UnicodeDecodeError:
                pass
    for ch in "°·—…《》【】℃℉“”‘’、，。！？：；（）～ー・♪♫★☆♥♡":
        cps.add(ord(ch))
    return cps


def render_glyph_10x10(font, ch, threshold=128, center_x=False):
    img = Image.new("L", (16, 16), 0)
    draw = ImageDraw.Draw(img)
    draw.text((2, 2), ch, fill=255, font=font)
    bbox = img.getbbox()
    if not bbox:
        return None
    x0, y0, x1, y1 = bbox
    gw = x1 - x0

    if center_x and gw < 10:
        # Center narrow alphabetic glyphs (Cyrillic/Greek) cleanly inside the 10px slot
        off_x = x0 - (10 - gw) // 2
    else:
        off_x = 2
        if x1 - off_x > 10:
            off_x = max(0, x1 - 10)
        if x0 < off_x:
            off_x = x0

    off_y = 2
    if y1 - off_y > 10:
        off_y = max(0, y1 - 10)
    if y0 < off_y:
        off_y = y0

    rows = []
    any_px = False
    for r in range(10):
        bits = 0
        yy = off_y + r
        for c in range(10):
            xx = off_x + c
            if 0 <= xx < 16 and 0 <= yy < 16 and img.getpixel((xx, yy)) >= threshold:
                bits |= 1 << (9 - c)
                any_px = True
        rows.append(bits)
    return rows if any_px else None


def find_first(candidates):
    for p in candidates:
        if os.path.exists(p):
            return p
    return None


def main():
    fp_path = find_first(TTF_CANDIDATES)
    if not fp_path:
        raise FileNotFoundError("Fusion Pixel 10px TTF not found!")
    tahoma_path = find_first(TAHOMA_CANDIDATES)
    cjk_fb_path = find_first(CJK_FALLBACK_CANDIDATES)

    fp_cmap = read_ttf_bmp_cmap(fp_path)
    tah_cmap = read_ttf_bmp_cmap(tahoma_path) if tahoma_path else set()
    cjk_fb_cmap = read_ttf_bmp_cmap(cjk_fb_path) if cjk_fb_path else set()

    fp_font = ImageFont.truetype(fp_path, 10)
    tah_font = ImageFont.truetype(tahoma_path, 10) if tahoma_path else None
    cjk_fb_font = ImageFont.truetype(cjk_fb_path, 10) if cjk_fb_path else None

    # 1) All valid BMP non-ASCII glyphs in Fusion Pixel (CN/JP/KR/Latin/Symbols)
    #    Skip private-use / surrogate ranges.
    primary_cps = {
        cp for cp in fp_cmap
        if not (0xD800 <= cp <= 0xF8FF)
    }

    # 2) Cyrillic (Russian + extended) & Greek (math + modern) via Tahoma 10px
    euro_cps = set()
    if tah_font:
        for cp in range(0x0400, 0x0460):
            if cp in tah_cmap and cp not in primary_cps:
                euro_cps.add(cp)
        for cp in range(0x0384, 0x03CF):
            if cp in tah_cmap and cp not in primary_cps:
                euro_cps.add(cp)

    # 3) Remaining GB2312 characters missing from Fusion Pixel (no tofu boxes!)
    gb_cps = collect_gb2312_codepoints()
    gb_fallback_cps = (gb_cps - primary_cps - euro_cps) & (cjk_fb_cmap | tah_cmap)

    all_cps = sorted(primary_cps | euro_cps | gb_fallback_cps)

    records = []
    cnt_primary = cnt_euro = cnt_gb_fb = 0
    for cp in all_cps:
        ch = chr(cp)
        rows = None
        if cp in primary_cps:
            rows = render_glyph_10x10(fp_font, ch, threshold=128, center_x=False)
            if rows:
                cnt_primary += 1
        elif cp in euro_cps and tah_font:
            rows = render_glyph_10x10(tah_font, ch, threshold=120, center_x=True)
            if rows:
                cnt_euro += 1
        elif cp in gb_fallback_cps:
            if cp in cjk_fb_cmap and cjk_fb_font:
                rows = render_glyph_10x10(cjk_fb_font, ch, threshold=110, center_x=False)
            elif cp in tah_cmap and tah_font:
                rows = render_glyph_10x10(tah_font, ch, threshold=120, center_x=True)
            if rows:
                cnt_gb_fb += 1
        if rows:
            records.append((cp, rows))

    assert len(records) <= MAX_GLYPHS, f"Too many glyphs: {len(records)} > {MAX_GLYPHS}"
    out_size = 8 + len(records) * 22
    assert out_size <= MAX_FILE_BYTES, f"File too large: {out_size} > {MAX_FILE_BYTES}"

    os.makedirs(os.path.dirname(OUT_BIN), exist_ok=True)
    with open(OUT_BIN, "wb") as f:
        f.write(b"F10B")
        f.write(struct.pack("<I", len(records)))
        for cp, rows in records:
            f.write(struct.pack("<H10H", cp, *rows))

    actual = os.path.getsize(OUT_BIN)
    print(
        f"Generated {OUT_BIN}: {len(records)} glyphs "
        f"(FusionPixel={cnt_primary}, Cyrillic+Greek={cnt_euro}, GB2312_FB={cnt_gb_fb}), "
        f"{actual} bytes ({actual / 1024:.1f} KB)"
    )


if __name__ == "__main__":
    main()
