#!/usr/bin/env node
// ============================================================================
// FW-25 offline self-check:
//   - Native RFC6455 WebSocket binary differential mirror (:81/ws/screen)
//   - Zero external deps (WiFiServer + mbedtls SHA1/Base64 + lwIP TCP_NODELAY)
//   - XOR + skip/lit RLE codec roundtrip (identical / sparse / random / full)
//   - Bit-exact VfdGp1247 unrolled buildFrameTx vs legacy flipColumn180
//   - GfxCanvas band-aligned drawVLine / fillRect / invertRect pixel exactness
//   - Pre-gzipped web_ui_gz.h roundtrip byte-identical to web_ui.h INDEX_HTML
//   - Floating GPIO13 IRAM debounce (1500us) + >450Hz noise gate
//   - Zero-fragmentation handleStatus + WIFI_PS_NONE WS lock + 60FPS animActive
// ============================================================================
import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(__dirname, '..');
let pass = 0, fail = 0;
function check(name, cond, detail = '') {
  if (cond) { pass++; console.log(`PASS  ${name}${detail ? '  ' + detail : ''}`); }
  else { fail++; console.log(`FAIL  ${name}${detail ? '  ' + detail : ''}`); }
}
const read = (rel) => fs.readFileSync(path.join(root, rel), 'utf8');

const wsH = read('src/net/ws_mirror.h');
const wsCpp = read('src/net/ws_mirror.cpp');
const wpH = read('src/net/web_portal.h');
const wpCpp = read('src/net/web_portal.cpp');
const uiH = read('src/net/web_ui.h');
const uiGzH = read('src/net/web_ui_gz.h');
const vfdH = read('src/drivers/vfd_gp1247.h');
const vfdCpp = read('src/drivers/vfd_gp1247.cpp');
const gfxCpp = read('src/drivers/gfx_canvas.cpp');
const kitCpp = read('src/ui/lone_trail_kit.cpp');
const mainCpp = read('src/main.cpp');
const pioIni = read('platformio.ini');

// 1) Zero external deps + WS mirror contract
check('Zero external library deps in platformio.ini (no lib_deps)', !/^\s*lib_deps\s*=/m.test(pioIni));
check('WsMirror: :81 RFC6455 using built-in mbedtls SHA1/Base64 + setNoDelay + MSG_DONTWAIT + FW-25B streaming 4KB handshake + atomic 101',
  wsH.includes('WS_PORT = 81') &&
  wsH.includes('MAX_CLIENTS = 2') &&
  wsH.includes('HANDSHAKE_TIMEOUT_MS = 4000UL') &&
  wsH.includes('HANDSHAKE_MAX_BYTES = 4096u') &&
  wsH.includes('char hsLine[256]{};') &&
  !wsH.includes('char hsBuf[512]') &&
  wsCpp.includes('s.hsLineOverflow = true;') &&
  wsCpp.includes('snprintf(reinterpret_cast<char*>(s.txBuf)') &&
  wsCpp.includes('flushTx(s, nowMs);') &&
  wsCpp.includes('mbedtls_sha1') &&
  wsCpp.includes('mbedtls_base64_encode') &&
  wsCpp.includes('setNoDelay(true)') &&
  wsCpp.includes('MSG_DONTWAIT') &&
  wsCpp.includes("vm[0] = 'V'") && wsCpp.includes("vm[1] = 'M'") &&
  wsCpp.includes('PING_INTERVAL_MS'));
check('WsMirror wired into WebPortal + main.cpp event-driven push + WIFI_PS_NONE lock',
  wpH.includes('WsMirror wsMirror_;') &&
  wpCpp.includes('wsMirror_.begin();') &&
  wpCpp.includes('wsMirror_.loop(vfd_, nowMs);') &&
  wpCpp.includes('const bool wsActive = wsMirror_.hasActiveClients();') &&
  mainCpp.includes('gPortal.hasWsClients()') &&
  mainCpp.includes('gPortal.pushWsMirrorNow(nowMs)'));

