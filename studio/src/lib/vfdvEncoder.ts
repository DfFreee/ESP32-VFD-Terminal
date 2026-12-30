// ============================================================================
// GP1247AI VFDV v1 (1-bit) & v2 (4-GRAY) Binary Video Encoder (Zero FFmpeg)
// Exact match to firmware/src/apps/app_badapple.h & app_badapple.cpp:
//   - Header (32 B packed LE): magic="VFDV", version=1|2, width=253, height=63,
//     fpsNum, fpsDen, flags (bit4=0x0010 for 4-GRAY), frameCount,
//     keyframeInterval, reserved, seekTableOffset, durationMs
//   - Packet: [ftype:u8, reserved:u8, lenLo:u8, lenHi:u8, payload[len]]
//       0x00 = RAW (v1=2024 B, v2=4048 B [MSB][LSB])
//       0x01 = KEY_RLE (Apple PackBits RLE)
//       0x02 = DELTA_XOR_RLE (Apple PackBits RLE on cur[i] ^ prev[i])
//       0x03 = NOOP (0 B payload, unchanged frame)
//   - Band layout: 8 bands x 253 columns, MSB-top (bit 7 = top row of band)
// ============================================================================

export const VFDV_W = 253;
export const VFDV_H = 63;
export const VFDV_BANDS = 8;
export const VFDV_FB_BYTES = VFDV_BANDS * VFDV_W; // 2024
export const VFDV_GRAY_FB_BYTES = VFDV_FB_BYTES * 2; // 4048 ([MSB][LSB])
export const VFDV_HDR_BYTES = 32;
export const VFDV_FLAG_GRAY4 = 0x0010;
export const VFDV_FTYPE_RAW = 0x00;
export const VFDV_FTYPE_KEY_RLE = 0x01;
export const VFDV_FTYPE_DELTA_XOR_RLE = 0x02;
export const VFDV_FTYPE_NOOP = 0x03;

export type DitherMode = 'gray4_bayer' | 'gray4_clean' | 'bayer4' | 'floyd' | 'threshold';
export type Gray4Mode = 'gray4_bayer' | 'gray4_clean';
export type VfdvVideoMode = 'gray4' | 'mono1';

const BAYER4 = [
  0, 8, 2, 10,
  12, 4, 14, 6,
  3, 11, 1, 9,
  15, 7, 13, 5,
];

/**
 * Converts RGBA pixel array (253x63x4) into GP1247AI 2024-byte 1-bit MSB-top band framebuffer.
 */
export function rgbaToVfdBand(
  rgba: Uint8ClampedArray,
  dither: 'bayer4' | 'floyd' | 'threshold' = 'bayer4',
  brightness = 0, // -100..+100
  contrast = 1.0, // 0.3..2.5
  threshold = 128,
): Uint8Array {
  const luma = new Float32Array(VFDV_W * VFDV_H);
  for (let i = 0; i < VFDV_W * VFDV_H; i++) {
    const r = rgba[i * 4];
    const g = rgba[i * 4 + 1];
    const b = rgba[i * 4 + 2];
    const y = 0.299 * r + 0.587 * g + 0.114 * b;
    const adj = (y - 128) * contrast + 128 + brightness * 1.2;
    luma[i] = Math.max(0, Math.min(255, adj));
  }

  const bits = new Uint8Array(VFDV_W * VFDV_H);
  if (dither === 'floyd') {
    const err = new Float32Array(luma);
    for (let y = 0; y < VFDV_H; y++) {
      for (let x = 0; x < VFDV_W; x++) {
        const idx = y * VFDV_W + x;
        const oldVal = err[idx];
        const newVal = oldVal >= threshold ? 255 : 0;
        bits[idx] = newVal ? 1 : 0;
        const quantErr = oldVal - newVal;
        if (x + 1 < VFDV_W) err[idx + 1] += quantErr * (7 / 16);
        if (y + 1 < VFDV_H) {
          if (x > 0) err[idx + VFDV_W - 1] += quantErr * (3 / 16);
          err[idx + VFDV_W] += quantErr * (5 / 16);
          if (x + 1 < VFDV_W) err[idx + VFDV_W + 1] += quantErr * (1 / 16);
        }
      }
    }
  } else if (dither === 'bayer4') {
    for (let y = 0; y < VFDV_H; y++) {
      for (let x = 0; x < VFDV_W; x++) {
        const idx = y * VFDV_W + x;
        const bayer = ((BAYER4[(y & 3) * 4 + (x & 3)] + 0.5) / 16) * 255;
        const bias = (threshold - 128);
        bits[idx] = luma[idx] - bias >= bayer ? 1 : 0;
      }
    }
  } else {
    for (let i = 0; i < VFDV_W * VFDV_H; i++) {
      bits[i] = luma[i] >= threshold ? 1 : 0;
    }
  }

  // Pack MSB-top into 8 x 253 bands
  const fb = new Uint8Array(VFDV_FB_BYTES);
  for (let band = 0; band < VFDV_BANDS; band++) {
    const y0 = band * 8;
    const maxBits = band === 7 ? 7 : 8;
    const base = band * VFDV_W;
    for (let x = 0; x < VFDV_W; x++) {
      let col = 0;
      for (let bit = 0; bit < maxBits; bit++) {
        if (bits[(y0 + bit) * VFDV_W + x]) {
          col |= 0x80 >> bit;
        }
      }
      fb[base + x] = col;
    }
  }
  return fb;
}

