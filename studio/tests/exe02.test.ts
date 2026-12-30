import assert from 'node:assert/strict';
import { describe, it } from 'node:test';
import {
  CONFIG_BACKUP_SCHEMA,
  backupToSettingsParams,
  buildConfigBackup,
  validateConfigBackup,
} from '../src/lib/configBackup.ts';
import {
  VFDV_FB_BYTES,
  VFDV_FLAG_GRAY4,
  VFDV_FTYPE_DELTA_XOR_RLE,
  VFDV_FTYPE_KEY_RLE,
  VFDV_FTYPE_NOOP,
  VFDV_FTYPE_RAW,
  VFDV_GRAY_FB_BYTES,
  VFDV_HDR_BYTES,
  encodeVfdvFile,
  encodeVfdvV2File,
  packBitsDecode,
  packBitsEncode,
  rgbaToVfdBand,
  rgbaToVfdGray4Band,
} from '../src/lib/vfdvEncoder.ts';

describe('JSON config backup sanitize & validation (#EXE-02)', () => {
  it('never exports secrets and strips accidentally injected password/key fields', () => {
    const fakeStatus = {
      app: 0,
      lang: 1,
      uiTheme: 1,
      pageOrder: [0, 2, 3, 5, 6],
      summaryLayout: 0,
      summaryOrder: [0, 1, 2, 3],
      wxCity: '上海',
      wifiPass: 'TOP_SECRET',
      qwKey: 'MY_API_KEY',
      cards: [{ slot: 0, title: '电费', value: '12.8', sub: '4天' }],
    };
    const exported = buildConfigBackup(fakeStatus as never);
    assert.equal(exported.schema, CONFIG_BACKUP_SCHEMA);
    assert.equal(exported.sanitized, true);
    const json = JSON.stringify(exported);
    assert.equal(json.includes('TOP_SECRET'), false);
    assert.equal(json.includes('MY_API_KEY'), false);

    // Inject forbidden fields and verify validator strips them
    const poisoned = {
      ...exported,
      settings: { ...exported.settings, wifiPass: 'HACK', qwKey: 'LEAK' },
    };
    const v = validateConfigBackup(poisoned);
    assert.equal(v.ok, true);
    assert.equal('wifiPass' in (v.payload!.settings as Record<string, unknown>), false);
    assert.equal('qwKey' in (v.payload!.settings as Record<string, unknown>), false);
    const params = backupToSettingsParams(v.payload!);
    assert.equal(params.pageOrder, '0,2,3,5,6');
    assert.equal(params.wxCity, '上海');
  });

  it('rejects invalid schema', () => {
    const v = validateConfigBackup({ schema: 'wrong/v0', settings: {} });
    assert.equal(v.ok, false);
  });
});

describe('VFDV v1 video encoder (#EXE-02)', () => {
  it('packs MSB-top 8x253 band coordinates accurately', () => {
    const rgba = new Uint8ClampedArray(253 * 63 * 4);
    // Light pixel at (x=10, y=0) -> band 0 col 10 bit 7 (0x80)
    rgba[(0 * 253 + 10) * 4] = 255;
    rgba[(0 * 253 + 10) * 4 + 1] = 255;
    rgba[(0 * 253 + 10) * 4 + 2] = 255;
    rgba[(0 * 253 + 10) * 4 + 3] = 255;
    // Light pixel at (x=10, y=7) -> band 0 col 10 bit 0 (0x01)
    rgba[(7 * 253 + 10) * 4] = 255;
    rgba[(7 * 253 + 10) * 4 + 1] = 255;
    rgba[(7 * 253 + 10) * 4 + 2] = 255;
    rgba[(7 * 253 + 10) * 4 + 3] = 255;

    const fb = rgbaToVfdBand(rgba, 'threshold', 0, 1.0, 128);
    assert.equal(fb.length, VFDV_FB_BYTES);
    assert.equal(fb[10], 0x81);
  });

  it('writes exact 32-byte VFDV header (253x63) and compresses repeated diff frames', () => {
    const f0 = new Uint8Array(VFDV_FB_BYTES);
    f0[5] = 0xAA;
    const f1 = new Uint8Array(f0);
    f1[6] = 0x55; // tiny 1-byte delta -> compresses heavily!
    const bin = encodeVfdvFile([f0, f1], 15, 30);
    assert.equal(String.fromCharCode(bin[0], bin[1], bin[2], bin[3]), 'VFDV');
    const dv = new DataView(bin.buffer, bin.byteOffset, bin.byteLength);
    assert.equal(dv.getUint16(4, true), 1); // version
    assert.equal(dv.getUint16(6, true), 253); // width
    assert.equal(dv.getUint16(8, true), 63); // height
    assert.equal(dv.getUint16(10, true), 15); // fpsNum
    assert.equal(dv.getUint32(16, true), 2); // frameCount
    assert.equal(dv.getUint32(28, true), 133); // durationMs
    // Frame 0 is RAW (4 + 2024), frame 1 is DELTA_XOR_RLE (much smaller than 2024!)
    assert.ok(bin.length < VFDV_HDR_BYTES + 4 + VFDV_FB_BYTES + 200);
    assert.ok(packBitsEncode(new Uint8Array(100)).length <= 4);
  });
});

