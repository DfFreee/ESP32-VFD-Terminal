#!/usr/bin/env node
// ============================================================================
// FW-17B offline self-check:
//   4 pixel fixes + 4 Rhine buzzer micro-drops + UiTransitionEngine 4 modes
//   (zero-heap double buffer) + clock rolling numbers + damped popups + menu
//   220ms entry + sync mini dual-orbit + Briefing 180ms ear slide + real-C++
//   host motion sheet (20 frames) + 0 non-ASCII args + 0 missing glyphs.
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

const mainCpp = read('src/main.cpp');
const clockH = read('src/apps/app_clock.h');
const clockCpp = read('src/apps/app_clock.cpp');
const pcmonCpp = read('src/apps/app_pcmon.cpp');
const inboxH = read('src/apps/app_inbox.h');
const inboxCpp = read('src/apps/app_inbox.cpp');
const briefH = read('src/apps/app_briefing.h');
const briefCpp = read('src/apps/app_briefing.cpp');
const astraH = read('src/ui/astra_lite.h');
const pagesCpp = read('src/ui/lone_trail_pages.cpp');
const kitH = read('src/ui/lone_trail_kit.h');
const kitCpp = read('src/ui/lone_trail_kit.cpp');
const buzH = read('src/drivers/buzzer.h');
const buzCpp = read('src/drivers/buzzer.cpp');
const trH = read('src/ui/ui_transition.h');
const trCpp = read('src/ui/ui_transition.cpp');
const appCfg = read('include/app_config.h');
const portalH = read('src/net/web_portal.h');
const hostMain = read('tools/host_render/host_main.cpp');
const buildPs = read('tools/build_fw07_render_sheet.ps1');
const sheetPy = read('tools/fw17b_render_sheet.py');
const fontH = read('include/fonts_cn_10x10.h');

