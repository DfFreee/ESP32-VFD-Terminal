// ============================================================================
// GP1247AI VM binary frame codec (#FW-25 / #FW-26 / #FW-27 100% compatible)
//
// Wire header (8 bytes):
//   [0]    'V' (0x56)
//   [1]    'M' (0x4D)
//   [2]    flags: 0 = full 2024B framebuffer, 1 = XOR + skip/lit RLE diff
//   [3]    frameDeltaMs (uint8, clamped 0..255 ms since previous frame)
//   [4..7] seq (uint32 LE)
//
// Skip + Lit RLE codec on XOR diff (cur[i] ^ prev[i]):
//   ctrl 0x00..0x7F -> skip (ctrl + 1) unchanged 0x00 bytes (1..128)
//   ctrl 0x80..0xFF -> copy next (ctrl - 127) XOR diff bytes verbatim (1..128)
// ============================================================================

export const VFD_WIDTH = 253;
export const VFD_HEIGHT = 63;
export const VFD_BANDS = 8;
export const VFD_FB_BYTES = VFD_BANDS * VFD_WIDTH; // 2024
export const VM_HEADER_BYTES = 8;
export const VM_MAGIC_0 = 0x56; // 'V'
export const VM_MAGIC_1 = 0x4d; // 'M'

export interface DecodedVmPacket {
  flags: number;
  dtMs: number;
  seq: number;
  wireBytes: number;
}

/**
 * Pure lossless XOR + skip/lit RLE encoder matching firmware WsMirror::encodeXorRle.
 * Returns null if the encoded diff is not strictly smaller than `cur.length`.
 */
export function encodeXorRle(prev: Uint8Array, cur: Uint8Array): Uint8Array | null {
  const len = cur.length;
  if (prev.length !== len || len === 0) return null;
  const out: number[] = [];
  let i = 0;

  while (i < len) {
    let z = 0;
    while (i + z < len && z < 128 && (cur[i + z] ^ prev[i + z]) === 0) {
      z++;
    }
    if (z > 0) {
      if (out.length + 1 >= len) return null;
      out.push(z - 1);
      i += z;
      continue;
    }
    const litStart = i;
    while (i < len && i - litStart < 128) {
      if ((cur[i] ^ prev[i]) === 0) {
        let tz = 1;
        while (i + tz < len && tz < 3 && (cur[i + tz] ^ prev[i + tz]) === 0) {
          tz++;
        }
        if (tz >= 3 || i + tz === len) break;
      }
      i++;
    }
    const litLen = i - litStart;
    if (out.length + 1 + litLen >= len) return null;
    out.push(0x80 | (litLen - 1));
    for (let k = 0; k < litLen; k++) {
      out.push(cur[litStart + k] ^ prev[litStart + k]);
    }
  }
  return out.length < len ? Uint8Array.from(out) : null;
}

/**
 * In-place XOR + skip/lit RLE decoder matching firmware WsMirror::decodeXorRle.
 * Mutates `target` only when the payload finishes cleanly at exact `len` bytes.
 */
export function decodeXorRle(
  prev: Uint8Array,
  enc: Uint8Array,
  offset = 0,
  end = enc.length,
  outLen = VFD_FB_BYTES,
): Uint8Array | null {
  if (prev.length !== outLen || offset < 0 || end > enc.length || offset > end) {
    return null;
  }
  const out = new Uint8Array(prev);
  let i = offset;
  let o = 0;
  while (i < end && o < outLen) {
    const ctrl = enc[i++];
    if (ctrl < 0x80) {
      const skip = ctrl + 1;
      if (o + skip > outLen) return null;
      o += skip;
    } else {
      const lit = (ctrl & 0x7f) + 1;
      if (i + lit > end || o + lit > outLen) return null;
      for (let k = 0; k < lit; k++) {
        out[o + k] = prev[o + k] ^ enc[i + k];
      }
      i += lit;
      o += lit;
    }
  }
  return o === outLen && i === end ? out : null;
}

/**
 * Stateful VM stream decoder shared across Wi-Fi WebSocket and future USB Serial bridge.
 */
export class VmStreamDecoder {
  private fb: Uint8Array = new Uint8Array(VFD_FB_BYTES);
  private hasBase = false;

  reset(): void {
    this.fb.fill(0);
    this.hasBase = false;
  }

  get framebuffer(): Uint8Array {
    return this.fb;
  }

