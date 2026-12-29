import { describe, it } from 'node:test';
import assert from 'node:assert/strict';
import {
  VFD_FB2_BYTES,
  VFD_FB_BYTES,
  VFD_GRAY4_PALETTE_U32,
  VFD_HEIGHT,
  VFD_WIDTH,
  VM_FLAG_DIFF,
  VM_FLAG_GRAY2,
  VM_HEADER_BYTES,
  VM_MAGIC_0,
  VM_MAGIC_1,
  VmStreamDecoder,
  blitFramebufferToU32,
  buildVmPacket,
  decodeXorRle,
  encodeXorRle,
} from '../src/transport/codec.ts';
import { WifiTransport } from '../src/transport/wifiTransport.ts';
import {
  BRIDGE_TYPE_PONG,
  BRIDGE_TYPE_STATUS_JSON,
  BRIDGE_TYPE_VM_FRAME,
  UsbBridgeDemuxer,
  UsbSerialTransport,
  crc8Maxim,
  encodeBridgePacket,
} from '../src/transport/usbSerialTransport.ts';

function makeRandomBytes(len: number, seed: number): Uint8Array {
  const out = new Uint8Array(len);
  let x = seed >>> 0;
  for (let i = 0; i < len; i++) {
    x ^= x << 13;
    x ^= x >>> 17;
    x ^= x << 5;
    out[i] = x & 0xff;
  }
  return out;
}

describe('VM XOR+RLE codec (#FW-25/26/27 compatibility)', () => {
  it('roundtrips all-zero, all-FF, checkerboard, and sparse diffs losslessly', () => {
    const empty = new Uint8Array(VFD_FB_BYTES);
    const full = new Uint8Array(VFD_FB_BYTES).fill(0xff);
    const checker = new Uint8Array(VFD_FB_BYTES).map((_, i) => (i % 2 === 0 ? 0xaa : 0x55));
    const sparse = new Uint8Array(checker);
    for (let i = 100; i < 124; i++) sparse[i] ^= 0xff;
    sparse[1999] = 0x3c;

    const frames = [empty, full, checker, sparse, empty];
    const decoder = new VmStreamDecoder();

    let prev: Uint8Array | null = null;
    frames.forEach((frame, idx) => {
      const seq = 1000 + idx;
      const dtMs = idx === 0 ? 0 : 16;
      const pkt = buildVmPacket(frame, seq, prev, dtMs);
      assert.equal(pkt[0], VM_MAGIC_0);
      assert.equal(pkt[1], VM_MAGIC_1);

      const info = decoder.applyPacket(pkt);
      assert.ok(info !== null, `frame ${idx} failed to decode`);
      assert.equal(info.seq, seq);
      assert.equal(info.dtMs, dtMs);
      assert.deepEqual(decoder.framebuffer, frame);
      prev = frame;
    });

    // Sparse diff should compress dramatically (< 150 bytes vs 2024 bytes raw)
    const sparsePkt = buildVmPacket(sparse, 42, checker, 17);
    assert.equal(sparsePkt[2], 1);
    assert.ok(sparsePkt.byteLength < 150, `expected compact diff, got ${sparsePkt.byteLength}B`);
  });

  it('falls back to full frame (flags=0) when dense random diff does not save bytes', () => {
    const a = makeRandomBytes(VFD_FB_BYTES, 0x12345678);
    const b = makeRandomBytes(VFD_FB_BYTES, 0x9e3779b9);

    assert.equal(encodeXorRle(a, b), null);
    const pkt = buildVmPacket(b, 99, a, 999);
    assert.equal(pkt[2], 0);
    assert.equal(pkt[3], 255, 'dtMs must clamp to 255');
    assert.equal(pkt.byteLength, VM_HEADER_BYTES + VFD_FB_BYTES);

    const decoder = new VmStreamDecoder();
    const res = decoder.applyPacket(pkt);
    assert.ok(res !== null);
    assert.equal(res.dtMs, 255);
    assert.deepEqual(decoder.framebuffer, b);
  });

  it('handles uint32 seq values and rejects malformed/truncated packets', () => {
    const a = new Uint8Array(VFD_FB_BYTES);
    const b = new Uint8Array(VFD_FB_BYTES);
    b[512] = 0x7f;

    const decoder = new VmStreamDecoder();
    // Diff frame before any base frame must be rejected
    const orphanDiff = buildVmPacket(b, 1, a, 16);
    assert.equal(orphanDiff[2], 1);
    assert.equal(decoder.applyPacket(orphanDiff), null);

    // Valid base with large uint32 seq
    const bigSeq = 0xfedcba98;
    const base = buildVmPacket(a, bigSeq, null, 0);
    const ok = decoder.applyPacket(base);
    assert.ok(ok !== null);
    assert.equal(ok.seq, bigSeq);

    // Bad magic
    const badMagic = new Uint8Array(base);
    badMagic[0] = 0x00;
    assert.equal(decoder.applyPacket(badMagic), null);

    // Truncated diff
    const trunc = orphanDiff.subarray(0, orphanDiff.length - 1);
    assert.equal(decoder.applyPacket(trunc), null);

    // Direct decodeXorRle bounds check
    const enc = encodeXorRle(a, b);
    assert.ok(enc !== null);
    assert.deepEqual(decodeXorRle(a, enc), b);
    assert.equal(decodeXorRle(a, enc.subarray(0, enc.length - 1)), null);
  });
});

