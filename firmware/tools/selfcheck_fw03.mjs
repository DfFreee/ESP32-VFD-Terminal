#!/usr/bin/env node
// FW-03 offline self-check (no hardware required)
//   1. HLK-LD2410D 131-byte engineering frame decode (manual p.21 example)
//   2. SW2 (GPIO0) debounce / single / double / long state machine
//   3. Buzzer MLT-7525 duty hard-cap <=50% + idle LOW invariants
//   4. LD2410D command frames / ACK match / radar source invariants
//   5. FW-02 review INT timeout auto-skip + sit reminder wiring checks
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const read = (rel) => fs.readFileSync(path.join(root, rel), 'utf8');
let pass = 0, fail = 0;
function check(name, cond, detail = '') {
  if (cond) { pass++; console.log('PASS  ' + name + (detail ? '  ' + detail : '')); }
  else { fail++; console.log('FAIL  ' + name + (detail ? '  ' + detail : '')); }
}
function hexToBytes(s) {
  return s.trim().split(/\s+/).map((h) => parseInt(h, 16));
}

// ============================================================================
// 1) LD2410D 131-byte payload decoder (mirror of RadarLd2410::decodeLd2410DPayload)
// ============================================================================
function decodeLd2410DPayload(payload) {
  if (!payload || payload.length !== 131) return null;
  if (payload[0] > 2) return null;
  const state = payload[0];
  const distCm = payload[1] | (payload[2] << 8);
  const gateDb = (off) => {
    const raw = (payload[off] | (payload[off + 1] << 8) | (payload[off + 2] << 16) | (payload[off + 3] << 24)) >>> 0;
    if (raw === 0) return 0;
    return Math.max(0, Math.min(95, 10 * Math.log10(raw)));
  };
  const moveDb = Array.from({ length: 16 }, (_, i) => gateDb(3 + i * 4));
  const statDb = Array.from({ length: 16 }, (_, i) => gateDb(67 + i * 4));
  return { state, distCm, moveDb, statDb };
}

// Manual p.21 example frame (header F4F3F2F1 len 0x0083 ... tail F8F7F6F5)
const SPEC_FRAME = hexToBytes(`
  F4 F3 F2 F1 83 00 01 66 00 F6 11 00 00 6C 0A 00 00 3D 02 00 00 A3 02 00 00
  20 03 00 00 50 06 00 00 57 03 00 00 48 01 00 00 F3 01 00 00 3B 01 00 00 07 01
  00 00 00 01 00 00 D2 00 00 00 23 01 00 00 F3 00 00 00 F4 00 00 00 B1 27 03 00
  F3 0B 01 00 70 3E 00 00 8E 12 00 00 C5 08 00 00 3F 10 00 00 25 03 00 00 7A 06
  00 00 7F 08 00 00 7E 07 00 00 FB 05 00 00 64 04 00 00 F3 04 00 00 2D 04 00 00
  F9 03 00 00 43 04 00 00 F8 F7 F6 F5`);
const frameOk =
  SPEC_FRAME.length === 141 &&
  SPEC_FRAME.slice(0, 4).join(',') === '244,243,242,241' &&
  (SPEC_FRAME[4] | (SPEC_FRAME[5] << 8)) === 131 &&
  SPEC_FRAME.slice(137).join(',') === '248,247,246,245';
check('manual p.21 frame framing (len=131, header/tail)', frameOk, `total=${SPEC_FRAME.length}B`);

const payload = SPEC_FRAME.slice(6, 6 + 131);
const d = decodeLd2410DPayload(payload);
check('LD2410D state=1 (moving)', d && d.state === 1, d ? `state=${d.state}` : 'decode fail');
check('LD2410D distance=102cm', d && d.distCm === 102, d ? `dist=${d.distCm}cm` : '');
check('LD2410D gate0 moving energy = 36.62 dB', d && Math.abs(d.moveDb[0] - 36.62) < 0.02,
  d ? `gate0=${d.moveDb[0].toFixed(2)} dB (raw=4598)` : '');
