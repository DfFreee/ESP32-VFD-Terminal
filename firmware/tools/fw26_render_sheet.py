#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""FW-26 Rhine boot Act-3 upper-right auth text audit sheet (4x 505nm)."""
import os
import sys
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fw18_render_sheet import load_frames, pane_image, font, W, H, SCALE, BG, BORDER, DIM, TITLE

LABELS = {
    "BOOT_AUTH_F320_ID": (
        "Act 3 · f320  ID CONFIRMED (136,7) / : JOYCE MOORE (136,16) / 身份信息确认 (172,28)",
        "BOOT ACT 3 f320 — RIGHT-TOP AUTH BLOCK · LEFT GAP >=30px · BOTTOM GAP >=18px",
    ),
    "BOOT_AUTH_F390_REQ": (
        "Act 3 · f390  REQUEST RECEIVED (136,16) / 已接收请求 (172,28)",
        "BOOT ACT 3 f390 — REQUEST RECEIVED · UPPER-RIGHT BALANCED COMPOSITION",
    ),
    "BOOT_AUTH_F455_PROC": (
        "Act 3 · f455  START PROCESSING... (136,16) / 开始处理信息 (172,28)",
        "BOOT ACT 3 f455 — WIDEST 19-CHAR LINE x<=248 (ZERO RIGHT CLIP)",
    ),
    "BOOT_AUTH_F485_SING": (
        "Act 3 · f485  SING... (12 spaces, x=208..249) / 开始处理信息 (172,28)",
        "BOOT ACT 3 f485 — GLITCH SING... ADJUSTED TO 12 SPACES (x<=249 ZERO CLIP)",
    ),
}


def main():
    frames_bin = sys.argv[1] if len(sys.argv) > 1 else "fw26_frames.bin"
    out_png = sys.argv[2] if len(sys.argv) > 2 else "fw26_boot_auth_sheet.png"
    frames = load_frames(frames_bin)
    assert len(frames) == 4, len(frames)
    cols = 2
    rows = 2
    cw, ch = W * SCALE, H * SCALE
    cell_w, cell_h = cw + 34, ch + 72
    margin, header_h = 26, 98
    sheet = Image.new("RGB", (cols * cell_w + margin, rows * cell_h + header_h + margin), BG)
    d = ImageDraw.Draw(sheet)
    f_title = font(26, True)
    f_sub = font(14)
    f_label = font(12, True)
    f_label_en = font(11)
    d.text((margin, 14), "GP1247AI V4.0 FW-26 · RHINE BOOT ACT-3 UPPER-RIGHT AUTH LAYOUT AUDIT (4 frames)", font=f_title, fill=TITLE)
    d.text((margin, 50), "真 C++ 固件渲染 (4× 505nm) · 右侧认证文案整体右上移：(136, 7) / (136, 16) / (172, 28) · SING... 前导空格 14→12 防右侧截断", font=f_sub, fill=DIM)
    d.text((margin, 72), "安全区校验：x ≤ 251、y ≥ 4、左缘距 SYNTHESIZE INFORMATION ≥ 30px、底缘距 POWERED BY RHINE LAB ≥ 18px · 零截断零撞字", font=f_sub, fill=(232, 93, 42))
    for i, (name, raw) in enumerate(frames):
        r, c = i // cols, i % cols
        x = margin + c * cell_w
        y = header_h + r * cell_h
        pane = pane_image(raw)
        sheet.paste(pane, (x, y))
        d.rectangle((x - 1, y - 1, x + cw, y + ch), outline=BORDER)
        cn, en = LABELS.get(name, (name, name))
        d.text((x, y + ch + 6), cn, font=f_label, fill=TITLE)
        d.text((x, y + ch + 30), f"{i + 1:02d}  {en}", font=f_label_en, fill=DIM)
    sheet.save(out_png)
    print("WROTE", out_png, sheet.size, os.path.getsize(out_png))


if __name__ == "__main__":
    main()
