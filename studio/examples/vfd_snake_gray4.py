#!/usr/bin/env python3
"""
GP1247AI VFD — 4-Level Hardware Grayscale Snake Demo (Zero Third-Party Deps)
=============================================================================
Connects to GP1247AI Studio Local Open API (default http://127.0.0.1:41740/v1)
and pushes real 253x63 2-bit (L0/L1/L2/L3) frames directly to the VFD screen.

Controls:
  - Hardware wheel LEFT / RIGHT (or keyboard A / D): turn left / right
  - Hardware wheel OK (or keyboard R): restart after game over
  - Ctrl+C or keyboard Q: cleanly release screen back to VFD Clock

Usage:
  python vfd_snake_gray4.py
  python vfd_snake_gray4.py --port 41740 --fps 10
  python vfd_snake_gray4.py --dump-frame snake_frame.bin   # emit one 4048B 2-bit frame
"""

import argparse
import base64
import json
import random
import sys
import time
import urllib.error
import urllib.request

try:
    import msvcrt  # Windows non-blocking console input
except ImportError:
    msvcrt = None

W, H = 253, 63
BANDS = 8
PLANE_BYTES = BANDS * W  # 2024
GRAY2_BYTES = PLANE_BYTES * 2  # 4048

# Playfield cell grid (4x4 px cells inside subtle L1 rounded arena)
CELL = 4
AX0, AY0 = 4, 4
COLS, ROWS = 52, 13  # 52*4=208 (x=4..211), 13*4=52 (y=4..55), right side for score HUD

# Tiny 3x5 digits for crisp score readout at right pure-black HUD
FONT_3X5 = {
    "0": ["111", "101", "101", "101", "111"],
    "1": ["010", "110", "010", "010", "111"],
    "2": ["111", "001", "111", "100", "111"],
    "3": ["111", "001", "111", "001", "111"],
    "4": ["101", "101", "111", "001", "001"],
    "5": ["111", "100", "111", "001", "111"],
    "6": ["111", "100", "111", "101", "111"],
    "7": ["111", "001", "010", "010", "010"],
    "8": ["111", "101", "111", "101", "111"],
    "9": ["111", "101", "111", "001", "111"],
    "S": ["111", "100", "111", "001", "111"],
    "C": ["111", "100", "100", "100", "111"],
    "O": ["111", "101", "101", "101", "111"],
    "R": ["110", "101", "110", "101", "101"],
    "E": ["111", "100", "110", "100", "111"],
    "G": ["111", "100", "101", "101", "111"],
    "A": ["010", "101", "111", "101", "101"],
    "M": ["101", "111", "101", "101", "101"],
    "V": ["101", "101", "101", "101", "010"],
    "P": ["111", "101", "111", "100", "100"],
    "T": ["111", "010", "010", "010", "010"],
    "L": ["100", "100", "100", "100", "111"],
    "N": ["111", "101", "101", "101", "101"],
    "K": ["101", "110", "100", "110", "101"],
    "I": ["111", "010", "010", "010", "111"],
    "F": ["111", "100", "110", "100", "100"],
    "D": ["110", "101", "101", "101", "110"],
    "U": ["101", "101", "101", "101", "111"],
    "X": ["101", "101", "010", "101", "101"],
    "Y": ["101", "101", "010", "010", "010"],
    "-": ["000", "000", "111", "000", "000"],
    "/": ["001", "001", "010", "100", "100"],
    " ": ["000", "000", "000", "000", "000"],
}


def set_px(px, x, y, lv):
    if 0 <= x < W and 0 <= y < H:
        px[y * W + x] = lv & 3


def draw_text35(px, x, y, text, lv):
    cx = x
    for ch in text.upper():
        g = FONT_3X5.get(ch, FONT_3X5[" "])
        for ry, row in enumerate(g):
            for rx, bit in enumerate(row):
                if bit == "1":
                    set_px(px, cx + rx, y + ry, lv)
        cx += 4


def pack_gray2(pixels):
    """Pack 253x63 array of 0..3 into GP1247AI 4048B [MSB 2024B][LSB 2024B] MSB-top layout."""
    msb = bytearray(PLANE_BYTES)
    lsb = bytearray(PLANE_BYTES)
    for y in range(H):
        band = y >> 3
        mask = 0x80 >> (y & 7)
        row_off = y * W
        band_off = band * W
        for x in range(W):
            lv = pixels[row_off + x] & 3
            if lv & 2:
                msb[band_off + x] |= mask
            if lv & 1:
                lsb[band_off + x] |= mask
    return bytes(msb) + bytes(lsb)


