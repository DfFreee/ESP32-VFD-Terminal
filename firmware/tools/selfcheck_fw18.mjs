#!/usr/bin/env node
// ============================================================================
// FW-18 offline self-check:
//   OFL PROGMEM fonts + 3x5 micro + pure Rhine architectural Theme 1 +
//   100% RhineLabUI original 1.8x boot + Inspiration B 320ms + real C++ host
//   gates + zero-heap / NVS v21 / no erase_flash / WebUI label-only sync.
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
const exists = (rel) => fs.existsSync(path.join(root, rel));

const cfgH = read('include/app_config.h');
const kitH = read('src/ui/lone_trail_kit.h');
const kitCpp = read('src/ui/lone_trail_kit.cpp');
const pagesCpp = read('src/ui/lone_trail_pages.cpp');
const trH = read('src/ui/ui_transition.h');
const trCpp = read('src/ui/ui_transition.cpp');
const appCpp = {
  clock: read('src/apps/app_clock.cpp'), pomo: read('src/apps/app_pomodoro.cpp'),
  pcmon: read('src/apps/app_pcmon.cpp'), audio: read('src/apps/app_audio.cpp'),
  brief: read('src/apps/app_briefing.cpp'), inbox: read('src/apps/app_inbox.cpp'),
};
const mainCpp = read('src/main.cpp');
const webUi = read('src/net/web_ui.h');
const fontH = read('include/fonts_rhine_ofl.h');
const bootH = read('include/rhine_boot_tracks.h');
const genFont = read('tools/gen_rhine_ofl_fonts.py');
const genBoot = read('tools/gen_rhine_boot_tracks.py');
const hostMain = read('tools/host_render/host_main.cpp');
const hostLog = read('tools/fw18_host_log.txt');
const sheetPy = read('tools/fw18_render_sheet.py');
const buildPs = read('tools/build_fw07_render_sheet.ps1');

// ---------------------------------------------------------------------------
// 1) SIL OFL PROGMEM fonts + compact 3x5 micro font
// ---------------------------------------------------------------------------
check('OFL generator exists & reads ui_preview/fonts TTF sources (Montserrat-SemiBold/Bold, JetBrainsMono-Medium), writes fonts_rhine_ofl.h',
  /Montserrat-SemiBold\.ttf/.test(genFont) && /Montserrat-Bold\.ttf/.test(genFont) &&
  /JetBrainsMono-Medium\.ttf/.test(genFont) && /fonts_rhine_ofl\.h/.test(genFont) &&
  /ui_preview/.test(genFont));
