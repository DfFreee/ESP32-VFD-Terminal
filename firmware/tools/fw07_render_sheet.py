#!/usr/bin/env python3
"""FW-07 real C++ render audit sheet builder.

Reads frames dumped by tools/host_render/host_main.cpp (real GfxCanvas + M3eKit +
real App::render() compiled on host), scales each 253x63 1-bit frame 4x and
composes a dark 505nm two-column audit PNG (18 frames).
"""
import argparse
import os
import struct
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

W, H, BANDS = 253, 63, 8
SCALE = 4
BG = (4, 10, 11)
PANEL = (6, 16, 18)
BORDER = (26, 94, 88)
PHOSPHOR = (112, 255, 224)
DIM = (110, 175, 166)
TITLE = (160, 255, 236)

FRAME_LABELS = {
    "01_CLOCK_SUNNY_DAY": "时钟 · 晴（白天）",
    "02_CLOCK_CLEAR_NIGHT": "时钟 · 晴夜星月",
    "03_CLOCK_THUNDER_EMP": "时钟 · 雷阵雨 + 闪电 EMP",
    "04_CLOCK_CAR_DECK_12H": "时钟 · 80s 车机 12H",
    "05_AUDIO_LYRIC_SPEC48": "音频 0 · 双行歌词 + 48 段频谱 + 波浪条",
    "06_AUDIO_VINYL_3SLOT": "音频 1 · Ø42 黑胶 + 三槽歌词当前句反色胶囊",
    "07_AUDIO_VU_TAPE_EQ20": "音频 2 · L/R 30 段电平 + PK + 磁带 + 20 段 EQ",
    "08_SCOPE_CRT_MONITOR": "性能示波器 · CRT MONITOR 双大胶囊 + 双轨迹",
    "09_INBOX_3ROWS": "通知中心 · 3 条同屏圆角列表（选中反色）",
    "10_POMODORO_MAIN_09_23": "番茄专注 · 直进主界面 36px + Ø46 环",
    "11_DIAG_SYS_2X3": "硬件自检 · DIAGNOSTICS 2×3 胶囊行",
    "12_DIAG_RADAR_16GATE": "硬件自检 · LD2410D 16 门柱图",
    "13_BRIEF_OVERVIEW": "负一屏 · 卡 0 今日总览双圆角卡",
    "14_BRIEF_MEDIA": "负一屏 · 卡 1 正在播放 M3E 卡",
    "15_BRIEF_7DAY_WX": "负一屏 · 卡 2 七日双曲线 + 12 级图标 + 今",
    "16_BRIEF_MICROCLIMATE": "负一屏 · 卡 3 微气候 24px 大字 + 24h 双曲线",
    "17_BRIEF_CUSTOM_2CARDS": "负一屏 · 卡 4 双大卡信息卡 + 第三槽胶囊",
    "18_BRIEF_TODOS_3ROWS": "负一屏 · 卡 5 今日待办 3 行列表",
}


def load_frames(path):
    with open(path, "rb") as f:
        data = f.read()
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
        band = raw[(y >> 3) * W:(y + 1 >> 3) * W] if False else raw[(y >> 3) * W:(y >> 3) * W + W]
        mask = 0x80 >> (y & 7)
        for x in range(W):
            if band[x] & mask:
                px[x, y] = 255
    return img


