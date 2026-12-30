import { VFDV_FB_BYTES, VFDV_H, VFDV_W, getVfdvTemplate, type VfdvTemplateId } from './vfdvEncoder';
import { fmtMmSs } from './format';

// Minimal 5x7 crisp bitmap font matching Adafruit GFX / firmware GfxCanvas::drawText(scale=1)
const FONT5X7: Record<string, readonly number[]> = {
  ' ': [0, 0, 0, 0, 0],
  '!': [0, 0, 95, 0, 0],
  '#': [20, 127, 20, 127, 20],
  '.': [0, 96, 96, 0, 0],
  '/': [32, 16, 8, 4, 2],
  ':': [0, 54, 54, 0, 0],
  '>': [65, 34, 20, 8, 0],
  '0': [62, 81, 73, 69, 62],
  '1': [0, 66, 127, 64, 0],
  '2': [66, 97, 81, 73, 70],
  '3': [33, 65, 69, 75, 49],
  '4': [24, 20, 18, 127, 16],
  '5': [39, 69, 69, 69, 57],
  '6': [60, 74, 73, 73, 48],
  '7': [1, 113, 9, 5, 3],
  '8': [54, 73, 73, 73, 54],
  '9': [6, 73, 73, 41, 30],
  A: [126, 17, 17, 17, 126],
  B: [127, 73, 73, 73, 54],
  C: [62, 65, 65, 65, 34],
  D: [127, 65, 65, 34, 28],
  E: [127, 73, 73, 73, 65],
  F: [127, 9, 9, 9, 1],
  H: [127, 8, 8, 8, 127],
  K: [127, 8, 20, 34, 65],
  L: [127, 64, 64, 64, 64],
  M: [127, 2, 12, 2, 127],
  N: [127, 4, 8, 16, 127],
  O: [62, 65, 65, 65, 62],
  P: [127, 9, 9, 9, 6],
  R: [127, 9, 25, 41, 70],
  S: [70, 73, 73, 73, 49],
  T: [1, 1, 127, 1, 1],
  U: [63, 64, 64, 64, 63],
  V: [31, 32, 64, 32, 31],
  Y: [7, 8, 112, 8, 7],
};

function setPx(fb: Uint8Array, isGray4: boolean, x: number, y: number, on: boolean): void {
  const xi = x | 0;
  const yi = y | 0;
  if (xi < 0 || xi >= VFDV_W || yi < 0 || yi >= VFDV_H) return;
  const idx = (yi >> 3) * VFDV_W + xi;
  const mask = 0x80 >> (yi & 7);
  if (on) {
    fb[idx] |= mask;
    if (isGray4) fb[VFDV_FB_BYTES + idx] |= mask;
  } else {
    fb[idx] &= ~mask;
    if (isGray4) fb[VFDV_FB_BYTES + idx] &= ~mask;
  }
}

function xorPx(fb: Uint8Array, isGray4: boolean, x: number, y: number): void {
  const xi = x | 0;
  const yi = y | 0;
  if (xi < 0 || xi >= VFDV_W || yi < 0 || yi >= VFDV_H) return;
  const idx = (yi >> 3) * VFDV_W + xi;
  const mask = 0x80 >> (yi & 7);
  fb[idx] ^= mask;
  if (isGray4) fb[VFDV_FB_BYTES + idx] ^= mask;
}

function fillRect(fb: Uint8Array, isGray4: boolean, x: number, y: number, w: number, h: number, on: boolean): void {
  for (let r = 0; r < h; r++) {
    for (let c = 0; c < w; c++) setPx(fb, isGray4, x + c, y + r, on);
  }
}

function drawRect(fb: Uint8Array, isGray4: boolean, x: number, y: number, w: number, h: number): void {
  fillRect(fb, isGray4, x, y, w, 1, true);
  fillRect(fb, isGray4, x, y + h - 1, w, 1, true);
  fillRect(fb, isGray4, x, y, 1, h, true);
  fillRect(fb, isGray4, x + w - 1, y, 1, h, true);
}

function drawText(fb: Uint8Array, isGray4: boolean, x: number, y: number, s: string, sc = 1): void {
  let cx = x;
  for (const ch of s) {
    const g = FONT5X7[ch] ?? FONT5X7[' '];
    for (let c = 0; c < 5; c++) {
      const col = g[c];
      for (let r = 0; r < 7; r++) {
        if (col & (1 << r)) fillRect(fb, isGray4, cx + c * sc, y + r * sc, sc, sc, true);
      }
    }
    cx += 6 * sc;
  }
}

/**
 * Overlays GP1247AI 253x63 template HUD directly onto a decoded preview framebuffer
 * (writes BOTH MSB and LSB planes in 4-GRAY mode to eliminate ghosting, matching firmware).
 */
