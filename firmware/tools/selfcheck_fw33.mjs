#!/usr/bin/env node
// ============================================================================
// #FW-33 offline self-check:
//   - LoneTrailKit::drawWormDots() supports trailing bool on = true (inverted on=false)
//   - All 7 Rhine sites upgraded to 60FPS 260ms Worm liquid dots:
//       1) AppClock RL-02 / RL-03 (3 dots right-aligned, RL-03 >=6px gap)
//       2) AppPcMon 1/3 (center moat) + 2/3 & 3/3 (right-aligned)
//       3) AppPomodoro Rhine wizard (2 dots)
//       4) AppPomodoro Rhine main timer rounds (constrain(maxRounds, 2, 6))
//       5) AppAudio 1/4..3/4 & 4/4 inverse headers (4 black on=false dots)
//       6) AppDashboard 1/2 (right-aligned) & 2/2 (shortened hatch + black cutout)
//   - Zero leftover drawRhineNodes() calls in business apps
//   - Both M3E sites upgraded:
//       1) AppBriefing::drawPageDots() (6 Worm dots + '>' arrow + 16ms anim frameMs_)
//       2) AppPomodoro M3E WIZARD_1 / WIZARD_2 (2 Worm dots)
// ============================================================================
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const fwRoot = path.resolve(__dirname, '..');
let pass = 0, fail = 0;
function check(name, cond, detail = '') {
  if (cond) { pass++; console.log(`PASS  ${name}${detail ? '  ' + detail : ''}`); }
  else { fail++; console.log(`FAIL  ${name}${detail ? '  ' + detail : ''}`); }
}
const read = (rel) => fs.readFileSync(path.join(fwRoot, rel), 'utf8');

const kitH    = read('src/ui/lone_trail_kit.h');
const kitCpp  = read('src/ui/lone_trail_kit.cpp');
const clockH  = read('src/apps/app_clock.h');
const clockC  = read('src/apps/app_clock.cpp');
const pcmonH  = read('src/apps/app_pcmon.h');
const pcmonC  = read('src/apps/app_pcmon.cpp');
const pomoH   = read('src/apps/app_pomodoro.h');
const pomoC   = read('src/apps/app_pomodoro.cpp');
const audioH  = read('src/apps/app_audio.h');
const audioC  = read('src/apps/app_audio.cpp');
const dashH   = read('src/apps/app_dashboard.h');
const dashC   = read('src/apps/app_dashboard.cpp');
const briefH  = read('src/apps/app_briefing.h');
const briefC  = read('src/apps/app_briefing.cpp');

// 1. Primitive supports inverted on=false without hardcoded true inside drawCrossDot/drawPill
const wormImpl = kitCpp.slice(kitCpp.indexOf('void LoneTrailKit::drawWormDots('));
check('[PR-01] drawWormDots declares bool on = true default and uses `on` for dot & pill',
  /static void drawWormDots\([^)]*bool alignRight = false,\s*bool on = true\);/.test(kitH) &&
  /void LoneTrailKit::drawWormDots\([^)]*bool alignRight,\s*bool on\)/.test(kitCpp) &&
  !wormImpl.includes('gfx.setPixel(cx, cy - 1, true)') &&
  wormImpl.includes('gfx.setPixel(cx, cy - 1, on)'));

