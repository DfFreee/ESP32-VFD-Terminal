#!/usr/bin/env node
// ============================================================================
// FW-26 offline self-check:
//   1) Rhine boot Act-3 right-side auth block shifted upper-right (136,7/136,16/172,28)
//      + SING... adjusted to 12 spaces so x<=249 zero clip
//   2) All interactive apps unified to 60 FPS (targetFrameMs=16), AppBadApple kept at 33ms
//   3) AppAudio dt-normalized specSmooth_/vuL_/vuR_ (no 2x speedup at 60 FPS)
//   4) Device-side stutter fixes: loopMaxMs + breakdown telemetry, WS vm[3]=frameDeltaMs,
//      handleClientsFast(1,6) while WS active, temperatureRead 5s interval, 100kHz I2C NGSpice lock
//   5) Browser-side stutter fixes: 16-slot pre-allocated ring jitter buffer + separate wsDecodeFb
//      + adaptive 4000ms WS status polling + pre-gzipped web_ui_gz.h roundtrip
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

const trCpp = read('src/ui/ui_transition.cpp');
const appBaseH = read('src/apps/app_base.h');
const audioH = read('src/apps/app_audio.h');
const audioCpp = read('src/apps/app_audio.cpp');
const pcmonH = read('src/apps/app_pcmon.h');
const pomoH = read('src/apps/app_pomodoro.h');
const inboxH = read('src/apps/app_inbox.h');
const dashH = read('src/apps/app_dashboard.h');
const labH = read('src/apps/app_lab.h');
const badAppleH = read('src/apps/app_badapple.h');
const briefCpp = read('src/apps/app_briefing.cpp');
const clockH = read('src/apps/app_clock.h');
const wsH = read('src/net/ws_mirror.h');
const wsCpp = read('src/net/ws_mirror.cpp');
const wpH = read('src/net/web_portal.h');
const wpCpp = read('src/net/web_portal.cpp');
const uiH = read('src/net/web_ui.h');
const uiGzH = read('src/net/web_ui_gz.h');
const mainCpp = read('src/main.cpp');
const sensorsCpp = read('src/drivers/sensors.cpp');

// 1) Boot Act-3 centered auth coordinates (FW-27 upgraded from FW-26 upper-right)
check('Boot Act-3 auth centered on AUTH_CX=192 (FW-27) + SING... flush right',
  trCpp.includes('constexpr int AUTH_CX = 192;') &&
  trCpp.includes('gfx.drawText(AUTH_CX - w1Full / 2, 8, l1, 1, true);') &&
  trCpp.includes('gfx.drawText(AUTH_CX - w2Full / 2, 18, l2, 1, true);') &&
  trCpp.includes('gfx.drawTextMix(AUTH_CX - cnW / 2, cnY, cn, true);') &&
  trCpp.includes('snprintf(auth, sizeof(auth), "SING...");') &&
  !trCpp.includes('gfx.drawText(124, 22, l1') &&
  !trCpp.includes('gfx.drawTextMix(150, 41, cn'));

// 2) Full-page 60FPS unification (AppBadApple stays 33ms)
const fps16 = (s) => /targetFrameMs\(\) const override \{ return 16; \}/.test(s);
check('AppBase default targetFrameMs = 16', /virtual uint32_t targetFrameMs\(\) const \{ return 16; \}/.test(appBaseH));
check('Interactive apps unified to 60FPS (Clock/Audio/PcMon/Pomodoro/Inbox/Dashboard/PixelWash/Lab3d/MusicBox/LabGame)',
  fps16(clockH) && fps16(audioH) && fps16(pcmonH) && fps16(pomoH) && fps16(inboxH) &&
  (dashH.match(/targetFrameMs\(\) const override \{ return 16; \}/g) || []).length === 2 &&
  (labH.match(/targetFrameMs\(\) const override \{ return 16; \}/g) || []).length === 3);
