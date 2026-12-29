#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""smtc_lyrics.py — Windows SMTC lyrics feeder for the VFD AUDIO page.

Why this exists: the audio sender (C#) gets the spectrum from WASAPI, but .NET
Framework cannot reach Windows.Media.Control without WinRT projections. This
small Python sidecar reads the *real* media session (title / artist / position /
play state), fetches synced LRC, rasterizes the current line to a 1-bit strip
and pushes it to the display as a 0x05 LYRIC_BITMAP packet.

Packet (UDP 4214, same framing as AppPcMon):
  [0]=0xAA [1]=0x55 [2]=0x05 [3]=lenL [4]=lenH [5..]payload [5+len]=crc8
  payload: flags(1) scrollPps(1) width(u16 LE) height(1) then 1-bit rows, MSB-left

Usage:
  python smtc_lyrics.py [--host vfd.local] [--port 4214] [--verbose]
"""
import argparse
import asyncio
import ctypes
import hashlib
import io
import json
import math
import os
import re
import socket
import struct
import sys
import time
import urllib.parse
import urllib.request

try:
    from PIL import Image, ImageDraw, ImageFont
except Exception:
    print("[smtc] Pillow is required: pip install pillow", flush=True)
    raise SystemExit(1)

# FW-COMP-04: Python 3.12 official WinRT projection (pip winrt-*) with legacy winsdk fallback.
SMTC_BACKEND = "?"
try:
    from winsdk.windows.media.control import (
        GlobalSystemMediaTransportControlsSessionManager as SessionManager,
    )
    from winsdk.windows.media.control import (
        GlobalSystemMediaTransportControlsSessionPlaybackStatus as PlaybackStatus,
    )
    SMTC_BACKEND = "winsdk"
except Exception:
    try:
        from winrt.windows.media.control import (
            GlobalSystemMediaTransportControlsSessionManager as SessionManager,
        )
        from winrt.windows.media.control import (
            GlobalSystemMediaTransportControlsSessionPlaybackStatus as PlaybackStatus,
        )
        SMTC_BACKEND = "winrt"
    except Exception as exc:  # pragma: no cover
        print("[smtc] SMTC runtime missing: pip install winrt-runtime winrt-Windows.Foundation "
              "winrt-Windows.Foundation.Collections winrt-Windows.Media.Control (or legacy winsdk): %s" % exc,
              flush=True)
        raise SystemExit(1)

LYR_W, LYR_H = 640, 16
LYR_WRAP_W, LYR_WRAP_H = 250, 30
# #COMP-10C: Rhine 1/3 full-width viewport is x=3..249 (247px wide); allow up to 640px
# for ultra-long rap/bilingual lines (zero ellipsis chopping!).
RHINE_LYR_SAFE_W = 247
LYR_BI_MAX_W = 640
LYR_MARQUEE_MIN_PPS = 36
LYR_MARQUEE_MAX_PPS = 140
LYR_START_PAUSE_S = 0.25
LYR_TAIL_MARGIN_S = 0.35
VINYL_W = 192
# FW-COMP-07: hard cap for packed prev/cur/next bitmap; leaves margin inside
# M3E right stage (47px) and Rhine stage (46px) without bottom clipping.
VINYL_MAX_TOTAL_H = 44
# V3.8.31: scheduled tasks can run with an empty LOCALAPPDATA -> never fall back to a
# bare relative "VFD_Terminal\lrc_cache" (which would land in the process CWD).
_LOCAL_APP_DATA = os.environ.get("LOCALAPPDATA") or os.path.expanduser("~\\AppData\\Local")
CACHE_DIR = os.path.join(_LOCAL_APP_DATA, "VFD_Terminal", "lrc_cache")


def crc8(data):
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if (crc & 0x80) else ((crc << 1) & 0xFF)
    return crc


def frame(ptype, payload):
    n = len(payload)
    pkt = bytes([0xAA, 0x55, ptype, n & 0xFF, (n >> 8) & 0xFF]) + payload
    return pkt + bytes([crc8(pkt[2:])])


def utf8_truncate(text, max_bytes):
    """Truncate a string cleanly on UTF-8 character boundaries."""
    raw = (text or "").encode("utf-8", errors="ignore")
    if len(raw) <= max_bytes:
        return raw
    cut = raw[:max_bytes]
    while cut:
        try:
            cut.decode("utf-8")
            return cut
        except UnicodeDecodeError:
            cut = cut[:-1]
    return b""


def send_win32_media_key(cmd):
    """Fallback Win32 media key injection when SMTC session rejects or is absent."""
    vk_map = {1: 0xB3, 2: 0xB1, 3: 0xB0}  # PLAY_PAUSE, PREV_TRACK, NEXT_TRACK
    vk = vk_map.get(cmd)
    if vk is None:
        return False
    try:
        user32 = ctypes.windll.user32
        user32.keybd_event(vk, 0, 0x0001, 0)          # KEYEVENTF_EXTENDEDKEY
        user32.keybd_event(vk, 0, 0x0001 | 0x0002, 0) # KEYEVENTF_KEYUP
        return True
    except Exception:
        return False


def _sanitize_lyric_text(text):
    """FW-COMP-05: strip BOM / zero-width / bidi-format / control chars that render as stray tofu."""
    s = "" if text is None else str(text)
    # Hangul filler / choseong-jungseong fillers -> normal space (never tofu)
    s = s.replace("\u3164", " ").replace("\u115f", " ").replace("\u1160", " ")
    # BOM, zero-width, bidi embedding/override/isolate, soft hyphen, combining grapheme joiner, etc.
    s = re.sub(r"[\ufeff\u200b-\u200f\u202a-\u202e\u2060-\u206f\u00ad\u034f\u061c\u180e\ufff9-\ufffb]", "", s)
    # controls: line/tab breaks become spaces, remaining C0/DEL removed
    s = s.replace("\r", " ").replace("\n", " ").replace("\t", " ")
    s = re.sub(r"[\x00-\x1f\x7f]", "", s)
    return s


import struct

# FW-COMP-11: Pure 10x10 pixel bitmap font loader (cn10_gb2312.bin / F10B format, 25,869 glyphs).
# Eliminates 10px/11px Microsoft YaHei vector-binarization mush on dense CJK characters (墨/嗯/魔).
class _Cn10BitmapFont:
    def __init__(self, path):
        self.path = path
        self.glyphs = {}
        self.size = 10
        with open(path, "rb") as fh:
            data = fh.read()
        if len(data) < 8 or data[:4] != b"F10B":
            raise ValueError("Invalid F10B font header")
        cnt = struct.unpack_from("<I", data, 4)[0]
        if len(data) < 8 + cnt * 22:
            raise ValueError("Truncated F10B font file")
        for i in range(cnt):
            rec = struct.unpack_from("<H10H", data, 8 + i * 22)
            self.glyphs[rec[0]] = rec[1:]

    def has_char(self, ch):
        return ord(ch) in self.glyphs

    def getmetrics(self):
        return (9, 1)

    def getlength(self, text):
        w = 0.0
        for ch in text:
            o = ord(ch)
            if o < 0x80:
                w += 3.0 if ch == " " else 6.0
            else:
                w += 10.0 if o in self.glyphs else 6.0
        return w

    def draw_onto(self, img, x, y, text):
        pix = img.load()
        W, H = img.size
        cx = int(round(x))
        ty = int(round(y))
        for ch in text:
            o = ord(ch)
            if o < 0x80:
                cx += 3 if ch == " " else 6
                continue
            rows = self.glyphs.get(o)
            if rows is None:
                cx += 6
                continue
            for r in range(10):
                bits = rows[r]
                if not bits:
                    continue
                py = ty + r
                if py < 0 or py >= H:
                    continue
                for c in range(10):
                    if bits & (1 << (9 - c)):
                        px = cx + c
                        if 0 <= px < W:
                            pix[px, py] = 1
            cx += 10


def _load_cn10_font():
    here = os.path.dirname(os.path.abspath(__file__))
    candidates = (
        os.path.normpath(os.path.join(here, "..", "fonts", "cn10_gb2312.bin")),
        os.path.normpath(os.path.join(here, "..", "..", "flasher", "cn10_gb2312.bin")),
        os.path.normpath(os.path.join(here, "..", "..", "firmware", "release", "cn10_gb2312.bin")),
        os.path.normpath(os.path.join(here, "..", "..", "..", "firmware", "release", "cn10_gb2312.bin")),
    )
    for p in candidates:
        if os.path.isfile(p):
            try:
                return _Cn10BitmapFont(p)
            except Exception:
                continue
    return None


_CN10_FONT = _load_cn10_font()

# FW-COMP-06 / FW-COMP-11: bundled SIL OFL Montserrat for Latin, pure pixel CN10 / SimSun-12 for CJK.
FONT_FAMILY_NAMES = ("main", "latin", "ko", "ja", "sym")
LOCAL_FONT_DIR = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "fonts"))
_FONT_FAMILY_FILES = {
    "main": {
        "regular": ("simsun.ttc", "simhei.ttf", "msyh.ttc", "msyh.ttf"),
        "bold": ("simsun.ttc", "simhei.ttf", "msyhbd.ttc", "msyh.ttc"),
    },
    "latin": {
        "regular": ("Montserrat-Medium.ttf", "msyh.ttc", "simhei.ttf"),
        "bold": ("Montserrat-SemiBold.ttf", "Montserrat-Medium.ttf", "msyhbd.ttc"),
    },
    "ko": {
        "regular": ("malgun.ttf", "malgunbd.ttf"),
        "bold": ("malgunbd.ttf", "malgun.ttf"),
    },
    "ja": {
        "regular": ("YuGothM.ttc", "YuGothB.ttc", "msgothic.ttc"),
        "bold": ("YuGothB.ttc", "YuGothM.ttc", "msgothic.ttc"),
    },
    "sym": {
        "regular": ("seguisym.ttf", "simhei.ttf"),
        "bold": ("seguisym.ttf", "simhei.ttf"),
    },
}
_FONT_CACHE = {}
_FONT_SPEC_CACHE = {}


def _load_ttf_cached(filename, size):
    key = (filename, int(size))
    if key in _FONT_CACHE:
        return _FONT_CACHE[key]
    font = None
    candidates = []
    try:
        if LOCAL_FONT_DIR:
            candidates.append(os.path.join(LOCAL_FONT_DIR, filename))
    except Exception:
        pass
    candidates.append("C:/Windows/Fonts/" + filename)
    for path in candidates:
        try:
            # Local bundled SIL OFL fonts first, then stock Windows fonts.
            if not path or not os.path.isfile(path):
                continue
            font = ImageFont.truetype(path, int(size))
            break
        except Exception:
            font = None
    _FONT_CACHE[key] = font
    return font


def load_font_family(size, bold, family="main"):
    """Load (cached) one script family at size+bold; #COMP-11 uses pure pixel CN10 for <=11px & SimSun@12px."""
    if family == "main":
        if int(size) <= 11 and _CN10_FONT is not None:
            return _CN10_FONT
        if int(size) == 12:
            ss = _load_ttf_cached("simsun.ttc", 12)
            if ss is not None:
                return ss
            if _CN10_FONT is not None:
                return _CN10_FONT
    style = "bold" if bold else "regular"
    files = _FONT_FAMILY_FILES.get(family, {}).get(style, ())
    for name in files:
        f = _load_ttf_cached(name, size)
        if f is not None:
            return f
    if _CN10_FONT is not None and family == "main":
        return _CN10_FONT
    if family != "main":
        return load_font_family(size, bold, "main")
    return ImageFont.load_default()


def build_font_spec(size, bold=False):
    key = (int(size), bool(bold))
    if key not in _FONT_SPEC_CACHE:
        _FONT_SPEC_CACHE[key] = {
            fam: load_font_family(size, bold, fam) for fam in FONT_FAMILY_NAMES
        }
    return _FONT_SPEC_CACHE[key]


def load_font(size=14, bold=False):
    # Backward-compatible main (zh/en) font getter; multi-font code uses build_font_spec().
    return build_font_spec(size, bold)["main"]


FONT = build_font_spec(11, bold=False)       # View 0 crisp 11px regular (1 or 2 lines)
FONT_SMALL = build_font_spec(10, bold=False) # View 1 prev/next faded lines + bilingual translation
FONT_BOLD13 = build_font_spec(13, bold=True) # View 1 1-line bold main lyric
FONT_BOLD11 = build_font_spec(11, bold=True) # View 1 2-line bold main lyric / EN top line
# FW-COMP-07 active/neighbor hierarchy (Montserrat SemiBold / bold + stock CJK/KO/JA/sym)
FONT_SEMI16 = build_font_spec(16, bold=True) # active single-line, no translation (h=17)
FONT_BOLD14 = build_font_spec(14, bold=True) # active single-line + translation top (h=15)
FONT_BOLD12 = build_font_spec(12, bold=True) # active 2-line wrap (h=12/line)
FONT_TINY9 = build_font_spec(9, bold=False)  # prev/next (h=10) + translation (h=10)
PRELOADED_FONT_SPECS = (FONT, FONT_SMALL, FONT_BOLD13, FONT_BOLD11,
                        FONT_SEMI16, FONT_BOLD14, FONT_BOLD12, FONT_TINY9)


def packbits_encode(data):
    """Standard PackBits RLE encoder matching ESP32 AppAudio 0x08 decoder."""
    out = bytearray()
    n = len(data)
    i = 0
    while i < n:
        # Check for repeat run >= 3 bytes (worth encoding as RLE)
        run = 1
        while i + run < n and run < 128 and data[i + run] == data[i]:
            run += 1
        if run >= 3:
            out.append((257 - run) & 0xFF)
            out.append(data[i])
            i += run
        else:
            lit_start = i
            while i < n and (i - lit_start) < 128:
                if i + 2 < n and data[i] == data[i + 1] == data[i + 2]:
                    break
                i += 1
            lit_len = i - lit_start
            out.append((lit_len - 1) & 0xFF)
            out.extend(data[lit_start:i])
    return bytes(out)


def _raw_text_width(text, font):
    if not text:
        return 0.0
    try:
        return float(font.getlength(text))
    except Exception:
        try:
            img = Image.new("1", (4, 4), 0)
            bb = ImageDraw.Draw(img).textbbox((0, 0), text, font=font)
            return float(bb[2] - bb[0]) if bb else float(len(text) * 8)
        except Exception:
            return float(len(text) * 8)


def _font_family_for_char(ch):
    """Route one character to latin / ko / ja / sym / main family."""
    if not ch or ch.isspace():
        return "main"
    o = ord(ch)
    if (0x1100 <= o <= 0x11FF or 0x3130 <= o <= 0x318F or 0xA960 <= o <= 0xA97F or
            0xAC00 <= o <= 0xD7AF or 0xD7B0 <= o <= 0xD7FF or 0xFFA0 <= o <= 0xFFDC):
        return "ko"
    if (0x3040 <= o <= 0x30FF or 0x31F0 <= o <= 0x31FF or 0xFF66 <= o <= 0xFF9F):
        return "ja"
    if (0x2000 <= o <= 0x2BFF or 0x1F000 <= o <= 0x1FAFF):
        return "sym"
    # FW-COMP-06: printable ASCII (letters/digits/English punctuation) and
    # Latin-1 / Latin Extended accented letters use bundled Montserrat.
    if (0x21 <= o <= 0x7E) or (0x00A1 <= o <= 0x024F):
        return "latin"
    return "main"


def _char_family(ch):
    """FW-COMP-06 alias used by the run splitter and offline tests."""
    return _font_family_for_char(ch)


def _split_font_runs(text, font_spec):
    """Split text into contiguous same-font runs: [(run_text, font), ...]."""
    text = _sanitize_lyric_text(text)
    if not text:
        return []
    if not isinstance(font_spec, dict):
        return [(text, font_spec)]
    main_f = font_spec.get("main")
    chars = list(text)
    # Whitespace inherits the nearest non-space family to avoid high-frequency font switching.
    next_non_space = [None] * len(chars)
    nxt = None
    for idx in range(len(chars) - 1, -1, -1):
        if not chars[idx].isspace():
            nxt = _char_family(chars[idx])
        next_non_space[idx] = nxt
    runs = []
    cur_font = None
    buf = []
    prev_non_space = None
    for idx, ch in enumerate(chars):
        if ch.isspace():
            fam = prev_non_space if prev_non_space is not None else (next_non_space[idx] or "main")
        else:
            fam = _char_family(ch)
            prev_non_space = fam
        f = font_spec.get(fam) or main_f
        if f is cur_font:
            buf.append(ch)
        else:
            if buf:
                runs.append(("".join(buf), cur_font))
            buf = [ch]
            cur_font = f
    if buf:
        runs.append(("".join(buf), cur_font))
    return runs


def _measure_px(text, font):
    if not text:
        return 0
    if isinstance(font, dict):
        total = 0.0
        for run, f in _split_font_runs(text, font):
            total += _raw_text_width(run, f)
        return int(round(total))
    return int(round(_raw_text_width(text, font)))


def _truncate_px(text, font, max_w):
    text = _sanitize_lyric_text(text)
    if _measure_px(text, font) <= max_w:
        return text
    ell = "…"
    ew = _measure_px(ell, font)
    lo, hi = 0, len(text)
    while lo < hi:
        mid = (lo + hi + 1) // 2
        if _measure_px(text[:mid], font) + ew <= max_w:
            lo = mid
        else:
            hi = mid - 1
    return (text[:lo].rstrip() + ell) if lo > 0 else ell


def wrap_text_pixels(text, font, max_w, max_lines=2):
    """Wrap text into 1..max_lines balanced lines strictly fitting <= max_w px."""
    s = re.sub(r"\s+", " ", _sanitize_lyric_text(text).strip())
    if not s:
        return [""]
    if _measure_px(s, font) <= max_w or max_lines <= 1:
        return [_truncate_px(s, font, max_w)] if max_lines <= 1 else [s]

    # 1. Try balanced word-boundary split (great for English / spaced phrases)
    spaces = [i for i, ch in enumerate(s) if ch == " "]
    best_pair = None
    best_diff = 1 << 30
    for idx in spaces:
        a = s[:idx].strip()
        b = s[idx + 1:].strip()
        if not a or not b:
            continue
        wa = _measure_px(a, font)
        wb = _measure_px(b, font)
        if wa <= max_w and wb <= max_w:
            diff = abs(wa - wb)
            if diff < best_diff:
                best_diff = diff
                best_pair = (a, b)
    if best_pair is not None:
        return [best_pair[0], best_pair[1]]

    # 2. Try balanced CJK punctuation split
    punc_idxs = [i + 1 for i, ch in enumerate(s[:-1]) if ch in "，。、！？；：—…,.!?;:"]
    for idx in punc_idxs:
        a = s[:idx].strip()
        b = s[idx:].strip()
        if not a or not b:
            continue
        wa = _measure_px(a, font)
        wb = _measure_px(b, font)
        if wa <= max_w and wb <= max_w:
            diff = abs(wa - wb)
            if diff < best_diff:
                best_diff = diff
                best_pair = (a, b)
    if best_pair is not None:
        return [best_pair[0], best_pair[1]]

    # 3. Balanced character split for continuous CJK/Korean lines
    n = len(s)
    for idx in range(1, n):
        a = s[:idx].strip()
        b = s[idx:].strip()
        if not a or not b:
            continue
        wa = _measure_px(a, font)
        wb = _measure_px(b, font)
        if wa <= max_w and wb <= max_w:
            diff = abs(wa - wb)
            if diff < best_diff:
                best_diff = diff
                best_pair = (a, b)
    if best_pair is not None:
        return [best_pair[0], best_pair[1]]

    # 4. Very long line (> 2*max_w): fill line 1 nicely, truncate line 2 with ellipsis
    cut = 1
    for i in range(1, n):
        if _measure_px(s[:i], font) <= max_w:
            cut = i
        else:
            break
    sp = s.rfind(" ", 0, cut + 1)
    if sp > cut // 2:
        cut = sp
    l1 = s[:cut].strip()
    l2 = _truncate_px(s[cut:].strip(), font, max_w)
    return [l1, l2] if l2 else [l1]


def _img_to_1bit_rows(img, width, height):
    row_bytes = (width + 7) // 8
    out = bytearray(row_bytes * height)
    px = img.load()
    for y in range(height):
        base = y * row_bytes
        for xb in range(row_bytes):
            byte = 0
            x0 = xb * 8
            for bit in range(8):
                x = x0 + bit
                if x < width and px[x, y]:
                    byte |= 0x80 >> bit
            out[base + xb] = byte
    return bytes(out)


def _draw_runs_at(draw, x, y, text, font_spec, slot_h=None):
    """Draw mixed-font runs anchored strictly inside [0, slot_h-1] so top strokes are NEVER clipped!"""
    runs = _split_font_runs(text, font_spec)
    if not runs:
        return
    try:
        draw.fontmode = "1"
    except Exception:
        pass
    if isinstance(font_spec, dict):
        main_f = font_spec.get("main")
    else:
        main_f = font_spec
    ascent = 9
    if main_f is not None and hasattr(main_f, "getmetrics"):
        try:
            ascent, _descent = main_f.getmetrics()
        except Exception:
            ascent = 9
    baseline_y = int(round(y + ascent))
    probe_top = 10**9
    probe_bot = -10**9
    for run, f in runs:
        if not run:
            continue
        if isinstance(f, _Cn10BitmapFont):
            top = baseline_y - 9
            bot = top + 10
        else:
            try:
                bb = draw.textbbox((0, baseline_y), run, font=f, anchor="ls")
                top, bot = int(bb[1]), int(bb[3])
            except Exception:
                top, bot = baseline_y - 9, baseline_y + 1
        if top < probe_top:
            probe_top = top
        if bot > probe_bot:
            probe_bot = bot
    if probe_top < 10**8:
        shift = 0
        if probe_top < 0:
            shift = -probe_top
        if slot_h is not None and (probe_bot + shift) > slot_h:
            shift = max(-probe_top, slot_h - probe_bot)
        baseline_y += shift
    cursor = float(x)
    for run, f in runs:
        if not run:
            continue
        if isinstance(f, _Cn10BitmapFont):
            try:
                cn_y = max(0, int(round(baseline_y - 9)))
                if slot_h is not None:
                    cn_y = min(cn_y, max(0, int(slot_h) - 10))
                f.draw_onto(draw._image, cursor, cn_y, run)
            except Exception:
                pass
        else:
            try:
                draw.text((int(round(cursor)), baseline_y), run, fill=1, font=f, anchor="ls")
            except Exception:
                try:
                    draw.text((int(round(cursor)), int(round(y))), run, fill=1, font=f)
                except Exception:
                    pass
        cursor += _raw_text_width(run, f)


def _draw_centered_line(draw, text, font, y, canvas_w, slot_h=None):
    if not text:
        return
    tw = _measure_px(text, font)
    x = max(0, (int(canvas_w) - tw) // 2)
    _draw_runs_at(draw, x, y, text, font, slot_h=slot_h)


def compute_adaptive_scroll_pps(bmp_w, rem_dur=4.0, line_dur=None):
    """#COMP-10C: compute adaptive scroll speed (36..140 px/s) from real LRC remaining time."""
    overflow = max(0, int(bmp_w) - RHINE_LYR_SAFE_W)
    if overflow <= 0:
        return 0
    eff_dur = float(rem_dur) if rem_dur is not None else 4.0
    if line_dur is not None and float(line_dur) > 0.0:
        eff_dur = min(eff_dur, float(line_dur))
    eff_dur = max(0.8, eff_dur)
    scroll_window = max(0.45, eff_dur - (LYR_START_PAUSE_S + LYR_TAIL_MARGIN_S))
    pps = int(math.ceil(float(overflow) / scroll_window))
    return max(LYR_MARQUEE_MIN_PPS, min(LYR_MARQUEE_MAX_PPS, pps))


def text_bitmap(text, trans=""):
    """#COMP-10C: Full-width 247px 2-tier 26px bilingual bitmap (compact fit <=247px or full-width scroll <=640px, zero truncation!)."""
    text = _sanitize_lyric_text(text)
    tr_s = re.sub(r"\s+", " ", _sanitize_lyric_text(trans or "").strip())
    show_trans = bool(tr_s and tr_s != text and _has_foreign_script(text) and _has_cjk(tr_s))
    if show_trans:
        # #COMP-13: FIXED font weight & size across ALL sentences (no per-line shrinking/bold swapping!),
        # generous 28px height with guaranteed >=1px vertical gap between top lyric and Chinese translation.
        h = 28
        l1_font, l1_y = FONT_BOLD11, 1
        l2_font, l2_y = FONT_SMALL, 16
        w1 = _measure_px(text, l1_font)
        w2 = _measure_px(tr_s, l2_font)
        if w1 <= RHINE_LYR_SAFE_W and w2 <= RHINE_LYR_SAFE_W:
            canvas_w = RHINE_LYR_SAFE_W + 4
            img = Image.new("1", (canvas_w, h), 0)
            draw = ImageDraw.Draw(img)
            _draw_centered_line(draw, text, l1_font, l1_y, canvas_w, slot_h=14)
            _draw_centered_line(draw, tr_s, l2_font, l2_y, canvas_w, slot_h=h)
        else:
            canvas_w = max(8, min(LYR_BI_MAX_W, max(w1, w2) + 4))
            img = Image.new("1", (canvas_w, h), 0)
            draw = ImageDraw.Draw(img)
            _draw_runs_at(draw, 1, l1_y, text, l1_font, slot_h=14)
            _draw_runs_at(draw, 1, l2_y, tr_s, l2_font, slot_h=h)

        bbox = img.getbbox()
        if not bbox:
            return 8, LYR_H, bytes(LYR_H)
        x0 = max(0, bbox[0] - 1)
        x1 = min(img.width, bbox[2] + 2)
        width = max(8, min(LYR_BI_MAX_W, x1 - x0))
        cropped = img.crop((x0, 0, x0 + width, h))
        return width, h, _img_to_1bit_rows(cropped, width, h)

    lines = wrap_text_pixels(text, FONT, max_w=RHINE_LYR_SAFE_W - 4, max_lines=2)
    if len(lines) <= 1:
        raw_w = _measure_px(lines[0], FONT)
        cw = max(8, min(LYR_W, raw_w + 6))
        img = Image.new("1", (cw, LYR_H), 0)
        draw = ImageDraw.Draw(img)
        _draw_runs_at(draw, 1, 2, lines[0], FONT, slot_h=LYR_H)
        bbox = img.getbbox()
        width = (bbox[2] + 2) if bbox else 8
        width = max(8, min(LYR_W, width))
        return width, LYR_H, _img_to_1bit_rows(img, width, LYR_H)

    h = 26
    img = Image.new("1", (RHINE_LYR_SAFE_W, h), 0)
    draw = ImageDraw.Draw(img)
    _draw_centered_line(draw, lines[0], FONT, 0, RHINE_LYR_SAFE_W, slot_h=12)
    _draw_centered_line(draw, lines[1], FONT, 13, RHINE_LYR_SAFE_W, slot_h=h)
    bbox = img.getbbox()
    if not bbox:
        return 8, LYR_H, bytes(LYR_H)
    x0 = max(0, bbox[0] - 1)
    x1 = min(RHINE_LYR_SAFE_W, bbox[2] + 2)
    width = max(8, x1 - x0)
    cropped = img.crop((x0, 0, x0 + width, h))
    return width, h, _img_to_1bit_rows(cropped, width, h)


def _has_foreign_script(text):
    return bool(re.search(r"[A-Za-z\u3040-\u30ff\u1100-\u11ff\u3130-\u318f\uac00-\ud7af\uA960-\uA97F\uD7B0-\uD7FF]", text or ""))


def _has_cjk(text):
    return bool(re.search(r"[\u4e00-\u9fff]", text or ""))


def render_vinyl_slots(prev_text, cur_text, next_text, cur_trans=""):
    """Rasterize 3 slots (prev/cur/next) at width=192px for View 1 Vinyl Scrolling Lyrics."""
    w = VINYL_W
    prev_text = _sanitize_lyric_text(prev_text)
    cur_text = _sanitize_lyric_text(cur_text)
    next_text = _sanitize_lyric_text(next_text)
    cur_trans = _sanitize_lyric_text(cur_trans)

    def _small_slot(txt):
        s = re.sub(r"\s+", " ", (txt or "").strip())
        if not s:
            return 0, b""
        # #COMP-13: strictly >=0 Y clamp inside 11px slot so prev/next never clip top!
        s = _truncate_px(s, FONT_TINY9, w - 4)
        h = 11
        img = Image.new("1", (w, h), 0)
        draw = ImageDraw.Draw(img)
        _draw_centered_line(draw, s, FONT_TINY9, 0, w, slot_h=h)
        return h, _img_to_1bit_rows(img, w, h)

    prev_h, prev_raw = _small_slot(prev_text)
    next_h, next_raw = _small_slot(next_text)

    cur_s = re.sub(r"\s+", " ", (cur_text or "").strip())
    tr_s = re.sub(r"\s+", " ", (cur_trans or "").strip())
    show_trans = bool(tr_s and tr_s != cur_s and _has_foreign_script(cur_s) and _has_cjk(tr_s))

    # #COMP-13: FIXED uniform font weight across ALL vinyl active lines (never swap bold/regular or 16/14/11!)
    if not cur_s:
        cur_h, cur_raw = 0, b""
    elif show_trans:
        tr_lines = wrap_text_pixels(tr_s, FONT_TINY9, max_w=w - 4, max_lines=2)
        orig_lines = wrap_text_pixels(cur_s, FONT_BOLD11, max_w=w - 4, max_lines=2)
        n_o = len(orig_lines)
        n_t = len(tr_lines)
        if n_o <= 1 and n_t <= 1:
            cur_h = 25
            img = Image.new("1", (w, cur_h), 0)
            draw = ImageDraw.Draw(img)
            _draw_centered_line(draw, orig_lines[0], FONT_BOLD11, 1, w, slot_h=12)
            _draw_centered_line(draw, tr_lines[0], FONT_TINY9, 14, w, slot_h=cur_h)
        elif n_o >= 2 and n_t <= 1:
            cur_h = 35
            img = Image.new("1", (w, cur_h), 0)
            draw = ImageDraw.Draw(img)
            _draw_centered_line(draw, orig_lines[0], FONT_BOLD11, 0, w, slot_h=11)
            _draw_centered_line(draw, orig_lines[1], FONT_BOLD11, 11, w, slot_h=23)
            _draw_centered_line(draw, tr_lines[0], FONT_TINY9, 24, w, slot_h=cur_h)
        elif n_o <= 1 and n_t >= 2:
            cur_h = 35
            img = Image.new("1", (w, cur_h), 0)
            draw = ImageDraw.Draw(img)
            _draw_centered_line(draw, orig_lines[0], FONT_BOLD11, 0, w, slot_h=12)
            _draw_centered_line(draw, tr_lines[0], FONT_TINY9, 13, w, slot_h=24)
            _draw_centered_line(draw, tr_lines[1], FONT_TINY9, 24, w, slot_h=cur_h)
        else:
            cur_h = 36
            img = Image.new("1", (w, cur_h), 0)
            draw = ImageDraw.Draw(img)
            _draw_centered_line(draw, orig_lines[0], FONT_BOLD11, 0, w, slot_h=10)
            _draw_centered_line(draw, orig_lines[1], FONT_BOLD11, 9, w, slot_h=19)
            _draw_centered_line(draw, tr_lines[0], FONT_TINY9, 19, w, slot_h=28)
            _draw_centered_line(draw, tr_lines[1], FONT_TINY9, 27, w, slot_h=cur_h)
        cur_raw = _img_to_1bit_rows(img, w, cur_h)
    else:
        c_lines = wrap_text_pixels(cur_s, FONT_BOLD12, max_w=w - 4, max_lines=2)
        if len(c_lines) <= 1:
            cur_h = 15
            img = Image.new("1", (w, cur_h), 0)
            draw = ImageDraw.Draw(img)
            _draw_centered_line(draw, c_lines[0], FONT_BOLD12, 1, w, slot_h=cur_h)
        else:
            cur_h = 26
            img = Image.new("1", (w, cur_h), 0)
            draw = ImageDraw.Draw(img)
            _draw_centered_line(draw, c_lines[0], FONT_BOLD12, 0, w, slot_h=12)
            _draw_centered_line(draw, c_lines[1], FONT_BOLD12, 13, w, slot_h=cur_h)
        cur_raw = _img_to_1bit_rows(img, w, cur_h)

    # Global hard cap: prev + cur + next must fit inside 44px. 3-line active lyrics
    # (cur_h=32) drop the two neighbor rows so the active line + translation stay intact.
    if prev_h + cur_h + next_h > VINYL_MAX_TOTAL_H:
        if cur_h > VINYL_MAX_TOTAL_H - (prev_h + next_h):
            prev_h, prev_raw = 0, b""
            next_h, next_raw = 0, b""

    return w, prev_h, cur_h, next_h, prev_raw + cur_raw + next_raw


_DIRECT_OPENER = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def http_json(url, headers=None, timeout=6):
    hd = {"User-Agent": "vfd-terminal/3.8"}
    if headers:
        hd.update(headers)
    req = urllib.request.Request(url, headers=hd)
    try:
        with _DIRECT_OPENER.open(req, timeout=timeout) as r:
            return json.loads(r.read().decode("utf-8", "replace"))
    except Exception:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return json.loads(r.read().decode("utf-8", "replace"))


def fetch_lrc_pair(artist, title):
    """Fetch (synced_lrc, translated_lrc) with local cache. Returns (lrc_or_None, tlrc_or_None)."""
    os.makedirs(CACHE_DIR, exist_ok=True)
    key = hashlib.sha1(("%s|%s" % (artist, title)).lower().encode("utf-8")).hexdigest()[:20]
    path = os.path.join(CACHE_DIR, key + ".lrc")
    tpath = os.path.join(CACHE_DIR, key + ".tlrc")
    if os.path.exists(path):
        try:
            with open(path, "r", encoding="utf-8") as f:
                lrc = f.read()
            tlrc = None
            if os.path.exists(tpath):
                with open(tpath, "r", encoding="utf-8") as tf:
                    tlrc = tf.read()
            return lrc, tlrc
        except Exception:
            pass
    # Prefer NetEase first when available so foreign tracks also get Chinese tlyric!
    lrc, tlrc = netease_lrc_pair(artist, title)
    if not lrc and artist:
        first = re.split(r"[/,&、;]", artist)[0].strip()
        if first and first != artist:
            print("[lrc] retry with artist=%r" % first, flush=True)
            lrc, tlrc = netease_lrc_pair(first, title)
    if not lrc:
        print("[lrc] retry with title only", flush=True)
        lrc, tlrc = netease_lrc_pair("", title)
    if not lrc:
        clean = normalize_title(title)
        if clean and clean != title:
            print("[lrc] retry with cleaned title %r" % clean, flush=True)
            lrc, tlrc = netease_lrc_pair(artist, clean)
            if not lrc and artist:
                first_a = re.split(r"[/,&、;]", artist)[0].strip()
                if first_a:
                    lrc, tlrc = netease_lrc_pair(first_a, clean)
    if not lrc:
        try:
            d = http_json("https://lrclib.net/api/get?track_name=%s&artist_name=%s"
                          % (urllib.parse.quote(title, safe=""), urllib.parse.quote(artist, safe="")))
            lrc = d.get("syncedLyrics")
            if not lrc:
                arr = http_json("https://lrclib.net/api/search?q=%s"
                                % urllib.parse.quote("%s %s" % (title, artist), safe=""))
                for it in arr if isinstance(arr, list) else []:
                    if it.get("syncedLyrics"):
                        lrc = it["syncedLyrics"]
                        break
        except Exception:
            pass
    if lrc:
        try:
            with open(path, "w", encoding="utf-8") as f:
                f.write(lrc)
            if tlrc:
                with open(tpath, "w", encoding="utf-8") as tf:
                    tf.write(tlrc)
        except Exception:
            pass
    return lrc, tlrc


def fetch_lrc(artist, title):
    lrc, _ = fetch_lrc_pair(artist, title)
    return lrc


NE_HEADERS = {"User-Agent": "Mozilla/5.0", "Referer": "https://music.163.com/"}


def _pick_best_netease_song(songs, artist, title):
    """V3.8.31: NetEase search often ranks a same-named foreign track first
    (e.g. "Drunk Groove" above "Drunk (パミレド)"). Score the first 5 hits on
    normalised title match + artist match instead of blindly taking songs[0]."""
    if not songs:
        return None
    want = normalize_title(title or "").lower()
    want_art = (artist or "").strip().lower()
    best, best_score = songs[0], -10 ** 9
    for cand in songs[:5]:
        try:
            cname = normalize_title(str(cand.get("name") or "")).lower()
            singers = [str(a.get("name") or "").lower() for a in (cand.get("artists") or [])]
        except Exception:
            continue
        score = 0
        if want and cname:
            if cname == want:
                score += 100
            elif want in cname or cname in want:
                score += 50
        if want_art:
            if any(want_art in s or s in want_art for s in singers if s):
                score += 60
            elif singers:
                score -= 30
        if score > best_score:
            best, best_score = cand, score
    return best


def netease_lrc_pair(artist, title):
    """Search NetEase and return (synced_lrc, translated_lrc)."""
    import urllib.parse
    if not title:
        return None, None
    try:
        q = urllib.parse.quote(("%s %s" % (title, artist)).strip(), safe="")
        s = http_json("https://music.163.com/api/search/get/web?s=%s&type=1&limit=5" % q,
                      headers=NE_HEADERS)
        songs = (s.get("result") or {}).get("songs") or []
        if not songs:
            print("[ne] no search hit: %s - %s" % (artist, title), flush=True)
            return None, None
        best = _pick_best_netease_song(songs, artist, title) or songs[0]
        d = http_json("https://music.163.com/api/song/lyric?id=%s&lv=1&kv=1&tv=-1&yv=1" % best["id"],
                      headers=NE_HEADERS)
        lrc = (d.get("lrc") or {}).get("lyric") or ""
        tlrc = (d.get("tlyric") or {}).get("lyric") or ""
        ytlrc = (d.get("ytlrc") or {}).get("lyric") or ""
        valid_tlrc = tlrc if parse_lrc(tlrc) else (ytlrc if parse_lrc(ytlrc) else None)
        if parse_lrc(lrc):
            return lrc, valid_tlrc
        # V3.8.31 fallback: word-by-word YRC only (also covers metadata-only [by:...] lrc)
        yrc_lrc = _parse_yrc_to_lrc((d.get("yrc") or {}).get("lyric") or "")
        if yrc_lrc:
            print("[ne] id=%s -> YRC fallback (%d lines)" %
                  (best["id"], yrc_lrc.count("\n") + 1), flush=True)
            return yrc_lrc, valid_tlrc
        print("[ne] no synced lyric for id=%s" % best["id"], flush=True)
        return None, None
    except Exception as e:
        print("[ne] error: %s" % e, flush=True)
        return None, None


def netease_lrc(artist, title):
    lrc, _ = netease_lrc_pair(artist, title)
    return lrc


def window_title_fallback():
    """Title of a real music player window. Browsers are deliberately excluded:
    an Edge/Chrome tab title is a web page, not a song."""
    import ctypes
    from ctypes import wintypes

    players = ("cloudmusic", "qqmusic", "spotify", "foobar2000", "music.ui", "aimp",
               "potplayer", "kuwo", "kugou")
    found = []

    user32 = ctypes.windll.user32
    kernel32 = ctypes.windll.kernel32
    EnumWindows = user32.EnumWindows
    GetWindowTextW = user32.GetWindowTextW
    GetWindowTextLengthW = user32.GetWindowTextLengthW
    IsWindowVisible = user32.IsWindowVisible
    GetWindowThreadProcessId = user32.GetWindowThreadProcessId
    PROCESS_QUERY_LIMITED_INFORMATION = 0x1000

    def _exe(pid):
        h = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
        if not h:
            return ""
        try:
            buf = ctypes.create_unicode_buffer(512)
            size = wintypes.DWORD(512)
            if kernel32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(size)):
                return buf.value.lower()
            return ""
        finally:
            kernel32.CloseHandle(h)

    @ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)
    def _cb(hwnd, _):
        if not IsWindowVisible(hwnd):
            return True
        n = GetWindowTextLengthW(hwnd)
        if n <= 0:
            return True
        buf = ctypes.create_unicode_buffer(n + 1)
        GetWindowTextW(hwnd, buf, n + 1)
        title = buf.value.strip()
        if not title:
            return True
        pid = wintypes.DWORD()
        GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if any(k in _exe(pid.value) for k in players):
            found.append(title)
        return True

    try:
        EnumWindows(_cb, 0)
    except Exception:
        return None
    return found[0] if found else None