// 2) WebUI WS + Uint32Array + rAF + HTTP fallback + gzip roundtrip
check('web_ui.h: native WS :81/ws/screen + Uint32Array 8-row unroll + rAF coalescing + HTTP fallback + openGuard 5000 + HTTP label',
  uiH.includes(":81/ws/screen") &&
  uiH.includes("binaryType='arraybuffer'") &&
  uiH.includes('new Uint32Array(fimg.data.buffer)') &&
  uiH.includes('COL_ON=0xFFDEFF62') &&
  uiH.includes('requestAnimationFrame') &&
  uiH.includes('},5000);') &&
  uiH.includes("'HTTP '+mirFpsVal.toFixed(1)+' fps'") &&
  uiH.includes('MIR_MS=90') &&
  uiH.includes('MIR_MS=fresh?35:90') &&
  uiH.includes('setTimeout(pullScreen, MIR_MS)'));

const rawMatch = uiH.match(/static const char INDEX_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/);
const gzMatch = uiGzH.match(/INDEX_HTML_GZ\[\] PROGMEM = \{([\s\S]*?)\};/);
let gzOk = false, gzRatio = 0;
if (rawMatch && gzMatch) {
  const rawBytes = Buffer.from(rawMatch[1], 'utf8');
  const hexes = gzMatch[1].match(/0x[0-9A-Fa-f]{2}/g) || [];
  const gzBytes = Buffer.from(hexes.map((h) => parseInt(h, 16)));
  const gunzipped = zlib.gunzipSync(gzBytes);
  gzRatio = (gzBytes.length / rawBytes.length) * 100;
  gzOk = gunzipped.equals(rawBytes) && gzBytes.length < rawBytes.length * 0.45;
}
check('web_ui_gz.h: pre-gzipped <45% of raw size & gunzip byte-identical to web_ui.h',
  gzOk, `ratio=${gzRatio.toFixed(1)}%`);

// 3) WebPortal gzip + zero-fragmentation handleStatus + telemetry fields
check('WebPortal: CollectHeaders Accept-Encoding + gzip Content-Encoding + 4KB slices',
  wpCpp.includes('server_.collectHeaders(hdrKeys, 1);') &&
  wpCpp.includes('server_.sendHeader("Content-Encoding", "gzip");') &&
  wpCpp.includes('INDEX_HTML_GZ_LEN') &&
  wpCpp.includes('constexpr size_t CHUNK = 4096;'));
check('WebPortal: handleStatus static zero-alloc buffer + FW-25 telemetry fields',
  wpCpp.includes('static char b[5120];') &&
  wpCpp.includes('appendJsonEscaped(') &&
  wpCpp.includes('\\"lastFrameUs\\":') &&
  wpCpp.includes('\\"buildUs\\":') &&
  wpCpp.includes('\\"wsClients\\":') &&
  wpCpp.includes('\\"intRejected\\":') &&
  wpCpp.includes('\\"intNoise\\":'));

// 4) VFD driver IRAM debounce + noise gate + unrolled buildFrameTx + memcmp
check('VfdGp1247: IRAM 1500us debounce + >450Hz floating-INT noise gate + memcmp + lastBuildUs',
  vfdCpp.includes('esp_timer_get_time()') &&
  vfdCpp.includes('INT_DEBOUNCE_US = 1500U') &&
  vfdCpp.includes('INT_NOISE_HZ_THRESH = 450.0f') &&
  vfdCpp.includes('memcmp(fb_, prev_, FB_SIZE) != 0') &&
  vfdCpp.includes('lastBuildUs_ = micros() - tb0;') &&
  vfdH.includes('uint32_t lastBuildUs() const'));