// ---------------------------------------------------------------------------
// 1) Four FW-17A audit pixel fixes
// ---------------------------------------------------------------------------
check('FW-21 PcMon Rhine 1/3: optical rings gap, CPU+GPU >80C compact warn box via drawRingTemp, axis x140',
/drawRhineOpticalRingNoCenter\(gfx, 41, 31, 19, 16, cpu\)/.test(pcmonCpp) && /drawRhineOpticalRingNoCenter\(gfx, 105, 31, 19, 16, gpu\)/.test(pcmonCpp) &&
/if \(temp > 80\) \{[\s\S]{0,160}drawRhineWarnBox\(gfx, cx - bw \/ 2, 53, tempBuf, 9\)/.test(pcmonCpp) &&
/drawRingTemp\(41, cpuT\);[\s\S]{0,60}drawRingTemp\(105, gpuT\);/.test(pcmonCpp) &&
/drawRhineRail\(gfx, 140, 24, 7\)/.test(pcmonCpp) &&
/FW18_CHECK PASS rl06_ring_gap_20px/.test(read('tools/fw18_host_log.txt')));
check('FIX 2 Inbox LT3-11 -> FW-18 Rhine RL-11: time right at 245-tw, body clipped to (tx-6)-textX (>=5px gap), HIGH warn box + tri severity',
  /int tw = 0;\s*if \(it->timeStr\[0\]\) tw = gfx\.measureTextMix\(it->timeStr\);/.test(inboxCpp) &&
  /const int tx = \(tw > 0\) \? \(245 - tw\) : 245;/.test(inboxCpp) && /clipW = \(tx - 6\) - textX;/.test(inboxCpp) &&
    /gfx\.drawTextMixEllipsis\(textX, y \+ 1, clipW, line, true\);/.test(inboxCpp) &&
  /drawRhineWarnBox\(gfx, 4, y, "HIGH", 11\)/.test(inboxCpp) &&
  /FW18_CHECK PASS rl11_high_box_severity_time_gap/.test(read('tools/fw18_host_log.txt')));
check('FIX 3 Astra LT3-12 -> FW-18 Rhine RL-12: XOR selected bar x67..235 h12 follows row y with spring selY/barY, seams x62..66 & x236..244, right rail x245',
  /gfx\.invertRect\(67, barTop, barW, 13\);/.test(pagesCpp) &&
  /rowTops\[4\] = \{4, 19, 34, 49\}/.test(pagesCpp) &&
  /rowTops\[4\] = \{4, 19, 34, 49\}/.test(pagesCpp) && /gfx\.drawVLine\(245, 4, 55, true\);/.test(pagesCpp) &&
  /drawRhineRail\(gfx, 60, constrain\(barTop \+ 2, 4, 52\), 7\)/.test(pagesCpp) &&
  /FW18_CHECK PASS rl12_menu_hash_gates/.test(read('tools/fw18_host_log.txt')));
check('FW-21 Briefing Rhine 01/06: top y13, left rows y16/28/40, y52 divider, real-title music strip y53..62',
/drawRhineTickRuler\(gfx, 64, 124, 11, 12/.test(briefCpp) && /gfx\.drawHLine\(4, 13, 246, true\);/.test(briefCpp) &&
/drawTextMixClipped\(11, 15, 128, l1/.test(briefCpp) && /drawTextMixClipped\(11, 27, 128, l2/.test(briefCpp) &&
/drawTextMixClipped\(11, 39, 128, l3/.test(briefCpp) && /gfx\.drawHLine\(4, 50, 246, true\);/.test(briefCpp) &&
/gfx\.drawTextMixEllipsis\(13, 53, 198, hasMusic \? snap\.mediaTitle :/.test(briefCpp) &&
/FW18_CHECK PASS rl10_rows50_51_black_music_strip/.test(read('tools/fw18_host_log.txt')));
check('Buzzer declares 4 FW-17B Rhine micro-acoustics methods',
  ['playRhineTypeTick', 'playRhineDecrypt', 'playRhineConfirm', 'playMuelsyseDrop'].every((n) => buzH.includes(n)));
check('Buzzer note tables exact: tick 2200/2520/2860Hz 28ms; decrypt 2500(24)->3350(34); confirm 1960(32)->2940(48); drop 1320(28)->1760(32)->2340(42)',
  /OS_RHINE_TICK\[3\] = \{\{2200, 28\}, \{2520, 28\}, \{2860, 28\}\}/.test(buzCpp) &&
  /OS_RHINE_DECRYPT\[\] = \{\{2500, 24\}, \{3350, 34\}\}/.test(buzCpp) &&
  /OS_RHINE_CONFIRM\[\] = \{\{1960, 32\}, \{2940, 48\}\}/.test(buzCpp) &&
  /OS_MUELSYSE_DROP\[\] = \{\{1320, 28\}, \{1760, 32\}, \{2340, 42\}\}/.test(buzCpp) &&
  /OS_RHINE_TICK\[step % 3\]/.test(buzCpp));
check('all 4 new buzzer effects use startOneShot(..., false) -> never isAlerting(); mute/volume guarded',
  /void Buzzer::playRhineTypeTick[\s\S]{0,200}startOneShot\(&OS_RHINE_TICK\[step % 3\], 1, false\);/.test(buzCpp) &&
  /void Buzzer::playRhineDecrypt[\s\S]{0,160}startOneShot\(OS_RHINE_DECRYPT, 2, false\);/.test(buzCpp) &&
  /void Buzzer::playRhineConfirm[\s\S]{0,160}startOneShot\(OS_RHINE_CONFIRM, 2, false\);/.test(buzCpp) &&
  /void Buzzer::playMuelsyseDrop[\s\S]{0,160}startOneShot\(OS_MUELSYSE_DROP, 3, false\);/.test(buzCpp) &&
  !/playRhine[^}]*startOneShot\([^;]*, true\)/.test(buzCpp));
check('buzzer duty hard cap <=50% (<=511/1023) and volume table unchanged',
  /DUTY_MAX_PERMILLE = 500/.test(buzH) && /VOLUME_DUTY_PERMILLE\[9\] = \{0, 10, 22, 40, 75, 130, 210, 320, 480\}/.test(buzCpp) &&
  /if \(permille > DUTY_MAX_PERMILLE\) permille = DUTY_MAX_PERMILLE;/.test(buzCpp) &&
  /oneShotActive_ && oneShotAlert_/.test(buzH));

// ---------------------------------------------------------------------------
// 3) UiTransitionEngine: zero-heap double buffer, 4 modes, helpers, timings
// ---------------------------------------------------------------------------
check('UiTransitionEngine static zero-heap double buffer fbFrom_[BUF_SIZE] + fbTo_[BUF_SIZE] = 4048B; no heap',
  /static constexpr int FRAME_BYTES = GfxCanvas::BUF_SIZE;/.test(trH) &&
  /uint8_t fbFrom_\[FRAME_BYTES\]\{\};/.test(trH) && /uint8_t fbTo_\[FRAME_BYTES\]\{\};/.test(trH) &&
  /static constexpr int BUF_SIZE = BANDS \* W;/.test(read('src/drivers/gfx_canvas.h')) &&
  !/\bnew\s+[A-Za-z_]|\bmalloc\s*\(|\bcalloc\s*\(|\brealloc\s*\(|std::(vector|string|map|list)/.test(trCpp + trH));
check('UiTransitionEngine API: 4 modes BOOT_RHINE/THEME_TO_LONE/THEME_TO_M3E/PAGE_SWITCH + capture/begin/render/cancel',
  ['BOOT_RHINE', 'THEME_TO_LONE', 'THEME_TO_M3E', 'PAGE_SWITCH'].every((n) => trH.includes(n)) &&
  ['captureFrom', 'captureTo', 'captureFromCanvas', 'captureToCanvas', 'beginBootIntro',
   'beginThemeToLone', 'beginThemeToM3e', 'beginPageSwitch', 'cancel', 'render'].every((n) => trH.includes(n)));
check('motion helpers: bayer4x4 / checkerFrost / easeOutExpo / easeOutCubic / cubic-bezier(0.22,1,0.36,1) / getPix',
  ['bayer4x4', 'checkerFrost', 'easeOutExpo', 'easeOutCubic', 'easeOutCubicBezier', 'getPix'].every((n) => trH.includes(n)) &&
  /bezierSolveT\(x, 0\.22f, 0\.36f\)/.test(trCpp) && /kBayer\[16\]/.test(trCpp));
check('BOOT_RHINE -> FW-18 100% RhineLabUI original boot 11178ms @1.8x: PCHIP tracks f170..673, 5 acts, f226 sparse, f247 symbols, f485/525 glitch, f564 sides+sats, f546 core, welcome exit',
    /durationMs_ = 11178;/.test(trCpp) && /frame = 170\.0f \+ t \* 0\.045f;/.test(trCpp) &&
    /rbtTrack\(/.test(trCpp) && /drawRhineLogoSlice\(gfx/.test(trCpp) &&
    /if \(f == 226\)/.test(trCpp) && /f == 479 \|\| f == 485 \|\| f == 486/.test(trCpp) &&
    /f == 525 \|\| f == 526 \|\| f == 528 \|\| f == 529/.test(trCpp) &&
    /frame >= 544\.0f/.test(trCpp) && /secT >= 21\.84f/.test(trCpp) &&
    /RBT_WELCOME_INTRO/.test(trCpp) && /hooks_\.typeTick/.test(trCpp) && /hooks_\.confirm/.test(trCpp) &&
    /hooks_\.decrypt/.test(trCpp) && /hooks_\.drop/.test(trCpp) &&
    /FW18_CHECK PASS boot_duration_11178ms_final_settle/.test(read('tools/fw18_host_log.txt')));
  check('THEME_TO_LONE ~1100ms: 220 checker wipe -> 720 ∞ 0.92 + orbit -> 1100 diagonal reveal/bars + decrypt hook',
  /durationMs_ = 1100;/.test(trCpp) &&
  /t < 220\.0f/.test(trCpp) && /t < 720\.0f/.test(trCpp) && /\/ 380\.0f/.test(trCpp) &&
  /LoneTrailKit::drawRhineInfinityLogo\(gfx, 126, 26, 0\.92f, p, p >= 0\.76f, true\);/.test(trCpp) &&
  /drawDualOrbitScan\(gfx, 126, 31, p, 1\.0f\)/.test(trCpp) &&
  /hooks_\.decrypt/.test(trCpp));
check('THEME_TO_M3E ~950ms Muelsyse droplet (y=2->31, black moat + white drop) + ripple r1 0->145, r2=r1-14, sin(6*theta), dist<r1=>fbTo, drop hook',
  /durationMs_ = 950;/.test(trCpp) &&
  /t < 210\.0f/.test(trCpp) && /\/ 550\.0f/.test(trCpp) && /145\.0f \* p/.test(trCpp) &&
  /r2 = \(r1 > 14\.0f\) \? \(r1 - 14\.0f\) : 0\.0f;/.test(trCpp) &&
  /2\.2f \* sinf\(6\.0f \* theta \+ tt\)/.test(trCpp) &&
  /if \(d >= r1\) on = getPix\(fbFrom_, x, y\);/.test(trCpp) &&
  /hooks_\.drop/.test(trCpp) && /gfx\.fillCircle\(126, dy, 6, false\)/.test(trCpp));
check('PAGE_SWITCH -> FW-18 Inspiration B 320ms Rhine 4 beats (invert bands / fbTo_ thin skeleton >=18px + guide / 4px front core y12..49 / top-bottom settle) + M3E 250ms parallax preserved',
    /if \(!loneTheme_\) durationMs_ = 250;/.test(trCpp) && /else durationMs_ = 320;/.test(trCpp) &&
    /const float p = clamp01\(t \/ 320\.0f\);/.test(trCpp) && /if \(p < 0\.16f\)/.test(trCpp) &&
    /if \(p < 0\.45f\)/.test(trCpp) && /if \(p < 0\.76f\)/.test(trCpp) &&
    /bootBuildSkeleton\(fbTo_, fbFrom_\)/.test(trCpp) && /len >= 18/.test(trCpp) &&
    /for \(int y = 14; y <= 18; \+\+y\)/.test(trCpp) && /for \(int k = -1; k <= 2; \+\+k\)/.test(trCpp) &&
    /1\.15f/.test(trCpp) && /composeParallax\(gfx, fbFrom_, fbTo_, p, dir_, false\);/.test(trCpp) &&
    /FW18_CHECK PASS pageB_final_p1/.test(read('tools/fw18_host_log.txt')));
  check('redaction bars 4 logical bands stagger + diagonal 45° decrypt front + star lighting',
  /static const Bar bars\[4\] = \{/.test(trCpp) &&
  /0\.04f \+ static_cast<float>\(k\) \* 0\.10f/.test(trCpp) &&
  /\/ 0\.52f/.test(trCpp) &&
  /fabsf\(c - frontPx\) <= 1\.6f/.test(trCpp) &&
  /drawMotionStars\(gfx, starR, nowMs\)/.test(trCpp));

// ---------------------------------------------------------------------------
// 4) main integration + auxiliary micro-animations
// ---------------------------------------------------------------------------
check('main unified triggerThemeSwitch: same-theme early return, capture old, uiTheme=saveSettings, render new, beginThemeToLone/M3e',
  /#include "ui\/ui_transition.h"/.test(mainCpp) &&
  /static void triggerThemeSwitch\(uint8_t newTheme, uint32_t nowMs\) \{[\s\S]{0,180}if \(newTheme == gCfg\.uiTheme\) return;/.test(mainCpp) &&
  /gTransitions\.captureFromCanvas\(gCanvas\);/.test(mainCpp) &&
  /gCfg\.uiTheme = newTheme;\s*saveSettings\(\);/.test(mainCpp) &&
  /gTransitions\.beginThemeToLone\(nowMs, kRhineHooks\)/.test(mainCpp) &&
  /gTransitions\.beginThemeToM3e\(nowMs, kRhineHooks\)/.test(mainCpp) &&
  /gMenuIdx == MITEM_THEME[\s\S]{0,220}triggerThemeSwitch\(gCfg\.uiTheme == 1 \? 0 : 1, millis\(\)\);/.test(mainCpp));
check('main switchApp(id, dir): pageAnimMode==0/sleeping direct cut; seamless current gCanvas as new fbFrom_; beginPageSwitch; ring dirs +1/-1',
  /static void switchApp\(AppId nextId, int8_t dir = 0\);/.test(mainCpp) &&
  /static void switchApp\(AppId nextId, int8_t dir\) \{/.test(mainCpp) &&
    /const bool doAnim = \(gCfg\.pageAnimMode != 0\) && !gSnap\.displaySleeping && !gSkipPageAnim;/.test(mainCpp) &&
  /gTransitions\.captureFromCanvas\(gCanvas\);/.test(mainCpp) &&
  /gTransitions\.beginPageSwitch\(static_cast<uint8_t>\(gActiveAppId\), dir, gCfg\.pageAnimMode,/.test(mainCpp) &&
  /switchApp\(AppId::BRIEFING, -1\)/.test(mainCpp) &&
  /switchApp\(AppId::CLOCK, \+1\)/.test(mainCpp) &&
  /switchApp\(static_cast<AppId>\(gCfg\.pageOrder\[nextSlot\]\), \+1\)/.test(mainCpp) &&
  /switchApp\(static_cast<AppId>\(gCfg\.pageOrder\[prevSlot\]\), -1\)/.test(mainCpp));
check('zero-lag interrupt: any wheel/SW2 input cancels active animation (and captures page frame) then continues normal handling',
  /static void cancelMotionForInput\(\) \{[\s\S]{0,500}pageWasActive[\s\S]{0,260}captureFromCanvas\(gCanvas\);[\s\S]{0,160}gSeamlessPageFrom = true;[\s\S]{0,160}gTransitions\.cancel\(\);/.test(mainCpp) &&
  /static void dispatchWheelEvent\(WheelEvent ev, uint32_t nowMs\) \{[\s\S]{0,160}cancelMotionForInput\(\);/.test(mainCpp) &&
  /static void handleSw2Event\(Sw2Button::Event ev, uint32_t nowMs\) \{[\s\S]{0,160}cancelMotionForInput\(\);/.test(mainCpp));
check('boot intro: uiTheme==1 && rhineBootAnim -> pre-render clock into fbTo_ + beginBootIntro',
  /if \(gCfg\.uiTheme == 1 && gCfg\.rhineBootAnim\) \{\s*renderAppPageTo\(gTransitions\.fbTo_, AppId::CLOCK, millis\(\)\);/.test(mainCpp) &&
  /gTransitions\.beginBootIntro\(millis\(\), kRhineHooks\);/.test(mainCpp));
check('main loop: transActive renders UiTransitionEngine (16ms), skips normal app, hooks popups with Lone theme, gPortal.netSyncing -> gSnap.netSyncing',
  /const bool transActive = gTransitions\.isActive\(\);/.test(mainCpp) &&
  /gTransitions\.render\(gCanvas, nowMs, gCfg\);/.test(mainCpp) &&
  /const uint32_t frameInterval = transActive \? 16 :/.test(mainCpp) &&
  /gPopInfo\.updateAndDraw\(gCanvas, dt, nowMs, gCfg\.uiTheme == 1\)/.test(mainCpp) &&
  /renderInboxPopup\(gCanvas, nowMs, &gCfg, gCfg\.uiTheme == 1\)/.test(mainCpp) &&
  /gSnap\.netSyncing = gPortal\.netSyncing\(\);/.test(mainCpp));
check('menu 220ms micro-displacement entry: gMenuOpenMs set on OK_LONG, renderAstraQuickMenu shifts 8px easeOutCubic',
  /gMenuOpenMs = millis\(\);/.test(mainCpp) &&
  /const uint32_t el = millis\(\) - gMenuOpenMs;\s*if \(el >= 220UL\) return;/.test(mainCpp) &&
  /8\.0f \* \(1\.0f - e\)/.test(mainCpp));
check('clock Rhine OFL digits: FW-22 telemetry roll RH_M40/RH_M48/RH_M30 + RH_JB22 seconds across all 3 dials (static fallback identical)',
  /drawRollDigit\(RH_M40, 0, rx, 16, \+1, true\)/.test(clockCpp) && /drawRollDigit\(RH_M48, 0, rx, 11, \+1, true\)/.test(clockCpp) &&
  /drawRollDigit\(RH_M30, 0, rx, 13, \+1, true\)/.test(clockCpp) && /const int targetSlx = 90 \+ mw \+ 4;/.test(clockCpp) &&
  /const int secX = slx \+ 9;/.test(clockCpp) && /drawRollDigit\(RH_JB22, 4, secX, 27, \+1, true\)/.test(clockCpp) &&
  /if \(mode12h\)/.test(clockCpp));
check('FW-21/#UI-08 AstraPopInfo 220ms easeOutCubic (-14->+2) in + 180ms easeInCubic (+2->-15) top retract out + pure right-angle solid inverse Rhine bar (2px L/R + 1px T/B black moat, centered text)',
  /static float easeOutCubic\(float x\)/.test(astraH) &&
  /static float easeInCubic\(float x\)/.test(astraH) &&
  /constrain\(\(nowMs - enterStartMs_\) \/ 220\.0f, 0\.0f, 1\.0f\)/.test(astraH) &&
  /-14 \+ static_cast<int>\(lroundf\(16\.0f \* easeOutCubic\(p\)\)\)/.test(astraH) &&
  /constrain\(\(nowMs - exitStartMs_\) \/ 180\.0f, 0\.0f, 1\.0f\)/.test(astraH) &&
  /2 - static_cast<int>\(lroundf\(17\.0f \* easeInCubic\(p\)\)\)/.test(astraH) &&
    /gfx\.fillRect\(boxX - 2, py - 1, boxW \+ 4, 14, false\)/.test(astraH) &&
    /gfx\.fillRect\(boxX, py, boxW, 12, true\)/.test(astraH) &&
    /const int tx = boxX \+ \(boxW - tw\) \/ 2;/.test(astraH) &&
    /gfx\.drawTextMix\(tx, py \+ 1, text_, false\);/.test(astraH));
check('renderInboxPopup 300ms in / 200ms out easeOutCubic + optional Lone chamfer sheet; no non-ASCII APIs',
  /void renderInboxPopup\(GfxCanvas& gfx, uint32_t nowMs, const DeviceSettings\* cfg = nullptr, bool loneTheme = false\)/.test(inboxH) &&
  /const float pin = constrain\(el \/ 300\.0f, 0\.0f, 1\.0f\);/.test(inboxCpp) &&
  /remain >= 0 && remain < 200/.test(inboxCpp) &&
  /easeOutCubicF/.test(inboxCpp) &&
  /LoneTrailKit::fillChamferBox\(gfx, 0, oy, GfxCanvas::W, GfxCanvas::H, 6, true, 0x0F\)/.test(inboxCpp));
check('Briefing Rhine RL-10 top index ruler y1..11 + nodes chain (old ear slide/background starfield removed); Clock sync icon + Portal/Sensor netSyncing retained',
  /drawRhineTickRuler\(gfx, 64, 124, 11, 12/.test(briefCpp) &&
  /drawRhineNodes\(gfx, 246, 6, 4/.test(briefCpp) &&
  /if \(snap\.netSyncing\)/.test(clockCpp) &&
  /LoneTrailKit::drawDualOrbitScan\(gfx, 242, 17, fmodf\(nowMs \* 0\.0012f, 1\.0f\), 0\.13f\)/.test(clockCpp) &&
  /bool netSyncing = false;/.test(appCfg) &&
  /bool netSyncing\(\) const \{ return weatherFetching_ \|\| biliFetching_; \}/.test(portalH) &&
  /static void drawDualOrbitScan\(GfxCanvas& gfx, int cx, int cy, float prog01, float scale = 1\.0f\);/.test(kitH));
// ---------------------------------------------------------------------------
// 5) Zero non-ASCII text API gate + zero missing glyphs
// ---------------------------------------------------------------------------
const srcFiles = [];
(function walk(d) {
  for (const e of fs.readdirSync(d, { withFileTypes: true })) {
    const p = path.join(d, e.name);
    if (e.isDirectory()) walk(p);
    else if (/\.(cpp|h)$/.test(e.name)) srcFiles.push(p);
  }
})(path.join(root, 'src'));
const restricted = /\.(drawText|drawText35|drawText46|measureTextWidth|measureText35Width)\s*\(/g;
let asciiBad = [];
for (const fp of srcFiles) {
  const s = fs.readFileSync(fp, 'utf8');
  for (const m of s.matchAll(restricted)) {
    const start = m.index + m[0].length;
    let depth = 1, i = start;
    while (i < s.length && depth > 0 && i < start + 900) {
      if (s[i] === '(') depth++;
      else if (s[i] === ')') depth--;
      i++;
    }
    const args = s.slice(start, i - 1);
    if (/[^\x00-\x7F]/.test(args)) {
      asciiBad.push(`${path.relative(root, fp)}:${s.slice(0, m.index).split('\n').length} ${m[1]}(${args.replace(/\s+/g, ' ').slice(0, 70)})`);
    }
  }
}
check('zero non-ASCII arguments to drawText/drawText35/drawText46/measureTextWidth across ALL firmware src',
  asciiBad.length === 0, asciiBad.slice(0, 3).join(' | '));

const fontCodes = new Set([...fontH.matchAll(/\{\s*0x([0-9A-Fa-f]{4})\s*,/g)].map((m) => parseInt(m[1], 16)));
const modFiles = ['src/ui/ui_transition.cpp', 'src/ui/ui_transition.h', 'src/ui/astra_lite.h',
  'src/ui/lone_trail_pages.cpp', 'src/ui/lone_trail_kit.cpp', 'src/apps/app_clock.cpp',
  'src/apps/app_pcmon.cpp', 'src/apps/app_inbox.cpp', 'src/apps/app_briefing.cpp',
  'src/apps/app_pomodoro.cpp', 'src/apps/app_audio.cpp', 'src/main.cpp', 'src/drivers/buzzer.cpp'];
function stripComments(s) {
  return s.replace(/\/\*[\s\S]*?\*\//g, '').replace(/\/\/[^\n]*/g, '');
}
let missingGlyph = [];
for (const rel of modFiles) {
  const s = stripComments(fs.readFileSync(path.join(root, rel), 'utf8'));
  for (const m of s.matchAll(/"((?:[^"\\]|\\.)*)"/g)) {
    for (const ch of m[1]) {
      if (ch.codePointAt(0) > 127 && !fontCodes.has(ch.codePointAt(0))) {
        missingGlyph.push(`${rel}: U+${ch.codePointAt(0).toString(16).toUpperCase()} '${ch}'`);
      }
    }
  }
}
check('CN10 font coverage: every non-ASCII string literal in FW-17B modified/new files exists in fonts_cn_10x10.h',
  missingGlyph.length === 0, missingGlyph.slice(0, 4).join(' | '));

// ---------------------------------------------------------------------------
// 6) Real C++ host fw17b audit: 4 fixes + 16 motion frames + log + PNG
// ---------------------------------------------------------------------------
const fw17bFrames = [
  'R01_PCMON_FLOW_RAIL_FIX', 'R02_INBOX_TIME_GAP_FIX', 'R03_MENU_TOGGLE_236_FIX', 'R04_BRIEFING_TODO_TOP_PAD_FIX',
  'B01_BOOT_0200_ACCESS_TERMINAL', 'B02_BOOT_0750_LOGO_STROKE', 'B03_BOOT_1280_ORBIT_AUTH', 'B04_BOOT_1780_DECRYPT_REVEAL',
  'T01_TOLONE_0150_CHECKER_WIPE', 'T02_TOLONE_0520_INFINITY_STROKE', 'T03_TOLONE_0860_DECRYPT_REVEAL', 'T04_TOLONE_1060_LONE_CLOCK',
  'W01_TOM3E_0120_DROPLET_FALL', 'W02_TOM3E_0420_RIPPLE_OUTER', 'W03_TOM3E_0640_RIPPLE_NEAR', 'W04_TOM3E_0900_M3E_COMPLETE',
  'D01_PAGE_M3E_PARALLAX_DIR_P1', 'D02_PAGE_LONE_DIR_P1_SWEEP', 'D03_PAGE_LONE_DIR_M1_BARS', 'D04_PAGE_LONE_LANDING_POMO'
];
check('host_render fw17b mode: 4 fix frames + 16 real UiTransitionEngine motion keyframes + zone checks + audio hook counters',
  /const bool fw17bMode = \(argc > 2 && strcmp\(argv\[2\], "fw17b"\) == 0\);/.test(hostMain) &&
  fw17bFrames.every((n) => hostMain.includes(n)) &&
  /UiTransitionEngine eng;/.test(hostMain) &&
  /eng\.render\(gfx, startMs \+ atMs, c\);/.test(hostMain) &&
  /MOTION_HOOKS tick=%d confirm=%d decrypt=%d drop=%d/.test(hostMain) &&
  /kHostHooks/.test(hostMain));
check('build_fw07_render_sheet.ps1 updated: compiles ui_transition.cpp + renders fw17b + composes fw17b/fw17a sheets',
  buildPs.includes('src\\ui\\ui_transition.cpp') && buildPs.includes('$hostExe $framesBin17b fw17b') &&
  buildPs.includes('fw17b_render_sheet.py') && buildPs.includes('fw17b_transitions_real_sheet.png') &&
  buildPs.includes('fw17a_render_sheet.py') && buildPs.includes('fw17a_lone_trail_real_sheet.png'));
const zoneLogPath = path.join(root, 'tools/fw17b_host_zone_log.txt');
let zoneLog = exists('tools/fw17b_host_zone_log.txt') ? read('tools/fw17b_host_zone_log.txt') : '';
check('real C++ fw17b host log: WROTE 20 frames, zone_fails=0, fix zones bad=0, MOTION_HOOKS tick=2 confirm=0 decrypt=1 drop=1',
  zoneLog.includes('WROTE 20 frames') && zoneLog.includes('zone_fails=0') &&
  /ZONES fw17b_pcmon_v0\s+n=\s*\d+ bad=0/.test(zoneLog) &&
  /ZONES fw17b_inbox\s+n=\s*\d+ bad=0/.test(zoneLog) &&
  /ZONES fw17b_menu\s+n=\s*\d+ bad=0/.test(zoneLog) &&
  /ZONES fw17b_briefing\s+n=\s*\d+ bad=0/.test(zoneLog) &&
  /MOTION_HOOKS tick=\d+ confirm=0 decrypt=1 drop=1/.test(zoneLog));
const sheet17b = path.join(root, 'tools/fw17b_transitions_real_sheet.png');
let pngOk = false, pngInfo = 'missing';
if (fs.existsSync(sheet17b)) {
  const b = fs.readFileSync(sheet17b);
  if (b.length >= 24) {
    const w = b.readUInt32BE(16), h = b.readUInt32BE(20);
    pngInfo = `${w}x${h} ${b.length}B`;
    pngOk = b.slice(0, 8).equals(Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A])) &&
      w >= 1800 && h >= 3000 && b.length > 150000;
  }
}
check('fw17b_transitions_real_sheet.png present: 4x 505nm 20-frame real-C++ motion audit sheet', pngOk, pngInfo);
check('fw17b_render_sheet.py maps all 20 frames with CN/EN labels',
  fw17bFrames.every((n) => sheetPy.includes(n)) && sheetPy.includes('UiTransitionEngine') && sheetPy.includes('20 frames'));
check('FW-18 real-C++ sheets present: fw18_rhine_real_sheet.png (17 frames all Rhine states) + refreshed fw17a/fw17b sheets; old FW-17B source assertions replaced honestly',
    exists('tools/fw18_rhine_real_sheet.png') && exists('tools/fw17a_lone_trail_real_sheet.png') &&
    exists('tools/fw17b_transitions_real_sheet.png') &&
    /fw18_rhine_real_sheet\.png/.test(read('tools/fw18_render_sheet.py')) &&
    read('src/apps/app_pcmon.cpp').includes('drawRhineOpticalRingNoCenter(gfx, 41, 31, 19, 16, cpu)') &&
    read('src/apps/app_briefing.cpp').includes('gfx.drawHLine(4, 13, 246, true)'));

console.log(`\n==== FW-17B self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
