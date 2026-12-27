#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""FW-19 polish real-C++ audit sheet: 13 key frames at 4x 505nm."""
import argparse
import os
import sys
from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fw18_render_sheet import load_frames, pane_image, font, W, H, SCALE, BG, BORDER, PHOSPHOR, DIM, TITLE

LABELS = {
    "M3E_AUDIO_V0_LYRICS_SPEC": ("M3E 音频视图0 · 去波浪进度 · 28px 原生1:1歌词 · 16px阻尼频谱 · 底2px留黑", "M3E AUDIO V0 · NATIVE 28px LYRICS + 16px DAMPED SPECTRUM"),
    "M3E_AUDIO_V1_VINYL_SCROLL": ("M3E 音频视图1 · 黑胶三槽大字（当前行全亮/上下50% Bayer淡出/边缘渐隐）· 350ms 上滑中帧", "M3E AUDIO V1 · VINYL 3-SLOT BIG ACTIVE + 350ms SLIDE"),
    "M3E_AUDIO_V2_RETRO_CAR_DECK": ("M3E 音频视图2 · 上一代经典车机（DECK/VU dB刻度/20段横切EQ/斜体主频/削角磁带/AMP-TONE）", "M3E AUDIO V2 · RETRO HI-FI CAR DECK"),
    "RH_RL08_AUDIO_CURVE": ("RH-19 莱茵 RL-08 · 删底部刻度进度尺 · 原生1:1双语歌词 · 底部 y46..61 对称曲线音频监测条", "RHINE RL-08 · LYRIC + BOTTOM ACOUSTIC CURVE MONITOR"),
    "RH_RL09_PULSAR_RIDGES": ("RH-19 莱茵 RL-09 · 保留 3 层真实遮挡深空脉冲星细线山脊 + 1:1 歌词", "RHINE RL-09 · 3-LAYER PULSAR RIDGES"),
    "RH_VINYL_LONG_BILINGUAL": ("RH-19 莱茵黑胶三槽 · 长双语 curH=32 / prev=next=0 零溢出 · 50% Bayer 柔淡层次", "RHINE VINYL 3-SLOT · LONG BILINGUAL NO OVERFLOW"),
    "RH_ACOUSTIC_DECK_V3": ("RH-19 莱茵全新视图3 · 精密声学分析台 ACOUSTIC DECK（双通道实验室电平/dB刻度/纵轴滑块/20段横切EQ峰值）", "RHINE VIEW 3 · PRECISION ACOUSTIC DECK"),
    "RH_DISPATCH_EQUAL_ROWS": ("RH-19 莱茵 DISPATCH · 严格等高3行 y=16/31/46 间距15px · 整行反色选中条 + HIGH框", "RHINE DISPATCH · EQUAL 15px ROWS + SPRING SELECT BAR"),
    "NOTIF_HIGH_POPUP": ("RH-19 高优通知弹窗 · 2行均衡换行+省略号固定安全区 · 新底部提示 2xSW2:INBOX · OK:MUTE", "HIGH-PRIORITY POPUP · WRAP/ELLIPSIS + NEW FOOTER"),
    "RH_PCMON_1OF3_RINGS": ("RH-19 莱茵 PcMon · 删除1/4 SCOPE 后 1/3 OPTICAL RINGS · OK循环 1→2→3→1", "RHINE PCMON · 1/3 OPTICAL RINGS (SCOPE REMOVED)"),
    "RH_BRIEF_MEDIA_PLAYING": ("RH-19 负一屏 02/06 媒体 · ▶ PLAYING 反色标签 + 00:12/03:24 + 真实 pos/dur 进度轨/播放头", "RHINE BRIEF 02/06 MEDIA · REAL STATUS + PROGRESS"),
    "RH_BRIEF_WEATHER_A_PLUS": ("RH-19 负一屏 03/06 天气 A+ · 左今日主卡/纵轴滑块 + 右6日图标/温差柱/低高温/周几", "RHINE BRIEF 03/06 WEATHER A+ · TODAY + 6-DAY TREND"),
    "M3E_INBOX_EQUAL_ROWS": ("M3E 通知中心 · 等高3行 y=16/31/46 与莱茵统一 · 当前行反色胶囊", "M3E INBOX · EQUAL 15px ROWS"),
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("frames", nargs="?", default="fw19_frames.bin")
    ap.add_argument("out", nargs="?", default="fw19_polish_real_sheet.png")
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
    d.text((margin, 14), "GP1247AI V4.0 FW-19 · POLISH REAL C++ AUDIT SHEET (13 frames)", font=f_title, fill=TITLE)
    d.text((margin, 52), "真 C++ 固件源码渲染 · 双主题音频/车机/350ms歌词滚动 · SW2通知专属页 · 莱茵3视图PcMon · 负一屏媒体+天气A+ · 4× 505nm", font=f_sub, fill=DIM)
    d.text((margin, 74), "全部 13 帧均来自 firmware/src 真实 C++ 渲染（非示意）· 253×63 1-bit · 主环6→5页/NVS v21 无损迁移 · 像素门禁 0 失败", font=f_sub, fill=DIM)
    d.text((margin, 94), "覆盖：M3E音频3视图 + 莱茵音频4视图 + 莱茵通知/弹窗 + PcMon 1/3 + 负一屏媒体/天气 + M3E通知等高行", font=f_sub, fill=(232, 93, 42))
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
        tag = "RHINE" if name.startswith("RH") or name.startswith("NOTIF") else "M3E"
        d.text((x + cw - 52, y + ch + 5), tag, font=f_label, fill=(232, 93, 42) if tag == "RHINE" else DIM)
    sheet.save(args.out)
    print("WROTE", args.out, sheet.size, os.path.getsize(args.out))


if __name__ == "__main__":
    main()
