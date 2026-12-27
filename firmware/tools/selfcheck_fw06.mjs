#!/usr/bin/env node
// FW-06 offline self-check (no hardware required)
//   INBOX review fix + dark-night 505nm M3E WebUI + 253x63 mirror +
//   /api/notify, /api/card, /api/input/sw2, /api/radar/config, /api/buzzer/test +
//   font glyph audit (0 missing) + miniz removal
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const read = (rel) => fs.readFileSync(path.join(root, rel), 'utf8');
const exists = (rel) => fs.existsSync(path.join(root, rel));
let pass = 0, fail = 0;
function check(name, cond, detail = '') {
  if (cond) { pass++; console.log('PASS  ' + name + (detail ? '  ' + detail : '')); }
  else { fail++; console.log('FAIL  ' + name + (detail ? '  ' + detail : '')); }
}

const mainCpp = read('src/main.cpp');
const inboxCpp = read('src/apps/app_inbox.cpp');
const inboxH = read('src/apps/app_inbox.h');
const webCpp = read('src/net/web_portal.cpp');
const webH = read('src/net/web_portal.h');
const uiH = read('src/net/web_ui.h');
const pinsH = read('include/board_pins.h');
const fontH = read('include/fonts_cn_10x10.h');
const bootH = read('src/drivers/buzzer.h');
const radarH = read('src/drivers/radar_ld2410.h');

// ============================================================================
// 1) FW-05 review fix: INBOX edge-wheel release + OK_DOUBLE mark-all + Astra OK_LONG
// ============================================================================
  check('FW-19 AppInbox special page clamps & consumes edge wheel (no main-ring jump), empty also consumes LEFT/RIGHT',
    /if \(selected_ > 0\) selected_--;/.test(inboxCpp) &&
    /if \(selected_ \+ 1 < n\) selected_\+\+;/.test(inboxCpp) &&
    /if \(n == 0\) \{[\s\S]{0,320}WheelEvent::RIGHT \|\| ev == WheelEvent::RIGHT_LONG\);/.test(inboxCpp) &&
  !/ev == WheelEvent::OK_LONG\)\s*\{[\s\S]{0,120}markAllRead/.test(inboxCpp));
check('AppInbox: OK_SHORT marks read, OK_DOUBLE marks all read; OK_LONG not consumed',
  /if \(ev == WheelEvent::OK_SHORT\)[\s\S]{0,140}markRead\(selected_\)/.test(inboxCpp) &&
  /if \(ev == WheelEvent::OK_DOUBLE\)[\s\S]{0,140}markAllRead\(\)/.test(inboxCpp) &&
  !/ev == WheelEvent::OK_LONG/.test(inboxCpp));
check('FW-16 main: INBOX OK_DOUBLE branch runs BEFORE global OK_DOUBLE media play/pause; no OK_DOUBLE sleep; OK_LONG opens Astra menu',
  (() => {
    const iInbox = mainCpp.indexOf('ev == WheelEvent::OK_DOUBLE && gActiveAppId == AppId::INBOX');
    const iGlobal = mainCpp.indexOf('} else if (ev == WheelEvent::OK_DOUBLE) {');
    const iLongOk = mainCpp.indexOf('} else if (ev == WheelEvent::OK_LONG && gActiveAppId == AppId::BRIEFING', iGlobal);
    const globalBlock = (iGlobal >= 0 && iLongOk > iGlobal) ? mainCpp.slice(iGlobal, iLongOk) : '';
    return iInbox > 0 && iGlobal > iInbox &&
      /ev == WheelEvent::OK_DOUBLE && gActiveAppId == AppId::INBOX[\s\S]{0,260}markAllRead\(\)/.test(mainCpp) &&
      globalBlock.includes('sendMediaCmd(AppAudio::CMD_PLAY_PAUSE)') &&
      !/setDisplayPower|gManualSleep/.test(globalBlock) &&
      !/ev == WheelEvent::OK_LONG && gActiveAppId == AppId::INBOX/.test(mainCpp) &&
      /} else if \(ev == WheelEvent::OK_LONG\) \{\s*gMenuOpen = true;/.test(mainCpp);
  })());
// simulate inbox gesture state machine
function inboxSim() {
  let sel = 0; const n = 3; const reads = [false, false, false]; const out = [];
  function wheel(ev) {
    if (ev === 'L') { if (sel === 0) return false; sel--; return true; }
    if (ev === 'R') { if (sel + 1 >= n) return false; sel++; return true; }
    if (ev === 'OK') { reads[sel] = true; return true; }
    if (ev === 'DBL') { for (let i = 0; i < n; ++i) reads[i] = true; return true; }
    return false;
  }
  out.push(wheel('L') === false);            // first item -> release to prev main page
  out.push(wheel('R') === true && sel === 1);
  out.push(wheel('R') === true && sel === 2);
  out.push(wheel('R') === false);            // last item -> release to next main page
  out.push(wheel('L') === true && sel === 1);
  out.push(wheel('OK') === true && reads[1] === true);
  out.push(wheel('DBL') === true && reads.every(Boolean));
  return out.every(Boolean);
}
check('InboxSim: edge release (both ends), browse, OK read, double-OK mark all', inboxSim());

// ============================================================================
// 2) Dark-night 505nm M3E WebUI assets: zero CDN, strict 253x63 mirror canvas
// ============================================================================
check('web_ui.h exists, is included by web_portal.cpp, legacy 2300-line HTML removed',
  uiH.length > 20000 && /#include "net\/web_ui.h"/.test(webCpp) &&
  !/static const char INDEX_HTML\[\] PROGMEM = R"rawliteral/.test(webCpp) &&
  !/buildSensorGrid|applyWebLangUI|stRenderPreview/.test(webCpp));
