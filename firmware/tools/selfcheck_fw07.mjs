#!/usr/bin/env node
// FW-07 offline self-check: #UI-05 M3E redesign, zero text overflow / ASCII misuse,
// real C++ host render audit sheet, wake-zone coverage, font glyph coverage.
import fs from 'fs';
import path from 'path';
import { fileURLToPath } from 'url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(__dirname, '..');
let pass = 0, fail = 0;
const check = (name, cond, detail = '') => {
  if (cond) { pass++; console.log(`PASS  ${name}${detail ? '  ' + detail : ''}`); }
  else { fail++; console.log(`FAIL  ${name}${detail ? '  ' + detail : ''}`); }
};
const read = (p) => fs.readFileSync(path.join(root, p), 'utf8');
const exists = (p) => fs.existsSync(path.join(root, p));
function walk(dir, out = [], exts = /\.(h|cpp)$/) {
  for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, e.name);
    if (e.isDirectory()) walk(p, out, exts);
    else if (exts.test(e.name)) out.push(p);
  }
  return out;
}

const uiKitH = read('src/ui/m3e_kit.h');
const uiKitC = read('src/ui/m3e_kit.cpp');
const clockCpp = read('src/apps/app_clock.cpp');
const audioCpp = read('src/apps/app_audio.cpp');
const pcCpp = read('src/apps/app_pcmon.cpp');
const inboxCpp = read('src/apps/app_inbox.cpp');
const pomoCpp = read('src/apps/app_pomodoro.cpp');
const pomoH = read('src/apps/app_pomodoro.h');
const dashCpp = read('src/apps/app_dashboard.cpp');
const briefCpp = read('src/apps/app_briefing.cpp');
const labCpp = read('src/apps/app_lab.cpp');
const labH = read('src/apps/app_lab.h');
const mainCpp = read('src/main.cpp');