/**
 * Converts RGBA pixel array (253x63x4) into GP1247AI 4048-byte 4-GRAY plane pair [MSB 2024B][LSB 2024B].
 * Levels: 0=(0,0) off, 1=(0,1) L1, 2=(1,0) L2, 3=(1,1) L3 full bright.
 * Uses temporally stable 4x4 Bayer ordered dithering (never random noise) or clean direct quantization.
 */
export function rgbaToVfdGray4Band(
  rgba: Uint8ClampedArray,
  mode: Gray4Mode = 'gray4_bayer',
  brightness = 0, // -100..+100
  contrast = 1.0, // 0.3..2.5
  gamma = 1.6,    // 1.0..2.4
): Uint8Array {
  const safeGamma = Math.max(0.5, Math.min(3.5, gamma));
  const levels = new Uint8Array(VFDV_W * VFDV_H);
  for (let y = 0; y < VFDV_H; y++) {
    const rowOff = y * VFDV_W;
    for (let x = 0; x < VFDV_W; x++) {
      const idx = rowOff + x;
      const r = rgba[idx * 4];
      const g = rgba[idx * 4 + 1];
      const b = rgba[idx * 4 + 2];
      const luma = 0.299 * r + 0.587 * g + 0.114 * b;
      const adj = Math.max(0, Math.min(255, (luma - 128) * contrast + 128 + brightness * 1.2));
      const norm = Math.pow(adj / 255, safeGamma);
      if (mode === 'gray4_bayer') {
        const scaled = norm * 3.0;
        const base = Math.floor(scaled);
        const frac = scaled - base;
        const thr = (BAYER4[(y & 3) * 4 + (x & 3)] + 0.5) / 16.0;
        levels[idx] = Math.min(3, base + (frac >= thr ? 1 : 0));
      } else {
        levels[idx] = Math.max(0, Math.min(3, Math.round(norm * 3.0)));
      }
    }
  }

  const fb = new Uint8Array(VFDV_GRAY_FB_BYTES); // [0..2023]=MSB, [2024..4047]=LSB
  for (let band = 0; band < VFDV_BANDS; band++) {
    const y0 = band * 8;
    const maxBits = band === 7 ? 7 : 8;
    const base = band * VFDV_W;
    for (let x = 0; x < VFDV_W; x++) {
      let msbCol = 0;
      let lsbCol = 0;
      for (let bit = 0; bit < maxBits; bit++) {
        const lv = levels[(y0 + bit) * VFDV_W + x];
        const mask = 0x80 >> bit;
        if (lv & 2) msbCol |= mask;
        if (lv & 1) lsbCol |= mask;
      }
      fb[base + x] = msbCol;
      fb[VFDV_FB_BYTES + base + x] = lsbCol;
    }
  }
  return fb;
}

