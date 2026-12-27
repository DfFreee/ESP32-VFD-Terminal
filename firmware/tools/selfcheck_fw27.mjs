#!/usr/bin/env node
// ============================================================================
// FW-27 offline self-check:
//   - Zero-latency WS bidirectional control (:81 text commands K:/S:/A:/B:/W:/T:/L:)
//   - Full :80 HTTP budget restored (handleClientsFast(3, 15))
//   - Frontend default 0-latency direct mode + optional 4-frame smooth buffer + wsSendCmd
//   - All 10 UI pixel-level centering / anti-collision / seam-gap contracts
//   - web_ui_gz.h byte-identical roundtrip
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
const trCpp = read('src/ui/ui_transition.cpp');
const kitCpp = read('src/ui/lone_trail_kit.cpp');
const pagesCpp = read('src/ui/lone_trail_pages.cpp');
const clockCpp = read('src/apps/app_clock.cpp');
const pomoCpp = read('src/apps/app_pomodoro.cpp');
const pcmonCpp = read('src/apps/app_pcmon.cpp');
const audioCpp = read('src/apps/app_audio.cpp');
const briefCpp = read('src/apps/app_briefing.cpp');
const dashCpp = read('src/apps/app_dashboard.cpp');
const inboxCpp = read('src/apps/app_inbox.cpp');
const mainCpp = read('src/main.cpp');

// Part A: Zero-latency WS bidirectional control
check('WsMirror: zero-heap opcode 0x1 text cmd callback (<=64B, masked decode)',
  wsH.includes('typedef void (*CmdCallback)(const char* cmd, void* ctx);') &&
  wsH.includes('void setCommandCallback(') &&
  wsCpp.includes('if (opcode == 0x1)') &&
  wsCpp.includes('char cmdBuf[65]{};') &&
  wsCpp.includes('cmdCb_(cmdBuf, cmdCtx_);'));

check('WebPortal: WS K:/S:/A:/B:/W:/T:/L: dispatcher wired & full HTTP(3,15) budget restored',
  wpH.includes('void handleWsCommand(const char* cmd);') &&
  wpCpp.includes('wsMirror_.setCommandCallback(') &&
  wpCpp.includes("if (kind == 'K'") && wpCpp.includes("if (kind == 'S'") &&
  wpCpp.includes("if (kind == 'A'") && wpCpp.includes("if (kind == 'B'") &&
  wpCpp.includes("if (kind == 'W'") && wpCpp.includes("if (kind == 'T'") &&
  wpCpp.includes("if (kind == 'L'") &&
  wpCpp.includes('server_.handleClientsFast(3, 15);') &&
  !wpCpp.includes('server_.handleClientsFast(1, 6);'));

check('web_ui.h: default 0-latency mode (mirSmooth unchecked) + optional 4-frame buffer + wsSendCmd + 450ms debounce',
  uiH.includes('id="mirSmooth"') &&
  !uiH.includes('id="mirSmooth" checked') &&
  uiH.includes('let mirSmooth=false;') &&
  uiH.includes('const JB_CAP=4;') &&
  uiH.includes('function wsSendCmd(cmd)') &&
  uiH.includes('function jbFlushToLatest()') &&
  uiH.includes('function scheduleStatusSoon(ms)') &&
  uiH.includes("wsSendCmd('A:'+id)") &&
  uiH.includes("wsSendCmd('K:'+wk)") &&
  uiH.includes("wsSendCmd('S:'+ev)") &&
  uiH.includes("wsSendCmd('W:1')") &&
  uiH.includes("wsSendCmd('B:1')") &&
  uiH.includes("wsSendCmd('T:'+t)") &&
  uiH.includes("wsSendCmd('L:'+nl)"));

// Part B: 10 UI pixel-level centering & seam-gap fixes
check('UI-1 Boot Act-3 auth block strictly centered on AUTH_CX=192 + SING... flush right',
  trCpp.includes('constexpr int AUTH_CX = 192;') &&
  trCpp.includes('AUTH_CX - w1Full / 2, 8') &&
  trCpp.includes('AUTH_CX - w2Full / 2, 18') &&
  trCpp.includes('AUTH_CX - cnW / 2, cnY') &&
  trCpp.includes('pxEnd - ws, 14'));

