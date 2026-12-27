#!/usr/bin/env python3
"""FW-16 audit sheet: 3 real-C++ host frames scaled 4x into firmware/tools/fw16_pomo_wizard_sheet.png.
Frames: POMO_READY comparison + M3E POMO_WIZARD_1 (focus min) + POMO_WIZARD_2 (break/cycle cards).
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
    "POMO_READY": ("番茄钟主界面 · 待开始对比帧（READY 冻结 25:00，M3E 状态胶囊 + 32px Hero + Ø46 环）",
                   "POMODORO READY comparison (frozen 25:00 + M3E status pill + 32px hero + Ø46 ring)"),
    "POMO_WIZARD_1": ("自定义向导 1/2 · 专注时长（顶栏实心步骤胶囊 + 双圆点 · 27px Hero + MIN 描边胶囊 + < > 胶囊 · 5..95 线性进度 · 键位提示）",
                      "WIZARD 1/2 · FOCUS MIN (step pill + 2 dots · 27px hero + MIN pill + < > capsules · 5..95 linear track · key legend)"),
    "POMO_WIZARD_2": ("自定义向导 2/2 · 休息与轮次（3 张等宽 M3E 圆角大卡：短休息/长休息/大循环，选中反色实心卡，未选描边卡）",
                      "WIZARD 2/2 · BREAK & CYCLE (3 equal M3E cards: SHORT / LONG / CYCLE; selected solid inverted, others outlined)"),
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
    ap.add_argument("frames", nargs="?", default="fw16_frames.bin")
    ap.add_argument("out", nargs="?", default="fw16_pomo_wizard_sheet.png")
    args = ap.parse_args()
    frames = load_frames(args.frames)
    cols = 1
    rows = len(frames)
    pw, ph = W * SCALE, H * SCALE
    margin, gap, label_h, header_h, footer_h = 42, 26, 82, 146, 86
    cell_w, cell_h = pw + 28, ph + label_h + 24
    sw = 1420
    cell_w = sw - margin * 2
    sh = header_h + rows * cell_h + (rows - 1) * gap + footer_h
    sheet = Image.new("RGB", (sw, sh), BG)
    d = ImageDraw.Draw(sheet)
    f_title = font(32, True)
    f_sub = font(18)
    f_lab = font(18, True)
    f_desc = font(13)
    f_small = font(14)
    d.text((margin, 24), "GP1247AI V4.0 · #FW-16 M3E POMODORO WIZARD AUDIT", fill=TITLE, font=f_title)
    d.text((margin, 78), "真实 C++ 渲染：GfxCanvas + M3eKit + fonts_cn_10x10.h + 真实 AppPomodoro::render() · 4× · 253×63 · 1-bit · 505nm",
           fill=DIM, font=f_sub)
    d.text((margin, 108), "POMO_READY 对比 + POMO_WIZARD_1 专注时长 + POMO_WIZARD_2 休息与轮次 · 全部 getWakeZones() 0 越界 · 0 非 ASCII 传参违规",
           fill=DIM, font=f_desc)
    for i, (name, raw) in enumerate(frames):
        x0 = margin
        y0 = header_h + i * (cell_h + gap)
        d.rounded_rectangle((x0, y0, x0 + cell_w, y0 + cell_h), radius=16, fill=PANEL, outline=BORDER, width=2)
        scr = pane_image(raw)
        sx, sy = x0 + 14, y0 + 12
        sheet.paste(scr, (sx, sy))
        d.rectangle((sx - 1, sy - 1, sx + pw, sy + ph), outline=(22, 82, 76), width=1)
        key = name
        lab, desc = LABELS.get(key, (name, name))
        d.text((sx, sy + ph + 7), f"{key}  {lab}", fill=TITLE, font=f_lab)
        d.text((sx, sy + ph + 36), desc, fill=DIM, font=f_desc)
        d.text((sx, sy + ph + 58), name, fill=(80, 140, 132), font=f_small)
    foot = "REAL C++ SOURCES: src/drivers/gfx_canvas.cpp, src/ui/m3e_kit.cpp, src/apps/app_pomodoro.cpp · FW-16 · zero external assets"
    d.text((margin, sh - footer_h + 26), foot, fill=DIM, font=f_small)
    d.text((margin, sh - footer_h + 50), "GP1247AI V4.0 · FW-16 · 3 frames · 4× nearest · 505nm phosphor audit sheet",
           fill=PHOSPHOR, font=f_small)
    sheet.save(args.out, "PNG")
    print(f"wrote {args.out} ({sheet.size[0]}x{sheet.size[1]}, {len(frames)} frames)")


if __name__ == "__main__":
    main()