/**
 * Apple PackBits encoder (exact inverse of firmware AppBadApple::unpackPackBits).
 */
export function packBitsEncode(src: Uint8Array): Uint8Array {
  const out: number[] = [];
  let i = 0;
  while (i < src.length) {
    // Check run length of identical bytes (min 3 bytes to be worth a run header)
    let runLen = 1;
    while (i + runLen < src.length && runLen < 128 && src[i + runLen] === src[i]) {
      runLen++;
    }
    if (runLen >= 3) {
      out.push((257 - runLen) & 0xff); // int8_t n = 1 - runLen
      out.push(src[i]);
      i += runLen;
      continue;
    }
    // Literal run
    const litStart = i;
    while (i < src.length && i - litStart < 128) {
      let r = 1;
      while (i + r < src.length && r < 3 && src[i + r] === src[i]) r++;
      if (r >= 3) break;
      i++;
    }
    const litLen = i - litStart;
    out.push((litLen - 1) & 0xff);
    for (let k = 0; k < litLen; k++) {
      out.push(src[litStart + k]);
    }
  }
  return Uint8Array.from(out);
}

/**
 * Exact TypeScript mirror of firmware AppBadApple::unpackPackBits for unit testing.
 */
export function packBitsDecode(
  src: Uint8Array,
  dst: Uint8Array,
  xorMode: boolean,
): boolean {
  let si = 0;
  let di = 0;
  while (si < src.length && di < dst.length) {
    let n = src[si++];
    if (n > 127) n -= 256; // int8_t
    if (n >= 0) {
      const cnt = n + 1;
      if (si + cnt > src.length || di + cnt > dst.length) return false;
      if (xorMode) {
        for (let k = 0; k < cnt; k++) dst[di++] ^= src[si++];
      } else {
        dst.set(src.subarray(si, si + cnt), di);
        di += cnt;
        si += cnt;
      }
    } else if (n !== -128) {
      const cnt = 1 - n;
      if (si >= src.length || di + cnt > dst.length) return false;
      const val = src[si++];
      if (xorMode) {
        if (val === 0) {
          di += cnt;
        } else {
          for (let k = 0; k < cnt; k++) dst[di++] ^= val;
        }
      } else {
        dst.fill(val, di, di + cnt);
        di += cnt;
      }
    }
  }
  return di === dst.length;
}

function writeVfdvHeader(
  version: 1 | 2,
  fpsInt: number,
  frameCount: number,
  keyframeInterval: number,
  flags: number,
): Uint8Array {
  const durationMs = Math.round((frameCount * 1000) / fpsInt);
  const hdr = new Uint8Array(VFDV_HDR_BYTES);
  const dv = new DataView(hdr.buffer);
  hdr[0] = 0x56; // 'V'
  hdr[1] = 0x46; // 'F'
  hdr[2] = 0x44; // 'D'
  hdr[3] = 0x56; // 'V'
  dv.setUint16(4, version, true);
  dv.setUint16(6, VFDV_W, true);
  dv.setUint16(8, VFDV_H, true);
  dv.setUint16(10, fpsInt, true);
  dv.setUint16(12, 1, true);
  dv.setUint16(14, flags, true);
  dv.setUint32(16, frameCount, true);
  dv.setUint16(20, keyframeInterval, true);
  dv.setUint16(22, 0, true);
  dv.setUint32(24, 0, true);
  dv.setUint32(28, durationMs, true);
  return hdr;
}

/**
 * Encodes a sequence of 2024-byte 1-bit VFD band frames into a valid VFDV v1 binary file.
 */
