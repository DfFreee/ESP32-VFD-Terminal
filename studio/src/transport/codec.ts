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
export const VFD_FB2_BYTES = VFD_FB_BYTES * 2;     // 4048 ([MSB 2024B][LSB 2024B])
export const VM_HEADER_BYTES = 8;
export const VM_MAGIC_0 = 0x56; // 'V'
export const VM_MAGIC_1 = 0x4d; // 'M'
export const VM_FLAG_DIFF = 0x01;
export const VM_FLAG_GRAY2 = 0x10; // #FW-36: 2-bit true 4-level grayscale payload

// Little-endian ABGR packed 32-bit 505nm phosphor palette (#04100d / #135847 / #26a686 / #3cf2c2)
export const VFD_GRAY4_PALETTE_U32 = new Uint32Array([
  0xff0d1004, // L0: #04100d
  0xff475813, // L1: #135847
  0xff86a626, // L2: #26a686
  0xffc2f23c, // L3: #3cf2c2
]);

export interface DecodedVmPacket {
  flags: number;
  dtMs: number;
  seq: number;
  wireBytes: number;
  isGray2: boolean;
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
 * Stateful VM stream decoder shared across Wi-Fi WebSocket and USB Serial bridges.
 * Supports both legacy 1-bit frames (flags 0x00/0x01, 2024B) and #FW-36 2-bit true
 * 4-level grayscale frames (flags 0x10/0x11, 4048B = [MSB 2024B][LSB 2024B]).
 */
export class VmStreamDecoder {
  private fb: Uint8Array = new Uint8Array(VFD_FB2_BYTES);
  private hasBase = false;
  private gray2Mode = false;

  reset(): void {
    this.fb.fill(0);
    this.hasBase = false;
    this.gray2Mode = false;
  }

  get framebuffer(): Uint8Array {
    return this.gray2Mode ? this.fb : this.fb.subarray(0, VFD_FB_BYTES);
  }

  get isGray2(): boolean {
    return this.gray2Mode;
  }

  /**
   * Unpacks the latest decoded frame into per-pixel grayscale levels (0..3, length 253*63).
   */
  toGrayLevels(out: Uint8Array = new Uint8Array(VFD_WIDTH * VFD_HEIGHT)): Uint8Array {
    for (let y = 0; y < VFD_HEIGHT; y++) {
      const bandOff = (y >> 3) * VFD_WIDTH;
      const bit = 7 - (y & 7);
      const rowOff = y * VFD_WIDTH;
      for (let x = 0; x < VFD_WIDTH; x++) {
        const m = (this.fb[bandOff + x] >>> bit) & 1;
        if (this.gray2Mode) {
          const l = (this.fb[VFD_FB_BYTES + bandOff + x] >>> bit) & 1;
          out[rowOff + x] = (m << 1) | l;
        } else {
          out[rowOff + x] = m ? 3 : 0;
        }
      }
    }
    return out;
  }