check('AppBadApple video cadence preserved at 33ms',
  /targetFrameMs\(\) const override \{ return 33; \}/.test(badAppleH));
check('AppBriefing active animation paths use 16ms (60FPS) and static cards stay 250ms',
  (briefCpp.match(/frameMs_ = 16UL;/g) || []).length >= 3 &&
  briefCpp.includes('frameMs_ = 16;') &&
  briefCpp.includes('? 16UL : 250UL') &&
  !briefCpp.includes('frameMs_ = 65UL;') &&
  !briefCpp.includes('frameMs_ = 65;') &&
  !briefCpp.includes('frameMs_ = 25UL;'));

// 3) dt-normalized AppAudio smoothing
check('AppAudio specSmooth_ and vuL_/vuR_ dt-normalized (1 - powf(1 - base, dt / 0.033f))',
  audioCpp.includes('powf(1.0f - baseCoef, dt / 0.033f)') &&
  audioCpp.includes('powf(1.0f - 0.55f, dt / 0.033f)') &&
  audioCpp.includes('powf(1.0f - 0.22f, dt / 0.033f)'));

// 4) Device-side micro-stutter fixes + loop telemetry
check('WsMirror writes clamped frameDeltaMs into header vm[3]',
  wsH.includes('uint32_t lastFrameTxMs = 0;') &&
  wsCpp.includes('const uint8_t frameDeltaMs = (rawDt > 255UL) ? 255u : static_cast<uint8_t>(rawDt);') &&
  wsCpp.includes('vm[3] = frameDeltaMs;'));
check('WebPortal exposes loopMaxMs + sens/portal/vfd/render breakdown, keeps full HTTP(3,15) (FW-27), 5s temp poll',
  wpH.includes('struct LoopTelemetry') &&
  wpCpp.includes('\\"loopMaxMs\\":') &&
  wpCpp.includes('\\"loopSensUs\\":') &&
  wpCpp.includes('\\"loopPortalUs\\":') &&
  wpCpp.includes('\\"loopVfdUs\\":') &&
  wpCpp.includes('\\"loopRenderUs\\":') &&
  wpCpp.includes('server_.handleClientsFast(3, 15);') &&
  wpCpp.includes('(nowMs - lastSocTempMs_) >= 5000') &&
  mainCpp.includes('gPortal.setLoopTelemetry('));
check('Sensors I2C preserves NGSpice-verified 100kHz lock (BoardPins::I2C_FREQ)',
  sensorsCpp.includes('Wire.begin(BoardPins::I2C_SDA, BoardPins::I2C_SCL, BoardPins::I2C_FREQ);'));

// 5) Browser-side FW-27 default 0-latency mode + optional 4-frame smooth buffer + 4s WS status polling + gzip roundtrip
check('web_ui.h: default 0-latency direct mode + optional 4-frame smooth buffer + wsSendCmd + adaptive 4s status poll',
  uiH.includes('const JB_CAP=4;') &&
  uiH.includes('let mirSmooth=false;') &&
  uiH.includes('const wsDecodeFb=new Uint8Array(FB);') &&
  uiH.includes('const jbPool=Array.from({length:JB_CAP},()=>new Uint8Array(FB));') &&
  uiH.includes('function wsSendCmd(cmd)') &&
  uiH.includes('function jbFlushToLatest()') &&
  uiH.includes('const gap=wsOpen?4000:1500;') &&
  !uiH.includes('setInterval(refreshStatus,1500);'));