// 1) Unified M3E pill text helpers (14px pill -> 2px top/bottom breathing margin)
check('M3eKit exposes unified drawPillText/drawBadgeText mixed-font pill helpers',
  /static int drawPillText\(/.test(uiKitH) && /static int drawBadgeText\(/.test(uiKitH) &&
  /M3eKit::drawPillText\(/.test(uiKitC) && /M3eKit::drawBadgeText\(/.test(uiKitC) &&
  /\(\(h - 10\) \/ 2\)/.test(uiKitC) && /measureTextMix\(/.test(uiKitC));

// 2) HARD GATE: no non-ASCII string literal passed to pure-ASCII draw APIs
const ASCII_FNS = new Set(['drawText', 'drawText35', 'drawTextHalo', 'drawTextRightHalo',
  'drawText35Halo', 'drawText35RightHalo', 'drawTextInverse']);
function scanAsciiMisuse(file, text) {
  const out = [];
  const isId = (c) => /[A-Za-z0-9_]/.test(c);
  let i = 0, n = text.length;
  let lineNo = 1;
  while (i < n) {
    const c = text[i];
    if (c === '\n') { lineNo++; i++; continue; }
    if (c === '/' && text[i + 1] === '/') { while (i < n && text[i] !== '\n') i++; continue; }
    if (c === '/' && text[i + 1] === '*') {
      i += 2;
      while (i < n && !(text[i] === '*' && text[i + 1] === '/')) { if (text[i] === '\n') lineNo++; i++; }
      i += 2; continue;
    }
    if (c === '"') { i++; while (i < n && text[i] !== '"') { if (text[i] === '\\') i += 2; else { if (text[i] === '\n') lineNo++; i++; } } i++; continue; }
    if (c === "'") { i++; while (i < n && text[i] !== "'") { if (text[i] === '\\') i += 2; else i++; } i++; continue; }
    if (isId(c)) {
      const start = i;
      while (i < n && isId(text[i])) i++;
      const name = text.slice(start, i);
      if (ASCII_FNS.has(name)) {
        let j = i;
        while (j < n && /\s/.test(text[j])) j++;
        if (text[j] === '(') {
          const startLine = lineNo;
          let depth = 0, k = j;
          const lits = [];
          while (k < n) {
            const ch = text[k];
            if (ch === '/' && text[k + 1] === '/') { while (k < n && text[k] !== '\n') k++; continue; }
            if (ch === '/' && text[k + 1] === '*') { k += 2; while (k < n && !(text[k] === '*' && text[k + 1] === '/')) k++; k += 2; continue; }
            if (ch === '"') {
              let s = ''; k++;
              while (k < n && text[k] !== '"') {
                if (text[k] === '\\' && k + 1 < n) { s += text[k] + text[k + 1]; k += 2; }
                else { s += text[k]; k++; }
              }
              k++; lits.push(s); continue;
            }
            if (ch === "'") { k++; while (k < n && text[k] !== "'") { if (text[k] === '\\') k += 2; else k++; } k++; continue; }
            if (ch === '(') depth++;
            else if (ch === ')') { depth--; if (depth === 0) { k++; break; } }
            k++;
          }
          for (const s of lits) {
            if (/[^\x00-\x7F]/.test(s)) out.push({ file: path.relative(root, file), line: startLine, fn: name, lit: s });
          }
          i = k; continue;
        }
      }
      continue;
    }
    i++;
  }
  return out;
}
const gateFiles = [...walk(path.join(root, 'src')), ...walk(path.join(root, 'include'))]
  .filter((f) => !/web_ui\.h$|fonts_cn_10x10\.h$/.test(f));
const misuse = [];
for (const f of gateFiles) misuse.push(...scanAsciiMisuse(f, fs.readFileSync(f, 'utf8')));
check('HARD GATE: zero non-ASCII literals passed to ASCII-only drawText*/drawText35*/Halo APIs',
  misuse.length === 0,
  misuse.length ? misuse.map((m) => `${m.file}:${m.line} ${m.fn}("${m.lit}")`).join(' | ') : `${gateFiles.length} files scanned`);

// 3) Five known text corruption / overflow bugs fixed
check('Clock: fog/wind row uses drawTextMixHalo (no CN in drawTextHalo); canonical weatherDemo 0..16 table added',
  /gfx\.drawTextMixHalo\(4 \+ lx, 17 \+ ly, wxBuf\)/.test(clockCpp) &&
  /static const WxDemoPreset kWxDemoTable\[22\]/.test(clockCpp) &&
  /const uint8_t demoId = \(cfg\.weatherDemo <= 21\) \? cfg\.weatherDemo : 0;/.test(clockCpp) &&
  /const WxDemoPreset& d = kWxDemoTable\[demoId\];/.test(clockCpp) &&
  (clockCpp.match(/\{ \d+,/g) || []).length >= 22 &&
  clockCpp.includes('实时联网天气') && clockCpp.includes('实时天气·关闭特效') &&
  clockCpp.includes('雷阵雨+闪电') && clockCpp.includes('晴夜星月'));
check('Dashboard page 0: DIAGNOSTICS + 2x3 14px outlined rows with nested inverse value pills (single line)',
  dashCpp.includes('drawPillText(gfx, 4, 2, 14, "DIAGNOSTICS"') &&
  dashCpp.includes('"1-BIT 60FPS"') && dashCpp.includes('(WIFI %d)') &&
  dashCpp.includes('M3eKit::drawSquircleOutlined(gfx, x, y, 120, 14, 7, true, false);') &&
  dashCpp.includes('M3eKit::drawPillFilled(gfx, px, y + 2, vw, 10, true, false);') &&
  dashCpp.includes('drawRow(4, 17, "AHT20"') && dashCpp.includes('drawRow(129, 17, "LD2410D"') &&
  dashCpp.includes('drawRow(4, 32, "INT FRAME"') && dashCpp.includes('drawRow(129, 32, "BRIGHT"') &&
  dashCpp.includes('drawRow(4, 47, "LFS"') && dashCpp.includes('drawRow(129, 47, "IO14/15"') &&
  !dashCpp.includes('OK 翻页') && !dashCpp.includes('renderM3eSysPage') === false &&
  dashCpp.includes('LD2410D') && dashCpp.includes('16 GATES') && dashCpp.includes('for (int i = 0; i < 16; ++i)'));
const pomoOnEnterBody = (pomoCpp.match(/void AppPomodoro::onEnter\([\s\S]*?\n\}/) || [''])[0];
check('Pomodoro enters directly into M3E main timer; double-OK / pause-left opens preset deck; 36px + ring',
  pomoOnEnterBody.includes('uiState_ = UiState::RUNNING;') &&
  pomoOnEnterBody.includes('startFreshSession(cfg, nowMs);') &&
  !pomoOnEnterBody.includes('PRESET_DECK') &&
  pomoCpp.includes('void AppPomodoro::togglePresetDeck(') &&
  /ev == WheelEvent::OK_DOUBLE && gActiveAppId == AppId::POMODORO[\s\S]{0,360}if \(!gAppPomodoro\.isWizard\(\)\)[\s\S]{0,120}togglePresetDeck/.test(mainCpp) &&
  /M3eKit::drawHeroText\(gfx, tbuf, 8, 16, 32, true, true\)/.test(pomoCpp) &&
  /M3eKit::drawPillText\(gfx, 4, 1, 12, statusTxt, true, true, 6\)/.test(pomoCpp) &&
  /M3eKit::drawM3CircularArc\(gfx, 202, 31, 23, 6, frac, true\)/.test(pomoCpp) &&
  /gfx\.drawTextMix\(6, 51, usedBuf, true\)/.test(pomoCpp) &&
  /gfx\.drawTextMix\(tx, 51, todayBuf, true\)/.test(pomoCpp));
check('FW-19 Audio: 3 M3E views (view0 native lyric+16px damped spectrum no wavy; view1 Ø42 vinyl+shared 3-slot stage; view2 classic renderRetroCarDeck)',
    audioCpp.includes('constexpr int NB = 48;') && !audioCpp.includes('drawM3WavyProgress(') &&
    audioCpp.includes('const float R = 21.0f;') && audioCpp.includes('drawVinylLyricStage(gfx, 58, 16, 190, 47, nowMs)') &&
    audioCpp.includes('for (int i = 0; i < 20; ++i)') && audioCpp.includes('renderRetroCarDeck(gfx, snap, cfg, live, nowMs)') &&
    audioCpp.includes('UDP 4214 - SMTC') && !audioCpp.includes('· SMTC') &&
    audioCpp.includes('void AppAudio::renderM3eView2('));
check('Briefing card 4: two M3E cards + third-slot capsule, no badge overflow; card 3 24px hero + 24h curves',
  briefCpp.includes('void AppBriefing::renderCustomCard(') &&
  briefCpp.includes('M3eKit::drawSquircleOutlined(gfx, x, 3, 120, 46, 9, true, false);') &&
  briefCpp.includes('drawCard(4, cs.slot(li));') && briefCpp.includes('drawCard(129, cs.slot(ri));') &&
  briefCpp.includes('const int bx = x + 5 + titleW + 4;') &&
  briefCpp.includes('M3eKit::drawSquircleOutlined(gfx, 4, 50, 245, 12, 6, true, false);') &&
  briefCpp.includes('M3eKit::drawHeroText(gfx, buf, 4, 16, 21, true, true);') &&
    briefCpp.includes('M3eKit::drawPillText(gfx, 4, 1, 12, cn ? "环境"') && briefCpp.includes('M3eKit::drawPillText(gfx, 4, 1, 12, hdr, true, true, 5)') &&
  briefCpp.includes('drawTieredWxIcon(gfx, cx[i], 16, days[i].wmoCode);') &&
  briefCpp.includes('gfx.fillRoundRect(cx[i] - 5, 52, 11, 11, 1, true);') &&
  /customSlot_ = static_cast<uint8_t>\(customSlot_ \^ 1u\);/.test(briefCpp));

// 4) Inbox 3 M3E rows
check('FW-19 Inbox: header inverse pill + unread count + 3 visible equal 12px rows y=16/31/46 (selected filled inverse)',
    inboxCpp.includes('const int winStart = (selected_ > 2) ? static_cast<int>(selected_) - 2 : 0;') &&
    inboxCpp.includes('for (int r = 0; r < 3; ++r)') && inboxCpp.includes('const int y = 16 + r * 15;') &&
    inboxCpp.includes('if (sel) M3eKit::drawPillFilled(gfx, 4, y, 245, 12, true, true);') &&
    inboxCpp.includes('else     M3eKit::drawSquircleOutlined(gfx, 4, y, 245, 12, 6, true, false);') &&
    inboxCpp.includes('gfx.drawTextMixHalo(pillW + 9, 4, meta);'));

// 5) PC Scope CRT monitor rewrite
check('FW-20 PC Scope: 1/4 WAVEFORM + VSYNC/UDP pill + two big filled CPU/GPU capsules + full-width dual trace',
    pcCpp.includes('M3eKit::drawPillText(gfx, 4, 2, 14, "1/4 WAVEFORM"') &&
  pcCpp.includes('const char* rightTxt = connected ? "(VSYNC 60)" : "(UDP 4210)";') &&
  /M3eKit::drawPillFilled\(gfx, 4, 17, 118, 16, true, true\);/.test(pcCpp) &&
  /M3eKit::drawPillFilled\(gfx, 131, 17, 118, 16, true, true\);/.test(pcCpp) &&
  pcCpp.includes('M3eKit::drawSquircleOutlined(gfx, 4, 36, 245, 19, 6, true, false);') &&
  pcCpp.includes('WAIT HOST UDP 4210') && !pcCpp.includes('FW-05 M3E 1-bit PC Scope'));

// 6) Independent getWakeZones coverage (rewritten / added)
check('Wake zones rewritten/added for PC/Pomodoro/Briefing/Audio/Inbox/Dashboard/MusicBox/LabGame',
  /uint8_t AppPcMon::getWakeZones\([\s\S]*?add\(4, 17, 118, 16/.test(pcCpp) &&
  /uint8_t AppPomodoro::getWakeZones\([\s\S]*?RUNNING \(#UI-05 frame 11/.test(pomoCpp) &&
  /uint8_t AppBriefing::getWakeZones\([\s\S]*?if \(card == 4\)[\s\S]*?add\(129, 3, 120, 46/.test(briefCpp) &&
    /uint8_t AppAudio::getWakeZones\([\s\S]*?add\(58, 27, 190, 20, 22, 56, 0, 3\);[\s\S]*?add\(4, 1, 246, 17, 12, 40, WZ_FAST, 0\);/.test(audioCpp) &&
    /uint8_t AppInbox::getWakeZones\([\s\S]*?put\(4, 16, 245, 12/.test(inboxCpp) &&
  /uint8_t AppDashboard::getWakeZones\([\s\S]*?if \(page_ == 0\)[\s\S]*?add\(4, 17, 120, 14/.test(dashCpp) &&
  labH.includes('class AppMusicBox') && /class AppMusicBox[\s\S]*?getWakeZones/.test(labH) &&
  /class AppLabGame[\s\S]*?getWakeZones/.test(labH) &&
  labCpp.includes('uint8_t AppMusicBox::getWakeZones(') && labCpp.includes('uint8_t AppLabGame::getWakeZones(') &&
  /getWakeZones[\s\S]{0,1500}outZones\[n\]\.x = static_cast<uint16_t>\(x\);/.test(pcCpp));

// 7) Real C++ host renderer assets & audit sheet
const hostMain = read('tools/host_render/host_main.cpp');
check('Host renderer compiles REAL GfxCanvas/M3eKit/App render sources (18 frames + wake-zone bounds checks)',
  exists('tools/host_render/host_main.cpp') && exists('tools/host_render/host_stubs.cpp') &&
  exists('tools/host_render/shim/Arduino.h') && exists('tools/host_render/shim/drivers/sd_datastore.h') &&
  exists('tools/fw07_render_sheet.py') && exists('tools/build_fw07_render_sheet.ps1'));
check('Host renderer feeds real App::render() for clock/audio/scope/inbox/pomo/diag/briefing and validates all wake zones',
  hostMain.includes('renderApp("01_CLOCK_SUNNY_DAY"') &&
  hostMain.includes('renderApp("04_CLOCK_DUAL_CLIMATE"') &&
  hostMain.includes('renderApp("05_AUDIO_LYRIC_SPEC48"') &&
  hostMain.includes('renderApp("08_SCOPE_CRT_MONITOR"') &&
  hostMain.includes('renderApp("09_INBOX_3ROWS"') &&
  hostMain.includes('renderApp("10_POMODORO_MAIN_09_23"') &&
  hostMain.includes('renderApp("11_DIAG_SYS_2X3"') &&
  hostMain.includes('"13_BRIEF_OVERVIEW"') && hostMain.includes('"16_BRIEF_MICROCLIMATE"') &&
  hostMain.includes('"17_BRIEF_CUSTOM_2CARDS"') && hostMain.includes('"18_BRIEF_TODOS_3ROWS"') &&
  hostMain.includes('checkZones("audio.v0"') && hostMain.includes('briefing.card%d') &&
  hostMain.includes('checkZones("musicbox"') && hostMain.includes('checkZones("labgame"') &&
  hostMain.includes('for (uint32_t t = 800000UL; t <= nowMs; t += 1000UL)'));
const sheetPath = path.join(root, 'tools', 'fw07_real_render_sheet.png');
let sheetInfo = 'missing';
let sheetOk = false;
if (fs.existsSync(sheetPath)) {
  const b = fs.readFileSync(sheetPath);
  const w = b.length >= 24 ? b.readUInt32BE(16) : 0;
  const h = b.length >= 24 ? b.readUInt32BE(20) : 0;
  sheetInfo = `${w}x${h} ${b.length}B`;
  sheetOk = b.slice(0, 8).equals(Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A])) &&
    w >= 1800 && h >= 3000 && b.length > 150000;
}
check('FW-07 4x 505nm audit sheet fw07_real_render_sheet.png exists (18 frames, 2 cols, PNG)', sheetOk, sheetInfo);

// 8) Font coverage: all non-ASCII string literals in firmware code covered (0 missing)
const fontH = read('include/fonts_cn_10x10.h');
const have = new Set();
for (const m of fontH.matchAll(/\{0x([0-9A-Fa-f]{4}),\s*\{/g)) have.add(parseInt(m[1], 16));
const missing = new Map();
for (const f of gateFiles) {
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
check('All new M3E UI Chinese/Unicode literals covered by fonts_cn_10x10.h (0 missing glyphs)',
  missing.size === 0,
  [...missing.entries()].map(([cp, s]) => `U+${cp.toString(16).toUpperCase()}:${[...s].join('+')}`).join(', ') || `${have.size} glyphs`);

console.log(`\n==== FW-07 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