  applyPacket(raw: Uint8Array): DecodedVmPacket | null {
    if (raw.byteLength < VM_HEADER_BYTES) return null;
    if (raw[0] !== VM_MAGIC_0 || raw[1] !== VM_MAGIC_1) return null;
    const flags = raw[2];
    const dtMs = raw[3];
    const seq = (raw[4] | (raw[5] << 8) | (raw[6] << 16) | (raw[7] << 24)) >>> 0;

    if (flags === 0) {
      if (raw.byteLength !== VM_HEADER_BYTES + VFD_FB_BYTES) return null;
      this.fb.set(raw.subarray(VM_HEADER_BYTES, VM_HEADER_BYTES + VFD_FB_BYTES), 0);
      this.fb.fill(0, VFD_FB_BYTES);
      this.hasBase = true;
      this.gray2Mode = false;
      return { flags, dtMs, seq, wireBytes: raw.byteLength, isGray2: false };
    }
    if (flags === VM_FLAG_DIFF) {
      if (!this.hasBase || this.gray2Mode) return null;
      const next = decodeXorRle(
        this.fb.subarray(0, VFD_FB_BYTES),
        raw,
        VM_HEADER_BYTES,
        raw.byteLength,
        VFD_FB_BYTES,
      );
      if (!next) return null;
      this.fb.set(next, 0);
      return { flags, dtMs, seq, wireBytes: raw.byteLength, isGray2: false };
    }
    if (flags === VM_FLAG_GRAY2) {
      if (raw.byteLength !== VM_HEADER_BYTES + VFD_FB2_BYTES) return null;
      this.fb.set(raw.subarray(VM_HEADER_BYTES, VM_HEADER_BYTES + VFD_FB2_BYTES), 0);
      this.hasBase = true;
      this.gray2Mode = true;
      return { flags, dtMs, seq, wireBytes: raw.byteLength, isGray2: true };
    }
    if (flags === (VM_FLAG_GRAY2 | VM_FLAG_DIFF)) {
      if (!this.hasBase || !this.gray2Mode) return null;
      const next = decodeXorRle(this.fb, raw, VM_HEADER_BYTES, raw.byteLength, VFD_FB2_BYTES);
      if (!next) return null;
      this.fb = next;
      return { flags, dtMs, seq, wireBytes: raw.byteLength, isGray2: true };
    }
    return null;
  }
}

/**
 * Encodes a complete VM packet (used by unit tests and mock senders).
 * When `gray2 === true`, `cur` must be `VFD_FB2_BYTES` (4048B = [MSB][LSB]).
 */
export function buildVmPacket(
  cur: Uint8Array,
  seq: number,
  prev: Uint8Array | null = null,
  dtMs = 0,
  gray2 = false,
): Uint8Array {
  let flags = gray2 ? VM_FLAG_GRAY2 : 0;
  let payload: Uint8Array = cur;
  if (prev && prev.length === cur.length) {
    const diff = encodeXorRle(prev, cur);
    if (diff) {
      flags |= VM_FLAG_DIFF;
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
 * Unrolled MSB-top 8-row band blitter for 1-bit or 2-bit true 4-level grayscale frames.
 * When `fb.length >= VFD_FB2_BYTES` (or `isGray2 === true`), reads `[MSB][LSB]` planes and
 * maps `(msb << 1) | lsb` onto the 4-level 505nm phosphor palette.
 */
export function blitFramebufferToU32(
  fb: Uint8Array,
  u32: Uint32Array,
  colOn: number,
  colOff: number,
  isGray2 = false,
  palette: Uint32Array = VFD_GRAY4_PALETTE_U32,
): void {
  if (isGray2 && fb.length >= VFD_FB2_BYTES) {
    for (let b = 0; b < VFD_BANDS - 1; b++) {
      const srcOff = b * VFD_WIDTH;
      const base = (b << 3) * VFD_WIDTH;
      for (let x = 0; x < VFD_WIDTH; x++) {
        const m = fb[srcOff + x];
        const l = fb[VFD_FB_BYTES + srcOff + x];
        const p = base + x;
        u32[p] = palette[((m >> 6) & 2) | ((l >> 7) & 1)];
        u32[p + VFD_WIDTH] = palette[((m >> 5) & 2) | ((l >> 6) & 1)];
        u32[p + VFD_WIDTH * 2] = palette[((m >> 4) & 2) | ((l >> 5) & 1)];
        u32[p + VFD_WIDTH * 3] = palette[((m >> 3) & 2) | ((l >> 4) & 1)];
        u32[p + VFD_WIDTH * 4] = palette[((m >> 2) & 2) | ((l >> 3) & 1)];
        u32[p + VFD_WIDTH * 5] = palette[((m >> 1) & 2) | ((l >> 2) & 1)];
        u32[p + VFD_WIDTH * 6] = palette[(m & 2) | ((l >> 1) & 1)];
        u32[p + VFD_WIDTH * 7] = palette[((m & 1) << 1) | (l & 1)];
      }
    }
    const srcOff = 7 * VFD_WIDTH;
    const base = 56 * VFD_WIDTH;
    for (let x = 0; x < VFD_WIDTH; x++) {
      const m = fb[srcOff + x];
      const l = fb[VFD_FB_BYTES + srcOff + x];
      const p = base + x;
      u32[p] = palette[((m >> 6) & 2) | ((l >> 7) & 1)];
      u32[p + VFD_WIDTH] = palette[((m >> 5) & 2) | ((l >> 6) & 1)];
      u32[p + VFD_WIDTH * 2] = palette[((m >> 4) & 2) | ((l >> 5) & 1)];
      u32[p + VFD_WIDTH * 3] = palette[((m >> 3) & 2) | ((l >> 4) & 1)];
      u32[p + VFD_WIDTH * 4] = palette[((m >> 2) & 2) | ((l >> 3) & 1)];
      u32[p + VFD_WIDTH * 5] = palette[((m >> 1) & 2) | ((l >> 2) & 1)];
      u32[p + VFD_WIDTH * 6] = palette[(m & 2) | ((l >> 1) & 1)];
    }
    return;
  }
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
