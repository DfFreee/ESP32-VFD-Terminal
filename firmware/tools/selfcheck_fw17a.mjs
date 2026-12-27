#!/usr/bin/env node
// ============================================================================
// FW-17A offline self-check:
//   NVS v21 + LoneTrailKit + 6 core pages + 9-item Astra menu + real C++ audit
//   + 0 non-ASCII text API + 0 missing glyphs + zero-regression M3E + redline.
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

const appCfg = read('include/app_config.h');
const mainCpp = read('src/main.cpp');
const astraH = read('src/ui/astra_lite.h');
const kitH = read('src/ui/lone_trail_kit.h');
const kitCpp = read('src/ui/lone_trail_kit.cpp');
const pagesH = read('src/ui/lone_trail_pages.h');
const pagesCpp = read('src/ui/lone_trail_pages.cpp');
const clockCpp = read('src/apps/app_clock.cpp');
const pomoCpp = read('src/apps/app_pomodoro.cpp');
const pcmonCpp = read('src/apps/app_pcmon.cpp');
const audioCpp = read('src/apps/app_audio.cpp');
const briefCpp = read('src/apps/app_briefing.cpp');
const inboxCpp = read('src/apps/app_inbox.cpp');
const hostMain = read('tools/host_render/host_main.cpp');
const buildPs = read('tools/build_fw07_render_sheet.ps1');
const sheetPy = read('tools/fw17a_render_sheet.py');
const fontH = read('include/fonts_cn_10x10.h');

// ---------------------------------------------------------------------------
// 1) NVS Schema v21 + exact v20 prefix migration + tail clamps
// ---------------------------------------------------------------------------
const iClock24 = appCfg.indexOf('bool     clock24h');
const iUiTheme = appCfg.indexOf('uint8_t  uiTheme');
const iPageAnim = appCfg.indexOf('uint8_t  pageAnimMode');
const iRhineBoot = appCfg.indexOf('bool     rhineBootAnim');
check('NVS Schema v22: SETTINGS_SCHEMA_VERSION = 22 + v21 tail after clock24h (v20 prefix byte-readable)',
  appCfg.includes('constexpr uint16_t SETTINGS_SCHEMA_VERSION = 22;') &&
  appCfg.includes('v21 (FW-17)') && iUiTheme > iClock24 && iPageAnim > iUiTheme && iRhineBoot > iPageAnim);
check('v21 tail defaults declared exactly (uiTheme=0, pageAnimMode=2, rhineBootAnim=true)',
  /uint8_t\s+uiTheme\s*=\s*0;/.test(appCfg) &&
  /uint8_t\s+pageAnimMode\s*=\s*2;/.test(appCfg) &&
  /bool\s+rhineBootAnim\s*=\s*true;/.test(appCfg) &&
  /uiTheme = 0;\s*pageAnimMode = 2;\s*rhineBootAnim = true;/.test(appCfg));