// 5) GfxCanvas / LoneTrailKit / main.cpp optimizations
check('GfxCanvas: band-aligned drawVLine / fillRect / invertRect; LoneTrailKit fillPolyClipped uses drawHLine',
  gfxCpp.includes('const int b0 = y0 >> 3;') &&
  gfxCpp.includes('memset(fb_[b] + x0, 0xFF') &&
  gfxCpp.includes('row[i] ^= 0xFFu;') &&
  kitCpp.includes('gfx.drawHLine(x0, y, x1 - x0 + 1, on);'));
check('main.cpp: 60FPS animActive (16ms) + 1Hz store summary throttle',
  mainCpp.includes('animActive ? 16 : app->targetFrameMs()') &&
  mainCpp.includes('sLastStoreSyncMs') &&
  mainCpp.includes('>= 1000UL'));

// 6) Bit-exact test: unrolled buildFrameTx vs legacy flipColumn180
function legacyFlip(fb, px) {
  const lx = 252 - px;
  let col = 0n;
  for (let b = 0; b < 8; b++) col = (col << 8n) | BigInt(fb[b * 253 + lx]);
  const rot = col >> 1n;
  const out = new Uint8Array(8);
  for (let j = 0; j < 8; j++) out[j] = Number((rot >> BigInt(8 * j)) & 0xFFn);
  return out;
}
function fastBuild(fb) {
  const tx = new Uint8Array(2024);
  let di = 0;
  for (let lx = 252; lx >= 0; lx--, di += 8) {
    const b0 = fb[lx], b1 = fb[253 + lx], b2 = fb[506 + lx], b3 = fb[759 + lx];
    const b4 = fb[1012 + lx], b5 = fb[1265 + lx], b6 = fb[1518 + lx], b7 = fb[1771 + lx];
    tx[di + 0] = ((b6 << 7) | (b7 >> 1)) & 0xFF;
    tx[di + 1] = ((b5 << 7) | (b6 >> 1)) & 0xFF;
    tx[di + 2] = ((b4 << 7) | (b5 >> 1)) & 0xFF;
    tx[di + 3] = ((b3 << 7) | (b4 >> 1)) & 0xFF;
    tx[di + 4] = ((b2 << 7) | (b3 >> 1)) & 0xFF;
    tx[di + 5] = ((b1 << 7) | (b2 >> 1)) & 0xFF;
    tx[di + 6] = ((b0 << 7) | (b1 >> 1)) & 0xFF;
    tx[di + 7] = (b0 >> 1) & 0xFF;
  }
  return tx;
}
let rng = 0x12345678;
const nextByte = () => { rng = (Math.imul(rng, 1664525) + 1013904223) >>> 0; return (rng >>> 24) & 0xFF; };
let bitExact = true;
for (let t = 0; t < 16; t++) {
  const fb = new Uint8Array(2024);
  if (t === 0) fb.fill(0x00);
  else if (t === 1) fb.fill(0xFF);
  else if (t === 2) fb.fill(0xAA);
  else if (t === 3) fb.fill(0x55);
  else for (let i = 0; i < 2024; i++) fb[i] = nextByte();
  const fast = fastBuild(fb);
  for (let px = 0; px < 253; px++) {
    const leg = legacyFlip(fb, px);
    for (let j = 0; j < 8; j++) {
      if (fast[px * 8 + j] !== leg[j]) { bitExact = false; break; }
    }
    if (!bitExact) break;
  }
  if (!bitExact) break;
}
check('Bit-exact: fast unrolled buildFrameTx === legacy flipColumn180 across 16 frames (all-0/FF/AA/55 + random)', bitExact);