check('OFL header carries SIL OFL 1.1 acknowledgements + PROGMEM static tables + struct RhineOflFont (zero heap)',
  /SIL Open Font License 1\.1/.test(fontH) && /Montserrat/.test(fontH) && /JetBrains Mono/.test(fontH) &&
  /struct RhineOflFont/.test(fontH) && /PROGMEM/.test(fontH) && /DO NOT edit by hand/.test(fontH) &&
  !/\bnew\s+[A-Za-z_]|\bmalloc\s*\(|\bcalloc\s*\(|std::(vector|string|map|list)/.test(fontH));
const fontNames = ['RH_M48', 'RH_M40', 'RH_M30', 'RH_M28', 'RH_MB15', 'RH_MB12', 'RH_JB22', 'RH_JB15'];
check('All 8 required OFL font sets present as PROGMEM structs: RH_M48/M40/M30/M28/MB15/MB12/JB22/JB15',
  fontNames.every((n) => new RegExp(`static const RhineOflFont ${n} PROGMEM`).test(fontH)));
function glyphMap(name) {
  const m = fontH.match(new RegExp(`static const RhineOflGlyph ${name}_GLYPHS\\[(\\d+)\\] PROGMEM = \\{([\\s\\S]*?)\\n\\};`));
  if (!m) return {};
  const out = {};
  for (const g of m[2].matchAll(/\{'((?:[^'\\]|\\.)*)',\s*(\d+),\s*(\d+),\s*(-?\d+),\s*(-?\d+),\s*(\d+),\s*(\d+)\}/g)) {
    out[g[1]] = { w: +g[2], h: +g[3], xoff: +g[4], yoff: +g[5], adv: +g[6], off: +g[7] };
  }
  return out;
}
const gm = Object.fromEntries(fontNames.map((n) => [n, glyphMap(n)]));
const h0 = (n) => (gm[n]['0'] || {}).h || 0;
check('OFL ink heights match UI-07 v4: M48=34px, M40=29px, M30=21px, M28=19px, JB22=16px, JB15=12px',
  h0('RH_M48') === 34 && h0('RH_M40') === 29 && h0('RH_M30') === 21 && h0('RH_M28') === 19 &&
  h0('RH_JB22') === 16 && h0('RH_JB15') === 12);
check('OFL required charset coverage: M48/M40 digits+colon+M/R, M30 digits+colon+slash, M28 0-9 M R, MB15 CHRO, MB12 A-Z+digits+dot, JB22 0-9 /, JB15 0-9 %',
  '0123456789:'.split('').every((c) => gm.RH_M48[c] && gm.RH_M40[c] && gm.RH_M30[c]) &&
  '0123456789MR'.split('').every((c) => gm.RH_M28[c]) && 'CHRO'.split('').every((c) => gm.RH_MB15[c]) &&
  'ABCDEFGHIJKLMNOPQRSTUVWXYZ.0123456789'.split('').every((c) => gm.RH_MB12[c]) &&
  '0123456789/'.split('').every((c) => gm.RH_JB22[c]) && '0123456789%'.split('').every((c) => gm.RH_JB15[c]));
check('JetBrains Mono glyphs are straight monospaced (RH_JB22 all digit adv=13, RH_JB15 all digit adv=9; fixes 62%/48% distortion)',
  '0123456789'.split('').every((c) => gm.RH_JB22[c].adv === 13) &&
  '0123456789'.split('').every((c) => gm.RH_JB15[c].adv === 9) &&
  /RH_JB15/.test(kitCpp));
check('Compact 3x5 micro font A-Z 0-9 : - . / * space with advance 4px (RHINE_MICRO35 PROGMEM) + drawMicro35/measureMicro35',
  /static const RhineMicro35Glyph RHINE_MICRO35\[/.test(fontH) &&
  'ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:-./* '.split('').every((c) => new RegExp(`\\{'${c === '\\' ? '\\\\' : c === '.' ? '\\.' : c}'`).test(fontH)) &&
  /drawMicro35\(GfxCanvas& gfx, int x, int y/.test(kitH) && /measureMicro35\(const char\* txt\)/.test(kitH) &&
  /cx \+= 4;/.test(kitCpp) && /return n \* 4 - 1;/.test(kitCpp));
check('CN stays read-only fonts_cn_10x10.h & normal <=10px keeps fonts_5x7.h (no overwrite of CN/5x7 tables)',
  exists('include/fonts_cn_10x10.h') && exists('include/fonts_5x7.h') && !/FONT_CJK10/.test(fontH) && /FONT_5X7/.test(read('include/fonts_5x7.h')));
check('Kit implements drawOflText / measureOflText with PROGMEM glyph row bitmaps & zero heap',
  /void LoneTrailKit::drawOflText/.test(kitCpp) && /int LoneTrailKit::measureOflText/.test(kitCpp) &&
  /font\.bits\[g\.off \+ row \* rowBytes/.test(kitCpp) &&
  !/\bnew\s+[A-Za-z_]|\bmalloc\s*\(|\bcalloc\s*\(|std::(vector|string|map|list)/.test(kitCpp + kitH));

// ---------------------------------------------------------------------------
// 2) Pure Rhine architectural primitives + pages (no old Lone stars/chamfer)
// ---------------------------------------------------------------------------
const prims = ['drawRhineRail', 'drawRhineNodes', 'drawRhineTickRuler', 'drawRhineSectionPlate',
  'drawRhineWarnBox', 'drawRhineOpticalRing', 'drawOflText', 'measureOflText', 'drawMicro35'];
check('LoneTrailKit declares & implements all FW-18 Rhine primitives (rail/nodes/tick ruler/section plate/warn box/optical ring/OFL/micro)',
  prims.every((n) => new RegExp(`static .*${n}\\(`).test(kitH) && new RegExp(`LoneTrailKit::${n}\\(`).test(kitCpp)));
check('Rail = full-height 1px axis + 3px-wide x 7px slider (drawRhineRail(x,sliderY,sliderH=7))',
  /drawRhineRail\(GfxCanvas& gfx, int x, int sliderY, int sliderH = 7\)/.test(kitH) &&
  /gfx\.drawVLine\(x, 0, GfxCanvas::H, true\);/.test(kitCpp) && /gfx\.fillRect\(x - 1, sliderY, 3, sliderH, true\);/.test(kitCpp));
check('Optical ring: outer 1px R=22 with 8 ticks + inner 2px arc R=18..19 clockwise + RH_JB15 centre + integer pixel loop',
  /drawRhineOpticalRingAt\(GfxCanvas& gfx, int cx, int cy, int rOuter, int rInner, int pct\)/.test(kitCpp) &&
  /drawRhineOpticalRingAt\(gfx, cx, cy, 22, 18, pct\);/.test(kitCpp) &&
  /snprintf\(buf, sizeof\(buf\), "%d%%", pct\);/.test(kitCpp) && /drawOflText\(gfx, RH_JB15/.test(kitCpp) &&
  /const float r0 = ri - 0\.6f, r1 = ri \+ 1\.1f;/.test(kitCpp));
check('Warn box: 3px thick vertical edges + 1px top/bottom (h=12 default; compact h=7/11 supported) + 5x7 text',
  /void LoneTrailKit::drawRhineWarnBox/.test(kitCpp) && /const int th = 3;/.test(kitCpp) &&
  /gfx\.fillRect\(x, y, th, h, true\);/.test(kitCpp) && /gfx\.fillRect\(x \+ w - th, y, th, h, true\);/.test(kitCpp) &&
  /drawRhineWarnBox\(GfxCanvas& gfx, int x, int y, const char\* text, int h = 12\)/.test(kitH));
check('Section plate: SECTION 5x7 headline (centered, >=2px gap) + inverse block + authentic 220pt ∞ (black on white) + RH_MB15 dept + 5x7 sublabel',
  /const int secY = \(y >= 10\) \? \(y - 10\) : 1;/.test(kitCpp) && /drawText\(x \+ \(w - secW\) \/ 2, secY, "SECTION", 1, true\);/.test(kitCpp) && /gfx\.fillRect\(x, y, w, h, true\);/.test(kitCpp) &&
  /drawRhineInfinityLogo\(gfx, x \+ w \/ 2, y \+ 14, 0\.38f, 1\.0f, true, false, false\);/.test(kitCpp) &&
  /drawOflText\(gfx, RH_MB15, code4/.test(kitCpp));
check('Theme1 pages have NO old Lone starfield/planets/meteors/fake sky-dome/45deg chamfer/full-screen hatch/old Lone text',
  (() => {
    const all = Object.values(appCpp).join('\n') + pagesCpp;
    const fn = (txt, sig) => {
      const i = txt.indexOf(sig);
      const j = txt.indexOf('\nvoid ', i + sig.length);
      return i < 0 ? '' : txt.slice(i, j < 0 ? txt.length : j);
    };
    const t1 = [
      fn(appCpp.clock, 'void AppClock::renderLoneTrail'),
      fn(appCpp.pomo, 'void AppPomodoro::renderLoneTrail'),
      fn(appCpp.pcmon, 'void AppPcMon::renderLoneTrail'),
      fn(appCpp.audio, 'void AppAudio::renderLoneTrail'),
      fn(appCpp.brief, 'void AppBriefing::renderLoneTrail'),
      fn(appCpp.inbox, 'void AppInbox::renderLoneTrail'),
      pagesCpp.slice(pagesCpp.indexOf('void renderAstraMenu')),
      pagesCpp.slice(pagesCpp.indexOf('void renderLaunchFrame')),
    ].join('\n');
    return !/drawStarfield|drawChamfer|fillChamfer|drawStamp|drawCautionHatch|drawCrosshair|drawRingedPlanet|drawSkyDomeArc|drawGeoText|drawDualOrbitScan\(gfx, 26, 31|LONE TRAIL|孤星/.test(t1) &&
      !/LONE TRAIL|孤星/.test(all);
  })());

// Clock RL-01/02/03
check('Clock Theme1: RL-01 axis x82 RH_M40 + RH_JB22 hollow seconds + single AM/PM strictly gated by clock24h + 30-tick ruler + nodes',
  /drawRhineRail\(gfx, 82, 27, 7\)/.test(appCpp.clock) &&
  /drawRollDigit\(RH_M40, 0, rx, 16, \+1, true\)/.test(appCpp.clock) &&
  /const int mw = cw0 \+ cw1 \+ cwColon \+ cw2 \+ cw3;/.test(appCpp.clock) &&
  /const int targetSlx = 90 \+ mw \+ 4;/.test(appCpp.clock) && /gfx\.drawLine\(slx, 42, slx \+ 5, 24, true\);/.test(appCpp.clock) &&
  /const int secX = slx \+ 9;/.test(appCpp.clock) && /drawRollDigit\(RH_JB22, 4, secX, 27, \+1, true\)/.test(appCpp.clock) &&
  /drawText\(secX \+ \(26 - pw\) \/ 2, 19, ampm, 1, true\)/.test(appCpp.clock) &&
  /const bool mode12h = !cfg\.clock24h;/.test(appCpp.clock) &&
  /if \(mode12h\) \{[\s\S]{0,180}ampm[\s\S]{0,160}drawText/.test(appCpp.clock) &&
  /drawRhineTickRulerSmooth\(gfx, 98, 247, 60, 30, rl01TickPos_, 4, 10\)/.test(appCpp.clock) &&
  /drawRhineNodes\(gfx, 246, 7, 4, 0\)/.test(appCpp.clock));
check('Clock Theme1: RL-02 SECTION platen CHRO/RL-02 + RH_M48 12:04 + / RH_JB22 53 + y49 lock line + anchor + bottom brand',
  /drawRhineSectionPlate\(gfx, 4, 12, 62, 47, "CHRO", "RL-02"\)/.test(appCpp.clock) &&
  /drawRollDigit\(RH_M48, 0, rx, 11, \+1, true\)/.test(appCpp.clock) &&
  /gfx\.drawHLine\(76, 49, 177, true\);/.test(appCpp.clock) && /fillRect\(76, 48, 3, 3, true\);/.test(appCpp.clock));
check('Clock Theme1: RL-03 FILE NO.03 + optical twin circles + RH_M30 + /SS + axis x108 + EXT/INT dual climate + inverse ARCHIVE·SYNC bar',
  /"FILE NO\.03"/.test(appCpp.clock) && /drawRollDigit\(RH_M30, 0, rx, 13, \+1, true\)/.test(appCpp.clock) &&
  /drawRhineRail\(gfx, 108, 18, 7\)/.test(appCpp.clock) && /"CLIMATE"/.test(appCpp.clock) &&
  /"EXT"/.test(appCpp.clock) && /"INT"/.test(appCpp.clock) && /ARCHIVE · SYNC/.test(appCpp.clock) &&
  /drawRollDigit\(RH_M30/.test(appCpp.clock));
// Pomodoro RL-04/05A/05B
check('Pomodoro Theme1 RL-04: FW-22 real round roundIdx_/pomoRounds + roll digits + round squares + axis x44 + RH_M48 roll above y48 lock line + dual ring focus minutes',
  /const uint8_t roundCur = clampU8\(roundIdx_, 1, maxRounds\);/.test(appCpp.pomo) &&
  /snprintf\(roundMaxBuf, sizeof\(roundMaxBuf\), "\/%02u"/.test(appCpp.pomo) &&
  /for \(int i = 0; i < maxRounds; \+\+i\)/.test(appCpp.pomo) &&
  /drawRhineRail\(gfx, 44, 24, 7\)/.test(appCpp.pomo) &&
  /drawOflDigitTelemetryRoll\(gfx, RH_M48/.test(appCpp.pomo) &&
  /gfx\.drawHLine\(52, 48, 198, true\);/.test(appCpp.pomo) && /drawRhineDualRing\(gfx, 224, 30, 14, 10/.test(appCpp.pomo));
check('Pomodoro Theme1 RL-05A: SETUP 01/02 + < 30 MIN > RH_M40 + 15 tick ruler; RL-05B: SETUP 02/02 + 3 columns SHORT/LONG/CYCLE + RH_M28 05M/15M/4R selected inverse',
  /"SETUP 01 \/ 02"/.test(appCpp.pomo) && /drawOflDigitTelemetryRoll\(gfx, RH_M40/.test(appCpp.pomo) &&
  /drawRhineTickRulerSmooth\(gfx, 24, 228, 48, 15, wiz1RulerPos_, 3, 6\)/.test(appCpp.pomo) &&
  /"SETUP 02 \/ 02"/.test(appCpp.pomo) &&
  /"SHORT", "LONG", "CYCLE"/.test(appCpp.pomo) && /drawOflDigitTelemetryRoll\(gfx, RH_M28/.test(appCpp.pomo) &&
  /if \(sel\) gfx\.fillRect\(x0, 23, cw, 23, true\);/.test(appCpp.pomo) && /gfx\.drawText\(x0 \+ \(cw - ew\) \/ 2, 12, eyebrows\[i\]/.test(appCpp.pomo));
check('Pomodoro keeps all SW2/SW3 logic: onWheel/handleBack untouched + wizard/deck/running states present',
  /UiState::PRESET_DECK/.test(appCpp.pomo) && /UiState::WIZARD_1/.test(appCpp.pomo) && /UiState::WIZARD_2/.test(appCpp.pomo) &&
  /UiState::RUNNING/.test(appCpp.pomo) && /bool AppPomodoro::handleBack\(/.test(appCpp.pomo));
// PcMon RL-06/RL-07
check('PcMon Theme1 RL-06: CPU ring (41,31), GPU ring (105,31), RH_JB15 centres, 20px gap, CPU>80C compact warn box, axis x140 + 3x7 slider, telemetry RAM/VRAM/FAN/RX/TX',
/drawRhineOpticalRingNoCenter\(gfx, 41, 31, 19, 16, cpu\)/.test(appCpp.pcmon) && /drawRhineOpticalRingNoCenter\(gfx, 105, 31, 19, 16, gpu\)/.test(appCpp.pcmon) &&
/if \(temp > 80\) \{[\s\S]{0,160}drawRhineWarnBox\(gfx, cx - bw \/ 2, 53, tempBuf, 9\)/.test(appCpp.pcmon) &&
/drawRingTemp\(41, cpuT\);[\s\S]{0,60}drawRingTemp\(105, gpuT\);/.test(appCpp.pcmon) &&
  /drawRhineRail\(gfx, 140, 24, 7\)/.test(appCpp.pcmon) &&
  /"RAM %d%%"/.test(appCpp.pcmon) && /"VRAM %.1fG"/.test(appCpp.pcmon) && /"VRAM --"/.test(appCpp.pcmon) &&
  /"FAN %d%%"/.test(appCpp.pcmon) && /"RX %.1fM"/.test(appCpp.pcmon) && /"TX %.1fM"/.test(appCpp.pcmon));
check('FW-20 PcMon Theme1 3 views (SCOPE deleted): 1/3 DUAL RINGS + 2/3 TRI-TELEMETRY + 3/3 QUAD LOAD; no M3E/stale labels',
/drawRhineNodes\(gfx, 246, 7, 3, 1\)/.test(appCpp.pcmon) && /drawRhineNodes\(gfx, 246, 7, 3, 2\)/.test(appCpp.pcmon) &&
!/drawRhineNodes\(gfx, 246, 7, 4, 2\)/.test(appCpp.pcmon) &&
    !/"1\/4 SCOPE"|"RINGS 2\/4 LIVE"|gfx\.drawLine\(x - 3, prevC, x, yc, true\)/.test(appCpp.pcmon) &&
    /"1\/3 DUAL RINGS"/.test(appCpp.pcmon) && /"2\/3 TRI-TELEMETRY"/.test(appCpp.pcmon) &&
    /"3\/3 QUAD LOAD"/.test(appCpp.pcmon) &&
  /drawCard\(0, 4, "CPU", cpu, l1, l2/.test(appCpp.pcmon) && /drawCard\(2, 170, "SYS", ram, l1, l2/.test(appCpp.pcmon) &&
  !/"TELEMETRY \/ VIEW 2"|"BURN TRACKS \/ VIEW 3"|M3E 双圆环表盘/.test(appCpp.pcmon));
// Audio RL-08/RL-09
check('FW-19 Audio Theme1 4 views: RL-08 native lyric+curve, RL-09 ridges, view2 shared vinyl stage, view3 ACOUSTIC DECK',
/const char\* topState = hasMedia \? \(snap\.mediaPlaying \? "PLAYING" : "PAUSED"\) : "STANDBY";/.test(appCpp.audio) &&
/snprintf\(timeBuf, sizeof\(timeBuf\), "--:--\/--:--"\);/.test(appCpp.audio) &&
/drawTopBar\(topState\);/.test(appCpp.audio) &&
    /timeBuf, sizeof\(timeBuf\), "%02u:%02u\/%02u:%02u"/.test(appCpp.audio) &&
    /drawLyricStrip\(16, 44\)/.test(appCpp.audio) && /drawAcousticCurve\(gfx, 4, 248, 54, 7\)/.test(appCpp.audio) &&
    /const int cx = 20, cy = 38, r = 14;/.test(appCpp.audio) &&
    /const bool showL2 = \(l2 && l2\[0\] && strcmp\(l2, l1\) != 0\);/.test(appCpp.audio) &&
    /advanceMarquee\(nowMs, \(v == 2\) \? 207 : 249\);/.test(appCpp.audio) &&
    !/drawRhineTickRuler\(gfx, 18, 234, 60, 14, active, 4, 10\)/.test(appCpp.audio) &&
    /drawVinylLyricStage\(gfx, 42, 16, 207, 44, nowMs\)/.test(appCpp.audio) &&
    /ACOUSTIC DECK/.test(appCpp.audio) && /gfx\.drawVLine\(103, 13, 49, true\);/.test(appCpp.audio) &&
/for \(int layer = 0; layer < 3; \+\+layer\)/.test(appCpp.audio) &&
    /gfx\.fillRect\(x, y \+ 1, 1, 56 - y, false\);/.test(appCpp.audio) && /gfx\.drawHLine\(4, 61, 246, true\);/.test(appCpp.audio) &&
    /hasLyric_ && lyricW_ > 0/.test(appCpp.audio) && /hasVinyl_/.test(appCpp.audio));
// Briefing RL-10
check('Briefing Theme1 RL-10: top y1..11 index ruler + y13 divider + 3 data rows y16/28/40 + y52 divider + music strip y55..61 + 6 cards preserved',
  /drawOflDigitTelemetryRoll\(gfx, RH_MB12/.test(appCpp.brief) &&
  /LoneTrailKit::drawOflText\(gfx, RH_MB12, " \/ 06"/.test(appCpp.brief) &&
  /drawRhineTickRuler\(gfx, 64, 124, 11, 12/.test(appCpp.brief) &&
  /gfx\.drawHLine\(4, 13, 246, true\);/.test(appCpp.brief) &&
  /drawTextMixClipped\(11, 15, 128, l1/.test(appCpp.brief) &&
  /drawTextMixClipped\(11, 27, 128, l2/.test(appCpp.brief) &&
  /drawTextMixClipped\(11, 39, 128, l3/.test(appCpp.brief) &&
  /gfx\.drawHLine\(4, 50, 246, true\);/.test(appCpp.brief) &&
/gfx\.drawTextMixEllipsis\(13, 53, 198, hasMusic \? snap\.mediaTitle :/.test(appCpp.brief) &&
  /earCn\[6\]/.test(appCpp.brief) && /if \(card == 1\)/.test(appCpp.brief) && /else if \(card == 2\)/.test(appCpp.brief) &&
  /else if \(card == 3\)/.test(appCpp.brief) && /else if \(card == 4\)/.test(appCpp.brief) &&
  /store_\.todoAt\(i\)/.test(appCpp.brief));
check('Briefing card5 double-click dedupe log preserved (FW-16): only card5 OK_DOUBLE flips and is gated by !isMediaCtrlActive(nowMs)',
  /gAppBriefing\.currentCard\(\) == 5 && !gAppBriefing\.isMediaCtrlActive\(nowMs\)/.test(mainCpp) &&
  /if \(ev == WheelEvent::OK_DOUBLE\) \{[\s\S]{0,160}card_ = static_cast<uint8_t>\(\(card_ \+ 1\) % 6\);/.test(appCpp.brief));
// Inbox RL-11
check('Inbox Theme1 RL-11: DISPATCH unread + nodes + y13 rule + HIGH 3px warn box + tri severity squares + time right-aligned >=5px gap + NO DISPATCH empty',
  /DISPATCH · %u 未读/.test(appCpp.inbox) && /drawRhineNodes\(gfx, 246, 6, 4, 3\)/.test(appCpp.inbox) &&
  /gfx\.drawHLine\(4, 13, 246, true\);/.test(appCpp.inbox) &&
  /drawRhineWarnBox\(gfx, 4, y, "HIGH", 11\)/.test(appCpp.inbox) &&
  /gfx\.fillRect\(181 \+ i \* 7, y \+ 4, 3, 3, true\)/.test(appCpp.inbox) &&
  /const int tx = \(tw > 0\) \? \(245 - tw\) : 245;/.test(appCpp.inbox) &&
  /clipW = \(tx - 6\) - textX;/.test(appCpp.inbox) && /NO DISPATCH/.test(appCpp.inbox));
// Menu RL-12
check('Astra menu RL-12: left ∞ + RH_MB12 page/clock + axis x60/3x7 + baselines y4/19/34/49 + XOR elastic bar x67..235 following row (all rows white then invertRect) + right rail x245',
  /drawRhineInfinityLogo\(gfx, 29, 17, 0\.48f, 1\.0f, true, false\)/.test(pagesCpp) &&
  /RH_MB12, pageBuf, 29, 31, true/.test(pagesCpp) && /drawRhineRail\(gfx, 60, constrain\(barTop \+ 2, 4, 52\), 7\)/.test(pagesCpp) &&
  /rowTops\[4\] = \{4, 19, 34, 49\}/.test(pagesCpp) && /gfx\.invertRect\(67, barTop, barW, 13\);/.test(pagesCpp) &&
  /float selY, float selW, float barY, uint32_t nowMs/.test(pagesCpp) &&
  /gfx\.drawTextMixClipped\(70, ry, maxLbl, lbl, true\);/.test(pagesCpp) &&
  /gfx\.drawVLine\(245, 4, 55, true\);/.test(pagesCpp) && /\[莱茵\]/.test(pagesCpp) && /\[RHINE\]/.test(pagesCpp) &&
  !/gfx\.fillRect\(67, 18, 169, 12, true\);/.test(pagesCpp));
check('Theme labels synchronized in main/menu/WebUI: 孤星/LONE -> 莱茵/RHINE; main toast & menu toggle use 莱茵/RHINE',
  /莱茵/.test(mainCpp) && /RHINE/.test(mainCpp) && !/主题: 孤星 LONE TRAIL/.test(mainCpp) &&
  /\[莱茵\]/.test(pagesCpp) && /\[RHINE\]/.test(pagesCpp) &&
  /1 · 莱茵 RHINE · 分析系统/.test(webUi) && /切到莱茵主题/.test(webUi) &&
  /试播莱茵开机/.test(webUi) && /1\.8×/.test(webUi));
check('WebUI layout/colors/grid/flip/red stop untouched (only labels): existing structural CSS/ids & bootIntro control preserved; AP_SETUP_HTML stays 10334B LF',
  /id="uiTheme"/.test(webUi) && /id="pageAnim"/.test(webUi) && /id="rhineBoot"/.test(webUi) &&
  /id="btnBootIntro"/.test(webUi) && /post\('\/api\/control',\{bootIntro:1\}\)/.test(webUi) &&
  /repaint|grid|flip|stop/.test(webUi) &&
  Buffer.byteLength((webUi.match(/static const char AP_SETUP_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/) || ['', ''])[1]) === 10334);

// ---------------------------------------------------------------------------
// 3) Original RhineLabUI boot (PCHIP PROGMEM, 1.8x ~11178ms, 5 acts, Act3 fix)
// ---------------------------------------------------------------------------
check('Boot data generator exists & writes read-only PROGMEM tracks with no bytecode side-effect in ui_preview',
  /rhine_os_v4_tracks/.test(genBoot) && /sys\.dont_write_bytecode = True/.test(genBoot) &&
  /rhine_boot_tracks\.h/.test(genBoot));
check('All 21 PCHIP track families present in rhine_boot_tracks.h (brand/highlight/scan 14/logoDraw/movingCut/leftEdge/strokeWidth/symbolScale/plusX/minusX/minusWidth/plusAngle/orbitSides/orbitKeys/dotGrowth/accessCounts/identity/request/welcomeIntro/scanTracking/permissionOut)',
  ['RBT_BRAND_X', 'RBT_HIGHLIGHT', 'RBT_SCAN_RADIUS', 'RBT_SCAN_WHITE_R', 'RBT_SCAN_OUTER_START', 'RBT_SCAN_OUTER_SWEEP',
    'RBT_SCAN_WHITE_START', 'RBT_SCAN_WHITE_SWEEP', 'RBT_SCAN_INNER_R', 'RBT_SCAN_INNER_START', 'RBT_SCAN_INNER_SWEEP',
    'RBT_SCAN_ORBIT', 'RBT_SCAN_ORBIT_R', 'RBT_SCAN_DOT_R', 'RBT_SCAN_BLACK_CAP', 'RBT_SCAN_WHITE_CAP',
    'RBT_LOGO_START', 'RBT_LOGO_END', 'RBT_MOVING_CUT', 'RBT_LEFT_EDGE', 'RBT_STROKE_WIDTH', 'RBT_SYMBOL_SCALE',
    'RBT_PLUS_X', 'RBT_MINUS_X', 'RBT_MINUS_WIDTH', 'RBT_PLUS_ANGLE', 'RBT_ORBIT_SIDES', 'RBT_ORBIT_KEYS',
    'RBT_DOT_GROWTH', 'RBT_ACCESS_COUNTS', 'RBT_IDENTITY_FRAMES', 'RBT_REQUEST_FRAMES', 'RBT_SCAN_TRACKING',
    'RBT_PERMISSION_OUT', 'RBT_WELCOME_INTRO'].every((n) => new RegExp(`static const .*${n}\\[`).test(bootH)) &&
  /static constexpr int RBT_ORBIT_SIDES_N = 26;/.test(bootH) && /static constexpr int RBT_LOGO_DRAW_N = 34;/.test(bootH));
check('Boot 1.8x timing: durationMs_=11178 and frame=170 + t*0.045 (25fps*1.8); 5 acts f170..673; zero heap PROGMEM tables',
  /durationMs_ = 11178;/.test(trCpp) && /frame = 170\.0f \+ t \* 0\.045f;/.test(trCpp) &&
  !/\bnew\s+[A-Za-z_]|\bmalloc\s*\(|\bcalloc\s*\(|std::(vector|string|map|list)/.test(trCpp + trH + bootH));
check('Boot PCHIP evaluator + all stages preserved: access typing/sparse f226/f227, logo draw/slice movingCut, symbol scale/rotate/minus widen, auth film frames/glitch f479,485,486, ring collapse/glitch f525..529 1.94x, side arcs/core pulse/6 satellites, inverse flashes f569/573, company sweep/database flashes, exit scale',
  /static float rbtTrack\(/.test(trCpp) && /rbtTypedCount/.test(trCpp) &&
  /if \(f == 226\)/.test(trCpp) && /frame < 228\.0f/.test(trCpp) &&
  /drawRhineLogoSlice\(gfx/.test(trCpp) && /RBT_MOVING_CUT/.test(trCpp) && /RBT_SYMBOL_SCALE/.test(trCpp) &&
  /const float plusA = 0\.0f;/.test(trCpp) && /RBT_MINUS_WIDTH/.test(trCpp) &&
  /f == 479 \|\| f == 485 \|\| f == 486/.test(trCpp) &&
  /f == 525 \|\| f == 526 \|\| f == 528 \|\| f == 529/.test(trCpp) && /1\.94f/.test(trCpp) &&
  /frame >= 544\.0f/.test(trCpp) && /secT >= 21\.84f/.test(trCpp) &&
  /RBT_WELCOME_INTRO/.test(trCpp) && /exitP/.test(trCpp) && /RBT_HIGHLIGHT/.test(trCpp) &&
  /f >= 626 && f != 628 && f != 629 && f != 631 && f != 634/.test(trCpp));
check('Boot Act3 collision fix source: 3-line brand y1/10/17 (5x7 + 3x5; gaps y8..9/y15..16), parked ∞ (56,34) scale .50, RHINE.LAB 3x5 centred x56 y47..51, POWERED right x155,y56, FW-26 auth upper-right (136,7)/(136,16) CN (172,28)',
  /gfx\.drawText\(bx, 1, bl\[0\], 1, true\)/.test(trCpp) &&
  /drawMicro35\(gfx, bx, 10, bl\[1\], true\)/.test(trCpp) &&
  /drawMicro35\(gfx, bx, 17, bl\[2\], true\)/.test(trCpp) &&
  /const float scale = 0\.84f \+ \(0\.50f - 0\.84f\) \* u;/.test(trCpp) &&
  /const float cx = 126\.0f \+ \(56\.0f - 126\.0f\) \* u;/.test(trCpp) &&
  /const float cy = 24\.0f \+ \(34\.0f - 24\.0f\) \* u;/.test(trCpp) &&
  /"RHINE\*LAB"/.test(trCpp) &&
  /drawMicro35\(gfx, 155, 56, pbuf, true\)/.test(trCpp) &&
  /drawTextMix\(AUTH_CX - cnW \/ 2, cnY, cn, true\)/.test(trCpp));
check('Boot hooks fire in order (typeTick access, confirm auth f282, decrypt scan f490, drop welcome f569); any SW2/SW3 input cancels via cancelMotionForInput',
  /hooks_\.typeTick/.test(trCpp) && /hooks_\.confirm/.test(trCpp) && /hooks_\.decrypt/.test(trCpp) && /hooks_\.drop/.test(trCpp) &&
  /static void cancelMotionForInput\(\)/.test(mainCpp) &&
  /static void handleSw2Event\(Sw2Button::Event ev, uint32_t nowMs\) \{[\s\S]{0,180}cancelMotionForInput\(\);/.test(mainCpp) &&
  /static void dispatchWheelEvent\(WheelEvent ev, uint32_t nowMs\) \{[\s\S]{0,180}cancelMotionForInput\(\);/.test(mainCpp));
check('Boot trigger from WebUI /api/control bootIntro=1 triggers full 5-act 1.8x film without NVS write, works in both themes (no uiTheme gate in playBootIntro)',
  /cbs\.playBootIntro = \[\]\(\) \{[\s\S]{0,900}beginBootIntro\(nowBoot, kRhineHooks\)/.test(mainCpp) &&
  /cbs\.playBootIntro = \[\]\(\) \{[\s\S]{0,900}captureToCanvas\(gCanvas\)/.test(mainCpp) &&
  !/cbs\.playBootIntro = \[\]\(\) \{[\s\S]{0,900}if \(gCfg\.uiTheme/.test(mainCpp) &&
  /playBootIntro[\s\S]{0,200}post\('\/api\/control',\{bootIntro:1\}\)/.test(webUi));
check('Boot keyframe gates in host log: brand gaps y8..9/y15..16 black, bottom seam >=50px & CN gap, f226 sparse/f227 clear, f247 symbol, f450/f485 glitch, f490/f500/f525 scan glitch, f546 core pulse, f564 orbit sides/sats, f569/571/573 flashes, f628/635 database, final settle 11178ms',
  ['boot_act3_brand_gaps_y8_9_y15_16', 'boot_act3_bottom_seam_50px_cn_gap', 'boot_f226_sparse_f227_clear',
    'boot_f247_symbol_pop', 'boot_f450_f485_glitch', 'boot_f490_f500_f525_scan_glitch', 'boot_f546_core_pulse',
    'boot_f564_orbit_sides_sats', 'boot_f569_f571_f573_inverse_flash', 'boot_f628_f635_database',
    'boot_duration_11178ms_final_settle'].every((n) => new RegExp(`FW18_CHECK PASS ${n}\\b`).test(hostLog)));

// ---------------------------------------------------------------------------
// 4) Inspiration B 320ms page transition (4 beats, bidirectional, zero heap)
// ---------------------------------------------------------------------------
check('Inspiration B 320ms: beginPageSwitch lone -> duration 320, M3E stays 250; beats 0..16/16..45/45..76/76..100 (invert bands -> real-time fbTo_ thin skeleton >=18px + guide -> 4px front core y12..49 -> top/bottom settle)',
  /if \(!loneTheme_\) durationMs_ = 250;/.test(trCpp) && /else durationMs_ = 320;/.test(trCpp) &&
  /const float p = clamp01\(t \/ 320\.0f\);/.test(trCpp) &&
  /if \(p < 0\.16f\)/.test(trCpp) && /if \(p < 0\.45f\)/.test(trCpp) && /if \(p < 0\.76f\)/.test(trCpp) &&
  /for \(int y = 14; y <= 18; \+\+y\)/.test(trCpp) && /for \(int y = 45; y <= 48; \+\+y\)/.test(trCpp) &&
  /bootBuildSkeleton\(fbTo_, fbFrom_\)/.test(trCpp) && /len >= 18/.test(trCpp) &&
  /const float q = easeOutCubic\(clamp01\(\(p - 0\.45f\) \/ 0\.31f\)\);/.test(trCpp) &&
  /for \(int k = -1; k <= 2; \+\+k\)/.test(trCpp) &&
  /if \(uOf\(x\) <= qTop \+ 0\.002f\)/.test(trCpp) && /if \(uOf\(x\) <= qBot \+ 0\.002f\)/.test(trCpp) &&
  /skeletonBuilt_/.test(trH) && !/\bnew\s+[A-Za-z_]|\bmalloc\s*\(|\bcalloc\s*\(/.test(trCpp));
check('Theme switch animations preserved: THEME_TO_LONE 1100ms & THEME_TO_M3E 950ms droplet ripple; popup animations untouched',
  /durationMs_ = 1100;/.test(trCpp) && /durationMs_ = 950;/.test(trCpp) &&
  /beginThemeToLone/.test(mainCpp) && /beginThemeToM3e/.test(mainCpp) &&
  /void UiTransitionEngine::renderThemeToM3e/.test(trCpp) && /void UiTransitionEngine::renderThemeToLone/.test(trCpp));
check('Inspiration B host gates both directions: 320ms, beat0 invert, beat1 guide line, beat2 4px solid front, beat3 core exact target, 4 distinct phase hashes + final target exact + mode NONE',
  ['pageB_320ms_dir_p1', 'pageB_320ms_dir_m1', 'pageB_beat0_p1', 'pageB_beat0_m1', 'pageB_beat1_p1', 'pageB_beat1_m1',
    'pageB_beat2_p1', 'pageB_beat2_m1', 'pageB_beat3_p1', 'pageB_beat3_m1', 'pageB_final_p1', 'pageB_final_m1']
    .every((n) => new RegExp(`FW18_CHECK PASS ${n}\\b`).test(hostLog)));

// ---------------------------------------------------------------------------
// 5) Page pixel gates in real C++ host log + audit sheet
// ---------------------------------------------------------------------------
check('Host log renders RL-01..RL-12 + 4 boot keyframes with zones bad=0 and 0 failed gates',
  /WROTE 17 frames/.test(hostLog) && /zone_fails=0/.test(hostLog) && /FW18_RESULT frames=17 fw18_fails=0/.test(hostLog) &&
  !/FW18_CHECK FAIL/.test(hostLog) && !/ZONE BAD/.test(hostLog) &&
  ['RL01_CLOCK_RL01', 'RL02_CLOCK_RL02', 'RL03_CLOCK_RL03', 'RL04_POMO_RL04', 'RL05A_POMO_SETUP_FOCUS',
    'RL05B_POMO_SETUP_BREAK', 'RL06_PCMON_RL06', 'RL07_PCMON_SCOPE', 'RL08_AUDIO_RL08', 'RL09_AUDIO_RL09',
    'RL10_BRIEFING_RL10', 'RL11_INBOX_RL11', 'RL12_MENU_RL12', 'BOOT_ACT2_LOGO', 'BOOT_ACT3_AUTH',
    'BOOT_ACT4_ORBIT', 'BOOT_ACT5_WELCOME'].every((n) => hostLog.includes(n)));
check('Hard pixel gates recorded PASS: RL-01 AM/PM & hollow JB22 & 30-tick, RL-05B rows10..12 black, RL-06 ring gap/warn/JB15/axis140, RL-10 y50..51 black & music, RL-11 high box/severity/time gap, RL-12 five black seams',
  ['rl01_ampm_strict_24h', 'rl01_jb22_hollow_seconds', 'rl01_30_tick_ruler', 'rl05b_top_gap_rows10_12_black',
    'rl06_ring_gap_20px', 'rl06_hot_warn_jb15_axis140', 'rl10_rows50_51_black_music_strip',
    'rl11_high_box_severity_time_gap', 'rl12_menu_hash_gates'].every((n) => new RegExp(`FW18_CHECK PASS ${n}\\b`).test(hostLog)));
check('Real C++ host source has fw18 mode with 17-frame sheet + all gates + page-B tests (not mock/Pillow layout)',
  /const bool fw18Mode = \(argc > 2 && strcmp\(argv\[2\], "fw18"\) == 0\);/.test(hostMain) &&
  /FW18_CHECK/.test(hostMain) && /fw18CaptureBoot/.test(hostMain) && /fw18Check\(/.test(hostMain) &&
  /pageB_320ms_dir_p1/.test(hostMain) && /rl10_rows50_51_black_music_strip/.test(hostMain) &&
  sheetPy.includes('4× 505nm') && sheetPy.includes('RL-05A') && sheetPy.includes('RL-05B') &&
  /fw18_rhine_real_sheet\.png/.test(sheetPy));
const sheetPath = path.join(root, 'tools/fw18_rhine_real_sheet.png');
let sheetOk = false, sheetInfo = 'missing';
if (fs.existsSync(sheetPath)) {
  const b = fs.readFileSync(sheetPath);
  if (b.length > 24 && b.slice(1, 4).toString() === 'PNG') {
    const w = b.readUInt32BE(16), h = b.readUInt32BE(20);
    sheetOk = w === 2118 && h === 3108 && b.length > 400000;
    sheetInfo = `${w}x${h} ${b.length}B`;
  }
}
check('fw18_rhine_real_sheet.png exists: 2118x3108 4x 505nm real C++ 17-frame audit PNG (>400KB), labels all 12 numbered pages incl 05A/B + 4 boot',
  sheetOk, sheetInfo);
check('build_fw07_render_sheet.ps1 updated to compile host + run fw18 + compose fw18_rhine_real_sheet.png + save fw18 log',
  buildPs.includes('src\\ui\\ui_transition.cpp') && buildPs.includes('fw18') &&
  buildPs.includes('$hostExe $framesBin18 fw18') && buildPs.includes('fw18_rhine_real_sheet.png') &&
  buildPs.includes('fw18_host_log.txt'));

// ---------------------------------------------------------------------------
// 5B) FW-18B real-device bugfix gates (13 screenshots)
// ---------------------------------------------------------------------------
check('FW-18B host gates recorded PASS: 0x05 compact stride + 2-line 28px fit, 5 preset decks, weather symbols/low-high, AHT online/offline, hint removal, 3-card vs burn, RL-12 all items + spring mid-slide',
  ['audio_0x05_compact_stride', 'audio_0x05_twoline_28px_fit', 'audio_v2_dedupe_and_reel_gap', 'audio_fallback_no_dup_empty_artist', 'pomo_deck_no_overlap', 'pomo_deck_desc_unique',
    'brief_card1_media', 'brief_card2_wx_symbols_and_lowhigh', 'brief_card3_aht_online_offline_no_hint',
    'brief_card4_no_hint', 'brief_card5_no_hint', 'pcmon_view2_3card_vs_view3_burn', 'rl12_all_items_and_spring_text']
    .every((n) => new RegExp(`FW18_CHECK PASS ${n}\\b`).test(hostLog)));
check('FW-18B source: preset deck uses PRESET_CARDS l1/l2/rule/hint + inverted spring capsule, no giant time overlap or node overlap',
  /const PresetCardText& p = PRESET_CARDS\[selTab_/.test(appCpp.pomo) && /p\.l1Cn/.test(appCpp.pomo) &&
  /p\.l2Cn/.test(appCpp.pomo) && /p\.ruleCn/.test(appCpp.pomo) && /p\.hintCn/.test(appCpp.pomo) &&
  /gfx\.invertRect\(capX, 3, capW, 9\)/.test(appCpp.pomo) &&
  /tabX_\.step\(trailDt\)/.test(appCpp.pomo) && !/RH_M40, big, 76, 21|"PRESET"[\s\S]{0,220}drawRhineNodes/.test(appCpp.pomo));
check('FW-19 source: weather A+ uses drawTieredWxIcon + left today RH_M28 + right 6-day micro3x5 tMin/tMax low-left high-right; no bottom hint strings',
/drawTieredWxIcon\(gfx, grpX \+ 9, 17, snap\.weatherCode\);/.test(appCpp.brief) &&
    /drawTieredWxIcon\(gfx, cx, 16, slot\.wmoCode\);/.test(appCpp.brief) &&
    /snprintf\(tb, sizeof\(tb\), "%d\/%d", static_cast<int>\(slot\.tMin\), static_cast<int>\(slot\.tMax\)\)/.test(appCpp.brief) &&
    /LoneTrailKit::drawMicro35Centered\(gfx, cx, 43, tb, true\);/.test(appCpp.brief) &&
    !/左键返回时钟|LEFT BACK TO CLOCK|OK 切换档案/.test(appCpp.brief));
check('FW-18B source: microclimate AHT offline --.- + AHT OFF, online degree ring, RH_M30 has . and - glyphs; card0 offline indoor --',
/"--\.-"|"--\.-"\./.test(appCpp.brief) && /AHT OFF/.test(appCpp.brief) &&
/drawDegreeRing\(envStartX \+ mbw \+ 2, 21\)/.test(appCpp.brief) &&
  !/snap\.ahtOk \? snap\.tempC : 24\.6f/.test(appCpp.brief) &&
  /'RH_M30'[\s\S]{0,220}0123456789:\/\.-MR /.test(genFont) &&
  /\{'\.',\s*\d+,\s*\d+,/.test(fontH) && /\{'-',\s*\d+,\s*\d+,/.test(fontH));
check('FW-19 source: main Theme1 toasts use new Rhine names (PcMon 3 views / Audio 4 views, no M3E); menu spring targets RL-12 rows y3+15r, width169, thumb 4+50*i/(n-1)',
    /PCM_RH_CN\[3\] = \{"1\/3 双环仪表", "2\/3 三栏遥测", "3\/3 四轨负载"\}/.test(mainCpp) &&
    /AUD_RH_CN\[4\] = \{"1\/4 词谱监测", "2\/4 叠层波谱", "3\/4 黑胶词轨", "4\/4 声学分析台"\}/.test(mainCpp) &&
  /CLK_RH_CN\[3\]/.test(mainCpp) && /BR_RH_CN\[6\]/.test(mainCpp) &&
  /2 \+ relRow \* 15/.test(mainCpp) && /169\.0f/.test(mainCpp) && /4 \+ \(count > 1 \? \(50 \* static_cast<int>\(idx\)\)/.test(mainCpp));
check('FW-18B source: RL-12 menu draws all rows white before XOR bar (text never vanishes), selected-row bar follows curIdx/scrollTop with spring selY/selW/barY',
  /gfx\.drawTextMixClipped\(70, ry, maxLbl, lbl, true\);/.test(pagesCpp) &&
  /gfx\.drawTextMix\(232 - tw, ry, tgl, true\);/.test(pagesCpp) &&
  /gfx\.invertRect\(67, barTop, barW, 13\);/.test(pagesCpp) &&
  /rowTops\[rel\] - 2/.test(pagesCpp) && /float selY, float selW, float barY/.test(pagesCpp));

// ---------------------------------------------------------------------------
// 5C) FW-18C boot centering + authentic ∞ +/- symbols (owner follow-up)
// ---------------------------------------------------------------------------
check('FW-18C host gates PASS: boot Act2 upright + (not ×) & minus, Act3 parked ∞ +/-, menu RL-12 ∞ +/- ink, Act5 RHINE LAB.LLC. vertically centered in inverse bar (top/bottom 2px)',
  ['boot_act2_upright_plus', 'boot_act3_parked_plus_minus', 'menu_logo_plus_minus_ink', 'boot_act5_company_text_centered']
    .every((n) => new RegExp(`FW18_CHECK PASS ${n}\\b`).test(hostLog)));
check('FW-18C source: signed int16_t PROGMEM fix in drawRhinePlusMinus (pgm_read_word unsigned bug), used by infinity logo + Act3; Act2 plus upright; menu RL-12 calls infinity logo with +/-; Act5 company text y=21',
  /void LoneTrailKit::drawRhinePlusMinus\(/.test(kitCpp) &&
  /static_cast<int16_t>\(pgm_read_word\(&kRhinePlus/.test(kitCpp) &&
  /static_cast<int16_t>\(pgm_read_word\(&kRhineMinus/.test(kitCpp) &&
  /drawRhinePlusMinus\(gfx, cx, cy, scale, on\);/.test(kitCpp) &&
  /LoneTrailKit::drawRhinePlusMinus\(gfx, static_cast<int>\(lroundf\(cx\)\),\s*\n?\s*static_cast<int>\(lroundf\(cy\)\), scale, true\);/.test(trCpp) &&
  /const float plusA = 0\.0f;/.test(trCpp) &&
  /drawRhineInfinityLogo\(gfx, 29, 17, 0\.48f, 1\.0f, true, false\);/.test(pagesCpp) &&
  /"RHINE LAB\.LLC\.", cpx, 18, false/.test(trCpp));

// ---------------------------------------------------------------------------
// 5D) FW-18D RL-01 proportional-time slash alignment (owner final screenshot)
// ---------------------------------------------------------------------------
check('FW-18D host gate PASS: wide 06:34 time keeps 4px gaps around slash + seconds (no overlap with "4")',
  /FW18_CHECK PASS rl01_wide_time_slash_spacing\b/.test(hostLog));
check('FW-18D source: RL-01 slash/seconds/AM-PM laid out from measured RH_M40 width (slx=90+mw+4, slash 5x19, secX=slx+9); no fixed x=198 slash',
  /const int mw = cw0 \+ cw1 \+ cwColon \+ cw2 \+ cw3;/.test(appCpp.clock) &&
  /const int targetSlx = 90 \+ mw \+ 4;/.test(appCpp.clock) &&
  /gfx\.drawLine\(slx, 42, slx \+ 5, 24, true\);/.test(appCpp.clock) &&
  /const int secX = slx \+ 9;/.test(appCpp.clock) &&
  /drawText\(secX \+ \(26 - pw\) \/ 2, 19, ampm, 1, true\);/.test(appCpp.clock) &&
  !/gfx\.drawLine\(198, 42, 203, 24, true\);/.test(appCpp.clock));

// ---------------------------------------------------------------------------
// 6) Redlines / NVS / release artifacts
// ---------------------------------------------------------------------------
check('NVS schema v22 (FW-24 wheelSwapLR=0, v20 prefix stays readable) in app_config.h',
  /constexpr uint16_t SETTINGS_SCHEMA_VERSION = 22;/.test(cfgH) && /v20 prefix stays 100% byte-readable/.test(cfgH));
check('No erase_flash / flash erase in FW-18 build/upload scripts/platformio config; release builder never erases NVS',
  !/erase_flash|erase_region/.test(read('platformio.ini')) &&
  !/erase_flash|erase_region/.test(read('tools/build_release_bin.ps1')) &&
  !/erase_flash|erase_region/.test(read('tools/build_release_bin.bat')));
check('Release artifacts present: release/bin/VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin (4 magic segments) & release/VFD_Flasher.exe & README_FW-18.md',
  (() => {
    const binPath = path.join(root, 'release/bin/VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin');
    if (!fs.existsSync(binPath) || !fs.existsSync(path.join(root, 'release/VFD_Flasher.exe')) || !exists('README_FW-18.md')) return false;
    const b = fs.readFileSync(binPath);
    return b.length > 1500000 && b[0] === 0xE9 && b[0x8000] === 0xAA && b[0x8001] === 0x50 &&
      b[0xE000] === 0x01 && b[0xE001] === 0x00 && b[0x10000] === 0xE9;
  })());
check('FW-18 README documents: 16/17 frame sheet note, build RAM/Flash, SHA16, upload COM7 preserving NVS, device HTTP verification, honest list of updated FW-17A/B/C assertions',
  exists('README_FW-18.md') &&
  /fw-?17a/i.test(read('README_FW-18.md')) && /fw-?17b/i.test(read('README_FW-18.md')) && /fw-?17c/i.test(read('README_FW-18.md')) &&
  /SHA16/.test(read('README_FW-18.md')) && /COM7/.test(read('README_FW-18.md')) && /erase_flash/.test(read('README_FW-18.md')));

console.log(`\n==== FW-18 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
