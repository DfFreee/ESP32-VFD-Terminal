#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""FW-17A audit sheet: 17 Lone Trail real-C++ frames + 2 M3E regression frames at 4x 505nm."""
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
    "L01_CLOCK_DIAL0_SKYDOME": ("时钟表盘 0 · LT3-01 天穹地平线星轨 HUD（大雾 0° / 34px 切角 09:09 / 游标秒尺）", "CLOCK DIAL 0 · LT3-01 SKY-DOME HORIZON HUD"),
    "L02_CLOCK_DIAL1_GIANT_STAMP": ("时钟表盘 1 · LT3-02 莱茵星海竖印巨幕（44px 切角 09:09 / 左侧竖印 / 右侧 60s 燃料柱）", "CLOCK DIAL 1 · LT3-02 GIANT STAMP + VERTICAL FUEL BAR"),
    "L03_CLOCK_DIAL2_DUAL_CLIMATE": ("时钟表盘 2 · LT3-03 双域星象气候档案（36px + SS 反色块 / 室外 & 室内切角卡）", "CLOCK DIAL 2 · LT3-03 DUAL-DOMAIN CLIMATE DOSSIER"),
    "L04_POMO_APOLLO_24_38": ("番茄专注 · LT3-04 阿波罗多级发射倒计时台（S1..S4 / T-24:38 / 分段燃料槽）", "POMODORO · LT3-04 APOLLO LAUNCH COUNTDOWN"),
    "L05_POMO_WIZARD1_FOCUS": ("番茄向导 1/2 · LT3-05A 星轨专注时长设定（RL-CFG 1/2 防切字印章 / 28px / 游标尺）", "POMO WIZARD 1/2 · LT3-05A FOCUS DURATION"),
    "L06_POMO_WIZARD2_BREAK": ("番茄向导 2/2 · LT3-05B 休息与轮次（RL-CFG 2/2 / 3 张 45° 切角卡）", "POMO WIZARD 2/2 · LT3-05B BREAK & CYCLES"),
    "L07_PCMON_HALFARC_COCKPIT": ("性能视图 0 · LT3-06 航空驾驶舱半圆弧推力表 + PARAM + 双向流量尺", "PCMON 0 · LT3-06 COCKPIT HALF-ARC GAUGES + RX/TX SCALE"),
    "L08_PCMON_PUNCHCARD_HOT": ("性能视图 1 · LT3-07 穿孔卡遥测 + 独立热警报块（CPU 86C>80 → [!] HOT + 86C 巨字）", "PCMON 1 · LT3-07 PUNCH-CARD TELEMETRY + HOT BLOCK"),
    "L09_PCMON_SCOPE_LONE": ("性能视图 2 · 孤星双通道示波器（CPU/GPU 切角印章 + 瑞士网格）", "PCMON 2 · LONE DUAL-CHANNEL OSCILLOSCOPE"),
    "L10_PCMON_TRACKS_LONE": ("性能视图 3 · 孤星 4 轨分段刻痕仪表条（CPU/GPU/RAM/FAN + 右对齐读数）", "PCMON 3 · LONE 4-TRACK SEGMENTED BURN BARS"),
    "L11_AUDIO_FILM_LYRICS": ("音频视图 0 · LT3-08 35mm 电影胶片齿孔星海歌词窗（真实 0x05/0x03 歌词 + 对称频谱）", "AUDIO 0 · LT3-08 35MM FILM SPROCKET LYRIC WINDOW"),
    "L12_AUDIO_PULSAR_RIDGES": ("音频视图 1 · LT3-09 深空脉冲星声波山脊（三层错落遮挡 + 歌词“再次登场” + 进度）", "AUDIO 1 · LT3-09 PULSAR ACOUSTIC HORIZON (3 LAYERS)"),
    "L13_AUDIO_REEL_3SLOT": ("音频视图 2 · 孤星开盘机（Ø42 三孔卷盘 + 磁头臂 + 0x08 三槽歌词窗无叠水印）", "AUDIO 2 · LONE REEL-TO-REEL 3-SLOT LYRIC WINDOW"),
    "L14_BRIEFING_TRIMOUNT": ("今日负一屏 · LT3-10 特里蒙控制塔破穹轨迹总控板（索引耳 / TERRA 抛物线 / TODO / 磁带条）", "BRIEFING · LT3-10 TRIMOUNT CONTROL TOWER CONSOLE"),
    "L15_INBOX_TIMELINE": ("通知中心 · LT3-11 星空时间轴 + 警示斜纹反色 [HIGH] + 选中高亮", "INBOX · LT3-11 STAR TIMELINE + CAUTION HATCH CARDS"),
    "L16_ASTRA_MENU_STARMAP": ("Astra 星图系统菜单 · LT3-12 第 9 项 UI THEME（RL-SYS / 4 行切角反色光带 / 机械拨钮 / 星图徽标）", "ASTRA MENU · LT3-12 9-ITEM STAR-MAP CONFIG MATRIX"),
    "L17_RHINE_LAUNCH_LOGO": ("莱茵生命 ∞(+/-) 启航帧 · LT3-13 正宗 220 点等弧长轮廓 + 2px 缠绕断口 + RHINE·LAB // LONE TRAIL", "RHINE LAB ∞(+/-) LAUNCH EMBLEM · LT3-13"),
    "M01_M3E_CLOCK_REGRESSION": ("M3E 回归对照 · uiTheme==0 表盘 0（原 M3E 三层天气表盘，零退化）", "M3E REGRESSION · uiTheme==0 CLOCK DIAL 0"),
    "M02_M3E_PCMON_REGRESSION": ("M3E 回归对照 · uiTheme==0 性能视图 1（原 M3E 双圆环，零退化）", "M3E REGRESSION · uiTheme==0 PCMON DUAL RINGS"),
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