def font(size, bold=False):
    cands = [
        r"C:\Windows\Fonts\msyhbd.ttc" if bold else r"C:\Windows\Fonts\msyh.ttc",
        r"C:\Windows\Fonts\simhei.ttf",
        r"C:\Windows\Fonts\consola.ttf",
    ]
    for c in cands:
        if os.path.exists(c):
            try:
                return ImageFont.truetype(c, size)
            except Exception:
                pass
    return ImageFont.load_default()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("frames", nargs="?", default="fw07_frames.bin")
    ap.add_argument("out", nargs="?", default="fw07_real_render_sheet.png")
    ap.add_argument("--cols", type=int, default=2)
    args = ap.parse_args()

    frames = load_frames(args.frames)
    cols = args.cols
    rows = (len(frames) + cols - 1) // cols
    pw, ph = W * SCALE, H * SCALE
    margin = 42
    gap = 30
    label_h = 70
    header_h = 132
    footer_h = 86
    cell_w = pw + 28
    cell_h = ph + label_h + 24

    sheet_w = margin * 2 + cols * cell_w + (cols - 1) * gap
    sheet_h = header_h + rows * cell_h + (rows - 1) * gap + footer_h
    sheet = Image.new("RGB", (sheet_w, sheet_h), BG)
    draw = ImageDraw.Draw(sheet)

    f_title = font(44, bold=True)
    f_sub = font(22)
    f_label = font(24, bold=True)
    f_small = font(17)
    draw.text((margin, 30), "GP1247AI V4.0 · #FW-07 REAL C++ RENDER AUDIT", fill=TITLE, font=f_title)
    draw.text((margin, 90), "真实 C++ 渲染：GfxCanvas + M3eKit + fonts_cn_10x10.h + 各 App::render() · 4× · 253×63 · 1-bit · 505nm",
              fill=DIM, font=f_sub)

    for i, (name, raw) in enumerate(frames):
        col = i % cols
        row = i // cols
        x0 = margin + col * (cell_w + gap)
        y0 = header_h + row * (cell_h + gap)
        draw.rounded_rectangle((x0, y0, x0 + cell_w, y0 + cell_h), radius=16, fill=PANEL, outline=BORDER, width=2)
        mask = frame_image(raw)
        core = mask.resize((pw, ph), Image.Resampling.NEAREST)
        # dark inner screen + soft 505nm phosphor glow + crisp bright core
        screen = Image.new("RGB", (pw, ph), (2, 8, 8))
        glow_src = core.filter(ImageFilter.GaussianBlur(7))
        glow = Image.new("RGB", (pw, ph), (0, 0, 0))
        glow.putdata([(int(r * 0.20), int(g * 0.80), int(b * 0.68)) for (r, g, b) in core.convert("RGB").getdata()])
        glow = Image.composite(glow.point(lambda v: int(v * 0.75)), Image.new("RGB", (pw, ph), (0, 0, 0)), glow_src)
        screen = Image.composite(screen, Image.new("RGB", (pw, ph), (0, 0, 0)), Image.new("L", (pw, ph), 0))
        screen = Image.composite(glow, screen, glow_src)
        core_rgb = Image.new("RGB", (pw, ph), PHOSPHOR)
        screen = Image.composite(core_rgb, screen, core)
        # subtle 1px blue-ish screen grid (kept very dim to preserve 1-bit contrast)
        sd = ImageDraw.Draw(screen)
        for gx in range(0, pw, SCALE * 8):
            sd.line((gx, 0, gx, ph), fill=(5, 18, 18))
        for gy in range(0, ph, SCALE * 8):
            sd.line((0, gy, pw, gy), fill=(5, 18, 18))
        screen = Image.composite(core_rgb, screen, core)
        sx, sy = x0 + 14, y0 + 12
        sheet.paste(screen, (sx, sy))
        draw.rectangle((sx - 1, sy - 1, sx + pw, sy + ph), outline=(22, 82, 76), width=1)
        label = FRAME_LABELS.get(name, name)
        draw.text((sx, sy + ph + 8), f"{i + 1:02d}  {label}", fill=TITLE, font=f_label)
        draw.text((sx, sy + ph + 40), name, fill=DIM, font=f_small)

    foot = "SOURCE: firmware/tools/host_render/host_main.cpp (Zig c++ host build) · COMPILED REAL SOURCES: src/drivers/gfx_canvas.cpp, src/ui/m3e_kit.cpp, src/apps/*.cpp · zero external assets"
    draw.text((margin, sheet_h - footer_h + 28), foot, fill=DIM, font=f_small)
    draw.text((margin, sheet_h - footer_h + 52), "GP1247AI V4.0 · FW-07 · 18 frames · 4× nearest · 505nm phosphor audit sheet",
              fill=PHOSPHOR, font=f_small)

    sheet.save(args.out, "PNG")
    print(f"wrote {args.out} ({sheet.size[0]}x{sheet.size[1]}, {len(frames)} frames)")


if __name__ == "__main__":
    main()
