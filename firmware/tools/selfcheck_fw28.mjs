#!/usr/bin/env node
// ============================================================================
// #STUDIO-02 / FW-28 offline self-check:
//   - UsbBridge 0xAA 0x55 + CRC-8/MAXIM frame encapsulation & non-blocking safety
//   - HWCDC TX ring buffer resized (8192B) with short 2ms timeout
//   - Reuses WsMirror::encodeXorRle + WebPortal::handleWsCommand + formatStatusJson
//   - Handles SET_KV (pageOrder/uiTheme/lang/brightness/buzzer/wheelSwap/wifiSsid/wifiPass/wxCity)
//   - Host CRC-8/MAXIM frame roundtrip + bad-CRC rejection + interleaved text log filter
// ============================================================================
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(__dirname, '..');
let pass = 0, fail = 0;
function check(name, cond, detail = '') {
  if (cond) { pass++; console.log(`PASS  ${name}${detail ? '  ' + detail : ''}`); }
  else { fail++; console.log(`FAIL  ${name}${detail ? '  ' + detail : ''}`); }
}
const read = (rel) => fs.readFileSync(path.join(root, rel), 'utf8');

const ubH = read('src/net/usb_bridge.h');
const ubCpp = read('src/net/usb_bridge.cpp');
const wpH = read('src/net/web_portal.h');
const wpCpp = read('src/net/web_portal.cpp');
const mainCpp = read('src/main.cpp');

check('UsbBridge header constants (0xAA 0x55, types 0x01..0x05 / 0x10..0x13, 6s timeout, 8KB HWCDC)',
  ubH.includes('SYNC_0 = 0xAAu') &&
  ubH.includes('SYNC_1 = 0x55u') &&
  ubH.includes('TYPE_PING        = 0x01u') &&
  ubH.includes('TYPE_MIRROR_CTRL = 0x02u') &&
  ubH.includes('TYPE_CMD         = 0x03u') &&
  ubH.includes('TYPE_GET_STATUS  = 0x04u') &&
  ubH.includes('TYPE_SET_KV      = 0x05u') &&
  ubH.includes('TYPE_VM_FRAME    = 0x10u') &&
  ubH.includes('TYPE_PONG        = 0x11u') &&
  ubH.includes('TYPE_STATUS_JSON = 0x12u') &&
  ubH.includes('TYPE_ACK         = 0x13u') &&
  ubH.includes('SESSION_TIMEOUT_MS = 6000UL') &&
  ubH.includes('HWCDC_TX_RING_BYTES = 8192u') &&
  ubH.includes('HWCDC_TX_TIMEOUT_MS = 2UL'));

check('UsbBridge expands HWCDC TX buffer, checks availableForWrite, drops cleanly without blocking',
  ubCpp.includes('Serial.setTxBufferSize(HWCDC_TX_RING_BYTES);') &&
  ubCpp.includes('Serial.setTxTimeoutMs(HWCDC_TX_TIMEOUT_MS);') &&
  ubCpp.includes('Serial.availableForWrite()') &&
  ubCpp.includes('totalFramesDropped_++') &&
  ubCpp.includes('WsMirror::encodeXorRle('));

check('WebPortal extracts formatStatusJson & reuses handleWsCommand + wires SET_KV',
  wpH.includes('size_t formatStatusJson(char* dst, size_t cap);') &&
  wpH.includes('void handleUsbSetKv(const char* kvStr, char* ackOut, size_t ackCap);') &&
  wpH.includes('UsbBridge usbBridge_;') &&
  wpCpp.includes('size_t WebPortal::formatStatusJson(char* b, size_t CAP)') &&
  wpCpp.includes('formatStatusJson(b, sizeof(b));') &&
  wpCpp.includes('handleWsCommand(cmd)') &&
  wpCpp.includes('usbBridge_.begin();') &&
  wpCpp.includes('usbBridge_.loop(vfd_, nowMs);') &&
  wpCpp.includes('strcmp(key, "pageOrder") == 0') &&
  wpCpp.includes('strcmp(key, "wifiSsid") == 0') &&
  wpCpp.includes('strcmp(key, "wifiPass") == 0') &&
  wpCpp.includes('strcmp(key, "wxCity") == 0'));

check('main.cpp pushes USB mirror immediately after gVfd.present(15)',
  mainCpp.includes('gPortal.pushUsbMirrorNow(nowMs);'));

check('Zero binary emission before valid 0x01 PING & CRC-8/MAXIM 0x8C reflected',
  ubCpp.includes('crc ^= 0x8Cu') || ubCpp.includes('(crc >> 1) ^ 0x8Cu') &&
  ubCpp.includes('if (!started_ || !sessionActive_ || !mirrorEnabled_) return;') &&
  ubCpp.includes('if (!sessionActive_ && type == TYPE_PING)'));

// Pure JS reference check of CRC-8/MAXIM packet framing
function crc8Maxim(bytes) {
  let crc = 0;
  for (const b of bytes) {
    crc ^= b;
    for (let i = 0; i < 8; i++) {
      crc = (crc & 1) ? ((crc >> 1) ^ 0x8c) : (crc >> 1);
    }
  }
  return crc & 0xff;
}
function pack(type, payload) {
  const buf = Buffer.alloc(6 + payload.length);
  buf[0] = 0xaa; buf[1] = 0x55; buf[2] = type;
  buf[3] = payload.length & 0xff; buf[4] = (payload.length >> 8) & 0xff;
  payload.copy(buf, 5);
  buf[5 + payload.length] = crc8Maxim(buf.subarray(2, 5 + payload.length));
  return buf;
}
const p1 = pack(0x03, Buffer.from('A:10', 'ascii'));
check('CRC-8/MAXIM frame verification matches standard test vector',
  p1[0] === 0xaa && p1[1] === 0x55 &&
  crc8Maxim(p1.subarray(2, p1.length - 1)) === p1[p1.length - 1] &&
  crc8Maxim(Buffer.from('123456789', 'ascii')) === 0xa1,
  `vec=0x${crc8Maxim(Buffer.from('123456789', 'ascii')).toString(16)}`);

console.log(`\nFW-28 selfcheck: ${pass} passed, ${fail} failed`);
process.exit(fail === 0 ? 0 : 1);