export function applyTemplateHudOverlay(
  fb: Uint8Array,
  isGray4: boolean,
  templateId: VfdvTemplateId,
  curSec: number,
  totSec: number,
  frameIdx: number,
  frameCount: number,
  fps: number,
): void {
  const d = new Date();
  const hm = `${String(d.getHours()).padStart(2, '0')}:${String(d.getMinutes()).padStart(2, '0')}`;
  const ss = String(d.getSeconds()).padStart(2, '0');
  const frac = frameCount > 0 ? Math.max(0, Math.min(1, frameIdx / frameCount)) : 0.35;

  if (templateId === 1 || templateId === 2) {
    const tpl = getVfdvTemplate(templateId);
    const sL = tpl.stageX;
    const sR = tpl.stageX + tpl.stageW;
    // Clear sidebars cleanly on both planes
    fillRect(fb, isGray4, 0, 0, sL, VFDV_H, false);
    fillRect(fb, isGray4, sR, 0, VFDV_W - sR, VFDV_H, false);
    fillRect(fb, isGray4, sL - 2, 0, 1, VFDV_H, true);
    fillRect(fb, isGray4, sR + 1, 0, 1, VFDV_H, true);

    drawText(fb, isGray4, 4, 21, `VFDV ${fps}F`);
    drawText(fb, isGray4, 4, 31, fmtMmSs(curSec));
    drawText(fb, isGray4, 16, 40, `/${fmtMmSs(totSec)}`);
    for (let s = 0; s < 4; s++) {
      for (let k = 0; k < 3; k++) fillRect(fb, isGray4, 6 + s * 12, 60 - k * 2, 8, 1, true);
    }

    const rx = sR + 5;
    const rw = Math.max(24, VFDV_W - rx - 2);
    drawText(fb, isGray4, VFDV_W - 33, 2, hm);
    drawText(fb, isGray4, rx, 15, 'VFD');
    drawText(fb, isGray4, rx, 24, 'DECK');
    drawRect(fb, isGray4, rx, 36, rw, 6);
    fillRect(fb, isGray4, rx + 2, 38, Math.round((rw - 4) * frac), 2, true);
    drawText(fb, isGray4, rx, 46, `#${frameIdx}`);
    drawText(fb, isGray4, rx, 55, 'PLAY >');
  } else if (templateId === 3) {
    // NASA Left Telemetry Deck (x=0..72) + Right 179x63 Viewport (x=74..252)
    fillRect(fb, isGray4, 0, 0, 73, VFDV_H, false);
    fillRect(fb, isGray4, 72, 0, 1, VFDV_H, true);
    fillRect(fb, isGray4, 70, 15, 2, 1, true);
    fillRect(fb, isGray4, 70, 31, 2, 1, true);
    fillRect(fb, isGray4, 70, 47, 2, 1, true);

    drawText(fb, isGray4, 46, 2, 'CAM1');
    fillRect(fb, isGray4, 46, 11, 24, 1, true);
    fillRect(fb, isGray4, 2, 18, 69, 1, true);
    drawText(fb, isGray4, 4, 21, `${fmtMmSs(curSec)}/${fmtMmSs(totSec)}`);
    drawText(fb, isGray4, 4, 31, `#${String(frameIdx).padStart(4, '0')}`);
    drawText(fb, isGray4, 51, 31, `${fps}F`);
    drawRect(fb, isGray4, 4, 40, 66, 6);
    fillRect(fb, isGray4, 6, 42, Math.round(62 * frac), 2, true);
    for (let q = 1; q <= 3; q++) setPx(fb, isGray4, 4 + Math.floor((q * 66) / 4), 47, true);
    for (let s = 0; s < 4; s++) {
      for (let k = 0; k < 3; k++) fillRect(fb, isGray4, 4 + s * 8, 60 - k * 2, 6, 1, true);
    }
    drawText(fb, isGray4, 39, 54, hm);

    for (let k = 0; k < 4; k++) {
      xorPx(fb, isGray4, 74 + k, 0);
      xorPx(fb, isGray4, 74, k);
      xorPx(fb, isGray4, 252 - k, 0);
      xorPx(fb, isGray4, 252, k);
      xorPx(fb, isGray4, 74 + k, 62);
      xorPx(fb, isGray4, 74, 62 - k);
      xorPx(fb, isGray4, 252 - k, 62);
      xorPx(fb, isGray4, 252, 62 - k);
    }
  } else if (templateId === 4) {
    // Looping Wallpaper + Floating CRT Clock Card (cx=164, cy=33, cw=88, ch=29)
    fillRect(fb, isGray4, 163, 32, 90, 31, false);
    drawRect(fb, isGray4, 164, 33, 88, 29);
    const md = `${String(d.getMonth() + 1).padStart(2, '0')}/${String(d.getDate()).padStart(2, '0')} 24.6C`;
    drawText(fb, isGray4, 168, 35, md);
    fillRect(fb, isGray4, 245, 37, 3, 3, true);
    fillRect(fb, isGray4, 166, 43, 84, 1, true);
    drawText(fb, isGray4, 169, 46, hm, 2);
    drawText(fb, isGray4, 235, 52, ss, 1);
  }
}