def pane_image(raw):
    mask = frame_image(raw)
    core = mask.resize((W * SCALE, H * SCALE), Image.Resampling.NEAREST)
    pw, ph = core.size
    screen = Image.new("RGB", (pw, ph), (2, 8, 8))
    glow_src = core.filter(ImageFilter.GaussianBlur(7))
    glow = Image.new("RGB", (pw, ph), (0, 0, 0))
    pxs = core.convert("RGB").get_flattened_data() if hasattr(core, "get_flattened_data") else core.convert("RGB").getdata()
    glow.putdata([(int(r * 0.20), int(g * 0.80), int(b * 0.68)) for (r, g, b) in pxs])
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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("frames", nargs="?", default="fw17a_frames.bin")
    ap.add_argument("out", nargs="?", default="fw17a_lone_trail_real_sheet.png")
    args = ap.parse_args()
    frames = load_frames(args.frames)
    assert len(frames) == 19, len(frames)
    cols = 2
    rows = (len(frames) + cols - 1) // cols
    cw, ch = W * SCALE, H * SCALE
    cell_w, cell_h = cw + 34, ch + 74
    margin, header_h = 26, 104
    sheet = Image.new("RGB", (cols * cell_w + margin, rows * cell_h + header_h + margin), BG)
    d = ImageDraw.Draw(sheet)
    f_title = font(29, True)
    f_sub = font(15)
    f_label = font(13, True)
    f_label_en = font(11)
    d.text((margin, 18), "GP1247AI V4.0 FW-17A · LONE TRAIL DUAL-UI REAL C++ AUDIT SHEET (cfg.uiTheme==1)", font=f_title, fill=TITLE)
    d.text((margin, 58), "真 C++ 固件代码渲染 · 17 帧孤星 Lone Trail (NVS v21) + 2 帧 M3E 回归 · 253×63 1-bit · 4× 505nm 荧光 · 逐帧 wake zones bad=0", font=f_sub, fill=DIM)
    d.text((margin, 82), "NVS v21 + LoneTrailKit (zero heap, PROGMEM 220-pt Rhine ∞) + 6 core pages + 9-item Astra menu", font=f_sub, fill=DIM)
    for i, (name, raw) in enumerate(frames):
        r, c = i // cols, i % cols
        x = margin + c * cell_w
        y = header_h + r * cell_h
        pane = pane_image(raw)
        sheet.paste(pane, (x, y))
        d.rectangle((x - 1, y - 1, x + cw, y + ch), outline=BORDER)
        cn, en = LABELS.get(name, (name, name))
        d.text((x, y + ch + 5), cn, font=f_label, fill=TITLE)
        d.text((x, y + ch + 29), f"{i + 1:02d}  {en}", font=f_label_en, fill=DIM)
        d.text((x + cw - 56, y + ch + 5), "LONE" if name.startswith("L") else "M3E", font=f_label, fill=(232, 93, 42) if name.startswith("L") else DIM)
    sheet.save(args.out)
    print("WROTE", args.out, sheet.size, os.path.getsize(args.out))


if __name__ == "__main__":
    main()