class SnakeGame:
    DIRS = [(1, 0), (0, 1), (-1, 0), (0, -1)]  # R, D, L, U

    def __init__(self, demo_pose=False):
        self.reset()
        if demo_pose:
            self.snake = [
                (28, 6), (27, 6), (26, 6), (25, 6), (24, 6), (23, 6),
                (23, 7), (23, 8), (23, 9), (22, 9), (21, 9), (20, 9),
                (19, 9), (18, 9), (18, 8), (18, 7), (18, 6), (18, 5),
                (17, 5), (16, 5), (15, 5),
            ]
            self.dir_idx = 0
            self.food = (36, 6)
            self.score = 18

    def reset(self):
        cx, cy = COLS // 2, ROWS // 2
        self.snake = [(cx, cy), (cx - 1, cy), (cx - 2, cy), (cx - 3, cy), (cx - 4, cy)]
        self.dir_idx = 0
        self.score = 0
        self.alive = True
        self.food = self._spawn_food()

    def _spawn_food(self):
        occ = set(self.snake)
        for _ in range(200):
            p = (random.randint(1, COLS - 2), random.randint(1, ROWS - 2))
            if p not in occ:
                return p
        return (10, 6)

    def turn_left(self):
        self.dir_idx = (self.dir_idx + 3) % 4

    def turn_right(self):
        self.dir_idx = (self.dir_idx + 1) % 4

    def step(self):
        if not self.alive:
            return
        dx, dy = self.DIRS[self.dir_idx]
        hx, hy = self.snake[0]
        nx, ny = (hx + dx) % COLS, (hy + dy) % ROWS
        if (nx, ny) in self.snake[:-1]:
            self.alive = False
            return
        self.snake.insert(0, (nx, ny))
        if (nx, ny) == self.food:
            self.score += 1
            self.food = self._spawn_food()
        else:
            self.snake.pop()

    def render_pixels(self, tick=0):
        px = bytearray(W * H)
        ax1 = AX0 + COLS * CELL + 1
        ay1 = AY0 + ROWS * CELL + 1

        # L1 subtle arena border
        for x in range(AX0 - 1, ax1 + 1):
            set_px(px, x, AY0 - 1, 1)
            set_px(px, x, ay1, 1)
        for y in range(AY0 - 1, ay1 + 1):
            set_px(px, AX0 - 1, y, 1)
            set_px(px, ax1, y, 1)

        # L1 gentle background dot grid
        for gy in range(0, ROWS, 2):
            for gx in range(0, COLS, 2):
                set_px(px, AX0 + gx * CELL + 2, AY0 + gy * CELL + 2, 1)

        # Snake body (L2 tapering softly toward tail L1 for authentic 4-gray depth)
        n = len(self.snake)
        for i in range(n - 1, 0, -1):
            cx, cy = self.snake[i]
            lv = 1 if i >= n - 3 else 2
            bx, by = AX0 + cx * CELL, AY0 + cy * CELL
            for dy in range(CELL - 1):
                for dx in range(CELL - 1):
                    set_px(px, bx + dx + 1, by + dy + 1, lv)

        # Snake head (L3 crisp rounded 4x4)
        hx, hy = self.snake[0]
        bx, by = AX0 + hx * CELL, AY0 + hy * CELL
        for dy in range(CELL):
            for dx in range(CELL):
                if (dx in (0, 3)) and (dy in (0, 3)):
                    continue
                set_px(px, bx + dx, by + dy, 3)

        # Food (L3 bright blinking beacon with L1 halo)
        fx, fy = self.food
        fbx, fby = AX0 + fx * CELL, AY0 + fy * CELL
        food_lv = 3 if (tick % 4) != 3 else 2
        set_px(px, fbx + 1, fby + 1, food_lv)
        set_px(px, fbx + 2, fby + 1, food_lv)
        set_px(px, fbx + 1, fby + 2, food_lv)
        set_px(px, fbx + 2, fby + 2, food_lv)
        set_px(px, fbx + 1, fby, 1)
        set_px(px, fbx + 2, fby + 3, 1)
        set_px(px, fbx, fby + 2, 1)
        set_px(px, fbx + 3, fby + 1, 1)

        # Right pure-black HUD (x=218..251)
        draw_text35(px, 219, 6, "SNAKE", 2)
        for x in range(219, 250):
            set_px(px, x, 13, 1)
        draw_text35(px, 219, 17, "SCORE", 1)
        # 2x scaled score digits in L3
        score_str = f"{self.score:02d}"
        sx = 221
        for ch in score_str:
            g = FONT_3X5.get(ch, FONT_3X5["0"])
            for ry, row in enumerate(g):
                for rx, bit in enumerate(row):
                    if bit == "1":
                        for oy in range(2):
                            for ox in range(2):
                                set_px(px, sx + rx * 2 + ox, 25 + ry * 2 + oy, 3)
            sx += 8
        draw_text35(px, 219, 41, "L/R", 1)
        draw_text35(px, 219, 49, "TURN" if self.alive else "OK", 2)
        if not self.alive:
            draw_text35(px, 82, 26, "GAME OVER", 3)

        # Bottom subtle L1 status track (1px clean gap below arena border y=57)
        draw_text35(px, 4, 58, "VFD 4-GRAY EXT CANVAS", 1)
        return px