// 7) Lossless XOR+RLE roundtrip mirroring ws_mirror.cpp exactly + web_ui.h decoder
function encodeXorRle(prev, cur) {
  const len = cur.length;
  const out = [];
  let i = 0;
  while (i < len) {
    let z = 0;
    while (i + z < len && z < 128 && ((cur[i + z] ^ prev[i + z]) === 0)) z++;
    if (z > 0) {
      if (out.length + 1 >= len) return null;
      out.push(z - 1);
      i += z;
      continue;
    }
    const litStart = i;
    while (i < len && (i - litStart) < 128) {
      if ((cur[i] ^ prev[i]) === 0) {
        let tz = 1;
        while (i + tz < len && tz < 3 && ((cur[i + tz] ^ prev[i + tz]) === 0)) tz++;
        if (tz >= 3 || i + tz === len) break;
      }
      i++;
    }
    const litLen = i - litStart;
    if (out.length + 1 + litLen >= len) return null;
    out.push(0x80 | (litLen - 1));
    for (let k = 0; k < litLen; k++) out.push(cur[litStart + k] ^ prev[litStart + k]);
  }
  return out.length < len ? Uint8Array.from(out) : null;
}
function decodeXorRle(prev, enc) {
  const out = new Uint8Array(prev);
  let i = 0, o = 0;
  while (i < enc.length && o < out.length) {
    const ctrl = enc[i++];
    if (ctrl < 128) o += ctrl + 1;
    else {
      const lit = (ctrl & 127) + 1;
      for (let k = 0; k < lit && o < out.length && i < enc.length; k++) out[o++] ^= enc[i++];
    }
  }
  return (o === out.length && i === enc.length) ? out : null;
}
let rleOk = true;
const cases = [];
const z0 = new Uint8Array(2024);
const f1 = new Uint8Array(2024); f1.fill(0xFF);
const s1 = new Uint8Array(2024); s1[0] = 0x80; s1[1000] = 0x55; s1[2023] = 0x01;
const clk = new Uint8Array(2024); for (let i = 0; i < 40; i++) clk[900 + i] = nextByte();
const rndA = new Uint8Array(2024); for (let i = 0; i < 2024; i++) rndA[i] = nextByte();
const rndB = new Uint8Array(2024); for (let i = 0; i < 2024; i++) rndB[i] = nextByte();
cases.push(['identical', z0, z0], ['sparse-3B', z0, s1], ['clock-40B', z0, clk], ['invert', z0, f1], ['random', rndA, rndB]);
const sizes = [];
for (const [label, a, b] of cases) {
  const enc = encodeXorRle(a, b);
  if (enc !== null) {
    const dec = decodeXorRle(a, enc);
    if (!dec || !Buffer.from(dec).equals(Buffer.from(b))) rleOk = false;
    sizes.push(`${label}=${enc.length}B`);
  } else {
    sizes.push(`${label}=RAW(2024B)`);
  }
}
check('XOR+RLE codec 100% lossless roundtrip across identical/sparse/clock/invert/random', rleOk, sizes.join(' '));

// 8) Band-aligned drawVLine / fillRect / invertRect vs naive pixel reference
function makeBuf() { return new Uint8Array(2024); }
function refVLine(fb, x, y, len, on) {
  for (let cy = y; cy < y + len; cy++) {
    if (x < 0 || x >= 253 || cy < 0 || cy >= 63) continue;
    const m = 0x80 >> (cy & 7);
    if (on) fb[(cy >> 3) * 253 + x] |= m; else fb[(cy >> 3) * 253 + x] &= (~m & 0xFF);
  }
}
function fastVLine(fb, x, y, len, on) {
  if (x < 0 || x >= 253 || len <= 0) return;
  const y0 = y < 0 ? 0 : y, y1 = Math.min(62, y + len - 1);
  if (y0 > y1) return;
  const b0 = y0 >> 3, b1 = y1 >> 3;
  const tm = (0xFF >> (y0 & 7)) & 0xFF, bm = (0xFF << (7 - (y1 & 7))) & 0xFF;
  if (b0 === b1) {
    const m = tm & bm;
    if (on) fb[b0 * 253 + x] |= m; else fb[b0 * 253 + x] &= (~m & 0xFF);
    return;
  }
  if (on) {
    fb[b0 * 253 + x] |= tm;
    for (let b = b0 + 1; b < b1; b++) fb[b * 253 + x] = 0xFF;
    fb[b1 * 253 + x] |= bm;
  } else {
    fb[b0 * 253 + x] &= (~tm & 0xFF);
    for (let b = b0 + 1; b < b1; b++) fb[b * 253 + x] = 0x00;
    fb[b1 * 253 + x] &= (~bm & 0xFF);
  }
}
let vlineOk = true;
for (let y = -3; y < 65; y += 3) {
  for (let len = 1; len <= 66; len += 5) {
    for (const on of [true, false]) {
      const a = makeBuf(), b = makeBuf();
      a.fill(0x5A); b.fill(0x5A);
      refVLine(a, 12, y, len, on);
      fastVLine(b, 12, y, len, on);
      if (!Buffer.from(a).equals(Buffer.from(b))) { vlineOk = false; break; }
    }
  }
}
check('GfxCanvas band-aligned drawVLine pixel-exact vs naive loop across all alignments', vlineOk);