describe('DeviceTransport contract', () => {
  const REQUIRED_METHODS = [
    'connect',
    'disconnect',
    'getState',
    'sendCmd',
    'fetchStatus',
    'postApi',
    'uploadFile',
    'onFrame',
    'onStateChange',
    'onSerialLog',
    'dispose',
  ] as const;

  it('WifiTransport implements the unified DeviceTransport contract', () => {
    const wifi = new WifiTransport('192.168.137.63');
    assert.equal(wifi.mode, 'wifi');
    assert.equal(wifi.getHost(), '192.168.137.63');
    assert.equal(wifi.getState().state, 'disconnected');
    for (const m of REQUIRED_METHODS) {
      assert.equal(typeof wifi[m], 'function', `WifiTransport missing ${m}`);
    }
    wifi.dispose();
  });

  it('UsbSerialTransport implements the unified DeviceTransport contract', async () => {
    const usb = new UsbSerialTransport();
    assert.equal(usb.mode, 'usb');
    assert.equal(usb.getState().state, 'disconnected');
    assert.equal(usb.getState().usbBridgeReady, false);
    for (const m of REQUIRED_METHODS) {
      assert.equal(typeof usb[m], 'function', `UsbSerialTransport missing ${m}`);
    }
    await assert.rejects(() => usb.fetchStatus());
    usb.dispose();
  });
});

