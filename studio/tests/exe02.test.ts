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
  VFDV_HDR_BYTES,
  encodeVfdvFile,
  packBitsEncode,
  rgbaToVfdBand,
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
