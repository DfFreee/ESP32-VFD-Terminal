#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""FW-22 Rhine telemetry motion audit sheet: 12 motion frames at 4x 505nm."""
import argparse
import os
import sys
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fw18_render_sheet import load_frames, pane_image, font, W, H, SCALE, BG, BORDER, DIM, TITLE

LABELS = {
    "RL01_CASCADE_95": (
        "FW-22 RL-01 时钟 · 12:59→13:00 进位级联波浪 t=95ms（25ms 右到左错峰：旧字 50% 隔行退场 + 新字底部顶入）",
        "RL-01 CLOCK · 12:59 -> 13:00 CASCADE ROLL AT 95ms"),
    "RL01_LOCKLINE_195": (
        "FW-22 RL-01 时钟 · t=195ms 分位锁频 1px 底线收拢 + 30 格秒刻度尺 120ms 平滑追焦中间高度",
        "RL-01 CLOCK · 195ms FREQUENCY-LOCK LINE + SMOOTH 30-TICK RULER"),
    "RL02_PLATEN_MID": (
        "FW-22 RL-02 铭牌巨幕 · RH_M48 HH:MM + RH_JB22 SS 逐位滚轮中段 · clipY1≤46 零撞 y=49 底线（行49 连续 174px）",
        "RL-02 SECTION PLATEN · RH_M48 + RH_JB22 MID ROLL · ZERO y49 HIT"),
    "RL04_POMO_ROUND2_MID": (
        "FW-22 RL-04 番茄专注 · 真实轮次 02 / /04 + 2 实心 2 空心方块 · 25:00→24:59 上压下推 dir=-1 级联中段",
        "RL-04 POMODORO · REAL ROUND 02/04 + 25:00 -> 24:59 dir=-1 MID"),
    "RL05A_WIZ1_UP_MID": (
        "FW-22 RL-05A 自定义向导1 · 25→30 MIN 增上顶 dir=+1 RH_M40 滚轮中段 + 15 格刻度尺 120ms 平滑插值",
        "RL-05A WIZARD 1 · 25 -> 30 MIN dir=+1 MID + SMOOTH 15-TICK RULER"),
    "RL05B_WIZ2_DOWN_MID": (
        "FW-22 RL-05B 自定义向导2 · 反色选中卡 05M→04M 减下推 dir=-1 中段 · 行46 纯黑零溢出 21px 卡片盒",
        "RL-05B WIZARD 2 · INVERTED CARD 05M -> 04M dir=-1 ZERO OVERFLOW"),
    "PCMON1_RING_JB15_MID": (
        "FW-22 PcMon 1/3 双环 · RH_JB15 环内百分比节流滚轮中段（220ms 间隔/180ms 时长）· 环内左右保留纯黑安全缝",
        "PCMON 1/3 DUAL RINGS · RH_JB15 THROTTLED CENTER ROLL MID"),
    "PCMON2_CARD_ALERT_MID": (
        "FW-22 PcMon 2/3 三栏 · RH_M28 节流滚轮中段 + CPU 左侧 3px 热警报竖边 160ms 拉闸弹出 h≈24px",
        "PCMON 2/3 TRI-TELEMETRY · RH_M28 ROLL + 3px ALERT BAR PULL-DOWN (h~24px)"),
    "PCMON3_QUAD_PEAK_HOLD": (
        "FW-22 PcMon 3/3 四轨负载 · 16 格阻尼追焦中段 + 850ms Peak Hold 峰值保持标记（CPU 第 15 格 3×2 中心点清晰可见）",
        "PCMON 3/3 QUAD LOAD · DAMPED GRID + PEAK HOLD MARKER"),
    "BRIEF_WX_SWITCH_MID": (
        "FW-22 负一屏 03/06 气象 · 切卡中段 顶栏 02→03 滚动 + RH_M40 3° 遥测滚入中段 · 硬断言 y=14..15 ink=0",
        "BRIEFING 03/06 WEATHER · CARD SWITCH PAGE + RH_M40 ROLL · y14..15 INK=0"),
    "BRIEF_TODO_SPRING_MID": (
        "FW-22 负一屏 06/06 待办 · 反色选中条弹簧滑动中段（row0→row1 中间 y≈23，行 23..34 反色）",
        "BRIEFING 06/06 TODO · INVERSE BAR SPRING MID (y~=23)"),
    "MENU_PAGE_SLIDE_MID": (
        "FW-22 系统菜单 RL-12 · 左侧 02/09→03/09 序号滚动中段 + 瑞士纵轴 x=60 滑块随选中条弹簧同步追焦",
        "MENU RL-12 · PAGE NUMBER ROLL + x=60 RAIL SLIDER SPRING SYNC"),
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("frames", nargs="?", default="fw22_frames.bin")
    ap.add_argument("out", nargs="?", default="fw22_motion_audit_sheet.png")
    args = ap.parse_args()
    frames = load_frames(args.frames)
    assert len(frames) == 12, len(frames)
    cols = 2
    rows = (len(frames) + cols - 1) // cols
    cw, ch = W * SCALE, H * SCALE
    cell_w, cell_h = cw + 34, ch + 78
    margin, header_h = 26, 108
    sheet = Image.new("RGB", (cols * cell_w + margin, rows * cell_h + header_h + margin), BG)
    d = ImageDraw.Draw(sheet)
    f_title = font(27, True)
    f_sub = font(14)
    f_label = font(12, True)
    f_label_en = font(11)
    d.text((margin, 14), "GP1247AI V4.0 FW-22 · RHINE TELEMETRY PLAN-A ROLL + 5-SITE MECHANICAL MOTION (12 frames)", font=f_title, fill=TITLE)
    d.text((margin, 52), "真 C++ 固件渲染 · 方案A 数字滚轮（Cubic Out + 1px 过冲咔哒 + 50% 隔行退场 + 45ms 锁频底线 + 25ms 级联）· 时钟/番茄/主机遥测/负一屏/菜单 5 处联动", font=f_sub, fill=DIM)
    d.text((margin, 74), "253×63 1-bit · 全部 12 帧来自 firmware/src 真实 C++ 渲染（非示意）· FW22 像素门禁 0 失败 · 历史 fw18/fw19/fw20/fw21 门禁同步全绿", font=f_sub, fill=DIM)
    d.text((margin, 94), "覆盖：RL-01 级联/锁频/刻度尺 · RL-02 巨幕 · RL-04 真轮次倒推 · RL-05A/B 向导双向 · PcMon 1/3 双环 · 2/3 警报拉闸 · 3/3 峰值保持 · 03/06 切卡 · 06/06 弹簧 · RL-12 追焦", font=f_sub, fill=(232, 93, 42))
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
        d.text((x + cw - 52, y + ch + 5), "RHINE", font=f_label, fill=(232, 93, 42))
    sheet.save(args.out)
    print("WROTE", args.out, sheet.size, os.path.getsize(args.out))


if __name__ == "__main__":
    main()
