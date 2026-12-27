// ============================================================================
// GP1247AI VFDV v1 Binary Video Encoder (Zero FFmpeg Dependency)
// Exact match to firmware/src/apps/app_badapple.h & app_badapple.cpp:
//   - Header (32 B packed LE): magic="VFDV", version=1, width=253, height=63,
//     fpsNum, fpsDen, flags, frameCount, keyframeInterval, reserved, seekTableOffset, durationMs
//   - Packet: [ftype:u8, reserved:u8, lenLo:u8, lenHi:u8, payload[len]]
//       0x00 = RAW_2048 (2024 B)
//       0x02 = DELTA_XOR_RLE (Apple PackBits RLE on cur[i] ^ prev[i])
//   - Band layout: 8 bands x 253 columns, MSB-top (bit 7 = top row of band)
// ============================================================================

export const VFDV_W = 253;
export const VFDV_H = 63;
export const VFDV_BANDS = 8;
export const VFDV_FB_BYTES = VFDV_BANDS * VFDV_W; // 2024
export const VFDV_HDR_BYTES = 32;
export const VFDV_FTYPE_RAW = 0x00;
export const VFDV_FTYPE_DELTA_XOR_RLE = 0x02;

export type DitherMode = 'bayer4' | 'floyd' | 'threshold';

const BAYER4 = [
  0, 8, 2, 10,
  12, 4, 14, 6,
  3, 11, 1, 9,
  15, 7, 13, 5,
];

/**
 * Converts RGBA pixel array (253x63x4) into GP1247AI 2024-byte MSB-top band framebuffer.
 */
export function rgbaToVfdBand(
  rgba: Uint8ClampedArray,
  dither: DitherMode = 'bayer4',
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
 * Encodes a sequence of 2024-byte VFD band frames into a valid VFDV v1 binary file.
 */
export function encodeVfdvFile(
  frames: Uint8Array[],
  fps: number,
  keyframeInterval = 30,
): Uint8Array {
  const fpsInt = Math.max(1, Math.min(60, Math.round(fps)));
  const frameCount = frames.length;
  const durationMs = Math.round((frameCount * 1000) / fpsInt);

  const hdr = new Uint8Array(VFDV_HDR_BYTES);
  const dv = new DataView(hdr.buffer);
  hdr[0] = 0x56; // 'V'
  hdr[1] = 0x46; // 'F'
  hdr[2] = 0x44; // 'D'
  hdr[3] = 0x56; // 'V'
  dv.setUint16(4, 1, true); // version = 1
  dv.setUint16(6, VFDV_W, true); // 253
  dv.setUint16(8, VFDV_H, true); // 63
  dv.setUint16(10, fpsInt, true); // fpsNum
  dv.setUint16(12, 1, true); // fpsDen
  dv.setUint16(14, 0, true); // flags
  dv.setUint32(16, frameCount, true);
  dv.setUint16(20, keyframeInterval, true);
  dv.setUint16(22, 0, true); // reserved
  dv.setUint32(24, 0, true); // seekTableOffset
  dv.setUint32(28, durationMs, true);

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
