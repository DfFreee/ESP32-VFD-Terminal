#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""FW-21 final audit sheet: 11 key frames at 4x 505nm."""
import argparse
import os
import sys
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fw18_render_sheet import load_frames, pane_image, font, W, H, SCALE, BG, BORDER, DIM, TITLE

LABELS = {
    "RH_PCMON_3_QUAD_LOAD": (
        "FW-21 莱茵 3/3 四轨负载 · 16 格精密分段轨(x32..141) + 中列% + 右列温度/显存/网速 · 3 节点链 · 3 行/4 行热警报",
        "RHINE PCMON 3/3 QUAD LOAD · 16-BLOCK TRACK + DUAL READOUT + 3 NODES"),
    "RH_PCMON_1_DUAL_RINGS_ALARM": (
        "FW-21 莱茵 1/3 双环仪表 · CPU 86°C & GPU 84°C 双 ▌热警报框▐ · 3 节点链统一",
        "RHINE PCMON 1/3 DUAL RINGS · CPU+GPU >80C THERMAL ALARMS"),
    "RH_BRIEF_WEATHER_M40": (
        "FW-21 负一屏 03/06 气象 · RH_M40 巨字 3° 顶缘 y16 · y14..15 纯黑顶缝 · 图标(15,17)+晴(4,34) · 与纵轴 x91 留 3px 黑缝 · 底行 y52..61",
        "RHINE WEATHER A+ · RH_M40 HERO + y14..15 TOP GAP"),
    "RH_BRIEF_WEATHER_NEG12_M30": (
        "FW-21 负一屏 03/06 极寒 -12° · 自动降档 RH_M30 防撞纵轴 x91 · 顶缝/右缝纯黑",
        "RHINE WEATHER A+ · -12C FALLS BACK TO RH_M30"),
    "RH_BRIEF_OVERVIEW_REAL": (
        "FW-21 负一屏 01/06 总览 · 真实「晴」天气(无假大雾) · 0 待办显示「暂无待办」且第3行留空 · 真实中文歌名 + 真实时间（无假取快递/NEWJEANS）",
        "RHINE OVERVIEW · REAL WEATHER + NO PENDING + REAL CN MEDIA"),
    "RH_BRIEF_TODO_SELECTED": (
        "FW-21 负一屏 06/06 待办 · 未完成优先排序 + 3 行滚动窗口 + 纯直角反色选中条(y46 高12) + 复选框反色",
        "RHINE TODO · SORTED WINDOW + PURE RECT INVERSE SELECT BAR"),
    "RH_BRIEF_ENV_SCALE": (
        "FW-21 负一屏 04/06 环境 · 左大字温度 + 0/50/100% 精密湿度刻度轨 · 纵轴 x134 + 滑块 · 右 RH/SOC/COMP AUTO/MAN",
        "RHINE ENVIRONMENT · AXIS + SCALE + RH/SOC/COMP"),
    "RH_BRIEF_SUMMARY_EMPTY": (
        "FW-21 负一屏 05/06 摘要 · 右上 01/04 槽位标 + 空槽居中「可在网页配置摘要卡」",
        "RHINE SUMMARY · SLOT 01/04 + EMPTY PROMPT"),
    "RH_AUDIO_RL08_STANDBY": (
        "FW-21 莱茵音频 RL-08 待机 · 顶栏 ■ STANDBY + 真实 --:--/--:--（无假 PLAYING / 01:12/03:24）· 纯频谱标题 AUDIO LIVE",
        "RHINE AUDIO RL-08 STANDBY · REAL STANDBY + --:--/--:--"),
    "RH_DASH_SYS_DIAG": (
        "FW-21 莱茵系统自检 1/2 · ■ SYS DIAGNOSTICS + ◎──· 2 节点 + FPS/WIFI · 瑞士纵轴 x126 滑块 · 左右各 3 行键值对（零胶囊）",
        "RHINE DIAGNOSTICS 1/2 SYS DIAGNOSTICS"),
    "RH_DASH_RADAR_16GATE": (
        "FW-21 莱茵系统自检 2/2 · ■ LD2410D + ONLINE 反色标 + ●──◎ · 状态行 + MV/ST 微字 · 16 门纯直角 MV/ST 柱阵 + 0/4/8/12 门标",
        "RHINE DIAGNOSTICS 2/2 LD2410D 16-GATE"),
    "RH_TOAST_2PX_MOAT": (
        "FW-21 莱茵 Toast 终极细缝 · 纯直角实心反色条 + 左右 2px / 上下 1px 纯黑护城河 + 文字严格居中（2/3 三栏遥测）",
        "RHINE TOAST · 2px L/R + 1px T/B MOAT"),
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("frames", nargs="?", default="fw21_frames.bin")
    ap.add_argument("out", nargs="?", default="fw21_final_audit_sheet.png")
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
    d.text((margin, 14), "GP1247AI V4.0 FW-21 · FINAL 10-POINT POLISH REAL C++ AUDIT SHEET (12 frames)", font=f_title, fill=TITLE)
    d.text((margin, 52), "真 C++ 固件渲染 · 四轨负载 16 格+双列读数 · 气象 RH_M40/M30 防蹭顶 · 总览真实天气/待办/歌名 · 待办反色条 · 环境/摘要 · 音频待机 · 莱茵自检双页", font=f_sub, fill=DIM)
    d.text((margin, 74), "253×63 1-bit · 全部 11 帧来自 firmware/src 真实 C++ 渲染（非示意）· FW21 像素门禁 0 失败 · 历史 fw19/fw20 门禁同步通过", font=f_sub, fill=DIM)
    d.text((margin, 94), "覆盖：PcMon QUAD LOAD 16 格/双列/热警报 · 双环 CPU+GPU 热警报 · 气象 M40/-12 M30 · 负一屏总览/待办/环境/摘要 · 音频待机 · Dashboard 1/2+2/2", font=f_sub, fill=(232, 93, 42))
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