describe('UsbBridge 0xAA 0x55 + CRC-8/MAXIM framing (#STUDIO-02)', () => {
  it('matches standard CRC-8/MAXIM test vector (0xA1 for "123456789")', () => {
    const vec = new TextEncoder().encode('123456789');
    assert.equal(crc8Maxim(vec), 0xa1);
  });

  it('extracts valid packets across single-byte chunk splits while filtering interleaved text logs', () => {
    const rxPackets: Array<{ type: number; payload: Uint8Array }> = [];
    const rxLogs: string[] = [];
    const demux = new UsbBridgeDemuxer(
      (type, payload) => rxPackets.push({ type, payload }),
      (line) => rxLogs.push(line),
    );

    const enc = new TextEncoder();
    const log1 = enc.encode('[VFD] boot ok 0xAA stray byte\r\n');
    const pong = encodeBridgePacket(BRIDGE_TYPE_PONG, enc.encode('V4.0-FW28'));
    const bad = encodeBridgePacket(BRIDGE_TYPE_PONG, enc.encode('CORRUPT'));
    bad[bad.length - 1] ^= 0xff; // flip CRC bit
    const log2 = enc.encode('[WIFI] connected\n');
    const statusPkt = encodeBridgePacket(BRIDGE_TYPE_STATUS_JSON, enc.encode('{"app":0,"ok":true}'));
    const frame = new Uint8Array(VFD_FB_BYTES);
    frame[10] = 0x55;
    frame[11] = 0xaa;
    const vmPkt = encodeBridgePacket(BRIDGE_TYPE_VM_FRAME, buildVmPacket(frame, 777, null, 16));

    // Combine all streams (including corrupted packet & stray 0xAA/0x55 inside VM payload)
    const parts = [log1, pong, bad, log2, statusPkt, vmPkt];
    const totalLen = parts.reduce((s, p) => s + p.length, 0);
    const stream = new Uint8Array(totalLen);
    let off = 0;
    for (const p of parts) {
      stream.set(p, off);
      off += p.length;
    }

    // Feed 1 byte at a time to stress half-packet reassembly
    for (let i = 0; i < stream.length; i++) {
      demux.push(stream.subarray(i, i + 1));
    }

    assert.equal(rxPackets.length, 3, 'bad-CRC packet must be dropped');
    assert.equal(rxPackets[0].type, BRIDGE_TYPE_PONG);
    assert.equal(new TextDecoder().decode(rxPackets[0].payload), 'V4.0-FW28');
    assert.equal(rxPackets[1].type, BRIDGE_TYPE_STATUS_JSON);
    assert.deepEqual(JSON.parse(new TextDecoder().decode(rxPackets[1].payload)), { app: 0, ok: true });
    assert.equal(rxPackets[2].type, BRIDGE_TYPE_VM_FRAME);

    const vmDec = new VmStreamDecoder();
    const vmInfo = vmDec.applyPacket(rxPackets[2].payload);
    assert.ok(vmInfo !== null);
    assert.equal(vmInfo.seq, 777);
    assert.deepEqual(vmDec.framebuffer, frame);

    assert.ok(rxLogs.some((l) => l.includes('[VFD] boot ok')));
    assert.ok(rxLogs.some((l) => l.includes('[WIFI] connected')));
  });
});

describe('GP1247AI MSB-top 8-row band blitter', () => {
  it('maps bit 7 (0x80) to top row and bit 0 (0x01) to bottom row of each band', () => {
    const ON = 0xffdeff62;
    const OFF = 0xff0a1006;
    const fb = new Uint8Array(VFD_FB_BYTES);
    fb[0] = 0x80;                  // band 0, x=0 -> y=0
    fb[1] = 0x01;                  // band 0, x=1 -> y=7
    fb[2 * VFD_WIDTH + 10] = 0x20; // band 2 (y=16..23), x=10 -> y=18
    fb[7 * VFD_WIDTH + 5] = 0x80;  // band 7, x=5 -> y=56
    fb[7 * VFD_WIDTH + 6] = 0x02;  // band 7, x=6 -> y=62 (last visible row)
    fb[7 * VFD_WIDTH + 7] = 0x01;  // band 7 bit 0 is off-screen (y=63), must not write OOB

    const u32 = new Uint32Array(VFD_WIDTH * VFD_HEIGHT);
    blitFramebufferToU32(fb, u32, ON, OFF);

    const px = (x: number, y: number) => u32[y * VFD_WIDTH + x];
    assert.equal(px(0, 0), ON);
    assert.equal(px(0, 7), OFF);
    assert.equal(px(1, 7), ON);
    assert.equal(px(1, 0), OFF);
    assert.equal(px(10, 18), ON);
    assert.equal(px(10, 21), OFF);
    assert.equal(px(5, 56), ON);
    assert.equal(px(6, 62), ON);
    assert.equal(px(6, 56), OFF);
    assert.equal(px(7, 62), OFF);
    assert.equal(u32.length, VFD_WIDTH * VFD_HEIGHT);
  });
});