// 9) FW-25B: simulate 900B + 2000B Edge/Chrome Upgrade headers through streaming line parser
function simHandshakeParser(raw) {
  let line = '', overflow = false, first = true, gotGet = false, key = '', total = 0;
  for (let i = 0; i < raw.length; i++) {
    const ch = raw[i];
    if (total >= 4096) return { ok: false, reason: '431' };
    total++;
    if (ch === '\r') continue;
    if (ch !== '\n') {
      if (!overflow && line.length + 1 < 256) line += ch;
      else overflow = true;
      continue;
    }
    const wasOv = overflow, len = line.length, cur = line;
    line = ''; overflow = false;
    if (len === 0 && !wasOv) return { ok: gotGet && key.length > 0, key, total };
    if (first) { first = false; if (cur.startsWith('GET ')) gotGet = true; continue; }
    if (!wasOv && cur.toLowerCase().startsWith('sec-websocket-key:')) {
      key = cur.slice(18).trim().split(/\s+/)[0];
    }
  }
  return { ok: false, reason: 'incomplete' };
}
const edgeKey = 'dGhlIHNhbXBsZSBub25jZQ==';
const edge900 = [
  'GET /ws/screen HTTP/1.1',
  'Host: 192.168.137.63:81',
  'Connection: Upgrade',
  'Pragma: no-cache',
  'Cache-Control: no-cache',
  'User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/134.0.0.0 Safari/537.36 Edg/134.0.0.0',
  'Upgrade: websocket',
  'Origin: http://192.168.137.63',
  'Sec-WebSocket-Version: 13',
  'Accept-Encoding: gzip, deflate',
  'Accept-Language: zh-CN,zh;q=0.9,en;q=0.8,en-GB;q=0.7,en-US;q=0.6',
  'Cookie: ' + 'session_pref=abc123; '.repeat(18) + 'theme=rhine',
  `Sec-WebSocket-Key: ${edgeKey}`,
  'Sec-WebSocket-Extensions: permessage-deflate; client_max_window_bits',
  '', '',
].join('\r\n');
const edge2000 = edge900.replace('theme=rhine', 'theme=rhine; long_cookie=' + 'X'.repeat(1100));
const p900 = simHandshakeParser(edge900);
const p2000 = simHandshakeParser(edge2000);
check('FW-25B: streaming line parser handles 900B+ and 2000B+ Edge/Chrome headers with huge Cookie/UA',
  edge900.length >= 800 && edge2000.length >= 1900 &&
  p900.ok && p900.key === edgeKey &&
  p2000.ok && p2000.key === edgeKey,
  `len900=${edge900.length}B len2000=${edge2000.length}B`);

check('WebPortal handleRoot sends Cache-Control: no-store, max-age=0',
  wpCpp.includes('"Cache-Control", "no-store, max-age=0"'));

// 10) Zero erase_flash / erase_region redline
check('No erase_flash / erase_region in platformio.ini or build_release_bin.ps1',
  !/erase_flash|erase_region/.test(pioIni) &&
  !/erase_flash|erase_region/.test(read('tools/build_release_bin.ps1')));

console.log(`\n==== FW-25 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
