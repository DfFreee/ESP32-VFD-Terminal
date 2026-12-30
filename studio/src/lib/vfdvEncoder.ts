// ============================================================================
// GP1247AI VFDV v1 (1-bit) & v2 (4-GRAY) Binary Video Codec (Zero FFmpeg)
// Exact match to firmware/src/apps/app_badapple.h & app_badapple.cpp:
//   - Canvas: 253 x 63 (8 bands x 253 columns, MSB-top: bit 7 = top row)
//   - Header (32 B packed LE): magic="VFDV", version=1|2, width=253, height=63,
//     fpsNum, fpsDen, flags (bits1..3=templateId, bit4=0x0010 for 4-GRAY),
//     frameCount, keyframeInterval, reserved, seekTableOffset, durationMs
//   - Packet: [ftype:u8, reserved:u8, lenLo:u8, lenHi:u8, payload[len]]
//       0x00 = RAW (v1=2024 B, v2=4048 B [MSB][LSB])
//       0x01 = KEY_RLE (Apple PackBits RLE)
//       0x02 = DELTA_XOR_RLE (Apple PackBits RLE on cur[i] ^ prev[i])
//       0x03 = NOOP (0 B payload, unchanged frame)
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

export type VfdvTemplateId = 0 | 1 | 2 | 3 | 4;
export type DitherMode = 'gray4_bayer' | 'gray4_clean' | 'bayer4' | 'otsu' | 'floyd' | 'threshold';
export type MonoDitherMode = 'bayer4' | 'otsu' | 'floyd' | 'threshold';
export type Gray4Mode = 'gray4_bayer' | 'gray4_clean';
export type VfdvVideoMode = 'gray4' | 'mono1';
export type VideoFitMode = 'contain' | 'cover' | 'fill';

export interface VfdvTemplateSpec {
  id: VfdvTemplateId;
  name: string;
  desc: string;
  stageX: number;
  stageW: number;
  stageH: number;
}

/** Exact 253x63 template coordinates aligned with firmware/src/apps/app_badapple.cpp */
export const VFDV_TEMPLATES: readonly VfdvTemplateSpec[] = [
  { id: 3, name: 'NASA 左遥测 + 右宽屏', desc: '左73px任务遥测 + 右179×63 (16:9/4K首推)', stageX: 74, stageW: 179, stageH: 63 },
  { id: 1, name: '影院宽银幕 128×63', desc: '居中128×63 + 左右影院仪表栏 (4:3首推)', stageX: 62, stageW: 128, stageH: 63 },
  { id: 4, name: '循环壁纸 + 复古时钟', desc: '253×63全屏壁纸 + 右下CRT时钟卡', stageX: 0, stageW: 253, stageH: 63 },
  { id: 2, name: '经典 4:3 (85×63)', desc: '原比例4:3居中 + 左右双仪表栏', stageX: 84, stageW: 85, stageH: 63 },
  { id: 0, name: '全景满屏 253×63', desc: '无边全宽满屏（暂停显示进度条）', stageX: 0, stageW: 253, stageH: 63 },
];

export function getVfdvTemplate(id: number): VfdvTemplateSpec {
  return VFDV_TEMPLATES.find((t) => t.id === id) ?? VFDV_TEMPLATES[0];
}

export interface FitRect {
  x: number;
  y: number;
  w: number;
  h: number;
}

const BAYER4 = [
  0, 8, 2, 10,
  12, 4, 14, 6,
  3, 11, 1, 9,
  15, 7, 13, 5,
];

/** Computes Otsu adaptive global threshold (0..255) for high-contrast silhouette clips. */
export function computeOtsuThreshold(luma: Float32Array): number {
  const hist = new Uint32Array(256);
  const total = luma.length;
  for (let i = 0; i < total; i++) {
    const v = Math.max(0, Math.min(255, Math.round(luma[i])));
    hist[v]++;
  }
  let sum = 0;
  for (let t = 0; t < 256; t++) sum += t * hist[t];
  let sumB = 0;
  let wB = 0;
  let maxVar = -1;
  let bestT = 128;
  for (let t = 0; t < 256; t++) {
    wB += hist[t];
    if (wB === 0) continue;
    const wF = total - wB;
    if (wF === 0) break;
    sumB += t * hist[t];
    const mB = sumB / wB;
    const mF = (sum - sumB) / wF;
    const between = wB * wF * (mB - mF) * (mB - mF);
    if (between > maxVar) {
      maxVar = between;
      bestT = t;
    }
  }
  return bestT;
}