  applyPacket(raw: Uint8Array): DecodedVmPacket | null {
    if (raw.byteLength < VM_HEADER_BYTES) return null;
    if (raw[0] !== VM_MAGIC_0 || raw[1] !== VM_MAGIC_1) return null;
    const flags = raw[2];
    const dtMs = raw[3];
    const seq = (raw[4] | (raw[5] << 8) | (raw[6] << 16) | (raw[7] << 24)) >>> 0;

    if (flags === 0) {
      if (raw.byteLength !== VM_HEADER_BYTES + VFD_FB_BYTES) return null;
      this.fb.set(raw.subarray(VM_HEADER_BYTES, VM_HEADER_BYTES + VFD_FB_BYTES));
      this.hasBase = true;
      return { flags, dtMs, seq, wireBytes: raw.byteLength };
    }
    if (flags === 1) {
      if (!this.hasBase) return null;
      const next = decodeXorRle(this.fb, raw, VM_HEADER_BYTES, raw.byteLength, VFD_FB_BYTES);
      if (!next) return null;
      this.fb = next;
      return { flags, dtMs, seq, wireBytes: raw.byteLength };
    }
    return null;
  }
}

/**
 * Encodes a complete VM packet (used by unit tests and mock senders).
 */
export function buildVmPacket(
  cur: Uint8Array,
  seq: number,
  prev: Uint8Array | null = null,
  dtMs = 0,
): Uint8Array {
  let flags = 0;
  let payload: Uint8Array = cur;
  if (prev && prev.length === cur.length) {
    const diff = encodeXorRle(prev, cur);
    if (diff) {
      flags = 1;
      payload = diff;
    }
  }
  const out = new Uint8Array(VM_HEADER_BYTES + payload.length);
  out[0] = VM_MAGIC_0;
  out[1] = VM_MAGIC_1;
  out[2] = flags;
  out[3] = Math.max(0, Math.min(255, Math.round(dtMs)));
  out[4] = seq & 0xff;
  out[5] = (seq >>> 8) & 0xff;
  out[6] = (seq >>> 16) & 0xff;
  out[7] = (seq >>> 24) & 0xff;
  out.set(payload, VM_HEADER_BYTES);
  return out;
}

/**
 * Unrolled MSB-top 8-row band blitter matching GP1247AI framebuffer & web_ui.h.
 * Bit 7 (0x80) maps to top row y0, bit 0 (0x01) maps to bottom row y0+7 (band 7 stops at y=62).
 */
export function blitFramebufferToU32(
  fb: Uint8Array,
  u32: Uint32Array,
  colOn: number,
  colOff: number,
): void {
  for (let b = 0; b < VFD_BANDS - 1; b++) {
    const srcOff = b * VFD_WIDTH;
    const base = (b << 3) * VFD_WIDTH;
    for (let x = 0; x < VFD_WIDTH; x++) {
      const v = fb[srcOff + x];
      const p = base + x;
      u32[p] = (v & 128) !== 0 ? colOn : colOff;
      u32[p + VFD_WIDTH] = (v & 64) !== 0 ? colOn : colOff;
      u32[p + VFD_WIDTH * 2] = (v & 32) !== 0 ? colOn : colOff;
      u32[p + VFD_WIDTH * 3] = (v & 16) !== 0 ? colOn : colOff;
      u32[p + VFD_WIDTH * 4] = (v & 8) !== 0 ? colOn : colOff;
      u32[p + VFD_WIDTH * 5] = (v & 4) !== 0 ? colOn : colOff;
      u32[p + VFD_WIDTH * 6] = (v & 2) !== 0 ? colOn : colOff;
      u32[p + VFD_WIDTH * 7] = (v & 1) !== 0 ? colOn : colOff;
    }
  }
  // Band 7 (rows 56..62, 7 visible rows)
  const srcOff = 7 * VFD_WIDTH;
  const base = 56 * VFD_WIDTH;
  for (let x = 0; x < VFD_WIDTH; x++) {
    const v = fb[srcOff + x];
    const p = base + x;
    u32[p] = (v & 128) !== 0 ? colOn : colOff;
    u32[p + VFD_WIDTH] = (v & 64) !== 0 ? colOn : colOff;
    u32[p + VFD_WIDTH * 2] = (v & 32) !== 0 ? colOn : colOff;
    u32[p + VFD_WIDTH * 3] = (v & 16) !== 0 ? colOn : colOff;
    u32[p + VFD_WIDTH * 4] = (v & 8) !== 0 ? colOn : colOff;
    u32[p + VFD_WIDTH * 5] = (v & 4) !== 0 ? colOn : colOff;
    u32[p + VFD_WIDTH * 6] = (v & 2) !== 0 ? colOn : colOff;
  }
}