def parse_lrc(text):
    """Parse LRC into [(seconds, line)], supporting several stamps per line.

    V3.8.31: NetEase returns centisecond stamps with a COLON for some JP/ACG/indie
    releases (`[00:01:12]Oh baby, a fractured lullaby`) while the two credit lines
    use the usual dot (`[00:00.56] 作曲`). Accepting only dots silently dropped the
    whole body + translation, freezing the VFD on the credits line.
    """
    out = []
    for raw in (text or "").replace("\r", "").split("\n"):
        raw = raw.strip()
        if not raw or raw[0] != "[":
            continue
        stamps = re.findall(r"\[(\d+):(\d+)(?:[.:](\d+))?\]", raw)
        if not stamps:
            continue
        body = re.sub(r"\[(\d+):(\d+)(?:[.:](\d+))?\]", "", raw).strip()
        if not body:
            continue
        for mm, ss, frac in stamps:
            try:
                sec = int(mm) * 60.0 + int(ss) + (float("0." + frac) if frac else 0.0)
            except ValueError:
                continue
            out.append((sec, body))
    out.sort(key=lambda x: x[0])
    return out


def _parse_yrc_to_lrc(yrc_text):
    """Fallback: convert NetEase YRC (`[startMs,durMs](t,d,f)word...`) into plain LRC."""
    if not yrc_text:
        return ""
    rows = []
    for raw in yrc_text.replace("\r", "").split("\n"):
        raw = raw.strip()
        m = re.match(r"\[(\d+),(\d+)\]", raw)
        if not m:
            continue
        start_s = int(m.group(1)) / 1000.0
        body = re.sub(r"\(\d+,\d+,\d+\)", "", raw[m.end():]).strip()
        if not body:
            continue
        rows.append((start_s, body))
    if not rows:
        return ""
    rows.sort(key=lambda x: x[0])
    return "\n".join("[%02d:%05.2f]%s" % (int(sec // 60), sec % 60, txt) for sec, txt in rows)



BROWSER_APPS = ("msedge", "chrome", "firefox", "brave", "opera")

MUSIC_APPS = ("cloudmusic", "qqmusic", "spotify", "foobar2000", "music.ui", "aimp",
              "potplayer", "kuwo", "kugou")


def _is_music_app(app_id):
    a = (app_id or "").lower()
    return any(k in a for k in MUSIC_APPS)


def _is_browser_app(app_id):
    a = (app_id or "").lower()
    return any(k in a for k in BROWSER_APPS)



def normalize_title(title):
    """Strip decorations (feat./brackets/Remix/Live) that break lyric search."""
    s = title or ""
    s = re.sub(r"[（(\[][^)）\]]*[)）\]]", "", s)
    s = re.sub(r"\bfeat\.?\s+.*$", "", s, flags=re.I)
    s = re.sub(r"\s*[-–—]\s*(remix|live|ver\.?|version|acoustic|instrumental|cover)\b.*$",
               "", s, flags=re.I)
    s = re.sub(r"\s+", " ", s).strip(" -–—")
    return s

def _last_updated_ts(sess):
    try:
        tl = sess.get_timeline_properties()
        if tl.last_updated_time is not None:
            return tl.last_updated_time.timestamp()
    except Exception:
        pass
    return 0.0


def pick_session(mgr):
    """Any PLAYING session beats a paused one; music apps break ties.

    V3.8.10 tie-break (replaces "stick to self.track", which froze song changes):
      1) the session Windows currently reports as *current* wins a tie,
      2) otherwise the one with the newest last_updated_time wins.
    """
    try:
        sessions = list(mgr.get_sessions())
    except Exception:
        return None
    if not sessions:
        return None
    try:
        cur = mgr.get_current_session()
    except Exception:
        cur = None
    cur_app = (getattr(cur, "source_app_user_model_id", "") or "").lower() if cur else ""

    best, best_score, best_is_cur, best_ts = None, -1, False, -1.0
    for s in sessions:
        try:
            playing = s.get_playback_info().playback_status == PlaybackStatus.PLAYING
        except Exception:
            playing = False
        app = (getattr(s, "source_app_user_model_id", "") or "").lower()
        score = (4 if playing else 0) + (1 if _is_music_app(app) else 0)
        is_cur = bool(cur_app) and app == cur_app
        ts = _last_updated_ts(s)
        better = False
        if score > best_score:
            better = True
        elif score == best_score:
            if is_cur and not best_is_cur:
                better = True
            elif is_cur == best_is_cur and ts > best_ts:
                better = True
        if better:
            best, best_score, best_is_cur, best_ts = s, score, is_cur, ts
    return best



# --------------------------------------------------------------------- elog --
ELOG_PATH = os.path.join(_LOCAL_APP_DATA, "NetEase", "CloudMusic", "cloudmusic.elog")


def _elog_table():
    tbl = bytearray(256)
    for b in range(256):
        h, l = b >> 4, b & 0x0F
        x = (h ^ ((l + 8) % 16)) % 16
        tbl[b] = (x * 16 + (b >> 6) * 4 + ((~h) & 3)) & 0xFF
    return bytes(tbl)


ELOG_TBL = _elog_table()
ELOG_TS = re.compile(r"\[(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2})\]")


class ElogWatcher(object):
    """Incremental, read-only tail reader for cloudmusic.elog."""

    def __init__(self, path=None):
        self.path = path or ELOG_PATH
        self.offset = 0
        self.carry = b""
        self.available = False
        self.reason = "missing"
        self.events = 0
        self.song_id = None
        self.duration_ms = 0
        self.name = None
        self.last_event_wall = 0.0
        try:
            self.offset = max(0, os.path.getsize(self.path) - 512 * 1024)
            self.reason = "ok"
        except Exception as exc:
            self.reason = "missing: %s" % exc

    def poll(self):
        """Return a list of (kind, value) and update the internal state."""
        out = []
        try:
            size = os.path.getsize(self.path)
        except Exception as exc:
            self.available = False
            self.reason = "missing: %s" % exc
            return out
        if size < self.offset:                 # rotated / truncated
            self.offset = 0
            self.carry = b""
        if size == self.offset:
            self.available = True
            return out
        try:
            with open(self.path, "rb") as f:
                f.seek(self.offset)
                raw = f.read(min(size - self.offset, 512 * 1024))
            self.offset += len(raw)
        except Exception as exc:
            self.available = False
            self.reason = "read: %s" % exc
            return out

        try:
            data = bytes(ELOG_TBL[b] for b in raw)
        except Exception as exc:
            self.reason = "decode: %s" % exc
            return out

        self.carry += data
        parts = self.carry.split(b"\n")
        self.carry = parts.pop()
        if len(self.carry) > 262144:
            self.carry = b""
        for line in parts:
            try:
                self._parse(line.decode("utf-8", "replace"), out)
            except Exception:
                continue
        self.available = True
        self.reason = "ok"
        return out

    def _parse(self, line, out):
        if "\u3010playing\u3011" not in line:
            return
        if "setPlayingPosition" in line:
            m = re.search(r'"setPlayingPosition",([\d.]+)', line)
            if m:
                out.append(("seek", float(m.group(1))))
        elif '"native\u64ad\u653estate"' in line:
            m = re.search(r'"native\u64ad\u653estate",(\d+)', line)
            if m:
                out.append(("state", int(m.group(1))))
        elif "checkPlayPrivilege" in line:
            m = re.search(r'"id":"(\d+)".*?"duration":(\d+).*?"name":"([^"]*)"', line)
            if m:
                out.append(("track", (m.group(1), int(m.group(2)), m.group(3))))
        elif "\u52a0\u8f7d\u5b8c\u6210\uff0c\u5f00\u59cb\u64ad\u653e" in line:
            m = re.search(r'"songId":"(\d+)"', line)
            if m:
                out.append(("start", m.group(1)))
        elif "onPlayEnd handle" in line:
            out.append(("end", 0))

        self.events += 1
        self.last_event_wall = time.time()

    def fresh(self, seconds=5.0):
        return self.available and (time.time() - self.last_event_wall) <= seconds


def netease_lyric_by_id(song_id):
    """Exact lyric lookup by songId. Returns (lrc_text_or_None, tlrc_or_None, nolyric_bool)."""
    if not song_id:
        return None, None, False
    try:
        d = http_json("https://music.163.com/api/song/lyric?id=%s&lv=1&kv=1&tv=-1&yv=1" % song_id,
                      headers=NE_HEADERS)
        # V3.8.12: 网易云对纯音乐返回的是 pureMusic 而不是 nolyric
        noly = bool(d.get("nolyric") or d.get("pureMusic"))
        lrc = (d.get("lrc") or {}).get("lyric") or ""
        tlrc = (d.get("tlyric") or {}).get("lyric") or ""
        ytlrc = (d.get("ytlrc") or {}).get("lyric") or ""
        if noly:
            return None, None, True
        valid_tlrc = tlrc if parse_lrc(tlrc) else (ytlrc if parse_lrc(ytlrc) else None)
        if parse_lrc(lrc):
            return lrc, valid_tlrc, False
        # V3.8.31 fallback: some songs only ship the word-by-word YRC track (or metadata-only lrc)
        yrc_lrc = _parse_yrc_to_lrc((d.get("yrc") or {}).get("lyric") or "")
        if yrc_lrc:
            print("[ne] id=%s -> YRC fallback (%d lines)" %
                  (song_id, yrc_lrc.count("\n") + 1), flush=True)
            return yrc_lrc, valid_tlrc, False
        return None, None, False
    except Exception as exc:
        print("[ne] id lyric error: %s" % exc, flush=True)
        return None, None, False


def netease_search_info(artist, title):
    """Best-effort (songId, duration_sec) from NetEase search API."""
    import urllib.parse
    if not title:
        return None, 0.0
    queries = [("%s %s" % (title, artist)).strip()]
    clean = normalize_title(title)
    if clean and clean != title:
        queries.append(clean)
    elif artist:
        queries.append(title)
    for q_raw in queries:
        try:
            q = urllib.parse.quote(q_raw, safe="")
            s = http_json("https://music.163.com/api/search/get/web?s=%s&type=1&limit=5" % q,
                          headers=NE_HEADERS)
            songs = (s.get("result") or {}).get("songs") or []
            if songs:
                pick = _pick_best_netease_song(songs, artist, title) or songs[0]
                sid = str(pick.get("id") or "")
                dur_ms = pick.get("duration") or pick.get("dt") or 0
                dur_s = (float(dur_ms) / 1000.0) if dur_ms > 1000 else 0.0
                return (sid or None), dur_s
        except Exception:
            continue
    return None, 0.0


def netease_detail_duration(song_id):
    """Fetch exact song duration (seconds) from NetEase song detail API."""
    if not song_id:
        return 0.0
    try:
        d = http_json("https://music.163.com/api/song/detail/?ids=[%s]" % song_id,
                      headers=NE_HEADERS)
        songs = d.get("songs") or []
        if not songs:
            return 0.0
        dur_ms = songs[0].get("duration") or songs[0].get("dt") or 0
        return (float(dur_ms) / 1000.0) if dur_ms > 1000 else 0.0
    except Exception:
        return 0.0


PURE_MARKERS = ("\u7eaf\u97f3\u4e50\uff0c\u8bf7\u6b23\u8d4f", "\u7eaf\u97f3\u4e50")


def is_pure_music(lrc_text, nolyric_flag=False):
    """True for instrumentals: API flag, or an LRC that is only credits/placeholder."""
    if nolyric_flag:
        return True
    if not lrc_text:
        return False
    if any(k in lrc_text for k in PURE_MARKERS):
        real = []
        for line in lrc_text.split("\n"):
            body = re.sub(r"\[\d+:\d+(?:[.:]\d+)?\]", "", line).strip()
            if not body:
                continue
            if any(k in body for k in PURE_MARKERS):
                continue
            if re.match(r"^(\u4f5c\u8bcd|\u4f5c\u66f2|\u7f16\u66f2|\u5236\u4f5c|\u76d1\u5236|"
                        r"\u51fa\u54c1|\u6df7\u97f3|\u6bcd\u5e26|\u548c\u58f0|\u5409\u4ed6|"
                        r"\u8d1d\u65af|\u9f13|\u94a5\u76d8|arrang|compos|lyric|produc)", body, re.I):
                continue
            real.append(body)
        return not real
    return False


class Feeder:
    def __init__(self, host, port, verbose=False, browser_lyrics=False):
        self.host = host or "vfd.local"
        self.port = port
        self.addr = None
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        except Exception:
            pass
        self.resolve()
        self.verbose = verbose
        self.track = None
        self.cur_app_key = ""
        self.lines = []
        self.tlines = []           # V3.8.24: bilingual translation lines [(ts, cn_text)]
        self.last_line = None
        self.pos_base = 0.0
        self.wall_base = time.time()   # V3.8.14: not 0, otherwise the first [pos] is a garbage value
        self._tx_backoff = 0.0
        self.playing = False
        self.sent = 0
        self.lrc_retry_at = 0.0
        self._pos_log_at = 0.0
        self.lrc_retry_text = None
        self.browser_lyrics = browser_lyrics   # -A/-C: default off
        self.allow_lyrics = True
        self._cand = None          # debounce candidate (title, artist)
        self._cand_count = 0
        self._retry_count = 0     # V3.8.10: max 2 retries per track
        self.elog = None          # V3.8.12: NetEase elog watcher
        self.nolyric = False
        self.cur_title = ""
        self.cur_artist = ""
        self.elog_song = None
        self.elog_title = ""
        self.elog_updated_at = 0.0
        self.elog_duration = 0
        # V3.8.24/V3.8.28: Persistent per-track progress/lyrics memory & per-app last-track map
        self._saved_tracks = {}
        self._app_last_track = {}
        self._ne_last_start_wall = 0.0
        self._ne_last_seek_wall = 0.0
        self._ne_last_seek_pos = 0.0
        self._ne_last_state_wall = 0.0
        self._ne_last_state = 0
        self.cur_dur_s = 0.0
        self._last_meta_sig = None
        self._last_meta_tx = 0.0
        self._last_ctrl_seq = -1
        self._last_ctrl_ts = 0.0
        self._track_gen = 0
        self._lrc_task = None

        # V3.8.21 Bidirectional UDP listener for VFD physical dial media control (0x22)
        self.ctrl_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.ctrl_port = 0
        try:
            try:
                self.ctrl_sock.bind(("0.0.0.0", 4216))
            except OSError:
                self.ctrl_sock.bind(("0.0.0.0", 0))
            self.ctrl_sock.setblocking(False)
            self.ctrl_port = self.ctrl_sock.getsockname()[1]
            print("[ctrl] listening for VFD media commands on UDP %d" % self.ctrl_port, flush=True)
        except Exception as exc:
            print("[ctrl] bind failed (media ctrl disabled): %s" % exc, flush=True)
            try:
                self.ctrl_sock.close()
            except Exception:
                pass
            self.ctrl_sock = None

    def send_media_meta(self, clear=False, force=False):
        """Send 0x07 MEDIA_META (title/artist/pos/dur/playing/replyPort) to VFD Minus-One Card 3."""
        now = time.time()
        if self.addr is None or now < self._tx_backoff:
            return False
        if clear:
            sig = ("CLEAR",)
            if not force and self._last_meta_sig == sig and (now - self._last_meta_tx) < 3.0:
                return False
            payload = struct.pack("<BHHHBB", 0x02, 0, 0, self.ctrl_port & 0xFFFF, 0, 0)
        else:
            title_b = utf8_truncate(self.cur_title, 63)
            artist_b = utf8_truncate(self.cur_artist, 47)
            if not title_b and not artist_b:
                return False
            pos_i = max(0, min(65535, int(self.position())))
            dur_i = max(0, min(65535, int(self.cur_dur_s)))
            if dur_i == 0 and self.cur_app_key == "cloudmusic" and self.elog_duration > 1000:
                et = (self.elog_title or "").lower()
                tt = (self.cur_title or "").lower()
                if not et or not tt or (et in tt) or (tt in et):
                    dur_i = min(65535, int(self.elog_duration // 1000))
            if dur_i == 0 and len(self.lines) >= 3:
                dur_i = min(65535, int(self.lines[-1][0]) + 15)
            if dur_i > 0 and pos_i > dur_i:
                pos_i = dur_i
            flags = 0x01 if self.playing else 0x00
            sig = (flags, title_b, artist_b, dur_i)
            if not force and self._last_meta_sig == sig and (now - self._last_meta_tx) < 1.0:
                return False
            payload = (struct.pack("<BHHHBB", flags, pos_i, dur_i, self.ctrl_port & 0xFFFF,
                                   len(title_b), len(artist_b)) + title_b + artist_b)
        try:
            self.sock.sendto(frame(0x07, payload), self.addr)
            self._last_meta_sig = sig
            self._last_meta_tx = now
            return True
        except Exception as exc:
            if self.verbose:
                print("  [META] send failed: %s" % exc, flush=True)
            return False

    def _start_lyric_fetch(self, gen, title, artist, allow, is_cloudmusic, elog_sid, elog_title):
        """P1-1: Fetch lyrics asynchronously so track skips never block VFD media control or 0x07 heartbeats!"""
        if self._lrc_task is not None and not self._lrc_task.done():
            self._lrc_task.cancel()

        async def _worker():
            try:
                if not allow:
                    return
                lrc_text, noly = None, False
                sid = None
                dur_s = 0.0
                if is_cloudmusic and elog_sid:
                    et = (elog_title or "").lower()
                    tt = (title or "").lower()
                    if not et or (et in tt) or (tt in et):
                        sid = elog_sid
                if not sid:
                    sid, dur_s = await asyncio.to_thread(netease_search_info, artist, title)
                    if gen != self._track_gen:
                        return
                elif self.cur_dur_s <= 1.0:
                    # V3.8.31: elog already carries the exact duration (ms). The old guard
                    # skipped the lookup AND never copied elog_duration into cur_dur_s, so
                    # the track was later estimated as "last line + 15 s" and the progress
                    # bar pinned at 0:15 / 100%.
                    if self.elog_duration > 1000:
                        self.cur_dur_s = float(self.elog_duration) / 1000.0
                    else:
                        dur_s = await asyncio.to_thread(netease_detail_duration, sid)
                        if gen != self._track_gen:
                            return
                if dur_s > 1.0 and self.cur_dur_s <= 1.0:
                    self.cur_dur_s = dur_s
                    self.send_media_meta(clear=False, force=True)
                if sid:
                    lrc_text, tlrc_text, noly = await asyncio.to_thread(netease_lyric_by_id, sid)
                    if gen != self._track_gen:
                        return
                    if noly:
                        print("[lrc] songId=%s -> nolyric" % sid, flush=True)
                else:
                    tlrc_text = None
                if not lrc_text and not noly:
                    lrc_text, tlrc_text = await asyncio.to_thread(fetch_lrc_pair, artist, title)
                if gen != self._track_gen:
                    return
                self.lines = parse_lrc(lrc_text)
                self.tlines = parse_lrc(tlrc_text) if tlrc_text else []
                self.nolyric = is_pure_music(lrc_text or "", noly)
                self.last_line = None
                if self.cur_dur_s <= 1.0 and len(self.lines) >= 3:
                    # Only a real lyric body justifies the "last line + outro" estimate;
                    # 1-2 credit lines would fake a ~15 s track.
                    self.cur_dur_s = float(self.lines[-1][0]) + 15.0
                self.send_media_meta(clear=False, force=True)
                print("[lrc] %s%s%s dur=%.0fs" % (
                    ("%d lines" % len(self.lines)) if self.lines else "not found",
                    (" +%d trans" % len(self.tlines)) if self.tlines else "",
                    " (pure music)" if self.nolyric else "", self.cur_dur_s), flush=True)
                if not self.lines:
                    banner = ("%s - %s" % (artist, title)).strip(" -")
                    self.send_bitmap(banner, flags=1)
                    self.send_vinyl_slots("", title or banner, artist, "", animate=False, banner=True)
                else:
                    self.push_current_line(animate=False, force=True)
            except asyncio.CancelledError:
                pass
            except Exception as exc:
                if self.verbose:
                    print("[lrc] bg task error: %s" % exc, flush=True)

        self._lrc_task = asyncio.create_task(_worker())

    async def poll_vfd_media_ctrl(self, mgr):
        """Drain incoming 0x22 MEDIA_CTRL packets from VFD physical dial and dispatch to SMTC / Win32."""
        if self.ctrl_sock is None:
            return False
        handled_any = False
        for _ in range(8):
            try:
                data, src = self.ctrl_sock.recvfrom(64)
            except BlockingIOError:
                break
            except Exception:
                break
            if len(data) < 8 or data[0] != 0xAA or data[1] != 0x55 or data[2] != 0x22:
                continue
            plen = data[3] | (data[4] << 8)
            if plen < 2 or plen + 6 != len(data):
                continue
            if crc8(data[2:5 + plen]) != data[5 + plen]:
                continue
            cmd = data[5]
            seq = data[6]
            now_c = time.time()
            # P1-11: Expire seq dedupe after 1.5s so post-reboot seq=1 is never dropped!
            if seq == self._last_ctrl_seq and (now_c - self._last_ctrl_ts) < 1.5:
                continue
            self._last_ctrl_seq = seq
            self._last_ctrl_ts = now_c
            cmd_name = {1: "PLAY/PAUSE", 2: "PREV", 3: "NEXT"}.get(cmd, "UNK")
            ok = False
            via = "none"
            sess = pick_session(mgr)
            if sess is not None:
                try:
                    if cmd == 1:
                        ok = bool(await sess.try_toggle_play_pause_async())
                    elif cmd == 2:
                        ok = bool(await sess.try_skip_previous_async())
                    elif cmd == 3:
                        ok = bool(await sess.try_skip_next_async())
                    if ok:
                        via = "SMTC"
                except Exception as exc:
                    if self.verbose:
                        print("[ctrl] SMTC failed: %s" % exc, flush=True)
            if not ok:
                ok = send_win32_media_key(cmd)
                if ok:
                    via = "Win32MediaKey"
            print("[ctrl] VFD(%s) -> %s (seq=%d) via %s (%s)" % (
                src[0], cmd_name, seq, via, "OK" if ok else "FAIL"), flush=True)
            handled_any = True
        return handled_any

    def send_bitmap(self, text, flags=0, scroll=0, trans="", rem_dur=None, line_dur=None):
        """Send one 1-or-2-line / bilingual lyric bitmap (0x05) with adaptive LRC scroll speed."""
        now = time.time()
        if self.addr is None or now < self._tx_backoff:      # V3.8.14/17: wait for resolve / backoff
            return False
        width, height, bits = text_bitmap(text, trans=trans)
        # #COMP-10C: compute real-LRC-duration-adaptive scrollPps (36..140 px/s) whenever >247px
        eff_dur = float(rem_dur) if rem_dur is not None else 4.0
        if line_dur is not None and float(line_dur) > 0.0:
            eff_dur = min(eff_dur, float(line_dur))
        overflow = max(0, width - RHINE_LYR_SAFE_W)
        if scroll > 0:
            eff_scroll = min(255, int(scroll))
        else:
            eff_scroll = compute_adaptive_scroll_pps(width, rem_dur=rem_dur, line_dur=line_dur)
        payload = bytes([flags, eff_scroll,
                         width & 0xFF, (width >> 8) & 0xFF, height & 0xFF]) + bits
        if len(payload) > 2150:
            if self.verbose:
                print("  [TX 0x05] drop oversized payload %dB (%dx%d)" % (len(payload), width, height), flush=True)
            return False
        try:
            self.sock.sendto(frame(0x05, payload), self.addr)
            self.sent += 1
            self._tx_backoff = 0.0
            if overflow > 0 or self.verbose:
                print("  [TX 0x05] w=%d h=%d ov=%d dur=%.2fs pps=%d %r" % (
                    width, height, overflow, eff_dur, eff_scroll, text), flush=True)
            return True
        except Exception as exc:
            self._tx_backoff = now + 0.5
            print("  [TX] failed: %s (will retry)" % exc, flush=True)
            return False

    def send_vinyl_slots(self, prev_text, cur_text, next_text, cur_trans="", animate=True, banner=False):
        """V3.8.24: Send PackBits-RLE 3-slot (prev/cur/next + bilingual) packet (0x08) for View 1."""
        now = time.time()
        if self.addr is None or now < self._tx_backoff:
            return False
        w, ph, ch, nh, raw = render_vinyl_slots(prev_text, cur_text, next_text, cur_trans)
        rle = packbits_encode(raw)
        if len(rle) > 1380:
            # Safety cap under UDP MTU: trim prev/next slots if unusually noisy
            w, ph, ch, nh, raw = render_vinyl_slots("", cur_text, "", cur_trans)
            rle = packbits_encode(raw)
            if len(rle) > 1380:
                return False
        flags = (0x01 if animate else 0x00) | (0x04 if banner else 0x00)
        payload = struct.pack("<BBBBBH", flags, w & 0xFF, ph & 0xFF, ch & 0xFF, nh & 0xFF, len(rle)) + rle
        try:
            self.sock.sendto(frame(0x08, payload), self.addr)
            self.sent += 1
            if self.verbose:
                print("  [TX 0x08] cur=%r (%d+%d+%d px, %dB RLE)" % (cur_text, ph, ch, nh, len(rle)), flush=True)
            return True
        except Exception as exc:
            if self.verbose:
                print("  [TX 0x08] failed: %s" % exc, flush=True)
            return False

    async def maybe_retry_lyrics(self, artist, title, now):
        """Title banner is a placeholder; retry at most twice per track (non-blocking)."""
        if self.lines or self.nolyric:
            return
        if self._lrc_task is not None and not self._lrc_task.done():
            return
        if self._retry_count >= 2:
            return
        if now < self.lrc_retry_at:
            return
        self._retry_count += 1
        self.lrc_retry_at = now + 5.0
        gen = self._track_gen
        attempt = self._retry_count

        async def _retry():
            try:
                lrc_raw, tlrc_raw = await asyncio.to_thread(fetch_lrc_pair, artist, title)
                if gen != self._track_gen:
                    return
                lines = parse_lrc(lrc_raw)
                if lines:
                    self.lines = lines
                    self.tlines = parse_lrc(tlrc_raw) if tlrc_raw else []
                    self.last_line = None
                    # V3.8.31: a late success must also repair the track duration and
                    # re-push the metadata + current line, otherwise the bar stays wrong.
                    if self.cur_dur_s <= 1.0:
                        elog_match = False
                        if self.cur_app_key == "cloudmusic" and self.elog_duration > 1000:
                            et = (self.elog_title or "").lower()
                            tt = (title or "").lower()
                            elog_match = (not et) or (not tt) or (et in tt) or (tt in et)
                        if elog_match:
                            self.cur_dur_s = float(self.elog_duration) / 1000.0
                        else:
                            sid2, dur2 = await asyncio.to_thread(netease_search_info, artist, title)
                            if gen != self._track_gen:
                                return
                            if dur2 > 1.0:
                                self.cur_dur_s = dur2
                            elif len(lines) >= 3:
                                self.cur_dur_s = float(lines[-1][0]) + 15.0
                    self.send_media_meta(clear=False, force=True)
                    self.push_current_line(animate=False, force=True)
                    print("[lrc] late fetch ok: %d lines (attempt %d) dur=%.0fs" %
                          (len(lines), attempt, self.cur_dur_s), flush=True)
                else:
                    print("[lrc] retry %d/2 failed" % attempt, flush=True)
            except asyncio.CancelledError:
                pass
            except Exception as exc:
                if self.verbose:
                    print("[lrc] retry error: %s" % exc, flush=True)

        self._lrc_task = asyncio.create_task(_retry())

    def send_clear(self):
        """Tell the firmware to blank both View 0 (0x05) and View 1 (0x08) lyric areas."""
        if self.addr is None:
            return
        try:
            self.sock.sendto(frame(0x05, bytes([0x02, 0, 0, 0, 0])), self.addr)
            self.sock.sendto(frame(0x08, struct.pack("<BBBBBH", 0x02, 0, 0, 0, 0, 0)), self.addr)
            self.sent += 2
        except Exception:
            pass

    def position(self):
        if not self.playing:
            return self.pos_base
        return self.pos_base + (time.time() - self.wall_base)

    @staticmethod
    def _app_key(app_id):
        a = (app_id or "").lower()
        if "cloudmusic" in a:
            return "cloudmusic"
        return a

    def _save_current_track(self, pos_val, now):
        """Snapshot outgoing track progress & lyrics so returning from Bilibili/browser never resets to 0."""
        if not self.cur_title and not self.cur_artist:
            return
        key = (self.cur_app_key, self.cur_title, self.cur_artist)
        p = max(0.0, float(pos_val))
        if self.cur_dur_s > 1.0 and p > self.cur_dur_s:
            p = self.cur_dur_s
        self._saved_tracks[key] = {
            "pos": p,
            "dur": float(self.cur_dur_s),
            "lines": list(self.lines),
            "tlines": list(self.tlines),
            "nolyric": bool(self.nolyric),
            "saved_at": now,
        }
        if len(self._saved_tracks) > 24:
            oldest = min(self._saved_tracks.items(), key=lambda kv: kv[1]["saved_at"])[0]
            self._saved_tracks.pop(oldest, None)

    def _elog_poll(self, now, active_is_cloudmusic=True):
        """Always tail cloudmusic.elog into NetEase state; returns True if seek/start mutated active pos_base."""
        pos_mutated = False
        try:
            if self.elog is None:
                self.elog = ElogWatcher()
                print("[elog] watch %s" % self.elog.path, flush=True)
            for kind, val in self.elog.poll():
                if kind == "seek":
                    self._ne_last_seek_pos = float(val)
                    self._ne_last_seek_wall = now
                    if active_is_cloudmusic:
                        self.pos_base = float(val)
                        self.wall_base = now
                        self.playing = True
                        self.last_line = None
                        pos_mutated = True
                        self._save_current_track(self.pos_base, now)
                        self.send_media_meta(clear=False, force=True)
                    print("[elog] seek -> %.2fs (active=%d)" % (float(val), int(active_is_cloudmusic)), flush=True)
                elif kind == "state":
                    self._ne_last_state = int(val)
                    self._ne_last_state_wall = now
                    if active_is_cloudmusic:
                        self.pos_base = self.position()
                        self.wall_base = now
                        self.playing = (val == 1)
                        self._save_current_track(self.pos_base, now)
                        self.send_media_meta(clear=False, force=True)
                    print("[elog] state -> %s (active=%d)" % ("playing" if val == 1 else "paused", int(active_is_cloudmusic)), flush=True)
                elif kind == "start":
                    self.elog_song = val
                    self.elog_updated_at = now
                    self._ne_last_start_wall = now
                    if active_is_cloudmusic:
                        self.pos_base = 0.0
                        self.wall_base = now
                        self.playing = True
                        self.last_line = None
                        pos_mutated = True
                        self._save_current_track(0.0, now)
                        self.send_media_meta(clear=False, force=True)
                    print("[elog] start songId=%s" % val, flush=True)
                elif kind == "track":
                    sid, dur, name = val
                    self.elog_song = sid
                    self.elog_title = (name or "").strip()
                    self.elog_updated_at = now
                    self.elog_duration = dur
                    print("[elog] track songId=%s dur=%dms name=%r" % (sid, dur, name), flush=True)
                elif kind == "end":
                    self._ne_last_state = 0
                    self._ne_last_state_wall = now
                    if active_is_cloudmusic:
                        self.pos_base = self.position()
                        self.wall_base = now
                        self.playing = False
                        self._save_current_track(self.pos_base, now)
                    print("[elog] ended", flush=True)
        except Exception as exc:
            print("[elog] ignored: %s" % exc, flush=True)
        return pos_mutated

    def _find_trans(self, ts):
        if not self.tlines:
            return ""
        best = ""
        best_dt = 0.65
        for t_ts, t_txt in self.tlines:
            dt = abs(t_ts - ts)
            if dt <= best_dt:
                best_dt = dt
                best = t_txt
            elif t_ts > ts + 0.65:
                break
        return best

    def _banner(self, text, sub="", force=False):
        sig = ("BANNER", text, sub)
        if not text or (not force and sig == self.last_line):
            return
        ok1 = self.send_bitmap(text, flags=1)
        self.send_vinyl_slots("", self.cur_title or text, sub or self.cur_artist, "", animate=False, banner=True)
        if ok1:
            self.last_line = sig

    def push_current_line(self, animate=True, force=False):
        """Push both View 0 (0x05 2-line wrapped) and View 1 (0x08 3-slot vinyl scroll)."""
        title, artist = self.cur_title, self.cur_artist
        name = ("%s - %s" % (artist, title)).strip(" -") if artist else (title or "")

        if self.nolyric:
            self._banner(("%s · 纯音乐，请欣赏" % title).strip(" ·"), "纯音乐，请欣赏", force=force)
            return
        if not self.lines:
            self._banner(name, artist, force=force)
            return

        p = self.position() + 0.15
        if p < self.lines[0][0]:
            # Intro: show title banner in View 0; show title + upcoming 1st lyric in View 1!
            sig = ("INTRO", name, self.lines[0][1])
            if force or sig != self.last_line:
                ok1 = self.send_bitmap(name, flags=1)
                self.send_vinyl_slots(artist, title or name, self.lines[0][1], "", animate=False, banner=True)
                if ok1:
                    self.last_line = sig
            return

        idx = -1
        for i, (ts, _txt) in enumerate(self.lines):
            if ts <= p:
                idx = i
            else:
                break
        if idx < 0:
            return
        cur_ts, cur_txt = self.lines[idx]
        prev_txt = self.lines[idx - 1][1] if idx > 0 else ""
        next_txt = self.lines[idx + 1][1] if (idx + 1) < len(self.lines) else ""
        if (idx + 1) < len(self.lines):
            next_ts = self.lines[idx + 1][0]
            line_dur = max(0.8, next_ts - cur_ts)
            rem_dur = max(0.8, next_ts - max(cur_ts, p))
        else:
            line_dur = 4.0
            rem_dur = 4.0
        cur_tr = self._find_trans(cur_ts)
        sig = ("LINE", idx, cur_txt, cur_tr)
        if force or sig != self.last_line:
            ok1 = self.send_bitmap(cur_txt, flags=0, trans=cur_tr, rem_dur=rem_dur, line_dur=line_dur)
            self.send_vinyl_slots(prev_txt, cur_txt, next_txt, cur_tr, animate=animate, banner=False)
            if ok1:
                self.last_line = sig

    def resolve(self):
        try:
            try:
                socket.inet_aton(self.host)
                self.addr = (self.host, self.port)
                return
            except OSError:
                pass
            ip = socket.gethostbyname(self.host)
            if self.addr is None or self.addr[0] != ip:
                print("[net] resolved %s -> %s:%d" % (self.host, ip, self.port), flush=True)
            self.addr = (ip, self.port)
        except Exception as exc:
            print("[net] resolve %s failed: %s (will retry)" % (self.host, exc), flush=True)

    async def run(self):
        mgr = None
        mgr_attempt = 0
        while mgr is None:
            try:
                mgr = await SessionManager.request_async()
            except Exception as exc:
                mgr_attempt += 1
                delay = min(10.0, 2.0 * mgr_attempt)
                print("[smtc] SessionManager.request_async failed: %s (retry in %.1fs)" % (exc, delay),
                      file=sys.stderr, flush=True)
                await asyncio.sleep(delay)
        try:
            apps = [getattr(s, "source_app_user_model_id", "?") for s in mgr.get_sessions()]
            print("[smtc] sessions=%d %s" % (len(apps), apps), flush=True)
        except Exception as exc:
            print("[smtc] session list failed: %s" % exc, flush=True)

        last_poll = 0.0
        last_resolve = time.time()
        idle_since = None

        while True:
            now = time.time()
            # V3.8.21: Low-latency (<50ms) poll for VFD dial media commands (Prev / Play-Pause / Next)
            if await self.poll_vfd_media_ctrl(mgr):
                last_poll = 0.0
            res_period = 2.0 if self.addr is None else 10.0
            if now - last_resolve >= res_period:
                last_resolve = now
                await asyncio.to_thread(self.resolve)

            if now - last_poll >= 0.2:
                last_poll = now
                sess = pick_session(mgr)
                sess_app = (getattr(sess, "source_app_user_model_id", "") or "") if sess is not None else ""
                app_key = self._app_key(sess_app)
                is_cloudmusic = (app_key == "cloudmusic")
                # V3.8.28 P0 fix: Poll NetEase elog BEFORE snapshotting prev_active_pos so a seek/start
                # in this tick is never overwritten back to the pre-seek position!
                elog_mutated = self._elog_poll(now, active_is_cloudmusic=(self.cur_app_key == "cloudmusic"))
                prev_active_pos = self.position()
                title = artist = ""
                raw_pos = 0.0
                end_s = 0.0
                lag = 0.0
                has_timeline = False
                playing_now = False

                if sess is not None:
                    try:
                        props = await sess.try_get_media_properties_async()
                        title = (props.title or "").strip()
                        artist = (props.artist or "").strip()
                        info = sess.get_playback_info()
                        playing_now = info.playback_status == PlaybackStatus.PLAYING
                        tl = sess.get_timeline_properties()
                        raw_pos = tl.position.total_seconds()
                        end_s = tl.end_time.total_seconds() if tl.end_time is not None else 0.0
                        has_timeline = (end_s > 1.0) or (raw_pos > 0.1)
                        if playing_now and tl.last_updated_time is not None:
                            try:
                                from datetime import datetime, timezone
                                lag = (datetime.now(timezone.utc) - tl.last_updated_time).total_seconds()
                                if not (0.0 <= lag < 3600.0):
                                    lag = 0.0
                            except Exception:
                                lag = 0.0
                        if now - self._pos_log_at >= 2.0:
                            self._pos_log_at = now
                            print("[pos] app=%s raw=%.1fs end=%.1fs has_tl=%s lag=%.1fs "
                                  "pos=%.1fs status=%s lines=%d" % (
                                      getattr(sess, "source_app_user_model_id", "?"),
                                      raw_pos, end_s, has_timeline, lag,
                                      self.position(), info.playback_status, len(self.lines)),
                                  flush=True)
                    except Exception as exc:
                        if self.verbose:
                            print("[smtc] poll error: %s" % exc, flush=True)

                wt = window_title_fallback() if not title else None
                if sess is None and not wt:
                    self.pos_base = prev_active_pos
                    self.wall_base = now
                    self.playing = False

                if not title:
                    if wt and wt != self.track:
                        parts = [x.strip() for x in wt.split(" - ") if x.strip()]
                        if not parts:
                            wt = None
                        else:
                            if self.cur_app_key and (self.cur_title or self.cur_artist):
                                self._app_last_track[self.cur_app_key] = (self.cur_title, self.cur_artist)
                            self._save_current_track(prev_active_pos, now)
                            title, artist = (parts[0], parts[1]) if len(parts) >= 2 else (parts[0], "")
                            print("[win] %r" % wt, flush=True)
                            self.allow_lyrics = True   # real player window -> lyrics allowed
                            self.track = wt
                            self.cur_app_key = "win"
                            self._app_last_track["win"] = (title, artist)
                            self._track_gen += 1
                            self.lrc_retry_text = (artist, title)
                            self.last_line = None
                            self.lines = []
                            self.tlines = []
                            self.pos_base = 0.0
                            self.wall_base = now
                            self.playing = True
                            self.cur_title, self.cur_artist = title, artist
                            self.cur_dur_s = 0.0
                            self.nolyric = False
                            self.lrc_retry_at = now + 5.0
                            self.send_media_meta(clear=False, force=True)
                            banner = ("%s - %s" % (artist, title)).strip(" -")
                            self.send_bitmap(banner, flags=1)
                            self.send_vinyl_slots("", title or banner, artist, "", animate=False, banner=True)
                            self._start_lyric_fetch(self._track_gen, title, artist, True, False, None, "")
                    elif wt and self.lrc_retry_text and not self.lines:
                        self.pos_base = prev_active_pos
                        self.wall_base = now
                        await self.maybe_retry_lyrics(self.lrc_retry_text[0],
                                                      self.lrc_retry_text[1], now)
                else:
                    cand = (title, artist)
                    if self.track != cand:
                        # V3.8.10: require 2 consecutive identical reads before switching;
                        # NEVER contaminate self.pos_base / self.playing during Poll 1!
                        if self._cand != cand:
                            self._cand, self._cand_count = cand, 1
                        else:
                            self._cand_count += 1
                    else:
                        self._cand, self._cand_count = cand, 0

                    switched = False
                    if self.track != cand and self._cand_count >= 2:
                        # Save outgoing track's uncontaminated position & lyrics BEFORE switching!
                        prev_app_key = self.cur_app_key
                        if prev_app_key and (self.cur_title or self.cur_artist):
                            self._app_last_track[prev_app_key] = (self.cur_title, self.cur_artist)
                        self._save_current_track(prev_active_pos, now)
                        self.track = cand
                        self.cur_app_key = app_key
                        self.last_line = None
                        self.lrc_retry_text = (artist, title)
                        self._retry_count = 0
                        switched = True
                        try:
                            n_sess = len(list(mgr.get_sessions()))
                        except Exception:
                            n_sess = -1
                        print("[track] app=%s sessions=%d | %s - %s" % (sess_app, n_sess, artist, title),
                              flush=True)
                        allow = (not _is_browser_app(sess_app)) or self.browser_lyrics
                        self.allow_lyrics = allow
                        self.cur_title, self.cur_artist = title, artist
                        self._track_gen += 1
                        self.lrc_retry_at = now + 5.0

                        # V3.8.28 fix: Distinguish same-player track switch (A -> B -> A must restart at 0:00
                        # while still reusing cached lyrics/dur!) vs cross-player return (NetEase -> Bilibili -> NetEase).
                        saved = self._saved_tracks.get((app_key, title, artist))
                        can_restore_pos = (prev_app_key != app_key) and (self._app_last_track.get(app_key) == (title, artist))
                        if app_key:
                            self._app_last_track[app_key] = (title, artist)
                        restored = False
                        if saved and (now - saved["saved_at"]) < 6.0 * 3600.0:
                            restored = True
                            self.lines = list(saved["lines"])
                            self.tlines = list(saved["tlines"])
                            self.nolyric = bool(saved["nolyric"])
                            self.cur_dur_s = end_s if end_s > 1.0 else float(saved["dur"])
                            if has_timeline:
                                self.pos_base = raw_pos + (lag if playing_now else 0.0)
                                if not can_restore_pos:
                                    saved["pos"] = self.pos_base
                                    saved["saved_at"] = now
                            elif not can_restore_pos:
                                # Same player internal track switch (e.g. Song A -> B -> A): NEVER resume stale pos!
                                self.pos_base = 0.0
                                saved["pos"] = 0.0
                                saved["saved_at"] = now
                            elif is_cloudmusic and self._ne_last_start_wall > saved["saved_at"] + 0.5:
                                # Track was restarted from beginning while we were away
                                self.pos_base = max(0.0, now - self._ne_last_start_wall) if playing_now else 0.0
                            elif is_cloudmusic and self._ne_last_seek_wall > saved["saved_at"]:
                                # User dragged NetEase progress bar while away
                                dt_s = max(0.0, now - self._ne_last_seek_wall) if playing_now else 0.0
                                self.pos_base = self._ne_last_seek_pos + dt_s
                            else:
                                # Cross-player return: Pause NetEase -> Play Bilibili -> Pause Bilibili -> Resume NetEase!
                                extra = 0.0
                                if is_cloudmusic and playing_now and self._ne_last_state == 1 and self._ne_last_state_wall > saved["saved_at"]:
                                    extra = min(3.0, max(0.0, now - self._ne_last_state_wall))
                                self.pos_base = saved["pos"] + extra
                                if self.cur_dur_s > 1.0 and self.pos_base > self.cur_dur_s:
                                    self.pos_base = self.cur_dur_s
                            self.wall_base = now
                            self.playing = playing_now
                            print("[track] %s %s pos=%.1fs dur=%.0fs lines=%d" % (
                                "restored" if can_restore_pos else "replayed",
                                app_key, self.pos_base, self.cur_dur_s, len(self.lines)), flush=True)
                        else:
                            self.lines = []
                            self.tlines = []
                            self.nolyric = False
                            self.cur_dur_s = end_s if end_s > 1.0 else 0.0
                            self.pos_base = (raw_pos + (lag if playing_now else 0.0)) if has_timeline else 0.0
                            self.wall_base = now
                            self.playing = playing_now

                        # Push 0x07 metadata & immediate lyric/banner before any async lookup!
                        self.send_media_meta(clear=False, force=True)
                        if restored and (self.lines or self.nolyric):
                            self.push_current_line(animate=False, force=True)
                        else:
                            banner = ("%s - %s" % (artist, title)).strip(" -")
                            self.send_bitmap(banner, flags=1)
                            self.send_vinyl_slots("", title or banner, artist, "", animate=False, banner=True)

                        need_fetch = allow and ((not restored) or (not self.lines and not self.nolyric) or (self.cur_dur_s <= 1.0))
                        if need_fetch:
                            elog_sid = self.elog_song if (is_cloudmusic and self.elog_song and (now - self.elog_updated_at) < 30.0) else None
                            self._start_lyric_fetch(self._track_gen, title, artist, True, is_cloudmusic, elog_sid, self.elog_title)
                        elif not allow:
                            print("[lrc] browser session (%s) -> title banner only" % sess_app, flush=True)

                    elif self.track == cand:
                        # Steady state on the active track (safe to update timeline & playing state)
                        play_flipped = (playing_now != self.playing)
                        if end_s > 1.0:
                            self.cur_dur_s = end_s
                        if has_timeline:
                            if play_flipped and not playing_now:
                                self.pos_base = max(self.position(), raw_pos)
                            elif play_flipped and playing_now:
                                self.pos_base = max(self.pos_base, raw_pos + lag)
                            else:
                                self.pos_base = raw_pos + (lag if playing_now else 0.0)
                            self.wall_base = now
                            self.playing = playing_now
                        elif play_flipped and not elog_mutated:
                            # V3.8.28: No timeline (desktop NetEase) -> only freeze/refresh on play/pause flip!
                            # Never clobber self.pos_base on steady ticks or after an elog seek/start.
                            self.pos_base = self.position()
                            self.wall_base = now
                            self.playing = playing_now
                        if play_flipped and not elog_mutated:
                            self._save_current_track(self.pos_base, now)
                            self.send_media_meta(clear=False, force=True)

                    if not switched and self.track == cand and not self.lines and self.allow_lyrics:
                        await self.maybe_retry_lyrics(artist, title, now)

                # V3.8.9: a paused song still has a session/title - clearing the
                # strip then re-detecting it caused a track-change loop every 3 s.
                if playing_now or wt or title:
                    idle_since = None
                else:
                    if idle_since is None:
                        idle_since = now
                    elif now - idle_since >= 3.0 and self.track is not None:
                        if self.cur_app_key and (self.cur_title or self.cur_artist):
                            self._app_last_track[self.cur_app_key] = (self.cur_title, self.cur_artist)
                        self._save_current_track(prev_active_pos, now)
                        self.track = None
                        self.cur_app_key = ""
                        self.lines = []
                        self.tlines = []
                        self.last_line = None
                        self.cur_title = ""
                        self.cur_artist = ""
                        self.cur_dur_s = 0.0
                        self.playing = False
                        self.send_clear()
                        self.send_media_meta(clear=True, force=True)
                        idle_since = now

                self.push_current_line()
                if self.cur_title or self.cur_artist:
                    self.send_media_meta(clear=False)

            await asyncio.sleep(0.05)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="vfd.local")
    ap.add_argument("--port", type=int, default=4214)
    ap.add_argument("--verbose", action="store_true")
    ap.add_argument("--browser-lyrics", action="store_true",
                    help="also look up lyrics for browser media sessions (default: off)")
    args = ap.parse_args()
    # zh-CN Windows consoles are GBK; a title containing e.g. "ł" used to raise
    # UnicodeEncodeError and kill the whole sidecar.
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass
    print("[smtc] target %s:%d" % (args.host, args.port), flush=True)
    feeder = Feeder(args.host, args.port, args.verbose, args.browser_lyrics)
    retry_delays = (2.0, 5.0, 10.0)
    attempt = 0
    while True:
        try:
            asyncio.run(feeder.run())
            break
        except KeyboardInterrupt:
            break
        except Exception as exc:
            delay = retry_delays[min(attempt, len(retry_delays) - 1)]
            attempt += 1
            print("[smtc] loop error: %s (retry in %.1fs)" % (exc, delay), file=sys.stderr, flush=True)
            try:
                time.sleep(delay)
            except KeyboardInterrupt:
                break


if __name__ == "__main__":
    main()