describe('VM_FLAG_GRAY2 2-bit true 4-level grayscale protocol (#FW-36 / #STUDIO-06)', () => {
  it('roundtrips full 4048B & XOR-RLE diff frames, switches cleanly with 1-bit, and blits 4 phosphor levels', () => {
    const f0 = new Uint8Array(VFD_FB2_BYTES);
    // Band 0, x=0..3: set pixels to L0(0), L1(1), L2(2), L3(3) at row y=0 (bit 7 = 0x80)
    // x=0: MSB=0, LSB=0 -> L0
    // x=1: MSB=0, LSB=1 -> L1
    f0[VFD_FB_BYTES + 1] = 0x80;
    // x=2: MSB=1, LSB=0 -> L2
    f0[2] = 0x80;
    // x=3: MSB=1, LSB=1 -> L3
    f0[3] = 0x80;
    f0[VFD_FB_BYTES + 3] = 0x80;

    const f1 = new Uint8Array(f0);
    // Change x=10 row y=2 (bit 5 = 0x20) to L2 and x=11 row y=62 (band 7 bit 1 = 0x02) to L1
    f1[10] = 0x20;
    f1[VFD_FB_BYTES + 7 * VFD_WIDTH + 11] = 0x02;

    const dec = new VmStreamDecoder();
    const pkt0 = buildVmPacket(f0, 200, null, 0, true);
    assert.equal(pkt0[2], VM_FLAG_GRAY2);
    assert.equal(pkt0.byteLength, VM_HEADER_BYTES + VFD_FB2_BYTES);

    const d0 = dec.applyPacket(pkt0);
    assert.ok(d0 !== null);
    assert.equal(d0.isGray2, true);
    assert.equal(d0.flags, VM_FLAG_GRAY2);

    const pkt1 = buildVmPacket(f1, 201, f0, 16, true);
    assert.equal(pkt1[2], VM_FLAG_GRAY2 | VM_FLAG_DIFF);
    assert.ok(pkt1.byteLength < 100, `expected tiny 2-bit XOR-RLE diff, got ${pkt1.byteLength}B`);

    const d1 = dec.applyPacket(pkt1);
    assert.ok(d1 !== null);
    assert.equal(d1.isGray2, true);
    assert.deepEqual(dec.framebuffer, f1);

    // Check 4-level phosphor palette blitting
    const u32 = new Uint32Array(VFD_WIDTH * VFD_HEIGHT);
    blitFramebufferToU32(dec.framebuffer, u32, 0xffdeff62, 0xff0a1006, true);
    const px = (x: number, y: number) => u32[y * VFD_WIDTH + x];
    assert.equal(px(0, 0), VFD_GRAY4_PALETTE_U32[0]); // #04100d
    assert.equal(px(1, 0), VFD_GRAY4_PALETTE_U32[1]); // #135847
    assert.equal(px(2, 0), VFD_GRAY4_PALETTE_U32[2]); // #26a686
    assert.equal(px(3, 0), VFD_GRAY4_PALETTE_U32[3]); // #3cf2c2
    assert.equal(px(10, 2), VFD_GRAY4_PALETTE_U32[2]);
    assert.equal(px(11, 62), VFD_GRAY4_PALETTE_U32[1]);

    // Check toGrayLevels helper
    const levels = dec.toGrayLevels();
    assert.equal(levels[0], 0);
    assert.equal(levels[1], 1);
    assert.equal(levels[2], 2);
    assert.equal(levels[3], 3);
    assert.equal(levels[2 * VFD_WIDTH + 10], 2);
    assert.equal(levels[62 * VFD_WIDTH + 11], 1);

    // Reject 1-bit diff while in gray2 mode; accept clean switch back to 1-bit full frame
    const monoFull = new Uint8Array(VFD_FB_BYTES);
    monoFull[5] = 0x80;
    const monoDiff = buildVmPacket(monoFull, 202, new Uint8Array(VFD_FB_BYTES), 16, false);
    assert.equal(dec.applyPacket(monoDiff), null);

    const monoBase = buildVmPacket(monoFull, 203, null, 16, false);
    const d2 = dec.applyPacket(monoBase);
    assert.ok(d2 !== null);
    assert.equal(d2.isGray2, false);
    assert.equal(dec.framebuffer.length, VFD_FB_BYTES);
  });
});