check('LD2410D 16 moving + 16 static gates decoded',
  d && d.moveDb.length === 16 && d.statDb.length === 16 &&
  d.moveDb.every((v) => Number.isFinite(v) && v >= 0 && v <= 95) &&
  d.statDb.every((v) => Number.isFinite(v) && v >= 0 && v <= 95));
// static gate0 raw = 0x000327B1 = 206769 -> 10*log10
check('LD2410D gate0 static energy matches raw 0x000327B1',
  d && Math.abs(d.statDb[0] - 10 * Math.log10(206769)) < 0.02, d ? d.statDb[0].toFixed(2) + ' dB' : '');
// invalid cases
const zeroPayload = new Uint8Array(131);
const d0 = decodeLd2410DPayload(zeroPayload);
check('LD2410D empty state=0 dist=0 gates=0', d0 && d0.state === 0 && d0.distCm === 0 && d0.moveDb.every((v) => v === 0));
check('LD2410D rejects len!=131 / state>2',
  decodeLd2410DPayload(new Uint8Array(130)) === null &&
  decodeLd2410DPayload((() => { const p = new Uint8Array(131); p[0] = 3; return p; })()) === null);

// ============================================================================
// 2) SW2 state machine (mirror of src/drivers/sw2_button.h)
// ============================================================================
const sw2h = read('src/drivers/sw2_button.h');
const num = (re) => { const m = sw2h.match(re); return m ? Number(m[1]) : NaN; };
const DEBOUNCE = num(/DEBOUNCE_MS\s*=\s*(\d+)/);
const DBL = num(/DOUBLE_WINDOW_MS\s*=\s*(\d+)/);
const LONG = num(/LONG_HOLD_MS\s*=\s*(\d+)/);
check('SW2 constants 25ms / 320ms / 1500ms', DEBOUNCE === 25 && DBL === 320 && LONG === 1500, `${DEBOUNCE}/${DBL}/${LONG}`);

class Sw2 {
  constructor() {
    this.prevRaw = false; this.stable = false; this.longFired = false;
    this.pending = false; this.second = false;
    this.changeMs = 0; this.downMs = 0; this.releaseMs = 0;
  }
  update(raw, now) {
    let ev = 'NONE';
    if (raw !== this.prevRaw) { this.prevRaw = raw; this.changeMs = now; }
    if ((now - this.changeMs) >= DEBOUNCE && raw !== this.stable) {
      this.stable = raw;
      if (this.stable) {
        this.second = this.pending && ((now - this.releaseMs) <= DBL);
        if (this.pending && !this.second) { this.pending = false; ev = 'SINGLE'; }
        this.downMs = now; this.longFired = false;
      } else {
        if (!this.longFired) {
          if (this.second) { this.second = false; this.pending = false; ev = 'DOUBLE'; }
          else if (ev === 'NONE') { this.pending = true; this.releaseMs = now; }
        }
        this.longFired = false;
      }
    }
    if (this.stable && !this.longFired && (now - this.downMs) >= LONG) {
      this.longFired = true; this.pending = false; this.second = false; ev = 'LONG';
    }
    if (ev === 'NONE' && this.pending && !this.stable && (now - this.releaseMs) > DBL) {
      this.pending = false; ev = 'SINGLE';
    }
    return ev;
  }
}
// feed a list of [t, raw] edges at 5ms ticks up to duration; return emitted events
function runSw2(schedule, durationMs, step = 5) {
  const b = new Sw2();
  const events = [];
  let idx = 0;
  for (let t = 0; t <= durationMs; t += step) {
    let raw = false;
    if (idx < schedule.length && t >= schedule[idx][0]) { raw = schedule[idx][1]; idx++; }
    // maintain last raw state
    for (let k = 0; k < idx; k++) if (schedule[k][1] !== undefined) raw = schedule[idx - 1] ? raw : raw;
    const ev = b.update(raw, t);
    if (ev !== 'NONE') events.push({ t, ev });
  }
  return events;
}
// Simpler explicit raw lookup function
function runSw2Fn(isRaw, durationMs, step = 5) {
  const b = new Sw2();
  const events = [];
  for (let t = 0; t <= durationMs; t += step) {
    const ev = b.update(isRaw(t), t);
    if (ev !== 'NONE') events.push({ t, ev });
  }
  return events;
}
const singleEv = runSw2Fn((t) => t >= 100 && t < 200, 1200);
check('SW2 single tap -> SINGLE', singleEv.length === 1 && singleEv[0].ev === 'SINGLE', JSON.stringify(singleEv));
const doubleEv = runSw2Fn((t) => (t >= 100 && t < 180) || (t >= 280 && t < 360), 1500);
check('SW2 double tap within 320ms -> DOUBLE only',
  doubleEv.length === 1 && doubleEv[0].ev === 'DOUBLE', JSON.stringify(doubleEv));