export function encodeVfdvFile(
  frames: Uint8Array[],
  fps: number,
  keyframeInterval = 30,
): Uint8Array {
  const fpsInt = Math.max(1, Math.min(60, Math.round(fps)));
  const frameCount = frames.length;
  const hdr = writeVfdvHeader(1, fpsInt, frameCount, keyframeInterval, 0);

  const chunks: Uint8Array[] = [hdr];
  let totalBytes = VFDV_HDR_BYTES;
  let prev: Uint8Array = new Uint8Array(VFDV_FB_BYTES);

  for (let idx = 0; idx < frameCount; idx++) {
    const cur = frames[idx];
    const isKey = idx === 0 || (keyframeInterval > 0 && idx % keyframeInterval === 0);
    let ftype = VFDV_FTYPE_RAW;
    let payload: Uint8Array = cur;

    if (!isKey) {
      const xor = new Uint8Array(VFDV_FB_BYTES);
      for (let k = 0; k < VFDV_FB_BYTES; k++) xor[k] = cur[k] ^ prev[k];
      const packed = packBitsEncode(xor);
      if (packed.length < VFDV_FB_BYTES) {
        ftype = VFDV_FTYPE_DELTA_XOR_RLE;
        payload = packed;
      }
    }

    const pktHdr = new Uint8Array(4);
    pktHdr[0] = ftype;
    pktHdr[1] = 0;
    pktHdr[2] = payload.length & 0xff;
    pktHdr[3] = (payload.length >>> 8) & 0xff;

    chunks.push(pktHdr, payload);
    totalBytes += 4 + payload.length;
    prev = cur;
  }

  const out = new Uint8Array(totalBytes);
  let off = 0;
  for (const c of chunks) {
    out.set(c, off);
    off += c.length;
  }
  return out;
}

/**
 * Encodes a sequence of 4048-byte 4-GRAY VFD frames ([MSB 2024B][LSB 2024B])
 * into a valid VFDV v2 binary file with PackBits keyframe/delta compression.
 */
export function encodeVfdvV2File(
  frames: Uint8Array[],
  fps: number,
  keyframeInterval = 30,
): Uint8Array {
  const fpsInt = Math.max(1, Math.min(60, Math.round(fps)));
  const frameCount = frames.length;
  const hdr = writeVfdvHeader(2, fpsInt, frameCount, keyframeInterval, VFDV_FLAG_GRAY4);

  const chunks: Uint8Array[] = [hdr];
  let totalBytes = VFDV_HDR_BYTES;
  let prev: Uint8Array = new Uint8Array(VFDV_GRAY_FB_BYTES);

  for (let idx = 0; idx < frameCount; idx++) {
    const cur = frames[idx];
    if (cur.length !== VFDV_GRAY_FB_BYTES) {
      throw new Error(`VFDV v2 frame ${idx} must be ${VFDV_GRAY_FB_BYTES} bytes, got ${cur.length}`);
    }
    const isKey = idx === 0 || (keyframeInterval > 0 && idx % keyframeInterval === 0);
    let ftype = VFDV_FTYPE_RAW;
    let payload: Uint8Array = cur;

    if (isKey) {
      const packed = packBitsEncode(cur);
      if (packed.length < VFDV_GRAY_FB_BYTES) {
        ftype = VFDV_FTYPE_KEY_RLE;
        payload = packed;
      }
    } else {
      let same = true;
      const xor = new Uint8Array(VFDV_GRAY_FB_BYTES);
      for (let k = 0; k < VFDV_GRAY_FB_BYTES; k++) {
        const d = cur[k] ^ prev[k];
        xor[k] = d;
        if (d !== 0) same = false;
      }
      if (same) {
        ftype = VFDV_FTYPE_NOOP;
        payload = new Uint8Array(0);
      } else {
        const packed = packBitsEncode(xor);
        if (packed.length < VFDV_GRAY_FB_BYTES) {
          ftype = VFDV_FTYPE_DELTA_XOR_RLE;
          payload = packed;
        }
      }
    }

    const pktHdr = new Uint8Array(4);
    pktHdr[0] = ftype;
    pktHdr[1] = 0;
    pktHdr[2] = payload.length & 0xff;
    pktHdr[3] = (payload.length >>> 8) & 0xff;

    chunks.push(pktHdr, payload);
    totalBytes += 4 + payload.length;
    prev = cur;
  }

  const out = new Uint8Array(totalBytes);
  let off = 0;
  for (const c of chunks) {
    out.set(c, off);
    off += c.length;
  }
  return out;
}