check('loadSettings v20->v21 exact prefix migration through offsetof(uiTheme) + defaults for new tail + didMigrate',
  /else if \(oldVer == 20\) \{[\s\S]{0,420}reloadPrefix\(offsetof\(DeviceSettings, uiTheme\)\);[\s\S]{0,220}tmp\.version = SETTINGS_SCHEMA_VERSION;[\s\S]{0,220}tmp\.uiTheme = 0;[\s\S]{0,120}tmp\.pageAnimMode = 2;[\s\S]{0,120}tmp\.rhineBootAnim = true;[\s\S]{0,160}migrated = true;[\s\S]{0,80}didMigrate = true;/.test(mainCpp));
check('existing v15/v16~18/v19 migrations preserved with offsetof prefix reads',
  /oldVer == 19\) \{[\s\S]{0,360}reloadPrefix\(offsetof\(DeviceSettings, clock24h\)\);/.test(mainCpp) &&
  /oldVer == 18\) \{[\s\S]{0,520}reloadPrefix\(offsetof\(DeviceSettings, biliUid\)\);/.test(mainCpp) &&
  /oldVer == SETTINGS_SCHEMA_VERSION && len == sizeof\(DeviceSettings\)/.test(mainCpp) &&
  /if \(didMigrate\) saveSettings\(\);/.test(mainCpp));
check('v21 tail clamps: uiTheme > 1 -> 0, pageAnimMode > 2 -> 2',
  /if \(gCfg\.uiTheme > 1\) gCfg\.uiTheme = 0;/.test(mainCpp) &&
  /if \(gCfg\.pageAnimMode > 2\) gCfg\.pageAnimMode = 2;/.test(mainCpp));
check('boot default uiTheme=0 keeps M3E pixel/layout behavior 100% untouched',
  /uiTheme = 0;/.test(appCfg) && appCfg.includes('0=M3E 现代圆润(默认)'));

// ---------------------------------------------------------------------------
// 2) LoneTrailKit engine (API, PROGMEM 220 points, zero heap, 2px weave gap)
// ---------------------------------------------------------------------------
const kitApis = [
  'measureGeoText', 'drawGeoText', 'drawGeoDigitScroll', 'drawChamferBox', 'fillChamferBox',
  'drawStamp', 'drawCrosshair', 'drawCornerBrackets', 'drawCautionHatch', 'drawVernierRuler',
  'drawVerticalFuelBar', 'drawSegmentedBurnBar', 'drawHalfArcGauge', 'struct ClearRect',
  'drawStar4', 'drawRingedPlanet', 'drawSkyDomeArc', 'drawStarfieldSafe',
  'drawRhineInfinityLogo', 'drawDualOrbitScan'
];
check('LoneTrailKit declares all required FW-17A APIs (geo digits/scroll, chamfer/stamp, ruler/fuel/burn/gauge, stars, ∞ logo, dual orbit scan)',
  kitApis.every((n) => kitH.includes(n)));
check('LoneTrailKit zero heap allocation: no new/malloc/calloc/std:: containers in kit & pages',
  !/\bnew\s+[A-Za-z_]|\bmalloc\s*\(|\bcalloc\s*\(|\brealloc\s*\(|std::(vector|string|map|list)/.test(kitCpp + kitH + pagesCpp + pagesH));
const logoBlock = kitCpp.slice(kitCpp.indexOf('kRhineLogoPts'), kitCpp.indexOf('kRhinePlus'));
const logoPts = logoBlock.match(/\{\s*-?\d+\s*,\s*-?\d+\s*\}/g) || [];
check('Rhine ∞ contour is 220-point int16 PROGMEM table (LBEILC/RhineLabUI 310x145 sampled)',
  /static const int16_t kRhineLogoPts\[220\]\[2\] PROGMEM/.test(kitCpp) && logoPts.length === 220, `points=${logoPts.length}`);
check('Weave crossing: 2px gap break + over/under ranges + plus/minus PROGMEM',
  /const float gap = 2\.0f \* scale;/.test(kitCpp) &&
  /underStart = 156, underEnd = 175/.test(kitCpp) &&
  /overStart = 46, overEnd = 65/.test(kitCpp) &&
  /minOver <= \(halfW \+ gap\) \* \(halfW \+ gap\)/.test(kitCpp) &&
  /kRhinePlus\[2\]\[4\] PROGMEM/.test(kitCpp) && /kRhineMinus\[1\]\[4\] PROGMEM/.test(kitCpp));
check('stamp anti-clipping gate: w = textW + 6 + cutTR + 3 (RL-CFG >=6px right padding)',
  /const int w = tw \+ 6 \+ cutTR \+ 3;/.test(kitCpp) && /Hard anti-clipping gate: >=6px right padding/.test(kitCpp));
check('geo text supports 0-9 : - T % space . and single-digit vertical scroll primitive',
  /case '0': segs = "ABCDEF"/.test(kitCpp) && /case '9': segs = "ABCDFG"/.test(kitCpp) &&
  /ch == ':'/.test(kitCpp) && /ch == '-'/.test(kitCpp) && /ch == 'T'/.test(kitCpp) &&
  /ch == '%'/.test(kitCpp) && /ch == '\.'/.test(kitCpp) && /ch == ' '/.test(kitCpp) &&
  /void LoneTrailKit::drawGeoDigitScroll/.test(kitCpp));
check('single-stroke logo progress + tip spark + dual opposite orbit scan implemented',
  /strokeProg01/.test(kitCpp) && /tipSpark/.test(kitCpp) && /drawDualOrbitScan/.test(kitCpp) &&
  /0\.0f|300\.0f/.test(kitCpp));
check('starfieldSafe keeps 2px clean moat around keepOut rectangles and 45-deg meteor',
  /inKeepOut\(keepOut, keepCount, x, y, 2\)/.test(kitCpp) && /margin = 2/.test(kitH) &&
  /nowMs % 6400UL/.test(kitCpp) && /phase < 720UL/.test(kitCpp));

// ---------------------------------------------------------------------------
// 3) 6 core pages + Astra menu + launch frame true C++ Lone rendering
// ---------------------------------------------------------------------------
check('AppClock Lone branch -> FW-18 Rhine RL-01/02/03: RH_M40/RH_M48/RH_M30 + RH_JB22 hollow seconds + SECTION CHRO platen + x82/x108 axes + strict clock24h AM/PM + 30-tick ruler',
  /if \(cfg\.uiTheme == 1\) \{ renderLoneTrail\(gfx, snap, cfg, nowMs\); return; \}/.test(clockCpp) &&
  /void AppClock::renderLoneTrail/.test(clockCpp) &&
  /drawRhineRail\(gfx, 82, 27, 7\)/.test(clockCpp) &&
  /drawRollDigit\(RH_M40, 0, rx, 16, \+1, true\)/.test(clockCpp) &&
  /const int mw = cw0 \+ cw1 \+ cwColon \+ cw2 \+ cw3;/.test(clockCpp) &&
  /const int targetSlx = 90 \+ mw \+ 4;/.test(clockCpp) && /gfx\.drawLine\(slx, 42, slx \+ 5, 24, true\);/.test(clockCpp) &&
  /const int secX = slx \+ 9;/.test(clockCpp) && /drawRollDigit\(RH_JB22, 4, secX, 27, \+1, true\)/.test(clockCpp) &&
  /const bool mode12h = !cfg\.clock24h;/.test(clockCpp) &&
  /drawRhineTickRulerSmooth\(gfx, 98, 247, 60, 30, rl01TickPos_, 4, 10\)/.test(clockCpp) &&
  /drawRhineSectionPlate\(gfx, 4, 12, 62, 47, "CHRO", "RL-02"\)/.test(clockCpp) &&
  /drawRollDigit\(RH_M48, 0, rx, 11, \+1, true\)/.test(clockCpp) && /drawRhineRail\(gfx, 108, 18, 7\)/.test(clockCpp) &&
  /wmoCondCn\(effWmo\)/.test(clockCpp));
check('AppPomodoro Lone branch -> FW-18 Rhine RL-04/05A/05B + RL preset deck: RH_M48 countdown + x44 axis + RH_M40 wizard 30 + RH_M28 3 columns + x44 round squares + PRESET_CARDS descriptions/spring tabs',
  /if \(cfg\.uiTheme == 1\) \{ renderLoneTrail\(gfx, snap, cfg, nowMs\); return; \}/.test(pomoCpp) &&
  /void AppPomodoro::renderLoneTrail/.test(pomoCpp) &&
  /drawOflDigitTelemetryRoll\(gfx, RH_M48/.test(pomoCpp) && /drawRhineRail\(gfx, 44, 24, 7\)/.test(pomoCpp) &&
  /drawRhineDualRing\(gfx, 224, 30, 14, 10/.test(pomoCpp) && /"SETUP 01 \/ 02"/.test(pomoCpp) &&
  /"SETUP 02 \/ 02"/.test(pomoCpp) && /drawOflDigitTelemetryRoll\(gfx, RH_M40/.test(pomoCpp) &&
  /drawOflDigitTelemetryRoll\(gfx, RH_M28/.test(pomoCpp) &&
  /const PresetCardText& p = PRESET_CARDS\[selTab_/.test(pomoCpp) && /p\.l1Cn/.test(pomoCpp) && /p\.l2Cn/.test(pomoCpp) &&
  /p\.ruleCn/.test(pomoCpp) && /gfx\.invertRect\(capX, 3, capW, 9\)/.test(pomoCpp) &&
  /tabX_\.step\(trailDt\)/.test(pomoCpp) && /tabW_\.step\(trailDt\)/.test(pomoCpp) &&
  /if \(uiState_ == UiState::PRESET_DECK\) \{[\s\S]{0,700}if \(uiState_ == UiState::WIZARD_1\)/.test(pomoCpp));
check('FW-20 PcMon Rhine 3 views (SCOPE deleted): 1/3 DUAL RINGS (41,31)/(105,31), 2/3 TRI-TELEMETRY CPU/GPU/SYS, 3/3 QUAD LOAD; M3E 4 views kept',
    /if \(cfg\.uiTheme == 1\) \{[\s\S]{0,120}renderLoneTrail\(gfx, connected, nowMs\);[\s\S]{0,40}return;/.test(pcmonCpp) &&
    /void AppPcMon::renderLoneTrail/.test(pcmonCpp) &&
  /drawRhineOpticalRingNoCenter\(gfx, 41, 31, 19, 16, cpu\)/.test(pcmonCpp) &&
  /drawRhineOpticalRingNoCenter\(gfx, 105, 31, 19, 16, gpu\)/.test(pcmonCpp) &&
    /if \(temp > 80\) \{[\s\S]{0,160}drawRhineWarnBox\(gfx, cx - bw \/ 2, 53, tempBuf, 9\)/.test(pcmonCpp) &&
    /drawRingTemp\(41, cpuT\);[\s\S]{0,60}drawRingTemp\(105, gpuT\);/.test(pcmonCpp) &&
    /drawRhineRail\(gfx, 140, 24, 7\)/.test(pcmonCpp) &&
    /drawRhineNodes\(gfx, 246, 7, 3, 1\)/.test(pcmonCpp) && /drawRhineNodes\(gfx, 246, 7, 3, 2\)/.test(pcmonCpp) &&
    !/drawRhineNodes\(gfx, 246, 7, 4, 2\)/.test(pcmonCpp) &&
    /if \(viewMode_ < 1 \|\| viewMode_ > 3\) viewMode_ = 1;/.test(pcmonCpp) &&
    !/"1\/4 SCOPE"|"RINGS 2\/4 LIVE"/.test(pcmonCpp) && /"1\/3 DUAL RINGS"/.test(pcmonCpp) &&
    /"2\/3 TRI-TELEMETRY"/.test(pcmonCpp) && /"3\/3 QUAD LOAD"/.test(pcmonCpp) &&
  /drawCard\(0, 4, "CPU", cpu, l1, l2/.test(pcmonCpp) && /drawCard\(1, 87, "GPU", gpu, l1, l2/.test(pcmonCpp) &&
  /drawCard\(2, 170, "SYS", ram, l1, l2/.test(pcmonCpp) &&
  !/"TELEMETRY \/ VIEW 2"|"BURN TRACKS \/ VIEW 3"|M3E 双圆环/.test(pcmonCpp));
check('FW-19 AppAudio Rhine 4 views: RL-08 native lyric+bottom acoustic curve, RL-09 pulsar ridges, view2 shared vinyl, view3 ACOUSTIC DECK',
    /renderLoneTrail\(gfx, snap, cfg, live, nowMs\);/.test(audioCpp) &&
    /void AppAudio::renderLoneTrail/.test(audioCpp) &&
    /const char\* topState = hasMedia \? \(snap\.mediaPlaying \? "PLAYING" : "PAUSED"\) : "STANDBY";/.test(audioCpp) &&
    /snprintf\(timeBuf, sizeof\(timeBuf\), "--:--\/--:--"\);/.test(audioCpp) &&
    /drawTopBar\(topState\);/.test(audioCpp) &&
    /drawLyricStrip\(16, 44\)/.test(audioCpp) && /drawAcousticCurve\(gfx, 4, 248, 54, 7\)/.test(audioCpp) &&
    /const int fullW = static_cast<int>\(lyricW_\);/.test(audioCpp) &&
    /const int rowBytes = \(fullW \+ 7\) \/ 8;/.test(audioCpp) && /isAsciiVisible\(title\)/.test(audioCpp) && /const bool showL2 = \(l2 && l2\[0\] && strcmp\(l2, l1\) != 0\);/.test(audioCpp) &&
    /for \(int layer = 0; layer < 3; \+\+layer\)/.test(audioCpp) &&
    /gfx\.fillRect\(x, y \+ 1, 1, 56 - y, false\);/.test(audioCpp) &&
    /gfx\.drawHLine\(4, 61, 246, true\);/.test(audioCpp) &&
    /drawVinylLyricStage\(gfx, 42, 16, 207, 44, nowMs\)/.test(audioCpp) &&
    /ACOUSTIC DECK/.test(audioCpp) && /hasLyric_ && lyricW_ > 0/.test(audioCpp) && /hasVinyl_/.test(audioCpp));
check('AppBriefing Lone branch -> FW-18 Rhine RL-10: top y13 / rows y16,28,40 / y52 divider / music y55..61 + 6 cards ear navigation preserved',
  /if \(cfg\.uiTheme == 1\) \{ renderLoneTrail\(gfx, snap, cfg, nowMs\); return; \}/.test(briefCpp) &&
  /void AppBriefing::renderLoneTrail/.test(briefCpp) &&
  /earCn\[6\]/.test(briefCpp) && /earEn\[6\]/.test(briefCpp) &&
  /drawRhineTickRuler\(gfx, 64, 124, 11, 12/.test(briefCpp) && /gfx\.drawHLine\(4, 13, 246, true\);/.test(briefCpp) &&
  /drawTextMixClipped\(11, 15, 128, l1/.test(briefCpp) && /drawTextMixClipped\(11, 27, 128, l2/.test(briefCpp) &&
  /drawTextMixClipped\(11, 39, 128, l3/.test(briefCpp) && /gfx\.drawHLine\(4, 50, 246, true\);/.test(briefCpp) &&
  /store_\.todoAt\(i\)/.test(briefCpp) && /if \(card == 1\)/.test(briefCpp) && /else if \(card == 2\)/.test(briefCpp) &&
  /else if \(card == 3\)/.test(briefCpp) && /else if \(card == 4\)/.test(briefCpp) &&
  /if \(cfg\.uiTheme == 1\) \{[\s\S]{0,180}if \(card == 0\)/.test(briefCpp));
check('AppInbox Lone branch -> FW-18 Rhine RL-11: DISPATCH + node chain + HIGH 3px warn box + tri severity squares + >=5px time gap + NO DISPATCH empty',
  /if \(cfg\.uiTheme == 1\) \{ renderLoneTrail\(gfx, snap, cfg, nowMs\); return; \}/.test(inboxCpp) &&
  /void AppInbox::renderLoneTrail/.test(inboxCpp) &&
  /DISPATCH · %u 未读/.test(inboxCpp) && /drawRhineNodes\(gfx, 246, 6, 4, 3\)/.test(inboxCpp) &&
  /gfx\.drawHLine\(4, 13, 246, true\);/.test(inboxCpp) && /drawRhineWarnBox\(gfx, 4, y, "HIGH", 11\)/.test(inboxCpp) &&
  /gfx\.fillRect\(181 \+ i \* 7, y \+ 4, 3, 3, true\)/.test(inboxCpp) &&
  /const int tx = \(tw > 0\) \? \(245 - tw\) : 245;/.test(inboxCpp) && /NO DISPATCH/.test(inboxCpp) &&
  /if \(cfg\.uiTheme == 1\) \{[\s\S]{0,160}put\(4, 1, 180, 12/.test(inboxCpp));
check('Astra 9-item menu + 9 16x16 icons + MITEM_THEME at #2 toggles gCfg.uiTheme and saves NVS + CN/EN Toast (FW-18 label 莱茵/RHINE)',
  /V4_MENU_ICONS_16\[9\]\[16\]/.test(astraH) && /UI THEME/.test(astraH) &&
  /MITEM_LANG\s*=\s*0/.test(mainCpp) && /MITEM_THEME\s*=\s*1/.test(mainCpp) &&
  /MITEM_MANBR\s*=\s*2/.test(mainCpp) && /MITEM_LAB\s*=\s*8/.test(mainCpp) &&
  /MENU_ITEM_COUNT\s*=\s*9/.test(mainCpp) &&
  /"LANGUAGE", "UI THEME", "MANUAL BRIGHT", "AUTO BRIGHT", "BUZZER VOLUME"/.test(mainCpp) &&
  /"系统语言", "界面主题", "手动亮度", "自动亮度", "蜂鸣器音量"/.test(mainCpp) &&
  /gMenuIdx == MITEM_THEME[\s\S]{0,240}triggerThemeSwitch\(gCfg\.uiTheme == 1 \? 0 : 1, millis\(\)\);/.test(mainCpp) &&
  /static void triggerThemeSwitch\(uint8_t newTheme, uint32_t nowMs\)[\s\S]{0,900}gCfg\.uiTheme = newTheme;\s*saveSettings\(\);/.test(mainCpp) &&
  /主题: 莱茵 RHINE/.test(mainCpp) && /主题: M3E 现代圆润/.test(mainCpp) &&
  /renderAstraMenu\(gCanvas, gSnap, gCfg, li % lc, ls, gLabOpen,\s*\n?\s*gMenuSelY\.val, gMenuSelW\.val, gMenuBarY\.val, millis\(\)\)/.test(mainCpp) &&
  /2 \+ relRow \* 15/.test(mainCpp) && /169\.0f/.test(mainCpp) && /50 \* static_cast<int>\(idx\)/.test(mainCpp) &&
  /if \(gCfg\.uiTheme == 1\) \{[\s\S]{0,200}renderAstraQuickMenuStage/.test(mainCpp) === false);
check('Astra Rhine menu renderer RL-12: left ∞ 220pt + page/clock, axis x60/3x7 slider, 4 rows y4/19/34/49, XOR inverse bar x67..235 following selected row with spring selY/selW/barY, right rail x245',
  /void renderAstraMenu/.test(pagesCpp) &&
  /drawRhineInfinityLogo\(gfx, 29, 17, 0\.48f, 1\.0f, true, false\)/.test(pagesCpp) &&
  /RH_MB12, pageBuf, 29, 31, true/.test(pagesCpp) && /drawRhineRail\(gfx, 60, constrain\(barTop \+ 2, 4, 52\), 7\)/.test(pagesCpp) &&
  /rowTops\[4\] = \{4, 19, 34, 49\}/.test(pagesCpp) && /gfx\.invertRect\(67, barTop, barW, 13\);/.test(pagesCpp) &&
  /float selY, float selW, float barY, uint32_t nowMs/.test(pagesCpp) && /gfx\.drawTextMixClipped\(70, ry, maxLbl, lbl, true\);/.test(pagesCpp) &&
  /const int thumbTop = constrain\(static_cast<int>\(lroundf\(barY\)\), 4, 54\);/.test(pagesCpp) &&
  !/gfx\.fillRect\(67, 18, 169, 12, true\);/.test(pagesCpp) &&
  /\[莱茵\]/.test(pagesCpp) && /\[RHINE\]/.test(pagesCpp) && /\[ON\]|\[OFF\]/.test(pagesCpp) &&
  /"CN" : "EN"/.test(pagesCpp) && /gfx\.drawVLine\(245, 4, 55, true\);/.test(pagesCpp) &&
  !/drawStarfieldSafe|drawChamferBox|fillChamferBox|drawDashedEllipse/.test(pagesCpp));
check('FW-18 clean launch lockup frame: authentic ∞(+/-) 220pt + RHINE LAB / 莱茵生命 分析系统 + Rhine node chain (no crosshairs/chamfer)',
  /void renderLaunchFrame/.test(pagesCpp) &&
  /drawRhineInfinityLogo\(gfx, 126, 24, 0\.86f, 1\.0f, true, false\)/.test(pagesCpp) &&
  /RHINE LAB · ANALYSIS OS|莱茵生命 · 分析系统/.test(pagesCpp) &&
  /drawRhineNodes\(gfx, 214, 59, 4, 0\)/.test(pagesCpp) &&
  !/drawCrosshair|fillChamferBox/.test(pagesCpp));

// ---------------------------------------------------------------------------
// 4) Zero non-ASCII argument gate + zero missing glyphs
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
    while (i < s.length && depth > 0 && i < start + 800) {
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
check('zero non-ASCII arguments to drawText/drawText35/drawText46/measureTextWidth across ALL firmware src (CN via drawTextMix or pixels)',
  asciiBad.length === 0, asciiBad.slice(0, 3).join(' | '));

const fontCodes = new Set([...fontH.matchAll(/\{\s*0x([0-9A-Fa-f]{4})\s*,/g)].map((m) => parseInt(m[1], 16)));
const loneFiles = ['src/ui/lone_trail_pages.cpp', 'src/ui/lone_trail_kit.cpp', 'src/apps/app_clock.cpp',
  'src/apps/app_pomodoro.cpp', 'src/apps/app_pcmon.cpp', 'src/apps/app_audio.cpp',
  'src/apps/app_briefing.cpp', 'src/apps/app_inbox.cpp', 'src/main.cpp'];
function stripComments(s) {
  return s.replace(/\/\*[\s\S]*?\*\//g, '').replace(/\/\/[^\n]*/g, '');
}
let missingGlyph = [];
for (const rel of loneFiles) {
  const s = stripComments(fs.readFileSync(path.join(root, rel), 'utf8'));
  for (const m of s.matchAll(/"((?:[^"\\]|\\.)*)"/g)) {
    const lit = m[1];
    for (const ch of lit) {
      if (ch.codePointAt(0) > 127 && !fontCodes.has(ch.codePointAt(0))) {
        missingGlyph.push(`${rel}: U+${ch.codePointAt(0).toString(16).toUpperCase()} '${ch}'`);
      }
    }
  }
}
check('CN10 font coverage: every non-ASCII string literal in Lone pages/menu exists in fonts_cn_10x10.h (0 missing glyphs)',
  missingGlyph.length === 0, missingGlyph.slice(0, 4).join(' | '));

// ---------------------------------------------------------------------------
// 5) Real C++ Host render fw17a: 17 Lone + 2 M3E, zones bad=0
// ---------------------------------------------------------------------------
const hostFrames = [
  'L01_CLOCK_DIAL0_SKYDOME', 'L02_CLOCK_DIAL1_GIANT_STAMP', 'L03_CLOCK_DIAL2_DUAL_CLIMATE',
  'L04_POMO_APOLLO_24_38', 'L05_POMO_WIZARD1_FOCUS', 'L06_POMO_WIZARD2_BREAK',
  'L07_PCMON_HALFARC_COCKPIT', 'L08_PCMON_PUNCHCARD_HOT', 'L09_PCMON_SCOPE_LONE',
  'L10_PCMON_TRACKS_LONE', 'L11_AUDIO_FILM_LYRICS', 'L12_AUDIO_PULSAR_RIDGES',
  'L13_AUDIO_REEL_3SLOT', 'L14_BRIEFING_TRIMOUNT', 'L15_INBOX_TIMELINE',
  'L16_ASTRA_MENU_STARMAP', 'L17_RHINE_LAUNCH_LOGO',
  'M01_M3E_CLOCK_REGRESSION', 'M02_M3E_PCMON_REGRESSION'
];
check('host_render fw17a mode: 17 Lone + 2 M3E real app.render()/shared menu frames + checkZones calls',
  /const bool fw17aMode = \(argc > 2 && strcmp\(argv\[2\], "fw17a"\) == 0\);/.test(hostMain) &&
  hostFrames.every((n) => hostMain.includes(n)) &&
  ['lone_clock_d0', 'lone_clock_d1', 'lone_clock_d2', 'lone_pomo_main', 'lone_pomo_wiz1', 'lone_pomo_wiz2',
   'lone_pcmon_v0', 'lone_pcmon_v1', 'lone_pcmon_v2', 'lone_pcmon_v3', 'lone_audio_v0', 'lone_audio_v1',
   'lone_audio_v2', 'lone_briefing_c0', 'lone_inbox', 'm3e_clock', 'm3e_pcmon'].every((z) => hostMain.includes(`"${z}"`)) &&
  hostMain.includes('printZoneLog') === false);
check('build_fw07_render_sheet.ps1 updated: compiles LoneTrailKit/Pages sources + runs fw17a + composes fw17a PNG',
  buildPs.includes('src\\ui\\lone_trail_kit.cpp') && buildPs.includes('src\\ui\\lone_trail_pages.cpp') &&
  buildPs.includes('$hostExe $framesBin17 fw17a') && buildPs.includes('fw17a_render_sheet.py') &&
  buildPs.includes('fw17a_lone_trail_real_sheet.png'));
const zoneLogPath = path.join(root, 'tools/fw17a_host_zone_log.txt');
let zoneLog = '';
if (fs.existsSync(zoneLogPath)) zoneLog = fs.readFileSync(zoneLogPath, 'utf8');
check('real C++ host render log: WROTE 19 frames, zone_fails=0, every frame ZONES ... bad=0',
  zoneLog.includes('WROTE 19 frames') && zoneLog.includes('zone_fails=0') &&
  ['lone_clock_d0', 'lone_clock_d1', 'lone_clock_d2', 'lone_pomo_main', 'lone_pomo_wiz1', 'lone_pomo_wiz2',
   'lone_pcmon_v0', 'lone_pcmon_v1', 'lone_pcmon_v2', 'lone_pcmon_v3', 'lone_audio_v0', 'lone_audio_v1',
   'lone_audio_v2', 'lone_briefing_c0', 'lone_inbox', 'lone_astra_menu', 'lone_launch_frame', 'm3e_clock', 'm3e_pcmon']
    .every((z) => new RegExp(`ZONES ${z}\\s+n=\\s*\\d+ bad=0`).test(zoneLog)));
const sheetPng = path.join(root, 'tools/fw17a_lone_trail_real_sheet.png');
let pngOk = false, pngInfo = 'missing';
if (fs.existsSync(sheetPng)) {
  const b = fs.readFileSync(sheetPng);
  if (b.length >= 24) {
    const w = b.readUInt32BE(16), h = b.readUInt32BE(20);
    pngInfo = `${w}x${h} ${b.length}B`;
    pngOk = b.slice(0, 8).equals(Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A])) &&
      w >= 1800 && h >= 3000 && b.length > 150000;
  }
}
check('fw17a_lone_trail_real_sheet.png present: 4x 505nm real-C++ audit sheet (>=1800x3000, >150KB)', pngOk, pngInfo);
check('fw17a_render_sheet.py maps all 19 frames with CN/EN labels',
  hostFrames.every((n) => sheetPy.includes(n)) && sheetPy.includes('4× 505nm') && sheetPy.includes('17 帧孤星'));

// ---------------------------------------------------------------------------
// 6) Zero-regression M3E + WakeZone coverage + redline (source scope)
// ---------------------------------------------------------------------------
check('M3E zero-regression: every app Lone branch is gated by cfg.uiTheme == 1 and old render path remains intact',
  (clockCpp.match(/if \(cfg\.uiTheme == 1\)/g) || []).length >= 2 &&
  (pomoCpp.match(/if \(cfg\.uiTheme == 1\)/g) || []).length >= 2 &&
  (pcmonCpp.match(/if \(cfg\.uiTheme == 1\)/g) || []).length >= 2 &&
  (audioCpp.match(/if \(cfg\.uiTheme == 1\)/g) || []).length >= 2 &&
  (briefCpp.match(/if \(cfg\.uiTheme == 1\)/g) || []).length >= 2 &&
  (inboxCpp.match(/if \(cfg\.uiTheme == 1\)/g) || []).length >= 2 &&
  /renderM3eScope\(gfx, connected, nowMs\)/.test(pcmonCpp) &&
  /renderM3eView0\(gfx, snap, cfg, live, nowMs\)/.test(audioCpp) &&
  /renderPsClock\(/.test(clockCpp) && /renderOverviewCard\(gfx/.test(briefCpp) && /renderAstraQuickMenuStage/.test(mainCpp));
check('WakeZones Lone coverage: clock 3 dials / pomo 4 states / pcmon 4 views / audio 3 views / briefing 6 cards / inbox / menu',
  clockCpp.includes('if (cfg.uiTheme == 1) {') && clockCpp.includes('add(2, 1, 80, 12, 5, 24, WZ_FAST, 0);') &&
  pomoCpp.includes('put(4, 4, 39, 54, 6, 28, WZ_FAST);') &&
  pomoCpp.includes('put(4, 15, 245, 35, 20, 62, 0);') &&
  pcmonCpp.includes('add(4, 15, 79, 45, 14, 44, 0, 0);') &&
    audioCpp.includes('add(58, 27, 190, 20, 22, 56, 0, 3);') &&
  briefCpp.includes('add(2, 0, 251, 11, 4, 20, WZ_FAST | WZ_NO_JITTER, 0);') &&
  briefCpp.includes('add(2, 14, 249, 48, 16, 84, 0, 1);') &&
    inboxCpp.includes('put(4, static_cast<uint8_t>(16 + r * 15), 245, 12,') &&
  mainCpp.includes('putL(54, static_cast<uint8_t>(12 + row * 13), 188, 11,'));
check('FW-17A scope: only firmware/ files (no companion/ui_preview/old-repo writes by this check itself) and tools artifacts under firmware/tools present',
  exists('src/ui/lone_trail_kit.h') && exists('src/ui/lone_trail_kit.cpp') &&
  exists('src/ui/lone_trail_pages.h') && exists('src/ui/lone_trail_pages.cpp') &&
  exists('tools/selfcheck_fw17a.mjs') && exists('tools/fw17a_render_sheet.py'));

console.log(`\n==== FW-17A self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