const longEv = runSw2Fn((t) => t >= 100 && t < 1800, 3000);
check('SW2 hold 1.5s -> LONG only', longEv.length === 1 && longEv[0].ev === 'LONG', JSON.stringify(longEv));
const bounceEv = runSw2Fn((t) => t >= 100 && t < 105, 900);
check('SW2 5ms glitch ignored', bounceEv.length === 0, JSON.stringify(bounceEv));
const secondLateEv = runSw2Fn((t) => (t >= 100 && t < 180) || (t >= 900 && t < 980), 1800);
check('SW2 two taps >320ms apart -> two SINGLE',
  secondLateEv.length === 2 && secondLateEv.every((e) => e.ev === 'SINGLE'), JSON.stringify(secondLateEv));
const holdAfterTapEv = runSw2Fn((t) => (t >= 100 && t < 180) || (t >= 300 && t < 2000), 3000);
check('SW2 tap then hold long -> LONG (no stray SINGLE)',
  holdAfterTapEv.length === 1 && holdAfterTapEv[0].ev === 'LONG', JSON.stringify(holdAfterTapEv));

// main.cpp SW2 action wiring checks
const mainCpp = read('src/main.cpp');
check('SW2 DND banner CN/EN strings',
  mainCpp.includes('已开启勿扰静音') && mainCpp.includes('已关闭勿扰静音') &&
  mainCpp.includes('DND MUTE ON') && mainCpp.includes('DND MUTE OFF'));
check('FW-20 SW2 notification center hook + theme-aware banner (讯息调度/通知中心 via appIdName)',
  mainCpp.includes('appIdName(AppId::INBOX') &&
  read('include/app_config.h').includes('通知中心') && read('include/app_config.h').includes('讯息调度') &&
  mainCpp.includes('openNotificationCenterHook') && mainCpp.includes('isNotificationCenterActive'));
check('SW2 long press uses setDisplayPower true/false + stops buzzer',
  /ev == Sw2Button::Event::LONG[\s\S]{0,400}gBuzzer\.stop\(\)[\s\S]{0,200}setDisplayPower\(false\)/.test(mainCpp) &&
  /ev == Sw2Button::Event::LONG[\s\S]{0,600}setDisplayPower\(true\)/.test(mainCpp));
check('SW2 alert priority stops buzzer + dismiss + mark read',
  /gPopInfo\.isAlert\(\) \|\| gBuzzer\.isAlerting\(\)[\s\S]{0,260}gBuzzer\.stop\(\)[\s\S]{0,120}gPopInfo\.dismiss/.test(mainCpp));
check('SW2 single toggles dnd_mute + saveSettings', /gCfg\.dnd_mute = !gCfg\.dnd_mute;[\s\S]{0,300}saveSettings\(\)/.test(mainCpp));
check('SW2 double opens notification center hook', /Event::DOUBLE[\s\S]{0,120}openNotificationCenterHook/.test(mainCpp));
check('SW2 short bounce/click uses gSw2.update + event queue',
  /gSw2\.update\(sw2Raw, now\)/.test(mainCpp) && /popSw2Event/.test(mainCpp));

