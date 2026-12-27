#!/usr/bin/env python3
"""FW-09 weather/visual fix audit sheet builder.
Reads 9 real-C++ host frames (fw09 mode), scales 4x and composes
firmware/tools/fw09_weather_fix_sheet.png (505nm dark audit sheet).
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
    "F01": ("晴（0）· 0 朵云 + 右上 1/4 太阳", "SUNNY · zero clouds + top-right quarter sun (ordered 12.5/25% halftone)"),
    "F02": ("多云（2）· 蓬松大云轻遮 1/4 太阳", "CLOUDY · 2-3 fluffy big clouds drifting across quarter sun"),
    "F03": ("阴（3）· 6~8 朵厚重多层大云铺满天幕，无太阳/月亮", "OVERCAST · 6-8 thick multi-layer clouds, no sun/moon"),
    "F04": ("大雾（45）· 3~4 缕水平短虚线丝缕薄雾（y≤54 不碰 Y=58 秒轨）", "FOG · 3-4 silky undulating horizontal wisp threads, sparse dashes, bottom y<=54"),
    "F05": ("暴雨 + 8 级风 · 吹翻雨伞/纸飞机/大叶/疾风线", "DOWNPOUR + BFT8 · umbrella + paper plane + big leaves + wind lines"),
    "F06": ("暴雪（86）· 真像素屋檐不对称雪堆 + 边缘滑落 + 底部柔雪埂", "BLIZZARD · pixel-roofed asymmetric wind piles + edge slide + soft track mounds"),
    "F07": ("表盘双选（OK）· 秒下温度微角标「12°阴」1px 黑描边", "DUAL DIAL · temp micro-badge under 20px seconds, 1px black halo"),
    "F08": ("番茄待开始态 · 胶囊「待开始」+ ▶ 图标 + 不扣秒", "POMODORO READY · frozen 25:00, READY pill, play icon, OK/WebUI starts"),
    "F09": ("提醒横幅 · 实心亮青胶囊 + 黑字 + 1px 黑护城河（无脉冲闪烁）", "ALERT BANNER · fixed solid bright capsule + black text + 1px moat, NO flashing"),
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
    ap.add_argument("out", nargs="?", default="fw09_weather_fix_sheet.png")
    ap.add_argument("--cols", type=int, default=2)
    args = ap.parse_args()
    frames = load_frames(args.frames)
    frames = frames[:9]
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
    d.text((margin, 28), "GP1247AI V4.0 · #FW-09 WEATHER / VISUAL FIX AUDIT", fill=TITLE, font=f_title)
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
    foot = "REAL C++ SOURCES: src/drivers/gfx_canvas.cpp, src/ui/m3e_kit.cpp, src/apps/app_clock.cpp, app_pomodoro.cpp, src/ui/astra_lite.h · zero external assets"
    d.text((margin, sh - footer_h + 26), foot, fill=DIM, font=f_small)
    d.text((margin, sh - footer_h + 50), "GP1247AI V4.0 · FW-09 · 9 comparison frames · 4× nearest · 505nm phosphor audit sheet",
           fill=PHOSPHOR, font=f_small)
    sheet.save(args.out, "PNG")
    print(f"wrote {args.out} ({sheet.size[0]}x{sheet.size[1]}, {len(frames)} frames)")


if __name__ == "__main__":
    main()