check('UI-2 Boot Act-5 strictly centered cx=126 with >=2px gap above mini infinity',
  trCpp.includes('126.0f - ww * 0.5f)), 2') &&
  trCpp.includes('gfx.fillRect(62, 18, bwVis, 13, true);') &&
  trCpp.includes('126.0f - dw * 0.5f)), 32') &&
  trCpp.includes('drawRhineInfinityLogo(gfx, 126, 54, 0.34f'));

check('UI-3 Clock RL-01 top margin y=1 & RL-02 SECTION plate y=12 h=47 (3px black gap)',
  clockCpp.includes('drawOflText(gfx, RH_MB12, "RHINE LAB", 4, 1, true);') &&
  clockCpp.includes('drawRhineSectionPlate(gfx, 4, 12, 62, 47, "CHRO", "RL-02");') &&
  kitCpp.includes('const int secY = (y >= 10) ? (y - 10) : 1;') &&
  kitCpp.includes('x + (w - secW) / 2, secY, "SECTION"'));

check('UI-4 Pomodoro RL-04/05A/05B ruler separated from footer & 23px centered cards',
  pomoCpp.includes('drawRhineTickRulerSmooth(gfx, 24, 228, 48, 15, wiz1RulerPos_, 3, 6);') &&
  pomoCpp.includes('(GfxCanvas::W - f1W) / 2, 52') &&
  pomoCpp.includes('gfx.fillRect(x0, 23, cw, 23, true);') &&
  pomoCpp.includes('gfx.fillRect(x0, 46, cw, 2, false);') &&
  pomoCpp.includes('gfx.drawTextMix(x0 + (cw - lw) / 2, 49, lab, true);'));

check('UI-5 PcMon 1/3 R_out=19/R_in=16 ring clearance & 2/3 card border/line spacing',
  pcmonCpp.includes('drawRhineOpticalRingNoCenter(gfx, 41, 31, 19, 16, cpu);') &&
  pcmonCpp.includes('drawRhineWarnBox(gfx, cx - bw / 2, 53, tempBuf, 9);') &&
  pcmonCpp.includes('gfx.drawRect(x, 15, 79, 46, true);') &&
  pcmonCpp.includes('gfx.drawText(x + 6, 18, title, 1, true);') &&
  pcmonCpp.includes('gfx.drawText(x + 6, 43, l1, 1, true);'));

check('UI-6 Audio 1/4, 2/4, 3/4 >=3px top gap below y=12 divider',
  audioCpp.includes('drawLyricStrip(16, 44);') &&
  audioCpp.includes('drawLyricStrip(16, 41);') &&
  audioCpp.includes('drawVinylLyricStage(gfx, 42, 16, 207, 44, nowMs)'));

check('UI-7 Briefing 01 divider y=50, 03 left centered WX_LCX=46, 04 centered cx=67, 06 14px bar',
  briefCpp.includes('gfx.drawHLine(4, 50, 246, true);') &&
  briefCpp.includes('constexpr int WX_LCX = 46;') &&
  briefCpp.includes('const int envStartX = 67 - envTotalW / 2;') &&
  briefCpp.includes('gfx.drawText(142, 21, buf, 1, true);') &&
  briefCpp.includes('gfx.invertRect(4, barY, 245, 14);'));

check('UI-8 System diagnostics 1/2 refactored to 2-col x 4-row same-line KV grid (12px pitch)',
  dashCpp.includes('kvLeft(16, "HEAP", heapBuf);') &&
  dashCpp.includes('kvLeft(52, "UP",   upBuf);') &&
  dashCpp.includes('kvRight(16, "WIFI", wifiShort);') &&
  dashCpp.includes('kvRight(52, "IO",   ioBuf);'));

check('UI-9 Astra menu RL-12 13px inverse bar symmetric centering & left rail balanced',
  pagesCpp.includes('drawRhineInfinityLogo(gfx, 29, 17, 0.48f') &&
  pagesCpp.includes('gfx.invertRect(67, barTop, barW, 13);') &&
  mainCpp.includes('static_cast<float>(2 + relRow * 15)'));

check('UI-10 High-priority popup explicit 2px pure-black seam oy+48..49 in both themes',
  (inboxCpp.match(/gfx\.fillRect\(0, oy \+ 48, GfxCanvas::W, 2, false\);/g) || []).length === 2);

// Gzip roundtrip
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

console.log(`\nFW-27 selfcheck: ${pass} passed, ${fail} failed`);
process.exit(fail === 0 ? 0 : 1);
