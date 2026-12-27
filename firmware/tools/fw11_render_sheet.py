#!/usr/bin/env python3
"""FW-11 visual/physics fix audit sheet builder.
Reads 6 real-C++ host frames (fw11 mode), scales 4x and composes
firmware/tools/fw11_fix_sheet.png (505nm dark audit sheet).
"""
import argparse
import os
import struct
from PIL import Image, ImageDraw, ImageFilter, ImageFont

W, H, BANDS, SCALE = 253, 63, 8, 4
BG = (4, 10, 11)
PANEL = (6, 16, 18)
BORDER = (26, 94, 88)
PHOSPHOR = (112, 255, 224)
DIM = (110, 175, 166)
TITLE = (160, 255, 236)

LABELS = {
    "G01": ("大雾 · 3~4 缕丝缕薄雾（水平短虚线 8~12%，y≤54 不碰秒轨）", "FOG · 3-4 silky undulating horizontal wisp threads, sparse dashes, bottom y<=54"),
    "G02": ("提醒横幅 · 实心亮青胶囊 + 黑字 + 1px 黑护城河（彻底无脉冲闪烁）", "ALERT BANNER · fixed solid bright capsule + black text + 1px black moat, NO flashing"),
    "G03": ("暴雪 · 真像素屋檐不对称雪堆（含数字 1 窄支撑，风向右倾）", "BLIZZARD · true pixel-roofed asymmetric wind piles incl. narrow digit '1'"),
    "G04": ("暴雪 · 堆满/整分切字时顺风边缘滑落 2~3px 松散雪块", "BLIZZARD · loose 2-3px snow chunk sliding down leeward digit edge"),
    "G05": ("暴雪 · Y=58 秒轨上方 3 处圆润波浪柔雪埂（无 x+=2 锯齿点阵）", "BLIZZARD · 3 soft rounded 1-2px snow mounds above Y=58 track, no sawtooth dots"),
    "G06": ("普通通知 · 同款实心亮青胶囊 + 黑字 + 1px 护城河（无闪烁）", "NORMAL BANNER · same fixed solid bright capsule + black text + 1px moat"),
}


def load_frames(path):
    data = open(path, "rb").read()
    if data[:4] != b"FW07":
        raise ValueError("bad frames magic")
    (count,) = struct.unpack_from("<I", data, 4)
    pos = 8
    frames = []
    for _ in range(count):
        (nl,) = struct.unpack_from("<H", data, pos)
        pos += 2
        name = data[pos:pos + nl].decode("utf-8", "replace")
        pos += nl
        raw = data[pos:pos + BANDS * W]
        pos += BANDS * W
        frames.append((name, raw))
    return frames


def frame_image(raw):
    img = Image.new("L", (W, H), 0)
    px = img.load()
    for y in range(H):
        base = (y >> 3) * W
        bit = 0x80 >> (y & 7)
        for x in range(W):
            if raw[base + x] & bit:
                px[x, y] = 255
    return img


def font(size, bold=False):
    for c in ([r"C:\Windows\Fonts\msyhbd.ttc"] if bold else []) + [
        r"C:\Windows\Fonts\msyh.ttc", r"C:\Windows\Fonts\simhei.ttf", r"C:\Windows\Fonts\consola.ttf"
    ]:
        if os.path.exists(c):
            try:
                return ImageFont.truetype(c, size)
            except Exception:
                pass
    return ImageFont.load_default()


def pane_image(raw):
    mask = frame_image(raw)
    core = mask.resize((W * SCALE, H * SCALE), Image.Resampling.NEAREST)
    pw, ph = core.size
    screen = Image.new("RGB", (pw, ph), (2, 8, 8))
    glow_src = core.filter(ImageFilter.GaussianBlur(7))
    glow = Image.new("RGB", (pw, ph), (0, 0, 0))
    glow.putdata([(int(r * 0.20), int(g * 0.80), int(b * 0.68)) for (r, g, b) in core.convert("RGB").getdata()])
    screen = Image.composite(glow, screen, glow_src)
    rgb = Image.new("RGB", (pw, ph), PHOSPHOR)
    screen = Image.composite(rgb, screen, core)
    sd = ImageDraw.Draw(screen)
    for gx in range(0, pw, SCALE * 8):
        sd.line((gx, 0, gx, ph), fill=(5, 18, 18))
    for gy in range(0, ph, SCALE * 8):
        sd.line((0, gy, pw, gy), fill=(5, 18, 18))
    screen = Image.composite(rgb, screen, core)
    return screen


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("frames", nargs="?", default="fw09_frames.bin")
    ap.add_argument("out", nargs="?", default="fw11_fix_sheet.png")
    ap.add_argument("--cols", type=int, default=2)
    args = ap.parse_args()
    frames = load_frames(args.frames)
    frames = frames[:6]
    cols = args.cols
    rows = (len(frames) + cols - 1) // cols
    pw, ph = W * SCALE, H * SCALE
    margin, gap, label_h, header_h, footer_h = 42, 30, 78, 138, 86
    cell_w, cell_h = pw + 28, ph + label_h + 24
    sw = margin * 2 + cols * cell_w + (cols - 1) * gap
    sh = header_h + rows * cell_h + (rows - 1) * gap + footer_h
    sheet = Image.new("RGB", (sw, sh), BG)
    d = ImageDraw.Draw(sheet)
    f_title = font(42, True)
    f_sub = font(21)
    f_lab = font(22, True)
    f_desc = font(15)
    f_small = font(16)
    d.text((margin, 28), "GP1247AI V4.0 · #FW-11 VISUAL / PHYSICS FIX AUDIT", fill=TITLE, font=f_title)
    d.text((margin, 86), "真实 C++ 渲染：GfxCanvas + M3eKit + fonts_cn_10x10.h + 真实 App::render() · 4× · 253×63 · 1-bit · 505nm",
           fill=DIM, font=f_sub)
    for i, (name, raw) in enumerate(frames):
        col, row = i % cols, i // cols
        x0 = margin + col * (cell_w + gap)
        y0 = header_h + row * (cell_h + gap)
        d.rounded_rectangle((x0, y0, x0 + cell_w, y0 + cell_h), radius=16, fill=PANEL, outline=BORDER, width=2)
        scr = pane_image(raw)
        sx, sy = x0 + 14, y0 + 12
        sheet.paste(scr, (sx, sy))
        d.rectangle((sx - 1, sy - 1, sx + pw, sy + ph), outline=(22, 82, 76), width=1)
        key = name.split("_")[0]
        lab, desc = LABELS.get(key, (name, name))
        d.text((sx, sy + ph + 7), f"{key}  {lab}", fill=TITLE, font=f_lab)
        d.text((sx, sy + ph + 37), desc, fill=DIM, font=f_desc)
        d.text((sx, sy + ph + 57), name, fill=(80, 140, 132), font=f_small)
    foot = "REAL C++ SOURCES: src/drivers/gfx_canvas.cpp, src/ui/m3e_kit.cpp, src/apps/app_clock.cpp, src/ui/astra_lite.h · FW-11 · zero external assets"
    d.text((margin, sh - footer_h + 26), foot, fill=DIM, font=f_small)
    d.text((margin, sh - footer_h + 50), "GP1247AI V4.0 · FW-11 · 6 fix frames · 4× nearest · 505nm phosphor audit sheet",
           fill=PHOSPHOR, font=f_small)
    sheet.save(args.out, "PNG")
    print(f"wrote {args.out} ({sheet.size[0]}x{sheet.size[1]}, {len(frames)} frames)")


if __name__ == "__main__":
    main()
