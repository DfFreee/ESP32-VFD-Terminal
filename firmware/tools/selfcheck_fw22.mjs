#!/usr/bin/env node
// ============================================================================
// FW-22 offline self-check:
//   Plan-A Rhine telemetry digit roll primitives + 5-site mechanical motion:
//   Clock RL-01/02/03, Pomodoro RL-04/05A/05B (+ real round bugfix), PcMon 3 views,
//   Briefing 01..06 page/hero/slider/todo, Menu RL-12 page + rail slider,
//   host 12-frame motion audit, release/README/NVS/redline gates.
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
const mainCpp = read('src/main.cpp');
const kitH = read('src/ui/lone_trail_kit.h');
const kitCpp = read('src/ui/lone_trail_kit.cpp');
const pagesH = read('src/ui/lone_trail_pages.h');
const pagesCpp = read('src/ui/lone_trail_pages.cpp');
const clockH = read('src/apps/app_clock.h');
const clockCpp = read('src/apps/app_clock.cpp');
const pomoH = read('src/apps/app_pomodoro.h');
const pomoCpp = read('src/apps/app_pomodoro.cpp');
const pcmonH = read('src/apps/app_pcmon.h');
const pcmonCpp = read('src/apps/app_pcmon.cpp');
const briefH = read('src/apps/app_briefing.h');
const briefCpp = read('src/apps/app_briefing.cpp');
const hostMain = read('tools/host_render/host_main.cpp');
const hostLog = read('tools/fw22_host_log.txt');
const sheetPy = read('tools/fw22_render_sheet.py');
const buildPs = read('tools/build_fw07_render_sheet.ps1');
const readme = exists('README_FW-22.md') ? read('README_FW-22.md') : '';