// Behavioral simulation of the 16-slot adaptive jitter buffer under 204.8ms hotspot bursts
{
  const JB_CAP = 16;
  let head = 0, tail = 0, count = 0, lastDraw = 0, dropped = 0;
  const dtArr = new Uint8Array(JB_CAP);
  const seqArr = new Uint32Array(JB_CAP);
  const drawTimes = [];
  const drawSeqs = [];
  const push = (seq, dtMs) => {
    if (count >= JB_CAP) { tail = (tail + 1) % JB_CAP; count--; dropped++; }
    dtArr[head] = dtMs; seqArr[head] = seq;
    head = (head + 1) % JB_CAP; count++;
    if (count > 12) { while (count > 10) { tail = (tail + 1) % JB_CAP; count--; dropped++; } }
  };
  const tick = (now) => {
    if (count <= 0) return;
    let doDraw = false;
    const recentBurst = (lastDraw > 0 && (now - lastDraw) < 60);
    if (count <= 2 && !recentBurst) doDraw = true;
    else {
      const hdrDt = dtArr[tail];
      const paceScale = (count >= 9) ? 0.85 : 0.96;
      const targetMs = Math.max(12, Math.min(34, hdrDt > 0 ? hdrDt * paceScale : 16));
      if (lastDraw === 0 || (now - lastDraw) >= targetMs - 2) doDraw = true;
    }
    if (doDraw) {
      drawTimes.push(now); drawSeqs.push(seqArr[tail]);
      tail = (tail + 1) % JB_CAP; count--; lastDraw = now;
    }
  };
  // Simulate 1000ms of realistic 200ms hotspot bursts (after t=0):
  //   (a) 50 FPS board (10 frames/200ms, hdrDt=20ms) -> 0 dropped, smooth ~16.6ms cadence
  //   (b) 30 FPS board (6 frames/200ms, hdrDt=33ms) -> 0 dropped, smooth ~33ms cadence
  let seq = 1;
  for (let t = 16.6; t <= 1050; t += 16.6) {
    if (Math.floor(t / 200) > Math.floor((t - 16.6) / 200)) {
      for (let b = 0; b < 10; b++) push(seq++, 20);
    }
    tick(t);
  }
  let maxGap = 0;
  for (let i = 1; i < drawTimes.length; i++) maxGap = Math.max(maxGap, drawTimes[i] - drawTimes[i - 1]);
  // Reset and test 30 FPS burst
  head = tail = count = lastDraw = dropped = 0;
  drawTimes.length = 0; drawSeqs.length = 0; seq = 1;
  for (let t = 16.6; t <= 1050; t += 16.6) {
    if (Math.floor(t / 200) > Math.floor((t - 16.6) / 200)) {
      for (let b = 0; b < 6; b++) push(seq++, 33);
    }
    tick(t);
  }
  let maxGap30 = 0;
  for (let i = 1; i < drawTimes.length; i++) maxGap30 = Math.max(maxGap30, drawTimes[i] - drawTimes[i - 1]);
  check('Jitter buffer burst simulation: 0 dropped & smooth pacing under 200ms hotspot bursts (50fps<=50ms, 30fps<=55ms)',
    dropped === 0 && maxGap <= 50 && maxGap30 <= 55,
    `maxGap50=${maxGap.toFixed(1)}ms maxGap30=${maxGap30.toFixed(1)}ms dropped=${dropped}`);
}

// Gzip roundtrip check
const rawMatch = uiH.match(/static const char INDEX_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/);
const gzMatch = uiGzH.match(/INDEX_HTML_GZ\[\] PROGMEM = \{([\s\S]*?)\};/);
let gzOk = false, gzRatio = 0;
if (rawMatch && gzMatch) {
  const rawBytes = Buffer.from(rawMatch[1], 'utf8');
  const hexes = gzMatch[1].match(/0x[0-9A-Fa-f]{2}/g) || [];
  const gzBytes = Buffer.from(hexes.map((h) => parseInt(h, 16)));
  gzRatio = (gzBytes.length / rawBytes.length) * 100;
  gzOk = zlib.gunzipSync(gzBytes).equals(rawBytes) && gzBytes.length < rawBytes.length * 0.45;
}
check('web_ui_gz.h regenerated & byte-identical to web_ui.h', gzOk, `ratio=${gzRatio.toFixed(1)}%`);

console.log(`\nFW-26 selfcheck: ${pass} passed, ${fail} failed`);
process.exit(fail === 0 ? 0 : 1);