// ============================================================================
// 3) Buzzer MLT-7525 duty cap + idle-low invariants
// ============================================================================
const buzCpp = read('src/drivers/buzzer.cpp');
const buzH = read('src/drivers/buzzer.h');
const volMatch = buzCpp.match(/VOLUME_DUTY_PERMILLE\[9\]\s*=\s*\{([^}]+)\}/);
const volPm = volMatch ? volMatch[1].split(',').map((x) => Number(x.trim())) : [];
check('Buzzer 0/1..8 acoustic permille table (FW-04 upgrade)',
  volPm.length === 9 && volPm.join(',') === '0,10,22,40,75,130,210,320,480', JSON.stringify(volPm));
const resBits = Number((buzH.match(/LEDC_RES_BITS\s*=\s*(\d+)/) || [])[1]);
const maxPm = Number((buzH.match(/DUTY_MAX_PERMILLE\s*=\s*(\d+)/) || [])[1]);
const dutyPm = (pm) => Math.floor((Math.min(pm, 500) * 1023) / 1000);
check('Buzzer 10-bit LEDC hard duty cap <=50% (<=511/1023)',
  resBits === 10 && maxPm === 500 && dutyPm(500) === 511 && dutyPm(480) === 491 && dutyPm(0) === 0,
  `res=${resBits} cap=${maxPm}pm 50%->${dutyPm(500)}/1023`);
check('Buzzer idle shutdown: ledcWrite(...,0) + detach + pinMode OUTPUT + digitalWrite LOW',
  /void Buzzer::hwOff\(\)[\s\S]{0,500}ledcWrite\(LEDC_CHANNEL, 0\);[\s\S]{0,120}ledcDetachPin\(BoardPins::BUZZER_PWM\);[\s\S]{0,220}pinMode\(BoardPins::BUZZER_PWM, OUTPUT\);[\s\S]{0,120}digitalWrite\(BoardPins::BUZZER_PWM, LOW\);/.test(buzCpp));