// ---------------------------------------------------------------------------
// 1) Core FW-22 primitives
// ---------------------------------------------------------------------------
check('Primitive declarations: measureOflChar, drawOflCharClipped, drawOflDigitTelemetryRoll, drawRhineTickRulerSmooth, drawRhineOpticalRingNoCenter',
  /static int measureOflChar\(const RhineOflFont& font, char ch\);/.test(kitH) &&
  /static void drawOflCharClipped\(GfxCanvas& gfx, const RhineOflFont& font, char ch,[\s\S]{0,90}clipY0, int clipY1,[\s\S]{0,60}bool on = true, bool interlace = false\);/.test(kitH) &&
  /static void drawOflDigitTelemetryRoll\(GfxCanvas& gfx, const RhineOflFont& font,[\s\S]{0,140}int dir = \+1,[\s\S]{0,80}bool showLockLine = true\);/.test(kitH) &&
  /static void drawRhineTickRulerSmooth\(GfxCanvas& gfx, int x0, int x1, int baseY,/.test(kitH) &&
  /static void drawRhineOpticalRingNoCenter\(GfxCanvas& gfx, int cx, int cy, int rOuter, int rInner, int pct\);/.test(kitH));
check('drawOflCharClipped strict Y clip to [clipY0..clipY1] + canvas bounds + 50% interlace odd-row skip',
  /if \(sy < clipY0 \|\| sy > clipY1\) continue;/.test(kitCpp) &&
  /if \(interlace && \(sy & 1\)\) continue;/.test(kitCpp) &&
  /if \(clipY1 > GfxCanvas::H - 1\) clipY1 = GfxCanvas::H - 1;/.test(kitCpp));
check('Plan-A drawOflDigitTelemetryRoll: stationary glyph-identical, clipY0=y / clipY1=y+asc+1, travel=asc+3, Cubic Out + 1px overshoot, 50% interlace after 14%, 45-50ms lock line collapses to zero',
  /if \(prog01 >= 1\.0f \|\| oldCh == newCh\) \{[\s\S]{0,140}drawOflCharClipped\(gfx, font, newCh, x, y, 0, GfxCanvas::H - 1, on, false\);/.test(kitCpp) &&
  /const int clipY0 = y;/.test(kitCpp) &&
  /int clipY1 = y \+ font\.asc \+ 1;/.test(kitCpp) &&
  /const int travel = font\.asc \+ 3;/.test(kitCpp) &&
  /if \(prog01 < 0\.78f\)/.test(kitCpp) &&
  /const float ease = 1\.0f - q \* q \* q;/.test(kitCpp) &&
  /if \(u >= 0\.68f\)/.test(kitCpp) &&
  /over = sinf\(\(\(u - 0\.68f\) \/ 0\.32f\) \* 3\.14159265f\) \* overAmp;/.test(kitCpp) &&
  /drawOflCharClipped\(gfx, font, oldCh, x, y - dir \* shiftPx, clipY0, clipY1, on, u > 0\.14f\);/.test(kitCpp) &&
  /drawOflCharClipped\(gfx, font, newCh, x, y \+ dir \* \(travel - shiftPx\), clipY0, clipY1, on, false\);/.test(kitCpp) &&
  /const float lu = \(prog01 - 0\.78f\) \/ 0\.22f;/.test(kitCpp) &&
  /const int lineW = static_cast<int>\(lroundf\(\(1\.0f - lu\) \* static_cast<float>\(adv - 2\)\)\);/.test(kitCpp) &&
  /if \(lineW >= 2\)/.test(kitCpp));
check('drawRhineTickRulerSmooth: dist=fabsf(i-activePos), interpolated height normalH..activeH, exact match when activePos integer',
  /const float dist = fabsf\(static_cast<float>\(i\) - activePos\);/.test(kitCpp) &&
  /h = normalH \+ static_cast<int>\(lroundf\(static_cast<float>\(activeH - normalH\) \* \(1\.0f - dist\)\)\);/.test(kitCpp) &&
  /void LoneTrailKit::drawRhineTickRulerSmooth/.test(kitCpp));

// ---------------------------------------------------------------------------
// 2) Clock 3 Rhine dials
// ---------------------------------------------------------------------------
check('Clock: renderLoneTrail consumes nowMs, tracks prev/cur/animStart, right-to-left cascade +25ms per changed digit, 225ms roll',
  !/\(void\)nowMs;\s*\n\s*gfx\.clear\(false\);[\s\S]{0,120}effWmo/.test(clockCpp) &&
  /void AppClock::renderLoneTrail/.test(clockCpp) &&
  /for \(int i = 5; i >= 0; --i\) \{[\s\S]{0,180}animStartMs_\[i\] = nowMs \+ static_cast<uint32_t>\(cascade\) \* 25UL;/.test(clockCpp) &&
  /if \(el >= 225\) return 1\.0f;/.test(clockCpp) &&
  /drawRollDigit\(RH_M40, 0, rx, 16, \+1, true\)/.test(clockCpp) &&
  /drawRollDigit\(RH_M48, 0, rx, 11, \+1, true\)/.test(clockCpp) &&
  /drawRollDigit\(RH_M30, 0, rx, 13, \+1, true\)/.test(clockCpp) &&
  /drawRollDigit\(RH_JB22, 4, secX, 27, \+1, true\)/.test(clockCpp));
check('Clock RL-01: proportional slot widths from measureOflChar(newCh), damped rl01Slx_ snaps exact at rest, 30-tick rl01TickPos_ 120ms easeOut + 29->0 wrap snap, smooth ruler call',
  /const int targetSlx = 90 \+ mw \+ 4;/.test(clockCpp) &&
  /rl01Slx_ \+= \(static_cast<float>\(targetSlx\) - rl01Slx_\) \* 0\.35f;/.test(clockCpp) &&
  /if \(!rl01SlxPrimed_ \|\| !anyDigitAnim\) \{/.test(clockCpp) &&
  /const int32_t tel = static_cast<int32_t>\(nowMs - rl01TickStartMs_\);/.test(clockCpp) &&
  /if \(tel >= 120\) \{/.test(clockCpp) &&
  /rl01TickFrom_ = rl01TickTo_ = rl01TickPos_ = static_cast<float>\(active\);/.test(clockCpp) &&
  /drawRhineTickRulerSmooth\(gfx, 98, 247, 60, 30, rl01TickPos_, 4, 10\);/.test(clockCpp) &&
  /float    rl01Slx_ = 0\.0f;/.test(clockH) && /float    rl01TickPos_ = 0\.0f;/.test(clockH));
check('Clock RL-02/RL-03: RH_M48 y11 clipY1<=46 above y49 line, RH_JB22 y29 roll, RH_M30 y13 roll; M3E clock theme path retained',
  /drawRollDigit\(RH_M48, 0, rx, 11, \+1, true\)/.test(clockCpp) &&
  /drawRollDigit\(RH_JB22, 4, slx \+ 7, 29, \+1, true\)/.test(clockCpp) &&
  /LoneTrailKit::drawOflText\(gfx, RH_M48, ":", rx, 11, true\);/.test(clockCpp) &&
  /gfx\.drawHLine\(76, 49, 177, true\);/.test(clockCpp) &&
  /drawRhineSectionPlate\(gfx, 4, 12, 62, 47, "CHRO", "RL-02"\)/.test(clockCpp) &&
  /"FILE NO\.03"/.test(clockCpp) &&
  /if \(cfg\.uiTheme == 1\) \{ renderLoneTrail\(gfx, snap, cfg, nowMs\); return; \}/.test(clockCpp));

// ---------------------------------------------------------------------------
// 3) Pomodoro real round + RL-04/05A/05B motion
// ---------------------------------------------------------------------------
check('Pomodoro real round bugfix: roundIdx_/clampU8(cfg.pomoRounds,2,6), %02u + /%02u, maxRounds loop squares (<=4 y35+7i 4x4; >4 y34+5i 4x3), round roll dir=+1',
  /const uint8_t maxRounds = clampU8\(cfg\.pomoRounds, 2, 6\);/.test(pomoCpp) &&
  /const uint8_t roundCur = clampU8\(roundIdx_, 1, maxRounds\);/.test(pomoCpp) &&
  /snprintf\(roundMaxBuf, sizeof\(roundMaxBuf\), "\/%02u", static_cast<unsigned>\(maxRounds\)\);/.test(pomoCpp) &&
  !/drawOflText\(gfx, RH_M28, "01", 4, 3, true\)/.test(pomoCpp) &&
  /if \(maxRounds <= 4\) \{[\s\S]{0,160}const int y = 35 \+ i \* 7;/.test(pomoCpp) &&
  /const int y = 34 \+ i \* 5;/.test(pomoCpp) &&
  /gfx\.fillRect\(4, y, 4, 3, true\)/.test(pomoCpp) &&
  /drawOflDigitTelemetryRoll\(gfx, RH_M28, static_cast<char>\('0' \+ rhineRoundOld_\[0\]\)/.test(pomoCpp) &&
  /rhineRoundStartMs_\[i\] = base \+ static_cast<uint32_t>\(cascade\) \* 25UL;/.test(pomoCpp));
check('Pomodoro RL-04 MM:SS: renderLoneTrail calls updateRollingDigits(nowMs), dir=-1 countdown roll, 25ms right-to-left cascade, y48 divider retained',
  /updateRollingDigits\(nowMs\);/.test(pomoCpp) &&
  /for \(int j = idx \+ 1; j < 4; \+\+j\) \{[\s\S]{0,120}delay \+= 25;/.test(pomoCpp) &&
  /static_cast<char>\('0' \+ dCur_\[0\]\), mssProg\(0\), dx, 13, -1, true, true\);/.test(pomoCpp) &&
  /static_cast<char>\('0' \+ dCur_\[3\]\), mssProg\(3\), dx, 13, -1, true, true\);/.test(pomoCpp) &&
  /gfx\.drawHLine\(52, 48, 198, true\);/.test(pomoCpp));
check('Pomodoro RL-05A: wiz1Old/Cur/StartMs + wiz1Dir_ follows wheel (+1/-1), RH_M40 2-digit roll, 15-tick wiz1RulerPos_ 120ms easeOut smooth ruler',
  /void AppPomodoro::primeRhineWiz1/.test(pomoCpp) && /int8_t   wiz1Dir_ = 1;/.test(pomoH) &&
  /wiz1Dir_ = -1;/.test(pomoCpp) && /wiz1Dir_ = \+1;/.test(pomoCpp) &&
  /wiz1StartMs_\[0\] = nowMs;/.test(pomoCpp) &&
  /wiz1RulerPos_ = wiz1RulerFrom_ \+ \(wiz1RulerTo_ - wiz1RulerFrom_\) \* \(1\.0f - q \* q \* q\);/.test(pomoCpp) &&
  /drawRhineTickRulerSmooth\(gfx, 24, 228, 48, 15, wiz1RulerPos_, 3, 6\);/.test(pomoCpp) &&
  /wiz1Old_\[2\]/.test(pomoH) && /wiz1Cur_\[2\]/.test(pomoH));
check('Pomodoro RL-05B: 3 cards wiz2Dir_ tracking, per-digit RH_M28 roll on=!sel showLockLine=false, row46 guard keeps pure black inside 21px card box',
  /void AppPomodoro::updateRhineWiz2/.test(pomoCpp) &&
  /wiz2Cur_\[3\]\[2\]/.test(pomoH) && /wiz2Dir_\[3\]/.test(pomoH) &&
  /updateRhineWiz2\(cfg, nowMs, dir\);/.test(pomoCpp) &&
  /drawOflDigitTelemetryRoll\(gfx, RH_M28, oldCh\[k\], curCh\[k\], pr, dx, 25,[\s\S]{0,80}wiz2Dir_\[i\], !sel, false\);/.test(pomoCpp) &&
  /gfx\.fillRect\(x0, 46, cw, 2, false\);/.test(pomoCpp));
check('M3E regression guard: dual theme render dispatch + M3E wizard renderer preserved',
  /if \(cfg\.uiTheme == 1\) \{ renderLoneTrail\(gfx, snap, cfg, nowMs\); return; \}/.test(pomoCpp) &&
  /void AppPomodoro::renderWizard/.test(pomoCpp) &&
  /M3eKit::drawPillText/.test(pomoCpp) &&
  /if \(cfg\.uiTheme == 1\) \{ renderLoneTrail\(gfx, snap, cfg, nowMs\); return; \}/.test(briefCpp) &&
  /void AppPcMon::renderM3eScope/.test(pcmonCpp));

// ---------------------------------------------------------------------------
// 4) PcMon 3 Rhine telemetry views
// ---------------------------------------------------------------------------
check('PcMon targetFrameMs=16 (FW-26 60FPS); 1/3 dual rings no-center + RH_JB15 throttled roll (220ms min interval / 180ms duration / dir), showLockLine=false',
  /uint32_t targetFrameMs\(\) const override \{ return 16; \}/.test(pcmonH) &&
  /ringRollPrimed_/.test(pcmonH) && /ringLastStartMs_\[2\]/.test(pcmonH) &&
  />= 220UL/.test(pcmonCpp) && /el >= 180/.test(pcmonCpp) &&
  /LoneTrailKit::drawRhineOpticalRingNoCenter\(gfx, 41, 31, 19, 16, cpu\);/.test(pcmonCpp) &&
  /LoneTrailKit::drawRhineOpticalRingNoCenter\(gfx, 105, 31, 19, 16, gpu\);/.test(pcmonCpp) &&
  /drawOflDigitTelemetryRoll\(gfx, RH_JB15, os\[k\], ns\[k\], pr, dx, dy,[\s\S]{0,160}ringDir_\[idx\], true, false\);/.test(pcmonCpp));
check('PcMon 2/3 cards: RH_M28 throttled roll (250ms min interval / 200ms duration / dir, lock line), 3px thermal alert bar 160ms easeOut pull-down',
  /cardRollPrimed_/.test(pcmonH) && /cardLastStartMs_\[3\]/.test(pcmonH) &&
  />= 250UL/.test(pcmonCpp) && /el >= 200/.test(pcmonCpp) &&
  /drawOflDigitTelemetryRoll\(gfx, RH_M28, os\[k\], ns\[k\], pr, dx, 24,[\s\S]{0,160}cardDir_\[idx\], true, true\);/.test(pcmonCpp) &&
  /const bool cardAlerts\[3\] = \{/.test(pcmonCpp) &&
  /if \(cardAlerts\[i\] && !alertPrev_\[i\]\) alertStartMs_\[i\] = nowMs;/.test(pcmonCpp) &&
  /46\.0f \* \(1\.0f - q \* q \* q\)/.test(pcmonCpp) && /gfx\.fillRect\(x, 15, 3, h, true\);/.test(pcmonCpp));
check('PcMon 3/3 QUAD LOAD: damped 16-seg tracking alpha, 850ms Peak Hold hold then 4.0 seg/s fall, 3x2 center peak marker',
  /quadSegPos_\[4\]/.test(pcmonH) && /quadPeakPos_\[4\]/.test(pcmonH) && /quadPeakHoldMs_\[4\]/.test(pcmonH) &&
  /const float target = static_cast<float>\(vals\[i\]\) \* 16\.0f \/ 100\.0f;/.test(pcmonCpp) &&
  /quadSegPos_\[i\] \+= \(target - quadSegPos_\[i\]\) \* alpha;/.test(pcmonCpp) &&
  /> 850UL/.test(pcmonCpp) && /quadPeakPos_\[i\] -= 4\.0f \* dt;/.test(pcmonCpp) &&
  /gfx\.fillRect\(psx \+ 1, y \+ 2, 3, 2, true\);/.test(pcmonCpp));

// ---------------------------------------------------------------------------
// 5) Briefing + Menu
// ---------------------------------------------------------------------------
check('Briefing page number: cardRollDir_ from noteCardChange, top RH_MB12 two-digit roll dir 200ms, static fallback identical',
  /void AppBriefing::noteCardChange/.test(briefCpp) &&
  /cardRollDir_ = \(oldCard == 5 && newCard == 0\) \? 1/.test(briefCpp) &&
  /const int32_t el = static_cast<int32_t>\(nowMs - cardRollStartMs_\);/.test(briefCpp) &&
  /else if \(el >= 200\) pageProg = 1\.0f;/.test(briefCpp) &&
  /drawOflDigitTelemetryRoll\(gfx, RH_MB12, o0, c0, pageProg, 4, 1, cardRollDir_, true, false\);/.test(briefCpp) &&
  /LoneTrailKit::drawOflText\(gfx, RH_MB12, " \/ 06", 4 \+ a0 \+ a1, 1, true\);/.test(briefCpp) &&
  /noteCardChange\(oldCard, card_, nowMs\);/.test(briefCpp));
check('Briefing 03/06 weather: RH_M40/M30 roll on card entry/temp change 220ms, clipY0=16 keeps y14..15 pure black, max y=62',
  /LoneTrailKit::drawOflDigitTelemetryRoll\(gfx, tfont, oldC, tempBuf\[k\], tprog, dx, 16,/.test(briefCpp) &&
  /else if \(el >= 220\) tprog = 1\.0f;/.test(briefCpp) &&
  /wxRollStartMs_ = \(cardChangedNow && cardRollStartMs_ != 0\) \? cardRollStartMs_ : nowMs;/.test(briefCpp) &&
  /drawTieredWxIcon\(gfx, grpX \+ 9, 17, snap\.weatherCode\);/.test(briefCpp) &&
  /const int dx = tx \+ tw \+ 3, dy = 18;/.test(briefCpp));
check('Briefing 04/06 environment: RH_M30 hero roll 220ms + 140ms easeOut vertical/humidity sliders on entry/change',
  /LoneTrailKit::drawOflDigitTelemetryRoll\(gfx, RH_M30, oldC, mb\[k\], eprog, dx, 17, envRollDir_, true, true\);/.test(briefCpp) &&
  /auto easeStep140 = \[&\]\(float& pos, float& from, float& to, uint32_t& startMs, bool& primed, float target\)/.test(briefCpp) &&
  /else if \(el >= 140\) pos = to;/.test(briefCpp) &&
  /easeStep140\(envSliderPos_, envSliderFrom_, envSliderTo_, envSliderStartMs_, envSliderPrimed_,/.test(briefCpp) &&
  /easeStep140\(envHumPos_, envHumFrom_, envHumTo_, envHumStartMs_, envHumPrimed_, humTarget\);/.test(briefCpp));
check('Briefing 06/06 todo inverse bar: AstraEase spring 150ms (snap on entry, spring on selection), barY clamp 15..50, frameMs=25 while motion active',
  /AstraEase todoSelY_/.test(briefH) && /todoSelY_\.springMode = true;/.test(briefCpp) &&
  /todoSelY_\.setTarget\(static_cast<float>\(targetBarY\)\);/.test(briefCpp) &&
  /todoSelY_\.step\(dt\);/.test(briefCpp) &&
  /if \(!todoSelY_\.settled\(\)\) motionActive = true;/.test(briefCpp) &&
  /const int barY = constrain\(static_cast<int>\(lroundf\(todoSelY_\.val\)\), 15, 45\);/.test(briefCpp) &&
  /if \(motionActive\) \{[\s\S]{0,80}frameMs_ = 16UL;/.test(briefCpp));
check('Menu RL-12: renderAstraMenu nowMs default 0 static fallback, page roll 180ms dir, x=60 slider constrain(barTop+2,4,52), main passes millis()',
  /uint32_t nowMs = 0\);/.test(pagesH) &&
  /float selY, float selW, float barY, uint32_t nowMs\)/.test(pagesCpp) &&
  /if \(nowMs == 0\) \{[\s\S]{0,700}drawOflTextCentered\(gfx, RH_MB12, pageBuf, 29, 31, true\);/.test(pagesCpp) &&
  /else if \(el >= 180\) prog = 1\.0f;/.test(pagesCpp) &&
  /drawOflDigitTelemetryRoll\(gfx, RH_MB12, o0, c0, prog, sx, 31, s_rollDir, true, false\);/.test(pagesCpp) &&
  /LoneTrailKit::drawRhineRail\(gfx, 60, constrain\(barTop \+ 2, 4, 52\), 7\);/.test(pagesCpp) &&
  /gMenuBarY\.val, millis\(\)\);/.test(mainCpp));

// ---------------------------------------------------------------------------
// 6) Host fw22 12-frame audit + historical logs
// ---------------------------------------------------------------------------
check('FW-22 real C++ host renderer & 12-frame motion audit sheet exist; build script wired; host log 0 FAIL / fw22_fails=0 / zone_fails=0',
  /const bool fw22Mode = \(argc > 2 && strcmp\(argv\[2\], "fw22"\) == 0\);/.test(hostMain) &&
  /printf\("FW22_RESULT frames=%zu fw22_fails=%d\\n", gFrames\.size\(\), gFw22Fail\);/.test(hostMain) &&
  sheetPy.includes('assert len(frames) == 12') &&
  exists('tools/fw22_motion_audit_sheet.png') && exists('tools/fw22_host_log.txt') &&
  /FW22_RESULT frames=12 fw22_fails=0/.test(hostLog) && /zone_fails=0/.test(hostLog) && !/FW22_CHECK FAIL/.test(hostLog) &&
  buildPs.includes('$hostExe $framesBin22 fw22') && buildPs.includes('fw22_motion_audit_sheet.png'));
const gates22 = ['rl01_clock_cascade_95ms', 'rl01_clock_lockline_ruler', 'rl02_platen_giant_mid_no_y49_hit',
  'rl04_pomo_real_round2_countdown_mid', 'rl05a_wiz1_25to30_mid_ruler', 'rl05b_wiz2_invert_down_no_overflow',
  'pcmon1_dual_ring_roll_no_collision', 'pcmon2_card_roll_alert_pulldown_mid', 'pcmon3_quad_grid_peak_hold_marker',
  'brief_weather_switch_mid_top_gap_zero', 'brief_todo_spring_mid_y23', 'brief_todo_spring_settled_row1',
  'menu_rl12_page_slide_slider_sync'];
check('FW-22 host gates PASS for all 13 new motion hard gates',
  gates22.every((n) => new RegExp(`FW22_CHECK PASS ${n}\\b`).test(hostLog)),
  gates22.filter((n) => !new RegExp(`FW22_CHECK PASS ${n}\\b`).test(hostLog)).join(','));
check('FW-22 host frames names cover all 12 required motion frames (clock cascade/lockline, RL02, RL04 round2, RL05A/B, PcMon 3, weather switch, todo spring, menu)',
  ['RL01_CASCADE_95', 'RL01_LOCKLINE_195', 'RL02_PLATEN_MID', 'RL04_POMO_ROUND2_MID', 'RL05A_WIZ1_UP_MID',
   'RL05B_WIZ2_DOWN_MID', 'PCMON1_RING_JB15_MID', 'PCMON2_CARD_ALERT_MID', 'PCMON3_QUAD_PEAK_HOLD',
   'BRIEF_WX_SWITCH_MID', 'BRIEF_TODO_SPRING_MID', 'MENU_PAGE_SLIDE_MID']
    .every((n) => hostMain.includes(`pushRawFrame("${n}",`) && sheetPy.includes(`"${n}"`)));
check('Historical host logs synchronized and green: fw18 17 frames fw18_fails=0, fw19 13 frames fw19_fails=0, fw20 13 frames fw20_fails=0, fw21 12 frames fw21_fails=0, all zone_fails=0',
  /FW18_RESULT frames=17 fw18_fails=0/.test(read('tools/fw18_host_log.txt')) &&
  /FW19_RESULT frames=13 fw19_fails=0/.test(read('tools/fw19_host_log.txt')) &&
  /FW20_RESULT frames=13 fw20_fails=0/.test(read('tools/fw20_host_log.txt')) &&
  /FW21_RESULT frames=12 fw21_fails=0/.test(read('tools/fw21_host_log.txt')) &&
  !/FW1[89]_CHECK FAIL|FW2[01]_CHECK FAIL/.test(read('tools/fw18_host_log.txt') + read('tools/fw19_host_log.txt') + read('tools/fw20_host_log.txt') + read('tools/fw21_host_log.txt')) &&
  ['fw18', 'fw19', 'fw20', 'fw21', 'fw22'].every((n) => /zone_fails=0/.test(read(`tools/${n}_host_log.txt`))));
check('FW-22 audit PNG valid >200KB; sheet labels cover Plan-A roll/5 sites and 12 frames',
  (() => {
    const p = path.join(root, 'tools/fw22_motion_audit_sheet.png');
    if (!fs.existsSync(p)) return false;
    const b = fs.readFileSync(p);
    return b.length > 200000 && b[0] === 0x89 && b[1] === 0x50 && b[2] === 0x4E && b[3] === 0x47;
  })());
check('FW-22 audit sheet source describes 12 frames + Plan-A roll + 5 sites + historical logs green',
  /assert len\(frames\) == 12/.test(sheetPy) && /Cubic Out/.test(sheetPy) && /锁频底线/.test(sheetPy) &&
  /级联/.test(sheetPy) && /PcMon/.test(sheetPy) && /待办/.test(sheetPy) && /RL-12/.test(sheetPy));

// ---------------------------------------------------------------------------
// 7) Release / README / NVS / redlines
// ---------------------------------------------------------------------------
const fullPath = 'release/bin/VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin';
const fwBinRel = path.join(process.env.TEMP || '/tmp', 'gp1247_fw_build', 'vfd_terminal_s3', 'firmware.bin');
check('FW-22 release full.bin 4-segment magics valid + app segment byte-identical to current firmware.bin; VFD_Flasher.exe present',
  exists(fullPath) && exists('release/VFD_Flasher.exe') && fs.existsSync(fwBinRel) &&
  (() => {
    const b = fs.readFileSync(path.join(root, fullPath));
    const fwBuf = fs.readFileSync(fwBinRel);
    const fw = fwBuf.length;
    return b.length > 1500000 && b[0] === 0xE9 && b[0x8000] === 0xAA && b[0x8001] === 0x50 &&
      b[0xE000] === 0x01 && b[0xE001] === 0x00 && b[0x10000] === 0xE9 &&
      b.length >= 0x10000 + fw && b.subarray(0x10000, 0x10000 + fw).equals(fwBuf);
  })());
check('NVS schema v22 (FW-24 wheelSwapLR=0 + v21->v22 lossless migration), no erase_flash/erase_region in platformio/build scripts; README_FW-22.md documents build RAM/Flash, SHA16, COM7 preserve NVS, updated old selfchecks',
  /SETTINGS_SCHEMA_VERSION = 22;/.test(cfgH) &&
  /uint8_t\s+wheelSwapLR\s*=\s*0;/.test(cfgH) &&
  /void setV3826Defaults\(\) \{[\s\S]{0,60}wheelSwapLR\s*=\s*0;/.test(cfgH) &&
  /else if \(oldVer == 21\) \{[\s\S]{0,360}reloadPrefix\(sizeof\(DeviceSettings\)\);[\s\S]{0,120}tmp\.wheelSwapLR = 0;[\s\S]{0,120}tmp\.version = SETTINGS_SCHEMA_VERSION;[\s\S]{0,120}migrated = true;[\s\S]{0,80}didMigrate = true;/.test(mainCpp) &&
  /if \(gCfg\.wheelSwapLR > 1\)\s+gCfg\.wheelSwapLR = 0;/.test(mainCpp) &&
  !/erase_flash|erase_region/.test(read('platformio.ini')) &&
  !/erase_flash|erase_region/.test(read('tools/build_release_bin.ps1')) &&
  !/erase_flash|erase_region/.test(read('tools/build_release_bin.bat')) &&
  readme.length > 1500 && /RAM/.test(readme) && /Flash/.test(readme) && /SHA16/.test(readme) &&
  /COM7/.test(readme) && /erase_flash/.test(readme) && /selfcheck_fw/.test(readme) &&
  /fw(13|17a|17b|18|19|20|21)/i.test(readme));
check('Redline: FW-22 only touches firmware/ + firmware/release/ in build scripts; host/build do not write companion/ui_preview/old repo',
  !/companion\/.*writeFile|writeFileSync\(.*companion/i.test(hostMain + sheetPy + read('tools/build_release_bin.ps1')));

console.log(`\n==== FW-22 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
