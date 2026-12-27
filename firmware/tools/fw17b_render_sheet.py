#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""FW-17B audit sheet: 4 fixed pixel-defect frames + 16 real-C++ UiTransitionEngine motion keyframes."""
import argparse
import os
import struct
from PIL import Image, ImageDraw, ImageFilter, ImageFont

W, H, BANDS, SCALE = 253, 63, 8, 4
BG = (4, 10, 11)
BORDER = (26, 94, 88)
PHOSPHOR = (112, 255, 224)
DIM = (110, 175, 166)
TITLE = (160, 255, 236)

LABELS = {
    "R01_PCMON_FLOW_RAIL_FIX": ("精修 1 · PcMon LT3-06 底部流量尺收束 x=66..186 / RX x=4..60 / TX x=192..249，文字与条 ≥6px 黑缝", "FIX 1 · PCMON FLOW RAIL X=66..186, TEXT x=4..60 / x=192..249"),
    "R02_INBOX_TIME_GAP_FIX": ("精修 2 · Inbox LT3-11 时间戳右对齐 245-tw，正文裁剪 (240-tw)-textX 留 ≥5px 黑缝", "FIX 2 · INBOX TIME RIGHT-ALIGN 245-tw, BODY >=5px GAP"),
    "R03_MENU_TOGGLE_236_FIX": ("精修 3 · Astra LT3-12 拨钮整体右对齐 x=236，与 x=246 刻度滚动条留 9px 黑缝", "FIX 3 · ASTRA TOGGLE RIGHT EDGE x=236, >=6px GAP TO SCROLLBAR"),
    "R04_BRIEFING_TODO_TOP_PAD_FIX": ("精修 4 · Briefing LT3-10 待办卡标题 y=16 / 两条待办 y=26 & y=36 / 底边 y=46 零擦边", "FIX 4 · BRIEFING TODO CARD PAD, TITLE y=16, TASKS y=26/36"),
    "B01_BOOT_0200_ACCESS_TERMINAL": ("开机 1/4 · 0200ms Access 逐字终端 > REQUEST ACCESS // RHINE LAB + 闪烁块光标 + 微网格", "BOOT 0200ms · ACCESS TYPEWRITER TERMINAL"),
    "B02_BOOT_0750_LOGO_STROKE": ("开机 2/4 · 0750ms 正宗 ∞ 220点一笔画（p=0.53 亮尖端）+ 星野", "BOOT 0750ms · RHINE ∞ SINGLE-STROKE + TIP SPARK"),
    "B03_BOOT_1280_ORBIT_AUTH": ("开机 3/4 · 1280ms 双弧反向生长扫描 + 反色切角权限带 ID CONFIRMED // LONE TRAIL", "BOOT 1280ms · DUAL ORBIT SCAN + ID CONFIRMED BAND"),
    "B04_BOOT_1780_DECRYPT_REVEAL": ("开机 4/4 · 1780ms 45° 对角解密 + 4 条反色机密遮挡条错拍抽离 + 星辰点亮", "BOOT 1780ms · DIAGONAL DECRYPT + REDACTION BARS"),
    "T01_TOLONE_0150_CHECKER_WIPE": ("切入孤星 1/4 · 0150ms 旧 M3E 1-bit 精细棋盘磨砂自左向右扫清", "TO LONE 0150ms · CHECKER FROST WIPE"),
    "T02_TOLONE_0520_INFINITY_STROKE": ("切入孤星 2/4 · 0520ms ∞ 单笔画 0.92 + 外围双弧轨环 + RHINE ♦ LAB", "TO LONE 0520ms · ∞ STROKE 0.92 + ORBIT TRACKS"),
    "T03_TOLONE_0860_DECRYPT_REVEAL": ("切入孤星 3/4 · 0860ms 45° 对角解密线 + 4 逻辑区反色遮挡条 + 星辰点亮", "TO LONE 0860ms · DECRYPT REVEAL + REDACTION BARS"),
    "T04_TOLONE_1060_LONE_CLOCK": ("切入孤星 4/4 · 1060ms 完整孤星主屏揭示", "TO LONE 1060ms · FULL LONE CLOCK REVEALED"),
    "W01_TOM3E_0120_DROPLET_FALL": ("切回 M3E 1/4 · 0120ms 亮白水滴带 1px 纯黑护城河自 y=2 加速坠落", "TO M3E 0120ms · MUELSYSE DROPLET FALL"),
    "W02_TOM3E_0420_RIPPLE_OUTER": ("切回 M3E 2/4 · 0420ms 双层有机水波圆环扩张（r1<r 取 M3E / 外侧保留孤星）", "TO M3E 0420ms · ORGANIC RIPPLE OUTER WAVE"),
    "W03_TOM3E_0640_RIPPLE_NEAR": ("切回 M3E 3/4 · 0640ms 外波接近贴边，2px 亮环 + 内尾波 r2=r1-14", "TO M3E 0640ms · RIPPLE NEAR EDGE + INNER TAIL"),
    "W04_TOM3E_0900_M3E_COMPLETE": ("切回 M3E 4/4 · 0900ms 外波消散，完整 M3E 画面呈现", "TO M3E 0900ms · M3E COMPLETE"),
    "D01_PAGE_M3E_PARALLAX_DIR_P1": ("切页 1/4 · M3E dir=+1 0125ms 三层视差弹簧横滑（顶1.15×/主1.0×/底0.85×）", "PAGE M3E dir=+1 0125ms · 3-LAYER PARALLAX SLIDE"),
    "D02_PAGE_LONE_DIR_P1_SWEEP": ("切页 2/4 · 孤星 dir=+1 0170ms 三层视差甩出 + 45° 斜切解密面 + 反色遮挡条", "PAGE LONE dir=+1 0170ms · DIAGONAL SWEEP + BARS"),
    "D03_PAGE_LONE_DIR_M1_BARS": ("切页 3/4 · 孤星 dir=-1 0215ms 反向斜切扫入 + 遮挡条反向抽离", "PAGE LONE dir=-1 0215ms · REVERSE SWEEP + BARS"),
    "D04_PAGE_LONE_LANDING_POMO": ("切页 4/4 · 落地微暗号 0305ms → POMODORO 左侧 S1..S4 自下而上自检闪亮", "PAGE LANDING 0305ms · POMODORO S1..S4 SELF-TEST"),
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
    ap.add_argument("frames", nargs="?", default="fw17b_frames.bin")
    ap.add_argument("out", nargs="?", default="fw17b_transitions_real_sheet.png")
    args = ap.parse_args()
    frames = load_frames(args.frames)
    assert len(frames) == 20, len(frames)
    cols = 2
    rows = (len(frames) + cols - 1) // cols
    cw, ch = W * SCALE, H * SCALE
    cell_w, cell_h = cw + 34, ch + 74
    margin, header_h = 26, 104
    sheet = Image.new("RGB", (cols * cell_w + margin, rows * cell_h + header_h + margin), BG)
    d = ImageDraw.Draw(sheet)
    f_title = font(28, True)
    f_sub = font(15)
    f_label = font(13, True)
    f_label_en = font(11)
    d.text((margin, 18), "GP1247AI V4.0 FW-17B · LONE TRAIL MOTION ENGINE + 4 PIXEL FIXES REAL C++ AUDIT SHEET", font=f_title, fill=TITLE)
    d.text((margin, 58), "真 C++ 固件代码渲染 · 4 帧精修复检 + 开机 2000ms 4帧 + 切入孤星 1100ms 4帧 + 切回 M3E 涟漪 950ms 4帧 + 方向性切页 340ms 4帧", font=f_sub, fill=DIM)
    d.text((margin, 82), "UiTransitionEngine 零堆双帧缓存 (4048B) · Bayer/棋盘磨砂 · easeOutCubic 300/200ms · 38ms 电子微滴 · 20 frames × 4× 505nm", font=f_sub, fill=DIM)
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
        tag = "FIX" if name.startswith("R") else ("PAGE" if name.startswith("D") else ("BOOT" if name.startswith("B") else ("LONE" if name.startswith("T") else "M3E")))
        d.text((x + cw - 64, y + ch + 5), tag, font=f_label, fill=(232, 93, 42))
    sheet.save(args.out)
    print("WROTE", args.out, sheet.size, os.path.getsize(args.out))


if __name__ == "__main__":
    main()