def post_frame(base_url, frame_bytes):
    req = urllib.request.Request(
        f"{base_url}/canvas/frame",
        data=frame_bytes,
        headers={"Content-Type": "application/octet-stream"},
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=2.0) as r:
        r.read()


def release_canvas(base_url):
    try:
        req = urllib.request.Request(
            f"{base_url}/canvas/release",
            data=b"{}",
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=1.5) as r:
            r.read()
    except Exception:
        pass


def poll_input(base_url, since_seq):
    try:
        with urllib.request.urlopen(f"{base_url}/input/events?since={since_seq}", timeout=1.0) as r:
            j = json.loads(r.read().decode("utf-8"))
        return j.get("events", []), int(j.get("lastSeq", since_seq))
    except Exception:
        return [], since_seq


def main():
    ap = argparse.ArgumentParser(description="GP1247AI 4-level grayscale Snake demo")
    ap.add_argument("--port", type=int, default=41740, help="Studio Local Open API port")
    ap.add_argument("--fps", type=float, default=8.0, help="Target tick/push FPS")
    ap.add_argument("--dump-frame", type=str, default="", help="Write one 4048B 2-bit gray frame and exit")
    args = ap.parse_args()

    if args.dump_frame:
        g = SnakeGame(demo_pose=True)
        raw = pack_gray2(g.render_pixels(tick=0))
        assert len(raw) == GRAY2_BYTES
        with open(args.dump_frame, "wb") as f:
            f.write(raw)
        print(f"Wrote {len(raw)} bytes -> {args.dump_frame}")
        return

    base_url = f"http://127.0.0.1:{args.port}/v1"
    game = SnakeGame()
    since_seq = 0
    dt = max(0.05, 1.0 / max(1.0, args.fps))
    tick = 0
    print(f"Snake running -> {base_url}  (Wheel L/R or A/D to turn, OK/R restart, Q/Ctrl+C exit)")

    try:
        while True:
            t0 = time.monotonic()
            # 1) Keyboard non-blocking input (Windows)
            if msvcrt and msvcrt.kbhit():
                ch = msvcrt.getch().lower()
                if ch in (b"q", b"\x1b"):
                    break
                elif ch == b"a":
                    game.turn_left()
                elif ch == b"d":
                    game.turn_right()
                elif ch == b"r":
                    game.reset()

            # 2) Device physical wheel input via Studio /v1
            events, since_seq = poll_input(base_url, since_seq)
            for ev in events:
                k = ev.get("key", "")
                if k == "LEFT":
                    game.turn_left()
                elif k == "RIGHT":
                    game.turn_right()
                elif k == "OK" and not game.alive:
                    game.reset()

            # 3) Step & push 4-level grayscale frame
            game.step()
            frame = pack_gray2(game.render_pixels(tick=tick))
            try:
                post_frame(base_url, frame)
            except urllib.error.URLError as e:
                print(f"[warn] push failed: {e}", file=sys.stderr)
            tick += 1

            rem = dt - (time.monotonic() - t0)
            if rem > 0:
                time.sleep(rem)
    except KeyboardInterrupt:
        pass
    finally:
        release_canvas(base_url)
        print("Released external canvas. Bye!")


if __name__ == "__main__":
    main()
