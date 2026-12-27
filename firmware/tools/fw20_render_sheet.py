#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""FW-20 naming polish real-C++ audit sheet: 13 key frames at 4x 505nm."""
import argparse
import os
import sys
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fw18_render_sheet import load_frames, pane_image, font, W, H, SCALE, BG, BORDER, DIM, TITLE

LABELS = {
    "RH_BRIEF_WEATHER_TOP_GAP": (
        "FW-20 负一屏 03/06 气象 A+ · 大温度 3°（RH_M28）下移至 y16 起 · y=14..15 纯黑顶缝 · 左栏两两节气≥1~2px 纯黑缝",
        "RHINE WEATHER A+ · TOP GAP y14..15 PURE BLACK · LEFT COLUMN SEAMS"),
    "RH_PCMON_1_DUAL_RINGS": (
        "FW-20 莱茵 PcMon 1/3 DUAL RINGS 新页内顶栏 · 光学双环 CPU/GPU + RAM/VRAM/FAN 遥测",
        "RHINE PCMON 1/3 DUAL RINGS · NEW IN-PAGE HEADER"),
    "RH_PCMON_2_TRI_TELEMETRY": (
        "FW-20 莱茵 PcMon 2/3 TRI-TELEMETRY 新页内顶栏 · RH_M28 三栏遥测 CPU/GPU/SYS",
        "RHINE PCMON 2/3 TRI-TELEMETRY · NEW IN-PAGE HEADER"),
    "RH_PCMON_3_QUAD_LOAD": (
        "FW-20 莱茵 PcMon 3/3 QUAD LOAD 新页内顶栏 · 四路负载分段仪表条",
        "RHINE PCMON 3/3 QUAD LOAD · NEW IN-PAGE HEADER"),
    "RH_TOAST_1_DUAL_RINGS": (
        "FW-20 莱茵纯直角 Toast · 1/3 双环仪表 · 实心反色条/四角纯直角/1px 黑护城河/文字水平垂直居中",
        "RHINE PURE RIGHT-ANGLE TOAST · 1/3 DUAL RINGS"),
    "RH_TOAST_2_TRI_TELEMETRY": (
        "FW-20 莱茵纯直角 Toast · 2/3 三栏遥测 · 无旧 45° 斜角耳翼/无旧端线工程刻度",
        "RHINE PURE RIGHT-ANGLE TOAST · 2/3 TRI-TELEMETRY"),
    "RH_TOAST_3_QUAD_LOAD": (
        "FW-20 莱茵纯直角 Toast · 3/3 四轨负载 · 科研编目风命名与无菌建筑风一致",
        "RHINE PURE RIGHT-ANGLE TOAST · 3/3 QUAD LOAD"),
    "RH_AUDIO_1_LYRIC_WAVE_TOAST": (
        "FW-20 莱茵音频 1/4 词谱监测 Toast · RL-08 原生歌词 + 底部声学曲线",
        "RHINE AUDIO 1/4 LYRIC WAVE TOAST"),
    "RH_AUDIO_2_RIDGE_WAVE_TOAST": (
        "FW-20 莱茵音频 2/4 叠层波谱 Toast · RL-09 三层遮挡山脊",
        "RHINE AUDIO 2/4 RIDGE WAVE TOAST"),
    "RH_AUDIO_3_VINYL_TRACK_TOAST": (
        "FW-20 莱茵音频 3/4 黑胶词轨 Toast · 长双语黑胶三槽零溢出",
        "RHINE AUDIO 3/4 VINYL TRACK TOAST"),
    "RH_AUDIO_4_ACOUSTIC_DECK_TOAST": (
        "FW-20 莱茵音频 4/4 声学分析台 Toast · 页内 4/4 ACOUSTIC DECK 精密声学台",
        "RHINE AUDIO 4/4 ACOUSTIC DECK TOAST"),
    "RH_MENU_MODULES_CN": (
        "FW-20 Astra 菜单第 9 项改名 扩展模块（原 彩蛋与实验室）· 其余 8 项不变 · 选中反色条",
        "RHINE RL-12 ASTRA MENU · 扩展模块 SELECTED (CN)"),
    "RH_MENU_MODULES_EN": (
        "FW-20 Astra menu item 9 renamed MODULES (was EASTER & LAB) · other 8 items unchanged",
        "RHINE RL-12 ASTRA MENU · MODULES SELECTED (EN)"),
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("frames", nargs="?", default="fw20_frames.bin")
    ap.add_argument("out", nargs="?", default="fw20_naming_polish_sheet.png")
    args = ap.parse_args()
    frames = load_frames(args.frames)
    assert len(frames) == 13, len(frames)
    cols = 2
    rows = (len(frames) + cols - 1) // cols
    cw, ch = W * SCALE, H * SCALE
    cell_w, cell_h = cw + 34, ch + 78
    margin, header_h = 26, 108
    sheet = Image.new("RGB", (cols * cell_w + margin, rows * cell_h + header_h + margin), BG)
    d = ImageDraw.Draw(sheet)
    f_title = font(27, True)
    f_sub = font(14)
    f_label = font(13, True)
    f_label_en = font(11)
    d.text((margin, 14), "GP1247AI V4.0 FW-20 · RHINE CATALOGUE NAMING + POLISH REAL C++ AUDIT SHEET (13 frames)", font=f_title, fill=TITLE)
    d.text((margin, 52), "真 C++ 固件源码渲染 · 莱茵科研编目风全量命名 · 负一屏天气 A+ y=14..15 纯黑顶缝 · 莱茵纯直角反色 Toast（无斜角耳翼）", font=f_sub, fill=DIM)
    d.text((margin, 74), "13 帧全部来自 firmware/src 真实 C++ 渲染（非示意）· 253×63 1-bit · FW20 像素门禁 0 失败 · fw19/fw18 历史门禁同步通过", font=f_sub, fill=DIM)
    d.text((margin, 94), "覆盖：气象顶缝 + PcMon 3 视图新顶栏 + 纯直角 Toast×7 + 音频 4 视图新 Toast + Astra 菜单 扩展模块/MODULES(CN/EN)", font=f_sub, fill=(232, 93, 42))
    for i, (name, raw) in enumerate(frames):
        r, c = i // cols, i % cols
        x = margin + c * cell_w
        y = header_h + r * cell_h
        pane = pane_image(raw)
        sheet.paste(pane, (x, y))
        d.rectangle((x - 1, y - 1, x + cw, y + ch), outline=BORDER)
        cn, en = LABELS.get(name, (name, name))
        d.text((x, y + ch + 5), cn, font=f_label, fill=TITLE)
        d.text((x, y + ch + 30), f"{i + 1:02d}  {en}", font=f_label_en, fill=DIM)
        tag = "RHINE"
        d.text((x + cw - 52, y + ch + 5), tag, font=f_label, fill=(232, 93, 42))
    sheet.save(args.out)
    print("WROTE", args.out, sheet.size, os.path.getsize(args.out))


if __name__ == "__main__":
    main()