// 2. AppClock RL-01 / RL-02 / RL-03 (all 3 Worm dots aligned at y=5, RL-01 badge y=10..32, PM/SEC y=35, netSyncing at (246,56))
const clockDots = (clockC.match(/LoneTrailKit::drawWormDots\(gfx, 248, 5, 3,/g) || []).length;
check('[RH-01] AppClock RL-01/02/03 share 3-dot Worm at y=5; RL-01 badge y=10..32 + label y=35 + no icon overlap',
  clockH.includes('wormPrevDial_') &&
  clockDots === 3 &&
  clockC.includes('constexpr int secBx = 210, secBy = 10, secBw = 42, secBh = 23;') &&
  clockC.includes('drawMicro35Centered(gfx, secBx + secBw / 2, 35,') &&
  clockC.includes('drawDualOrbitScan(gfx, 246, 56,') &&
  !clockC.includes('drawDualOrbitScan(gfx, 233, 35,') &&
  clockC.includes('drawDiagHatch45(gfx, 70, 0, 136, 11, 6, 2, true);'));

// 3. AppPcMon 1/3 (center moat) + 2/3 & 3/3 (right-aligned)
const pcmonDots = (pcmonC.match(/LoneTrailKit::drawWormDots\(/g) || []).length;
check('[RH-02] AppPcMon 1/3, 2/3, 3/3 all use 3-dot Worm indicator',
  pcmonH.includes('wormPrevView_') &&
  pcmonDots === 3 &&
  pcmonC.includes('drawWormDots(gfx, 161, 7, 3,') &&
  (pcmonC.match(/drawWormDots\(gfx, 248, 6, 3,/g) || []).length === 2);

// 4. AppPomodoro Rhine wizard (2 dots) + main timer rounds (2..6 dots)
check('[RH-03] AppPomodoro Rhine wizard uses 2-dot Worm + main timer uses dynamic round Worm dots',
  pomoH.includes('wormWizPrev_') &&
  pomoH.includes('wormRndPrev_') &&
  pomoC.includes('drawWormDots(gfx, 248, 6, 2, static_cast<int>(wormWizFrom_), 0, wizWormP, 12, 1, 3, true, true);') &&
  pomoC.includes('drawWormDots(gfx, 248, 6, 2, static_cast<int>(wormWizFrom_), 1, wizWormP, 12, 1, 3, true, true);') &&
  pomoC.includes('const int rndCount = constrain(static_cast<int>(maxRounds), 2, 6);') &&
  pomoC.includes('drawWormDots(gfx, 248, 6, rndCount,'));

// 5. AppAudio 1/4..3/4 & 4/4 inverse solid banners use black on=false 4-dot Worm
const audioOnFalseCount = (audioC.match(/drawWormDots\([\s\S]*?,\s*false,\s*false\);/g) || []).length;
check('[RH-04] AppAudio 1/4..3/4 & 4/4 inverse headers embed black on=false 4-dot Worm',
  audioH.includes('wormPrevView_') &&
  audioC.includes('drawWormDots(gfx, 153, 6, 4,') &&
  audioC.includes('drawWormDots(gfx, 162, 6, 4,') &&
  audioOnFalseCount === 2);

// 6. AppDashboard 1/2 & 2/2 use 2-dot Worm with shortened hatch + black cutout
check('[RH-05] AppDashboard 1/2 & 2/2 use 2-dot Worm with shortened hatch cutout',
  dashH.includes('wormPrevPage_') &&
  dashC.includes('drawWormDots(gfx, 248, 8, 2,') &&
  dashC.includes('drawWormDots(gfx, 248, 6, 2,') &&
  dashC.includes('drawDiagHatch45(gfx, 155, 0, 61, 12, 6, 2, false);') &&
  dashC.includes('gfx.fillRect(222, 0, 31, 12, false);'));

// 7. Zero leftover drawRhineNodes calls in all business apps
const appFiles = fs.readdirSync(path.join(fwRoot, 'src/apps')).filter((f) => f.endsWith('.cpp') || f.endsWith('.h'));
const leftoverApps = appFiles.filter((f) => read(`src/apps/${f}`).includes('drawRhineNodes'));
check('[CLEAN] Zero leftover drawRhineNodes calls across src/apps/*',
  leftoverApps.length === 0,
  leftoverApps.length ? `leftover=${leftoverApps.join(',')}` : '(all cleared)');

// 8. M3E AppBriefing drawPageDots upgraded to 6-dot Worm + '>' arrow + 16ms anim frameMs_
check('[M3E-01] AppBriefing drawPageDots upgraded to 6-dot Worm + keeps > glyph + 16ms anim',
  briefH.includes('m3eNowMs_') &&
  !briefH.includes('static void drawPageDots(') &&
  briefC.includes('drawWormDots(gfx, 248, 5, 6, fromIdx, toIdx, prog, 6, 1, 2, true, true);') &&
  briefC.includes('gfx.setPixel(252, 4, true);') &&
  briefC.includes('wormDotsAnimating'));

// 9. M3E AppPomodoro WIZARD_1 / WIZARD_2 upgraded to 2-dot Worm
const pomoM3eDots = (pomoC.match(/drawWormDots\(gfx, 248, 7, 2,/g) || []).length;
check('[M3E-02] AppPomodoro M3E WIZARD_1/2 upgraded to 2-dot Worm',
  pomoM3eDots === 2 &&
  !pomoC.includes('M3eKit::drawCircleFill(gfx, 238.0f, 7.0f') &&
  !pomoC.includes('gfx.drawCircle(247, 7, 2, true)'));

console.log(`\nFW-33 selfcheck: ${pass} passed, ${fail} failed`);
process.exit(fail === 0 ? 0 : 1);