describe('VFDV v2 4-GRAY video encoder (v1.2.2)', () => {
  it('quantizes 4 phosphor levels accurately into [MSB][LSB] MSB-top planes', () => {
    const rgba = new Uint8ClampedArray(253 * 63 * 4);
    const setPx = (x: number, y: number, gray: number) => {
      const i = (y * 253 + x) * 4;
      rgba[i] = rgba[i + 1] = rgba[i + 2] = gray;
      rgba[i + 3] = 255;
    };
    // Test clean quantization with gamma=1.0: 0->L0(0,0), 85->L1(0,1), 170->L2(1,0), 255->L3(1,1)
    setPx(5, 0, 0);
    setPx(5, 1, 85);
    setPx(5, 2, 170);
    setPx(5, 3, 255);
    const fb = rgbaToVfdGray4Band(rgba, 'gray4_clean', 0, 1.0, 1.0);
    assert.equal(fb.length, VFDV_GRAY_FB_BYTES);
    // y=0 (bit7): L0 (msb=0, lsb=0)
    // y=1 (bit6): L1 (msb=0, lsb=1)
    // y=2 (bit5): L2 (msb=1, lsb=0)
    // y=3 (bit4): L3 (msb=1, lsb=1)
    assert.equal(fb[5], 0b00110000); // MSB plane
    assert.equal(fb[VFDV_FB_BYTES + 5], 0b01010000); // LSB plane

    // Ordered Bayer dither produces deterministic non-random output across calls
    const g1 = rgbaToVfdGray4Band(rgba, 'gray4_bayer', 0, 1.0, 1.6);
    const g2 = rgbaToVfdGray4Band(rgba, 'gray4_bayer', 0, 1.0, 1.6);
    assert.deepEqual(g1, g2);
  });

  it('encodes VFDV v2 header, NOOP, KEY_RLE, and DELTA_XOR_RLE with 100% lossless decode parity', () => {
    const f0 = new Uint8Array(VFDV_GRAY_FB_BYTES);
    for (let x = 0; x < 253; x++) {
      f0[x] = x & 0xff;
      f0[VFDV_FB_BYTES + x] = (255 - x) & 0xff;
    }
    const f1 = new Uint8Array(f0); // identical -> NOOP (0x03)
    const f2 = new Uint8Array(f0);
    f2[12] ^= 0xaa;
    f2[VFDV_FB_BYTES + 12] ^= 0x55; // tiny delta -> DELTA_XOR_RLE
    const frames = [f0, f1, f2];
    const bin = encodeVfdvV2File(frames, 24, 30);

    assert.equal(String.fromCharCode(bin[0], bin[1], bin[2], bin[3]), 'VFDV');
    const dv = new DataView(bin.buffer, bin.byteOffset, bin.byteLength);
    assert.equal(dv.getUint16(4, true), 2);
    assert.equal(dv.getUint16(6, true), 253);
    assert.equal(dv.getUint16(8, true), 63);
    assert.equal(dv.getUint16(10, true), 24);
    assert.equal(dv.getUint16(14, true) & VFDV_FLAG_GRAY4, VFDV_FLAG_GRAY4);
    assert.equal(dv.getUint32(16, true), 3);

    // Decode with exact mirror of firmware AppBadApple::unpackPackBits
    const cur = new Uint8Array(VFDV_GRAY_FB_BYTES);
    let off = VFDV_HDR_BYTES;
    const seenTypes: number[] = [];
    for (let idx = 0; idx < frames.length; idx++) {
      const ftype = bin[off];
      const len = bin[off + 2] | (bin[off + 3] << 8);
      off += 4;
      const payload = bin.subarray(off, off + len);
      off += len;
      seenTypes.push(ftype);
      if (ftype === VFDV_FTYPE_RAW) {
        assert.equal(len, VFDV_GRAY_FB_BYTES);
        cur.set(payload);
      } else if (ftype === VFDV_FTYPE_KEY_RLE) {
        assert.equal(packBitsDecode(payload, cur, false), true);
      } else if (ftype === VFDV_FTYPE_DELTA_XOR_RLE) {
        assert.equal(packBitsDecode(payload, cur, true), true);
      } else if (ftype === VFDV_FTYPE_NOOP) {
        assert.equal(len, 0);
      } else {
        assert.fail(`Unexpected ftype ${ftype}`);
      }
      assert.deepEqual(cur, frames[idx], `Frame ${idx} mismatch after decode`);
    }
    assert.equal(off, bin.length);
    assert.equal(seenTypes[1], VFDV_FTYPE_NOOP);
    assert.equal(seenTypes[2], VFDV_FTYPE_DELTA_XOR_RLE);
  });
});