check('Buzzer begin() parks pin LOW', /void Buzzer::begin\(\)[\s\S]{0,900}hwOff\(\);/.test(buzCpp));
check('Buzzer sequencer is non-blocking (no delay in buzzer.cpp)', !/\bdelay\s*\(/.test(buzCpp));
check('Buzzer has all 5 melodies + click/arc/thunder effects',
  ['MEL_BOOT_CHORD', 'MEL_POMO_WIN', 'MEL_MESSAGE', 'MEL_AI_DONE', 'MEL_SIT_REMIND'].every((n) => buzCpp.includes(n)) &&
  /CLICK_FREQ_HZ\s*=\s*2700/.test(buzH) && /CLICK_DUR_MS\s*=\s*4/.test(buzH) &&
  /void Buzzer::playArcPulse/.test(buzCpp) && /void Buzzer::playThunderPulse/.test(buzCpp));
check('Buzzer click honors buzzer_click / DND / volume',
  /void Buzzer::playClick\(\)[\s\S]{0,120}!clickEnabled_ \|\| muted_ \|\| volume_ == 0/.test(buzCpp));
check('Main wires buzzer: click, boot chord, pomo win, sit reminder, arc, thunder, todo message',
  /gBuzzer\.playClick\(\)/.test(mainCpp) && /gBuzzer\.playBootChord\(\)/.test(mainCpp) &&
  /gBuzzer\.playPomodoroWin\(\)/.test(mainCpp) && /gBuzzer\.playSitReminder\(\)/.test(mainCpp) &&
  /gBuzzer\.playArcPulse\(intensity\)/.test(mainCpp) && /gBuzzer\.playThunderPulse\(\)/.test(mainCpp) &&
  /gBuzzer\.playMessage\(\)/.test(mainCpp));

// ============================================================================
// 4) LD2410D command frames / ACK rule / radar invariants
// ============================================================================
const radarCpp = read('src/drivers/radar_ld2410.cpp');
const radarH = read('src/drivers/radar_ld2410.h');
const pinsH = read('include/board_pins.h');
const appCfg = read('include/app_config.h');

// Build frames using the same layout as sendCmdFrame()
function buildCmd(cmd, valBytes = []) {
  const plen = 2 + valBytes.length;
  return [0xFD, 0xFC, 0xFB, 0xFA, plen & 0xFF, (plen >> 8) & 0xFF, cmd & 0xFF, (cmd >> 8) & 0xFF, ...valBytes, 0x04, 0x03, 0x02, 0x01];
}
const expectHex = (arr) => arr.map((b) => b.toString(16).padStart(2, '0').toUpperCase()).join(' ');
const enFrame = buildCmd(0x00FF, [0x01, 0x00]);
const engFrame = buildCmd(0x0012, [0x00, 0x00, 0x04, 0x00, 0x00, 0x00]);
const maxFrame = buildCmd(0x0007, [0x01, 0x00, 0x0F, 0x00, 0x00, 0x00]);
const saveFrame = buildCmd(0x00FD);
const exitFrame = buildCmd(0x00FE);
const thrFrame = buildCmd(0x0009, [0x1E, 0x00, 0x14, 0x00, 0x1E, 0x00]);
check('LD2410D 0x00FF enable config frame matches manual',
  expectHex(enFrame) === 'FD FC FB FA 04 00 FF 00 01 00 04 03 02 01', expectHex(enFrame));
check('LD2410D 0x0012 engineering mode frame matches manual',
  expectHex(engFrame) === 'FD FC FB FA 08 00 12 00 00 00 04 00 00 00 04 03 02 01', expectHex(engFrame));
check('LD2410D 0x0007 max distance 1.5m frame matches manual',
  expectHex(maxFrame) === 'FD FC FB FA 08 00 07 00 01 00 0F 00 00 00 04 03 02 01', expectHex(maxFrame));
check('LD2410D 0x00FD save / 0x00FE exit frames match manual',
  expectHex(saveFrame) === 'FD FC FB FA 02 00 FD 00 04 03 02 01' &&
  expectHex(exitFrame) === 'FD FC FB FA 02 00 FE 00 04 03 02 01');
check('LD2410D 0x0009 auto-threshold frame matches manual',
  expectHex(thrFrame) === 'FD FC FB FA 08 00 09 00 1E 00 14 00 1E 00 04 03 02 01', expectHex(thrFrame));

// ACK rule check: ACK cmd word = command | 0x0100; status u16 LE; progress pct u16 LE
function parseAckPayload(p) {
  const ackCode = p[0] | (p[1] << 8);
  const status = p[2] | (p[3] << 8);
  const pct = p.length >= 6 ? (p[4] | (p[5] << 8)) : null;
  return { ackCode, status, pct };
}
const ackEn = parseAckPayload(hexToBytes('FF 01 00 00 02 00 20 00'));
const ackProg = parseAckPayload(hexToBytes('0A 01 00 00 3C 00'));
check('LD2410D ACK cmd|0x0100 rule + status=0',
  ackEn.ackCode === (0x00FF | 0x0100) && ackEn.status === 0 && ackProg.ackCode === (0x000A | 0x0100) && ackProg.status === 0);
check('LD2410D auto-threshold progress 0x3C -> 60%', ackProg.pct === 60);

check('Radar probes 115200 first (IO4 RX / IO5 TX full duplex)',
  /\{ BoardPins::LD2410_RX, 115200UL \}, \/\/ 0:/.test(radarCpp) &&
  /serial_\.begin\(p\.baud, SERIAL_8N1, p\.rxPin, txPin\)/.test(radarCpp) &&
  /const int txPin = \(p\.rxPin == BoardPins::LD2410_RX\) \? BoardPins::LD2410_TX : BoardPins::LD2410_RX;/.test(radarCpp));
check('Radar rxBuf_[160] + poll budget 256', /uint8_t rxBuf_\[160\]/.test(radarH) && /int budget = 256;/.test(radarCpp));
check('board_pins LD2410_BAUD = 115200', /LD2410_BAUD\s*=\s*115200/.test(pinsH));
check('LD2410D decode len==131 + 16 gates + snapshot dB fields',
  /if \(len == 131\)/.test(radarCpp) && /for \(int i = 0; i < 16; \+\+i\)/.test(radarCpp) &&
  /radarMoveGateDb\[16\]/.test(appCfg) && /radarStatGateDb\[16\]/.test(appCfg) &&
  /uint32_t sitDurationSec/.test(appCfg));
check('Radar APIs present: setEngineeringMode / setMaxDistanceDm / runAutoGain / startAutoThreshold / queryAutoThresholdProgress / saveParams',
  ['setEngineeringMode', 'setMaxDistanceDm', 'runAutoGain', 'startAutoThreshold', 'queryAutoThresholdProgress', 'saveParams', 'applyConfigFromSettings']
    .every((fn) => new RegExp('RadarLd2410::' + fn + '\\(').test(radarCpp) && radarH.includes(fn)));
check('Radar config sequence enable(0x00FF) -> cmd -> [0x00FD] -> exit(0x00FE)',
  /enqueueCmd\(0x00FF, enableVal, 2\)/.test(radarCpp) &&
  /if \(save && !enqueueCmd\(0x00FD, nullptr, 0\)\) return false;/.test(radarCpp) &&
  /if \(!enqueueCmd\(0x00FE, nullptr, 0\)\) return false;/.test(radarCpp));
check('Radar ACK match cmd|0x0100 + timeout 400ms/retry + abort',
  /\| 0x0100\)/.test(radarCpp) && /> 400UL/.test(radarCpp) && /finishCommandQueue\(nowMs, false\)/.test(radarCpp));
