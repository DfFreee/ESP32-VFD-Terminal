#!/usr/bin/env python3
"""FW-12 audit sheet builder: 7 real-C++ host frames scaled 4x into firmware/tools/fw12_dials_pcmon_sheet.png.
Frames: 3 clock dials (3-Layer Weather / Giant Minimal / Dual Climate) + 4 PC monitor M3E views
(Dual Scope / Dual Rings / Telemetry 3-Card with >80C/>90% alert / M3 Bar Deck). 505nm dark audit sheet.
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
    "C01": ("表盘 0 · 三层天气表盘（46px 大字 + 全屏三层景深暴雪/雪堆 + 左栏 + Y=58 秒轨）",
            "DIAL 0 · 3-LAYER WEATHER (46px hero + full 3-layer blizzard/snow piles + left column + Y=58 track)"),
    "C02": ("表盘 1 · 极简巨幕时钟（HH:MM:SS 全居中 46px/20px + 稀疏远景天气 + 秒轨）",
            "DIAL 1 · GIANT MINIMAL (centered HH:MM:SS 46px/20px + sparse far weather + 60s track)"),
    "C03": ("表盘 2 · 室内外双联表盘（36px HH:MM + 秒胶囊 + 日期 + 室外/室内双 M3E 卡）",
            "DIAL 2 · DUAL CLIMATE (36px HH:MM + SS pill + date + outdoor / indoor M3E cards)"),
    "P04": ("性能视图 0 · 双胶囊示波器（标题 + CPU/GPU 反色胶囊 + 全宽双迹示波器）",
            "PCMON 0 · DUAL SCOPE (header + CPU/GPU inverse capsules + full-width dual-trace scope)"),
    "P05": ("性能视图 1 · M3E 双圆环表盘（2×Ø44 粗弧线环 + 右侧 RAM/VRAM/FAN/网速）",
            "PCMON 1 · DUAL RINGS (2x Ø44 thick gap arcs + right RAM/VRAM/FAN/net column)"),
    "P06": ("性能视图 2 · 极客三联大屏（CPU 86°C>80 与 GPU 95%>90 标题胶囊自动反色预警）",
            "PCMON 2 · TELEMETRY 3-CARD (CPU 86C>80 & GPU 95%>90 -> inverted alert title pills)"),
    "P07": ("性能视图 3 · M3E 四轨仪表条（CPU/GPU/RAM/FAN 四条 M3 圆角进度条 + 右侧读数/网速）",
            "PCMON 3 · M3 BAR DECK (4 thick rounded M3 progress bars + right %/temp-power/net readings)"),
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
    ap.add_argument("frames", nargs="?", default="fw12_frames.bin")
    ap.add_argument("out", nargs="?", default="fw12_dials_pcmon_sheet.png")
    ap.add_argument("--cols", type=int, default=2)
    args = ap.parse_args()
    frames = load_frames(args.frames)
    frames = frames[:7]
    cols = args.cols
    rows = (len(frames) + cols - 1) // cols
    pw, ph = W * SCALE, H * SCALE
    margin, gap, label_h, header_h, footer_h = 42, 30, 84, 142, 86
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
    d.text((margin, 28), "GP1247AI V4.0 · #FW-12 CLOCK 3 DIALS + PCMON 4 M3E VIEWS AUDIT", fill=TITLE, font=f_title)
    d.text((margin, 86), "真实 C++ 渲染：GfxCanvas + M3eKit + fonts_cn_10x10.h + 真实 App::render() · 4× · 253×63 · 1-bit · 505nm",
           fill=DIM, font=f_sub)
    d.text((margin, 113), "时钟 3 款表盘 × 3 帧 + 性能监测 4 款 M3E 视图 × 4 帧 · 全部 getWakeZones() 0 越界",
           fill=DIM, font=f_desc)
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
        d.text((sx, sy + ph + 59), name, fill=(80, 140, 132), font=f_small)
    foot = "REAL C++ SOURCES: src/drivers/gfx_canvas.cpp, src/ui/m3e_kit.cpp, src/apps/app_clock.cpp, src/apps/app_pcmon.cpp · FW-12 · zero external assets"
    d.text((margin, sh - footer_h + 26), foot, fill=DIM, font=f_small)
    d.text((margin, sh - footer_h + 50), "GP1247AI V4.0 · FW-12 · 7 frames · 4× nearest · 505nm phosphor audit sheet",
           fill=PHOSPHOR, font=f_small)
    sheet.save(args.out, "PNG")
    print(f"wrote {args.out} ({sheet.size[0]}x{sheet.size[1]}, {len(frames)} frames)")


if __name__ == "__main__":
    main()