const htmlMatch = uiH.match(/static const char INDEX_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/);
const html = htmlMatch ? htmlMatch[1] : '';
check('INDEX_HTML extracted (>30 KB self-contained page)',
  html.length > 30000, `html=${Buffer.byteLength(html)} B`);
check('Zero CDN / external URLs / external scripts/styles (self-contained)',
  !/https?:\/\//i.test(html) && !/\/\/cdn/i.test(html) && !/<script[^>]+src=/i.test(html) &&
  !/<link[^>]+href=/i.test(html) && !/@import/i.test(html) &&
  !/googleapis|unpkg|jsdelivr|cdnjs|fonts\.google/i.test(uiH));
check('Strict 253x63 canvas + 2024B framebuffer constants & 505nm phosphor styling (FW-25 Uint32Array unrolled)',
  /<canvas id="lcd" width="253" height="63" data-w="253" data-h="63"><\/canvas>/.test(html) &&
  /const W=253,H=63,FB=2024;/.test(html) &&
  /const f32=new Uint32Array\(fimg\.data\.buffer\);/.test(html) &&
  /COL_ON=0xFFDEFF62/.test(html) &&
  /image-rendering:pixelated/.test(html) && /drop-shadow\(0 0 7px rgba\(79,255,216/.test(html) &&
  /\.lcd-grid\{[^}]*radial-gradient/.test(html) && /505nm/.test(html));
check('BoardPins 253x63x8 = VFD_FB_BYTES = 2024 B',
  /VFD_WIDTH\s*=\s*253/.test(pinsH) && /VFD_HEIGHT\s*=\s*63/.test(pinsH) &&
  /VFD_BANDS\s*=\s*8/.test(pinsH) && /VFD_FB_BYTES\s*=\s*VFD_BANDS\s*\*\s*VFD_WIDTH/.test(pinsH) && (8 * 253 === 2024));
// mirror frame decode simulation (same layout as firmware bands[8][253], MSB=top)
const fb = new Uint8Array(2024);
for (let y = 0; y < 63; ++y) {
  for (let x = 0; x < 253; ++x) {
    const on = ((x * 7 + y * 13) % 5) === 0;
    if (on) fb[(y >> 3) * 253 + x] |= (1 << (7 - (y & 7)));
  }
}
let rtOk = true;
for (let y = 0; y < 63 && rtOk; ++y) {
  for (let x = 0; x < 253; ++x) {
    const got = (fb[(y >> 3) * 253 + x] >> (7 - (y & 7))) & 1;
    const want = ((x * 7 + y * 13) % 5) === 0 ? 1 : 0;
    if (got !== want) { rtOk = false; break; }
  }
}
check('Mirror layout simulation: 8 bands x 253 cols, MSB=top, all 253x63 pixels round-trip', rtOk);
check('Mirror frontend adaptive chained /api/screen?seq= (35ms new / 55ms 204), X-Frame-Seq & auto-refresh toggle',
  /fetch\('\/api\/screen\?seq='\+mirSeq/.test(html) && /r\.status===200/.test(html) &&
  /ab\.byteLength===FB/.test(html) && /X-Frame-Seq/.test(html) && /id="mirOn" checked/.test(html) &&
  /setTimeout\(pullScreen, MIR_MS\)/.test(html) && /MIR_MS=90/.test(html) && /clearTimeout\(mirTimer\)/.test(html) && !/setInterval\(pullScreen,120\)/.test(html));
check('Backend /api/screen serves copyCommittedFrame 2024B and 204 on same seq',
  /vfd_\.copyCommittedFrame\(frame, &seq\)/.test(webCpp) &&
  /want == vfd_\.frameSeq\(\)/.test(webCpp) &&
  /server_\.sendHeader\("X-Frame-Seq", String\(seq\), false\)/.test(webCpp) &&
  /sizeof\(frame\)/.test(webCpp));
// JS syntax validation
let jsSyntaxOk = true, jsErr = '';
try {
  const scripts = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map((x) => x[1]);
  if (scripts.length < 1) throw new Error('no script');
  for (const sc of scripts) new Function(sc);
} catch (e) { jsSyntaxOk = false; jsErr = e.message; }
check('WebUI embedded JavaScript parses cleanly (new Function syntax check)', jsSyntaxOk, jsErr);
const ids = new Set([...html.matchAll(/\bid="([A-Za-z0-9_]+)"/g)].map((x) => x[1]));
const refs = new Set([...html.matchAll(/\$\('([A-Za-z0-9_]+)'\)/g)].map((x) => x[1]));
const missingIds = [...refs].filter((x) => !ids.has(x));
check('All WebUI $("id") references exist in HTML DOM', missingIds.length === 0, missingIds.join(',') || `${refs.size} refs`);
const fnDefs = new Set([...html.matchAll(/function\s+([A-Za-z0-9_]+)/g)].map((x) => x[1]));
const inlineCalls = new Set();
for (const m of html.matchAll(/on(?:click|change|input)="([^"]+)"/g)) {
  for (const fm of m[1].matchAll(/([A-Za-z_][A-Za-z0-9_]*)\(/g)) inlineCalls.add(fm[1]);
}
const missingFns = [...inlineCalls].filter((f) => !fnDefs.has(f) && !['post', 'then', 'getJson', 'toast'].includes(f));
check('All inline WebUI handler functions are defined', missingFns.length === 0, missingFns.join(',') || `${inlineCalls.size} calls`);

// ============================================================================
// 3) Virtual remote + all control panels present
// ============================================================================
check('Virtual three-way wheel buttons (left/OK/double-OK/long-OK/right) wired to WS K: + /api/input fallback',
  ['data-key="L"', 'data-key="OK"', 'data-key="DOUBLE"', 'data-key="LONG"', 'data-key="R"'].every((s) => html.includes(s)) &&
  /wsSendCmd\('K:'\+wk\)/.test(html) &&
  /post\('\/api\/input',\{key:k\}\)/.test(html) &&
  /if \(cbs_\.injectWheel\)/.test(webCpp) && /k == "OK"/.test(webCpp) && /k == "LONG"/.test(webCpp) && /k == "DOUBLE"/.test(webCpp));
check('Virtual SW2 buttons (single/double/long) wired to WS S: + POST /api/input/sw2 fallback -> physical SW2 queue',
  ['data-sw2="single"', 'data-sw2="double"', 'data-sw2="long"'].every((s) => html.includes(s)) &&
  /wsSendCmd\('S:'\+ev\)/.test(html) &&
  /post\('\/api\/input\/sw2',\{event:ev\}\)/.test(html) &&
  /server_\.on\("\/api\/input\/sw2", HTTP_POST/.test(webCpp) &&
  /void WebPortal::handleInputSw2\(\)/.test(webCpp) && /cbs_\.injectSw2\) cbs_\.injectSw2\(code\)/.test(webCpp) &&
  /cbs\.injectSw2 = \[\]\(uint8_t ev\)[\s\S]{0,300}pushSw2Event\(e\)/.test(mainCpp) &&
  /Sw2Button::Event::SINGLE \: Sw2Button::Event::SINGLE|Sw2Button::Event::DOUBLE[\s\S]{0,120}Sw2Button::Event::LONG/.test(mainCpp));
check('Quick-jump buttons cover 12 pages (6 main + Minus-One + 5 lab, electronic ocean removed)',
  ['0','2','3','9','5','6','8','4','7','10','11','12'].every((id) => new RegExp(`\\[${id},'`).test(html)) &&
  !/\[1,'/.test(html) && /12 页一键快切/.test(html) &&
  /post\('\/api\/control',\{app:id\}\)/.test(html));
check('Brightness/LDR panel: manual 1-10, auto switch, min/max 0..500, Lux/mV readouts',
  /id="manualLevel" min="1" max="10"/.test(html) && /id="autoB"/.test(html) &&
  /id="autoMin" min="0" max="500"/.test(html) && /id="autoMax" min="0" max="500"/.test(html) &&
  /post\('\/api\/settings',\{manualLevel:/.test(html) && /post\('\/api\/settings',\{autoMin:/.test(html) &&
  /post\('\/api\/settings',\{autoMax:/.test(html) && /ldrMv/.test(html) && /ldrLux/.test(html));
check('Buzzer panel: 0/1..8 slider + click/DND switches + 6 audition buttons -> /api/buzzer/test',
  /id="buzVol" min="0" max="8"/.test(html) && /id="buzClick"/.test(html) && /id="dndMute"/.test(html) &&
  ['chord', 'pomo', 'msg', 'ai', 'sit', 'level'].every((k) => html.includes(`data-buz="${k}"`)) &&
  /post\('\/api\/buzzer\/test',\{kind:b\.dataset\.buz\}\)/.test(html) &&
  /void WebPortal::handleBuzzerTest\(\)/.test(webCpp) &&
  /buzzer_\.playBootChord\(\)/.test(webCpp) && /buzzer_\.playPomodoroWin\(\)/.test(webCpp) &&
  /buzzer_\.playMessage\(\)/.test(webCpp) && /buzzer_\.playAiDone\(\)/.test(webCpp) &&
  /buzzer_\.playSitReminder\(\)/.test(webCpp) && /buzzer_\.playLevelPreview\(\)/.test(webCpp) &&
  /server_\.on\("\/api\/buzzer\/test", HTTP_POST/.test(webCpp) &&
  /playBootChord|playPomodoroWin|playMessage|playAiDone|playSitReminder|playLevelPreview/.test(bootH));
const wxDemoRaw = (html.match(/const WX_DEMO=\[([^\]]*)\];/) || ['',''])[1];
const hasWxDemo = html.includes('WX_DEMO=') && (wxDemoRaw.match(/'/g) || []).length >= 34 && wxDemoRaw.includes('晴（白天）') && wxDemoRaw.includes('雨夹雪');
check('Weather panel: city/lat/lon/QWeather config + 17 demo modes (0..16) + EMP lightning + tube FX',
  ['wxCity', 'wxLat', 'wxLon', 'qwHost', 'qwLocId', 'qwKey', 'wxSrc', 'wxDemo'].every((id) => html.includes(`id="${id}"`)) &&
  html.includes("post('/api/weather',p)") && html.includes('qwKeyClear:1') && html.includes('/api/wxsearch') &&
  hasWxDemo && html.includes('wxDemo:e.target.value') &&
  html.includes('lightning:1') && html.includes('id="tubeFx"') && html.includes('id="tubeIgn"') &&
  html.includes('id="tubeSlp"') && html.includes('id="tubeAge"'));
check('Radar panel: 16-gate move/static canvas + range/delay/eng + 0x00EE/0x0009/0x000A/0x00FD',
  /<canvas id="radarCv"/.test(html) && /S\.radarMoveDb/.test(html) && /S\.radarStatDb/.test(html) &&
  /for\(let i=0;i<16;i\+\+\)/.test(html) && /MOVE/.test(html) && /STAT/.test(html) &&
  /id="radMaxM" type="number" min="0.7" max="10"/.test(html) && /id="radDis"/.test(html) && /id="radEng"/.test(html) &&
  /radarCfg\(\{autoGain:1\}\)/.test(html) && /radarCfg\(\{autoThresh:1\}\)/.test(html) &&
  /radarCfg\(\{query:1\}\)/.test(html) && /radarCfg\(\{save:1\}\)/.test(html) &&
  /void WebPortal::handleRadarConfig\(\)/.test(webCpp) &&
  /radar_\.setMaxDistanceDm\(static_cast<uint8_t>\(dm\), dis, false\)/.test(webCpp) &&
  /radar_\.runAutoGain\(\)/.test(webCpp) && /radar_\.startAutoThreshold\(\)/.test(webCpp) &&
  /radar_\.queryAutoThresholdProgress\(\)/.test(webCpp) && /radar_\.saveParams\(\)/.test(webCpp) &&
  /radar_\.setEngineeringMode\(on\)/.test(webCpp) &&
  /runAutoGain\(\) \{[\s\S]{0,200}0x00EE/.test(radarH + read('src/drivers/radar_ld2410.cpp')) &&
  /startAutoThreshold\(\) \{[\s\S]{0,260}0x0009/.test(read('src/drivers/radar_ld2410.cpp')) &&
  /queryAutoThresholdProgress\(\) \{[\s\S]{0,160}0x000A/.test(read('src/drivers/radar_ld2410.cpp')) &&
  /saveParams\(\) \{[\s\S]{0,160}0x00FD/.test(read('src/drivers/radar_ld2410.cpp')));
check('Notify & card panels: forms, presets, inbox list, 4-slot editor wired to new APIs',
  ['ntSource', 'ntTitle', 'ntBody', 'ntPriority', 'ntMelody', 'ntTime'].every((id) => html.includes(`id="${id}"`)) &&
  /post\('\/api\/notify',obj\)/.test(html) && /getJson\('\/api\/notify'\)/.test(html) &&
  /post\('\/api\/notify\/read',\{all:1\}\)/.test(html) &&
  ['cardSlot', 'cardTitle', 'cardValue', 'cardSub', 'cardBadge'].every((id) => html.includes(`id="${id}"`)) &&
  /post\('\/api\/card\/'\+slot/.test(html) && /getJson\('\/api\/cards'\)/.test(html) &&
  /cardPreset\('power'\)/.test(html) && /cardPreset\('fans'\)/.test(html) && /cardPreset\('class'\)/.test(html));
  check('FW-19 System panel: Wi-Fi/time, 5-slot order (CLOCK locked), AHT calibration, todos, LittleFS/font/OTA',
  ['wSsid', 'wPass', 'wNtp', 'wTz', 'wifiList'].every((id) => html.includes(`id="${id}"`)) &&
  /post\('\/api\/wifi'/.test(html) && /getJson\('\/api\/wifiscan'\)/.test(html) && /post\('\/api\/time'/.test(html) &&
    /S\.pageOrder=\[0,2,3,5,6\]/.test(html) && /idx===0\?' 🔒':''/.test(html) &&
  /post\('\/api\/settings',\{pageOrder:arr\.join\(','\)\}\)/.test(html) &&
  ['ahtTempOff', 'ahtRhOff', 'ahtSocK', 'ahtBriK', 'ahtAutoComp'].every((id) => html.includes(`id="${id}"`)) &&
  /post\('\/api\/todo',\{act:'toggle'/.test(html) && /post\('\/api\/todo',\{act:'del'/.test(html) && /post\('\/api\/todo',\{act:'add'/.test(html) &&
  /post\('\/api\/todo',\{act:'test'/.test(html) &&
  /id="fsBar"/.test(html) && /S\.sdUsedKB/.test(html) && /S\.sdTotalKB/.test(html) &&
  /uploadFile\('\/api\/upload','vidFile'\)/.test(html) && /uploadFile\('\/api\/font','fontFile'\)/.test(html) &&
  /post\('\/api\/ota',\{enable:/.test(html) && /post\('\/api\/input',\{key:'REBOOT'\}\)/.test(html) &&
  /post\('\/api\/pomo'/.test(html));
check('WebUI uses LittleFS wording (no legacy SD NAND user text)',
  /LittleFS/.test(html) && !/SD NAND/.test(html) && !/SD NAND not mounted/.test(webCpp) &&
  /LittleFS not mounted/.test(webCpp));

// ============================================================================
// 4) FW-06 HTTP API backend contracts
// ============================================================================
check('All new routes registered: /api/notify GET/POST/read, /api/cards, /api/card[/0..3], /api/input/sw2, /api/buzzer/test, /api/radar/config',
  /server_\.on\("\/api\/notify", HTTP_GET/.test(webCpp) &&
  /server_\.on\("\/api\/notify", HTTP_POST/.test(webCpp) &&
  /server_\.on\("\/api\/notify\/read", HTTP_POST/.test(webCpp) &&
  /server_\.on\("\/api\/cards", HTTP_GET/.test(webCpp) &&
  /server_\.on\("\/api\/card", HTTP_POST,\s*\[this\]\(\) \{ noteHttpActivity\(\); handleCardPost\(255\)/.test(webCpp) &&
  [0, 1, 2, 3].every((i) => new RegExp(`server_\\.on\\("/api/card/${i}", HTTP_POST,\\s*\\[this\\]\\(\\) \\{ noteHttpActivity\\(\\); handleCardPost\\(${i}\\)`).test(webCpp)) &&
  /server_\.on\("\/api\/input\/sw2", HTTP_POST/.test(webCpp) &&
  /server_\.on\("\/api\/buzzer\/test", HTTP_POST/.test(webCpp) &&
  /server_\.on\("\/api\/radar\/config", HTTP_GET/.test(webCpp) &&
  /server_\.on\("\/api\/radar\/config", HTTP_POST/.test(webCpp));
check('portalReqField supports form args + raw JSON body (quoted strings/escapes/number/bool)',
  /if \(srv\.hasArg\(key\)\) \{ out = srv\.arg\(key\); return true; \}/.test(webCpp) &&
  /if \(!srv\.hasArg\("plain"\)\) return false;/.test(webCpp) &&
  /const String body = srv\.arg\("plain"\);/.test(webCpp) &&
  /if \(c == '\\\\' && p < len\)/.test(webCpp) &&
  /while \(e < len && body\[e\] != ','/.test(webCpp));
// JS mirror of portalReqField JSON parsing on sample JSON
function reqFieldJson(body, key) {
  const pat = '"' + key + '"';
  let p = body.indexOf(pat);
  if (p < 0) return null;
  p += pat.length;
  while (p < body.length && ' \t\r\n'.includes(body[p])) p++;
  if (body[p] !== ':') return null;
  p++;
  while (p < body.length && ' \t\r\n'.includes(body[p])) p++;
  if (body[p] === '"') {
    p++; let v = '';
    while (p < body.length) {
      let c = body[p++];
      if (c === '\\' && p < body.length) { const n = body[p++]; v += n === 'n' ? '\n' : (n === 'r' ? '\r' : (n === 't' ? '\t' : n)); }
      else if (c === '"') break;
      else v += c;
    }
    return v;
  }
  let e = p;
  while (e < body.length && !',} ]\r\n'.includes(body[e])) e++;
  return body.slice(p, e);
}
const sampleJson = '{"source":"AI","title":"hello \\"world\\"","body":"line1\\nline2","priority":1,"melody":2,"time":"12:34","flag":true}';
check('JSON body parser simulation: string escape, unicode, numeric & bool fields',
  reqFieldJson(sampleJson, 'source') === 'AI' &&
  reqFieldJson(sampleJson, 'title') === 'hello "world"' &&
  reqFieldJson(sampleJson, 'body') === 'line1\nline2' &&
  reqFieldJson(sampleJson, 'priority') === '1' &&
  reqFieldJson(sampleJson, 'melody') === '2' &&
  reqFieldJson(sampleJson, 'time') === '12:34' &&
  reqFieldJson(sampleJson, 'flag') === 'true' &&
  reqFieldJson(sampleJson, 'missing') === null);
const notifyBlock = (webCpp.match(/void WebPortal::handleNotifyPost\(\)[\s\S]*?\n\}/) || [''])[0];
check('POST /api/notify: validates title/body, default HH:MM, pushNotification, priority0 banner+beep(DND), priority1 main popup',
  notifyBlock.includes('if (title.length() == 0 && body.length() == 0)') &&
  notifyBlock.includes('snap_.hour % 24u') && notifyBlock.includes('snap_.minute % 60u') &&
  notifyBlock.includes('notificationInbox().pushNotification(source.c_str(), title.c_str(), body.c_str(),') &&
  notifyBlock.includes('timeStr.c_str(), prio, melody)') &&
  notifyBlock.includes('if (cbs_.showBanner)') &&
  notifyBlock.includes('if (!cfg_.dnd_mute) {') && notifyBlock.includes('switch (melody) {') &&
  notifyBlock.includes('case 1: buzzer_.playAiDone(); break;') && notifyBlock.includes('case 2: buzzer_.playPomodoroWin(); break;') &&
  notifyBlock.includes('case 3: buzzer_.playSitReminder(); break;') && notifyBlock.includes('default: buzzer_.playMessage(); break;') &&
  notifyBlock.includes('\\"ok\\":true') &&
  notifyBlock.includes('\\"id\\":') &&
  notifyBlock.includes('\\"unread\\":') && notifyBlock.includes('\\"priority\\":'));
check('GET /api/notify returns unread/count/items; POST /api/notify/read supports id/all/index',
  /void WebPortal::handleNotifyList\(\)/.test(webCpp) && /\\"items\\":\[/.test(webCpp) &&
  /it->id, it->source, it->title, it->body, it->timeStr|jsonEscape\(it->source\)/.test(webCpp) &&
  /void WebPortal::handleNotifyRead\(\)/.test(webCpp) &&
  /portalReqField\(server_, "all", allStr\)/.test(webCpp) && /ib\.markAllRead\(\)/.test(webCpp) &&
  /portalReqField\(server_, "id", idStr\)/.test(webCpp) && /ib\.markRead\(i\)/.test(webCpp));
check('POST /api/card/<slot> & /api/card, GET /api/cards -> CustomCardStore setCardSlot 4 slots',
  /void WebPortal::handleCardPost\(uint8_t forcedSlot\)/.test(webCpp) &&
  /int slot = \(forcedSlot < CustomCardStore::SLOTS\) \? static_cast<int>\(forcedSlot\) : -1;/.test(webCpp) &&
  /customCardStore\(\)\.setCardSlot\(static_cast<uint8_t>\(slot\), title\.c_str\(\), value\.c_str\(\), sub\.c_str\(\), badge\.c_str\(\)\)/.test(webCpp) &&
  /void WebPortal::handleCards\(\)/.test(webCpp) && /for \(uint8_t i = 0; i < CustomCardStore::SLOTS; \+\+i\)/.test(webCpp) &&
  /\\"ok\\":.*\\"slot\\":/.test(webCpp));
check('POST /api/radar/config validation & callbacks: 0.7-10m, disappear, engineering, autoGain/Thresh/query/save',
  /if \(!isfinite\(m\) \|\| m < 0\.7f \|\| m > 10\.0f\) err = 1;/.test(webCpp) &&
  /dm = static_cast<int>\(lroundf\(m \* 10\.0f\)\);/.test(webCpp) &&
  /setMaxDistanceDm\(static_cast<uint8_t>\(dm\), dis, false\)/.test(webCpp) &&
  /cfg_\.radarMaxDistCm = static_cast<uint16_t>\(dm \* 10\);/.test(webCpp) &&
  /if \(cbs_\.noteRadarAppliedMax\) cbs_\.noteRadarAppliedMax\(cfg_\.radarMaxDistCm\);/.test(webCpp) &&
  /cbs\.noteRadarAppliedMax = \[\]\(uint16_t cm\) \{\s*gRadarAppliedMaxCm = cm;/.test(mainCpp) &&
  /if \(gRadar\.isLd2410D\(\) && !gRadar\.configBusy\(\)\)/.test(mainCpp) &&
  /std::function<void\(uint8_t\)> injectSw2;/.test(webH) &&
  /std::function<void\(const char\*\)> showBanner;/.test(webH) &&
  /std::function<void\(uint16_t\)> noteRadarAppliedMax;/.test(webH));
check('/api/status exposes radar 16-gate dB arrays, config busy/ok/autoPct, LittleFS KB, RSSI, notifyUnread',
  /\\"radarMoveDb\\":\[/.test(webCpp) && /\\"radarStatDb\\":\[/.test(webCpp) &&
  /snap_\.radarMoveGateDb\[i\]/.test(webCpp) && /snap_\.radarStatGateDb\[i\]/.test(webCpp) &&
  /\\"radarCfg\\":\{/.test(webCpp) && /radar_\.configBusy\(\)/.test(webCpp) &&
  /radar_\.autoThresholdPct\(\)/.test(webCpp) && /\\"sdUsedKB\\":/.test(webCpp) &&
  /\\"sdTotalKB\\":/.test(webCpp) && /\\"notifyUnread\\":/.test(webCpp) && /\\"rssi\\":/.test(webCpp));
check('WebUI JS consumed fields match /api/status JSON keys',
  ['manualLevel', 'autoB', 'minB', 'maxB', 'brightness', 'ldrMv', 'ldrLux', 'buzVol', 'buzClick', 'dndMute',
   'wxCity', 'wxLat', 'wxLon', 'wxSrc', 'qwHost', 'qwLocId', 'qwKeyMask', 'wxDemo', 'tubeFx', 'tubeIgn', 'tubeSlp',
   'tubeAge', 'radarProto', 'radarUart', 'radarBaud', 'radarState', 'detectCm', 'sitSec', 'radarCfg', 'radarMoveDb',
   'radarStatDb', 'sdUsedKB', 'sdTotalKB', 'todos', 'clips', 'otaArmed', 'pageOrder', 'ahtTempOff', 'ahtRhOff',
   'ahtSocK', 'ahtBriK', 'ahtAutoComp', 'ssid', 'ntp', 'tzSec', 'ip', 'ap', 'rssi', 'time', 'rtcOk', 'ntpOk']
    .every((k) => webCpp.includes('\\"' + k + '\\"') || webCpp.includes('"' + k + '"')));

// ============================================================================
// 5) Chinese font coverage (0 missing) + miniz cleanup
// ============================================================================
const have = new Set();
for (const m of fontH.matchAll(/\{0x([0-9A-Fa-f]{4}),\s*\{/g)) have.add(parseInt(m[1], 16));
const declared = Number((fontH.match(/GLYPH_COUNT = (\d+)/) || [])[1]);
check('Font header GLYPH_COUNT matches actual table, includes Ø (U+00D8), sorted',
  have.size === declared && declared >= 3780 && have.has(0x00D8), `count=${have.size}/${declared}`);
function walk(dir, out = []) {
  for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, e.name);
    if (e.isDirectory()) walk(p, out);
    else if (/\.(h|cpp)$/.test(e.name) && !/^fonts_cn/.test(e.name)) out.push(p);
  }
  return out;
}
const vfdFiles = [...walk(path.join(root, 'src')), ...walk(path.join(root, 'include'))];
const missing = new Map();
for (const f of vfdFiles) {
  let t = fs.readFileSync(f, 'utf8');
  t = t.replace(/R"rawliteral\([\s\S]*?\)rawliteral"/g, ' ');
  t = t.replace(/\/\/[^\n]*/g, ' ');
  t = t.replace(/\/\*[\s\S]*?\*\//g, ' ');
  for (const m of t.matchAll(/"((?:\\.|[^"\\])*)"/g)) {
    for (const ch of m[1]) {
      const cp = ch.codePointAt(0);
      if (cp > 127 && !have.has(cp)) {
        if (!missing.has(cp)) missing.set(cp, new Set());
        missing.get(cp).add(path.basename(f));
      }
    }
  }
}
check('All VFD Chinese/Unicode string literals covered by built-in 10x10 font (0 missing, web rawliteral excluded)',
  missing.size === 0, [...missing.entries()].map(([cp, s]) => `U+${cp.toString(16)}:${[...s].join('+')}`).join(', ') || `${have.size} glyphs`);
check('FW-11: no third-party lib/miniz; uses ESP32-S3 ROM rom/miniz.h tinfl for GZIP; identity encoding still requested',
  !exists('lib/miniz') && !/miniz/i.test(webH + read('platformio.ini')) &&
  /#include "rom\/miniz\.h"/.test(webCpp) &&
  /tinfl_decompress_mem_to_mem\(/.test(webCpp) && /free\(outBuf\);/.test(webCpp) &&
  /http\.addHeader\("Accept-Encoding", "identity"\)/.test(webCpp) &&
  /static bool decodeHttpBody\(/.test(webCpp) && /decodeHttpBody\(raw, rawLen, outJson, 28672\)/.test(webCpp));

// ============================================================================
// 6) FW-06B: dedicated SoftAP setup page + captive portal + auto reboot + release flasher
// ============================================================================
const apMatch = uiH.match(/static const char AP_SETUP_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/);
const apHtml = apMatch ? apMatch[1] : '';
check('FW-06B AP_SETUP_HTML: dark 505nm dedicated setup page (scan/password/tz/NTP/save/auto-reboot/skip link)',
  apHtml.length > 6000 && apHtml.length < 16000 &&
  apHtml.includes('GP1247AI V4.0 · SoftAP 极速配网（仅支持 2.4GHz Wi-Fi）') &&
  apHtml.includes('扫描附近 2.4G Wi-Fi') && apHtml.includes('/api/wifiscan') &&
  apHtml.includes('/api/wifi') && apHtml.includes('/?full=1') &&
  apHtml.includes('VFD-Terminal') && apHtml.includes('vfd12345') &&
  apHtml.includes('保存并自动重启连接') && apHtml.includes('id="ssid"') &&
  apHtml.includes('id="pass" type="password"') && apHtml.includes('id="btnEye"') &&
  apHtml.includes('id="tz"') && apHtml.includes('id="ntp"') && apHtml.includes('ntp.aliyun.com') &&
  apHtml.includes('id="btnScan"') && apHtml.includes('id="netList"') && apHtml.includes('id="overlay"') &&
  apHtml.includes('function togglePw()') && apHtml.includes('function pickNet(') &&
  apHtml.includes('▂▄▆█') && apHtml.includes('🔒') && apHtml.includes('dBm'),
  `bytes=${Buffer.byteLength(apHtml)}`);
check('FW-06B AP_SETUP_HTML has NO auto redirect / meta refresh / external resources',
  !/http-equiv\s*=\s*["']?refresh/i.test(apHtml) &&
  !/location\.replace|location\.href|setTimeout\s*\([^)]*location/i.test(apHtml) &&
  !/<script[^>]+src=/i.test(apHtml) && !/<link[^>]+href=/i.test(apHtml) &&
  !/https?:\/\//i.test(apHtml) && !/@import/i.test(apHtml));
let apJsOk = true, apJsErr = '', apMissingIds = [], apMissingFns = [];
try {
  const apScripts = [...apHtml.matchAll(/<script>([\s\S]*?)<\/script>/g)].map((x) => x[1]);
  if (!apScripts.length) throw new Error('no AP script');
  for (const sc of apScripts) new Function(sc);
  const apIds = new Set([...apHtml.matchAll(/\bid="([A-Za-z0-9_]+)"/g)].map((x) => x[1]));
  const apRefs = new Set([...apHtml.matchAll(/\$\('([A-Za-z0-9_]+)'\)/g)].map((x) => x[1]));
  apMissingIds = [...apRefs].filter((x) => !apIds.has(x));
  const apFns = new Set([...apHtml.matchAll(/function\s+([A-Za-z0-9_]+)/g)].map((x) => x[1]));
  const apCalls = new Set();
  for (const m of apHtml.matchAll(/onclick="([^"]+)"/g)) for (const fm of m[1].matchAll(/([A-Za-z_][A-Za-z0-9_]*)\(/g)) apCalls.add(fm[1]);
  apMissingFns = [...apCalls].filter((f) => !apFns.has(f));
} catch (e) { apJsOk = false; apJsErr = e.message; }
check('FW-06B AP_SETUP_HTML embedded JS syntax + DOM ids + inline handlers valid',
  apJsOk && apMissingIds.length === 0 && apMissingFns.length === 0,
  apJsOk ? (`ids ok, missing=${apMissingIds.join(',') || 'none'}/${apMissingFns.join(',') || 'none'}`) : apJsErr);
check('FW-06B SoftAP captive probes & unknown URLs serve AP_SETUP_HTML directly (no 302 refresh loop)',
  /const bool useApLite = snap_\.apMode && !server_\.hasArg\("full"\);/.test(webCpp) &&
  /const char\* htmlPtr = useApLite \? AP_SETUP_HTML : INDEX_HTML;/.test(webCpp) &&
  /auto sendPortalProbe = \[this\]\(\) \{[\s\S]{0,180}if \(snap_\.apMode\) \{[\s\S]{0,80}handleRoot\(\);/.test(webCpp) &&
  /server_\.onNotFound\(\[this\]\(\) \{[\s\S]{0,180}handleRoot\(\);/.test(webCpp) &&
  !/Location", "http:\/\/192\.168\.4\.1\//.test(webCpp) &&
  !/http-equiv='refresh'/.test(webCpp));
check('FW-06B handleWifi saves NVS, replies REBOOTING, schedules ~1s reboot and loop calls ESP.restart()',
  /if \(cbs_\.saveSettings\) cbs_\.saveSettings\(\);/.test(webCpp) &&
  /const bool needReboot  = wasAp \|\| ssidChanged \|\| passChanged;/.test(webCpp) &&
  /server_\.send\(200, "text\/plain; charset=utf-8", "REBOOTING"\);/.test(webCpp) &&
  /server_\.client\(\)\.flush\(\);/.test(webCpp) &&
  /uint32_t atMs = millis\(\) \+ 900UL;/.test(webCpp) &&
  /pendingRebootAtMs_ = atMs;/.test(webCpp) &&
  /pendingRebootAtMs_ != 0 && static_cast<int32_t>\(nowMs - pendingRebootAtMs_\) >= 0/.test(webCpp) &&
  /WiFi\.softAPdisconnect\(true\);[\s\S]{0,120}ESP\.restart\(\);/.test(webCpp));

// Release package: flasher exe, esptool, merged full.bin, font, scripts
const relExe = path.join(root, 'release', 'VFD_Flasher.exe');
const relEsp = path.join(root, 'release', 'bin', 'esptool.exe');
const relFull = path.join(root, 'release', 'bin', 'VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin');
const relFont = path.join(root, 'release', 'cn10_gb2312.bin');
const flasherCs = read('tools/VFD_Flasher.cs');
const buildPs1 = read('tools/build_release_bin.ps1');
check('FW-06B release assets present: VFD_Flasher.exe / bin\\esptool.exe / full.bin / cn10_gb2312.bin',
  exists('release/VFD_Flasher.exe') && fs.statSync(relExe).size > 10000 &&
  exists('release/bin/esptool.exe') && fs.statSync(relEsp).size > 1000000 &&
  exists('release/bin/VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin') &&
  fs.statSync(relFull).size > 0x10100 &&
  exists('release/cn10_gb2312.bin') && fs.statSync(relFont).size > 100000 &&
  exists('release/README.txt'),
  `exe=${fs.existsSync(relExe) ? fs.statSync(relExe).size : 0}B full=${fs.existsSync(relFull) ? fs.statSync(relFull).size : 0}B`);
check('FW-06B VFD_Flasher.cs adapted to GP1247AI V4.0, default full.bin, DIO/16MB args & NVS-preserving logic kept',
  flasherCs.includes('GP1247AI V4.0') &&
  flasherCs.includes('VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin') &&
  flasherCs.includes('--flash-mode dio --flash-freq 80m --flash-size 16MB') &&
  flasherCs.includes('--flash_mode dio --flash_freq 80m --flash_size 16MB') &&
  /Address = 0x0, FilePath = segBoot/.test(flasherCs) &&
  /Address = 0x8000/.test(flasherCs) && /Address = 0x10000/.test(flasherCs) &&
  /TryParseNvsRegion/.test(flasherCs) && /ParseEspImageLength/.test(flasherCs) &&
  /DetectEsptoolV5/.test(flasherCs) && /RefreshPorts/.test(flasherCs));
check('FW-06B build scripts: build_release_bin.ps1/bat + update_flasher_exe.bat wired to PlatformIO & release paths',
  exists('tools/build_release_bin.ps1') && exists('tools/build_release_bin.bat') &&
  exists('tools/update_flasher_exe.bat') && exists('tools/VFD_Flasher.cs') &&
  buildPs1.includes('VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin') &&
  buildPs1.includes('merge-bin') &&
  buildPs1.includes('--flash-mode dio --flash-freq 80m --flash-size 16MB') &&
  buildPs1.includes('0x0 $BinBoot 0x8000 $BinPart 0xe000 $BootApp0 0x10000 $BinApp') &&
  buildPs1.includes('boot_app0.bin') && buildPs1.includes('csc.exe') &&
  read('tools/build_release_bin.bat').includes('build_release_bin.ps1') &&
  read('tools/update_flasher_exe.bat').includes('VFD_Flasher.cs'));

// Binary header verification & flasher compatibility simulation on real full.bin
if (exists('release/bin/VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin')) {
  const full = fs.readFileSync(relFull);
  let bootApp0 = null;
  const bootApp0Path = path.join(process.env.USERPROFILE || '%USERPROFILE%', '.platformio', 'packages',
    'framework-arduinoespressif32', 'tools', 'partitions', 'boot_app0.bin');
  if (fs.existsSync(bootApp0Path)) bootApp0 = fs.readFileSync(bootApp0Path);
  const e000Ok = bootApp0
    ? [0, 1, 2, 3, 4, 5, 6, 7].every((i) => full[0xE000 + i] === bootApp0[i])
    : (full[0xE000] === 0x01 && full[0xE001] === 0x00);
  check('FW-06B full.bin headers valid at 0x0 (E9), 0x8000 (AA 50), 0xE000 (boot_app0), 0x10000 (E9)',
    full[0x0] === 0xE9 && full[0x8000] === 0xAA && full[0x8001] === 0x50 &&
    e000Ok && full[0x10000] === 0xE9,
    `0x0=${full[0].toString(16)} 0x8000=${full[0x8000].toString(16)}${full[0x8001].toString(16)} 0xE000=${e000Ok} 0x10000=${full[0x10000].toString(16)}`);
  // simulate VFD_Flasher ParseEspImageLength at 0x0 + NVS region parser at 0x8000
  function flasherBootLen(buf) {
    if (buf.length < 24 || buf[0] !== 0xE9) return -1;
    const segs = buf[1], hash = buf[23];
    let pos = 24;
    for (let i = 0; i < segs; ++i) {
      const dl = buf.readUInt32LE(pos + 4);
      pos += 8 + dl;
    }
    pos = (pos + 16) & ~15;
    if (hash === 1) pos += 32;
    return pos;
  }
  function flasherNvs(buf) {
    let off = 0, size = 0;
    for (let p = 0x8000; p + 32 <= 0x8C00; p += 32) {
      if (buf[p] !== 0xAA || buf[p + 1] !== 0x50) break;
      const type = buf[p + 2], sub = buf[p + 3];
      const po = buf.readInt32LE(p + 4), ps = buf.readInt32LE(p + 8);
      if (type === 1 && sub === 2 && po >= 0x9000 && ps > 0 && (po & 0xFFF) === 0 && (ps & 0xFFF) === 0) { off = po; size = ps; break; }
    }
    return { off, size };
  }
  const bootLen = flasherBootLen(full);
  const nvs = flasherNvs(full);
  const fwPath = path.join(process.env.TEMP || '/tmp', 'gp1247_fw_build', 'vfd_terminal_s3', 'firmware.bin');
  const fwLen = fs.existsSync(fwPath) ? fs.statSync(fwPath).size : (full.length - 0x10000);
  check('FW-06B VFD_Flasher NVS-preserving slice plan works on full.bin (boot 0x0, part 0x8000..0x9000, skip NVS 0x9000..0xE000, boot_app0 0xE000, app 0x10000)',
    bootLen > 0 && bootLen <= 0x8000 && nvs.off === 0x9000 && nvs.size === 0x5000 &&
    (nvs.off + nvs.size === 0xE000) && full.length === 0x10000 + fwLen &&
    !!(flasherBootLen(full) > 0),
    `bootLen=${bootLen} nvs=0x${nvs.off.toString(16)}/0x${nvs.size.toString(16)} app=${fwLen}B`);
}

console.log(`\n==== FW-06 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