/**
 * Converts RGBA pixel array (253x63x4) into GP1247AI 2024-byte 1-bit MSB-top band framebuffer.
 */
export function rgbaToVfdBand(
  rgba: Uint8ClampedArray,
  dither: MonoDitherMode = 'bayer4',
  brightness = 0, // -100..+100
  contrast = 1.0, // 0.3..2.5
  threshold = 128,
  invert = false,
): Uint8Array {
  const luma = new Float32Array(VFDV_W * VFDV_H);
  for (let i = 0; i < VFDV_W * VFDV_H; i++) {
    const r = rgba[i * 4];
    const g = rgba[i * 4 + 1];
    const b = rgba[i * 4 + 2];
    const y = 0.299 * r + 0.587 * g + 0.114 * b;
    let adj = (y - 128) * contrast + 128 + brightness * 1.2;
    adj = Math.max(0, Math.min(255, adj));
    luma[i] = invert ? 255 - adj : adj;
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
    const bias = threshold - 128;
    for (let y = 0; y < VFDV_H; y++) {
      for (let x = 0; x < VFDV_W; x++) {
        const idx = y * VFDV_W + x;
        const bayer = ((BAYER4[(y & 3) * 4 + (x & 3)] + 0.5) / 16) * 255;
        bits[idx] = luma[idx] - bias >= bayer ? 1 : 0;
      }
    }
  } else if (dither === 'otsu') {
    const t = computeOtsuThreshold(luma);
    for (let i = 0; i < VFDV_W * VFDV_H; i++) {
      bits[i] = luma[i] >= t ? 1 : 0;
    }
  } else {
    for (let i = 0; i < VFDV_W * VFDV_H; i++) {
      bits[i] = luma[i] >= threshold ? 1 : 0;
    }
  }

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
 */
export function rgbaToVfdGray4Band(
  rgba: Uint8ClampedArray,
  mode: Gray4Mode = 'gray4_bayer',
  brightness = 0, // -100..+100
  contrast = 1.0, // 0.3..2.5
  gamma = 1.6,    // 1.0..2.4
  invert = false,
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
      let adj = Math.max(0, Math.min(255, (luma - 128) * contrast + 128 + brightness * 1.2));
      if (invert) adj = 255 - adj;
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

  const fb = new Uint8Array(VFDV_GRAY_FB_BYTES);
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

/** Apple PackBits encoder (exact inverse of firmware AppBadApple::unpackPackBits). */
export function packBitsEncode(src: Uint8Array): Uint8Array {
  const out: number[] = [];
  let i = 0;
  while (i < src.length) {
    let runLen = 1;
    while (i + runLen < src.length && runLen < 128 && src[i + runLen] === src[i]) {
      runLen++;
    }
    if (runLen >= 3) {
      out.push((257 - runLen) & 0xff);
      out.push(src[i]);
      i += runLen;
      continue;
    }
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

/** Exact TypeScript mirror of firmware AppBadApple::unpackPackBits. */
export function packBitsDecode(
  src: Uint8Array,
  dst: Uint8Array,
  xorMode: boolean,
): boolean {
  let si = 0;
  let di = 0;
  while (si < src.length && di < dst.length) {
    let n = src[si++];
    if (n > 127) n -= 256;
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
 * Encodes 2024-byte 1-bit frames into a VFDV v1 binary file.
 * `templateId` is stored in header `flags` bits 1..3.
 */
export function encodeVfdvFile(
  frames: Uint8Array[],
  fps: number,
  keyframeInterval = 30,
  templateId: VfdvTemplateId = 0,
): Uint8Array {
  const fpsInt = Math.max(1, Math.min(60, Math.round(fps)));
  const frameCount = frames.length;
  const flags = (templateId & 0x07) << 1;
  const hdr = writeVfdvHeader(1, fpsInt, frameCount, keyframeInterval, flags);

  const chunks: Uint8Array[] = [hdr];
  let totalBytes = VFDV_HDR_BYTES;
  let prev: Uint8Array = new Uint8Array(VFDV_FB_BYTES);

  for (let idx = 0; idx < frameCount; idx++) {
    const cur = frames[idx];
    const isKey = idx === 0 || (keyframeInterval > 0 && idx % keyframeInterval === 0);
    let ftype = VFDV_FTYPE_RAW;
    let payload: Uint8Array = cur;

    if (!isKey) {
      let same = true;
      const xor = new Uint8Array(VFDV_FB_BYTES);
      for (let k = 0; k < VFDV_FB_BYTES; k++) {
        const d = cur[k] ^ prev[k];
        xor[k] = d;
        if (d !== 0) same = false;
      }
      if (same) {
        ftype = VFDV_FTYPE_NOOP;
        payload = new Uint8Array(0);
      } else {
        const packed = packBitsEncode(xor);
        if (packed.length < VFDV_FB_BYTES) {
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

/**
 * Encodes 4048-byte 4-GRAY frames ([MSB 2024B][LSB 2024B]) into a VFDV v2 binary file.
 * Preserves `VFDV_FLAG_GRAY4 (0x0010)` while encoding `templateId` in bits 1..3.
 */
export function encodeVfdvV2File(
  frames: Uint8Array[],
  fps: number,
  keyframeInterval = 30,
  templateId: VfdvTemplateId = 0,
): Uint8Array {
  const fpsInt = Math.max(1, Math.min(60, Math.round(fps)));
  const frameCount = frames.length;
  const flags = VFDV_FLAG_GRAY4 | ((templateId & 0x07) << 1);
  const hdr = writeVfdvHeader(2, fpsInt, frameCount, keyframeInterval, flags);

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

export interface DecodedVfdvClip {
  version: 1 | 2;
  width: number;
  height: number;
  fpsNum: number;
  fpsDen: number;
  flags: number;
  templateId: VfdvTemplateId;
  isGray4: boolean;
  frameCount: number;
  durationMs: number;
  frames: Uint8Array[];
}

/** Client-side VFDV v1/v2 decoder (mirrors firmware AppBadApple::decodePacket) for encoded playback preview. */
export function decodeVfdvFile(bin: Uint8Array): DecodedVfdvClip {
  if (bin.length < VFDV_HDR_BYTES) {
    throw new Error('VFDV 文件头长度不足');
  }
  if (String.fromCharCode(bin[0], bin[1], bin[2], bin[3]) !== 'VFDV') {
    throw new Error('无效 VFDV 魔数');
  }
  const dv = new DataView(bin.buffer, bin.byteOffset, bin.byteLength);
  const version = dv.getUint16(4, true);
  const width = dv.getUint16(6, true);
  const height = dv.getUint16(8, true);
  const fpsNum = dv.getUint16(10, true);
  const fpsDen = dv.getUint16(12, true);
  const flags = dv.getUint16(14, true);
  const frameCount = dv.getUint32(16, true);
  const durationMs = dv.getUint32(28, true);
  if ((version !== 1 && version !== 2) || width !== VFDV_W || height !== VFDV_H || fpsNum === 0 || fpsDen === 0) {
    throw new Error(`不支持的 VFDV 格式 (v${version}, ${width}x${height})`);
  }
  const isGray4 = version === 2 && (flags & VFDV_FLAG_GRAY4) !== 0;
  const frameBytes = isGray4 ? VFDV_GRAY_FB_BYTES : VFDV_FB_BYTES;
  const cur = new Uint8Array(frameBytes);
  const frames: Uint8Array[] = [];
  let off = VFDV_HDR_BYTES;

  for (let i = 0; i < frameCount; i++) {
    if (off + 4 > bin.length) throw new Error(`第 ${i} 帧包头越界`);
    const ftype = bin[off];
    const plen = bin[off + 2] | (bin[off + 3] << 8);
    off += 4;
    if (off + plen > bin.length) throw new Error(`第 ${i} 帧载荷越界`);
    const payload = bin.subarray(off, off + plen);
    off += plen;
    if (ftype === VFDV_FTYPE_RAW) {
      if (plen !== frameBytes) throw new Error(`第 ${i} 帧 RAW 长度错误: ${plen}`);
      cur.set(payload);
    } else if (ftype === VFDV_FTYPE_KEY_RLE) {
      if (!packBitsDecode(payload, cur, false)) throw new Error(`第 ${i} 帧 KEY_RLE 解码失败`);
    } else if (ftype === VFDV_FTYPE_DELTA_XOR_RLE) {
      if (!packBitsDecode(payload, cur, true)) throw new Error(`第 ${i} 帧 DELTA_XOR_RLE 解码失败`);
    } else if (ftype === VFDV_FTYPE_NOOP) {
      // unchanged frame
    } else {
      throw new Error(`未知帧类型 0x${ftype.toString(16)}`);
    }
    frames.push(new Uint8Array(cur));
  }

  const tplRaw = (flags >> 1) & 0x07;
  const templateId = (tplRaw <= 4 ? tplRaw : 0) as VfdvTemplateId;
  return {
    version: version as 1 | 2,
    width,
    height,
    fpsNum,
    fpsDen,
    flags,
    templateId,
    isGray4,
    frameCount,
    durationMs,
    frames,
  };
}

/**
 * Computes fixed-aspect viewfinder rectangle inside the left source preview canvas.
 */
export function computeViewfinderRect(
  canvasW: number,
  canvasH: number,
  stageW: number,
  stageH: number,
  padX = 18,
  padY = 14,
): FitRect {
  const ar = Math.max(0.25, stageW / Math.max(1, stageH));
  let w = canvasW - padX * 2;
  let h = w / ar;
  if (h > canvasH - padY * 2) {
    h = canvasH - padY * 2;
    w = h * ar;
  }
  return {
    x: Math.round((canvasW - w) / 2),
    y: Math.round((canvasH - h) / 2),
    w: Math.round(w),
    h: Math.round(h),
  };
}

/**
 * Computes max allowed pan offsets (in viewfinder-canvas pixels) for the current zoom level.
 */
export function computePanLimits(
  srcW: number,
  srcH: number,
  vfW: number,
  vfH: number,
  zoom: number,
): { maxX: number; maxY: number } {
  const vw = Math.max(1, srcW);
  const vh = Math.max(1, srcH);
  const sc = Math.max(vfW / vw, vfH / vh) * Math.max(1.0, zoom);
  return {
    maxX: Math.max(0, (vw * sc - vfW) * 0.5),
    maxY: Math.max(0, (vh * sc - vfH) * 0.5),
  };
}

/**
 * Computes normalized source crop rectangle inside `(srcW, srcH)` corresponding to
 * the exact fixed-aspect viewfinder + zoom + pan (100% shared between preview & export).
 */
export function computeZoomPanSourceRect(
  srcW: number,
  srcH: number,
  vfW: number,
  vfH: number,
  zoom: number,
  panX: number,
  panY: number,
): FitRect {
  const vw = Math.max(1, srcW);
  const vh = Math.max(1, srcH);
  const safeZoom = Math.max(1.0, Math.min(5.0, zoom));
  const sc = Math.max(vfW / vw, vfH / vh) * safeZoom;
  const drawW = vw * sc;
  const drawH = vh * sc;
  const maxX = Math.max(0, (drawW - vfW) * 0.5);
  const maxY = Math.max(0, (drawH - vfH) * 0.5);
  const clampedPanX = Math.max(-maxX, Math.min(maxX, panX));
  const clampedPanY = Math.max(-maxY, Math.min(maxY, panY));
  const drawX = (vfW - drawW) * 0.5 + clampedPanX;
  const drawY = (vfH - drawH) * 0.5 + clampedPanY;
  return {
    x: -drawX / sc,
    y: -drawY / sc,
    w: vfW / sc,
    h: vfH / sc,
  };
}

/**
 * Legacy helper kept for unit tests and simple fit modes (contain / cover+offsetY / fill).
 */
export function computeVideoFitRect(
  srcW: number,
  srcH: number,
  dstW: number,
  dstH: number,
  fitMode: VideoFitMode = 'cover',
  cropOffsetY = 0,
): FitRect {
  const sw = srcW > 0 ? srcW : dstW;
  const sh = srcH > 0 ? srcH : dstH;
  if (fitMode === 'fill') {
    return { x: 0, y: 0, w: dstW, h: dstH };
  }
  const scale =
    fitMode === 'contain'
      ? Math.min(dstW / sw, dstH / sh)
      : Math.max(dstW / sw, dstH / sh);
  const w = sw * scale;
  const h = sh * scale;
  const x = (dstW - w) / 2;
  if (fitMode === 'cover' && h > dstH) {
    const clamped = Math.max(-100, Math.min(100, cropOffsetY));
    const t = (clamped + 100) / 200;
    const y = (dstH - h) * t;
    return { x, y, w, h };
  }
  return { x, y: (dstH - h) / 2, w, h };
}