check('Radar auto-enter engineering on 115200 non-D lock',
  /p\.baud == 115200UL &&[\s\S]{0,120}proto_ != PROTO_LD2410D[\s\S]{0,300}enqueueEnableExit\(0x0012, engVal, 6, false\)/.test(radarCpp));
check('Radar setMaxDistanceDm 0x0007 param 0x0001 + 0x0004 support',
  /enqueueEnableExit\(0x0007, val, n, save\)/.test(radarCpp) &&
  /val\[n\+\+\] = 0x01; val\[n\+\+\] = 0x00;/.test(radarCpp) &&
  /val\[n\+\+\] = 0x04; val\[n\+\+\] = 0x00;/.test(radarCpp));
check('Main syncs cfg.radarMaxDistCm to LD2410D via 0x0007',
  /gRadar\.applyConfigFromSettings\(gCfg\)/.test(mainCpp));
check('Sit reminder: sitDurationSec, 120s absence reset, SW2 dismiss',
  /gSnap\.absenceSec >= 120UL/.test(mainCpp) && /gSitDurationSec = 0;/.test(mainCpp) &&
  /gSitReminded = true/.test(mainCpp) && /playSitReminder\(\)/.test(mainCpp) &&
  /sitDurationSec/.test(appCfg) && /sitSec/.test(read('src/net/web_portal.cpp')));

// ============================================================================
// 5) FW-02 review: INT consecutive timeout auto-skip
// ============================================================================
const vfdCpp = read('src/drivers/vfd_gp1247.cpp');
const vfdH = read('src/drivers/vfd_gp1247.h');
check('VFD INT: 5 consecutive timeouts auto-skip + new edge restores sync (FW-25 noise-gated)',
  /intConsecTimeouts_\s*=\s*0;/.test(vfdH) &&
  /if \(!intNoise_ && edgesAfterPayload != intLastEdgeSeen_\) \{[\s\S]{0,160}intConsecTimeouts_ = 0;/.test(vfdCpp) &&
  /if \(!intNoise_ && intConsecTimeouts_ < 5\)/.test(vfdCpp) &&
  /if \(intConsecTimeouts_ < 255\) intConsecTimeouts_\+\+;/.test(vfdCpp));

console.log(`\n==== FW-03 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
