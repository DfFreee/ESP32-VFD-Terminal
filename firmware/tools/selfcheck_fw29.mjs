#!/usr/bin/env node
// ============================================================================
// #FW-29 offline self-check:
//   - Rhine VFD 2.0 Direction A (Swiss Brutalist Split) primitives
//   - All core Rhine pages refactored (Clock A1/RL-02/03, PcMon A2/2-3/3-3,
//     Audio A3/2-4/3-4, Dashboard A4/04B, Pomodoro 05, Briefing header,
//     Inbox banner+hatch, Astra menu Bayer scroll track)
//   - Toast top-edge easeInCubic retract preserved (#UI-08)
//   - Zero heap allocation inside new Swiss primitives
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

const kitH = read('src/ui/lone_trail_kit.h');
const kitCpp = read('src/ui/lone_trail_kit.cpp');
const clockCpp = read('src/apps/app_clock.cpp');
const pcmonCpp = read('src/apps/app_pcmon.cpp');
const audioCpp = read('src/apps/app_audio.cpp');
const dashCpp = read('src/apps/app_dashboard.cpp');
const pomoCpp = read('src/apps/app_pomodoro.cpp');
const briefCpp = read('src/apps/app_briefing.cpp');
const inboxCpp = read('src/apps/app_inbox.cpp');
const pagesCpp = read('src/ui/lone_trail_pages.cpp');
const astraH = read('src/ui/astra_lite.h');

check('LoneTrailKit declares & implements 5 Swiss Brutalist 2.0 primitives (zero heap)',
  kitH.includes('drawDiagHatch45(') &&
  kitH.includes('drawBayer25Rect(') &&
  kitH.includes('drawSwissProgressBar(') &&
  kitH.includes('drawInvertedBadge(') &&
  kitH.includes('drawSwissPosterRail(') &&
  kitCpp.includes('void LoneTrailKit::drawDiagHatch45(') &&
  kitCpp.includes('void LoneTrailKit::drawBayer25Rect(') &&
  kitCpp.includes('void LoneTrailKit::drawSwissProgressBar(') &&
  kitCpp.includes('void LoneTrailKit::drawInvertedBadge(') &&
  kitCpp.includes('void LoneTrailKit::drawSwissPosterRail(') &&
  !/\bnew\b|malloc|String\b/.test(kitCpp.slice(kitCpp.indexOf('#FW-29:'))));

check('Clock RL-01 (A1) & RL-02/03 upgraded to Swiss poster rail + Bayer progress + #FW-22 roll',
  clockCpp.includes('drawSwissPosterRail(gfx, 0, 0, 70, 63, "01", "CHRONO", true);') &&
  clockCpp.includes('drawInvertedBadge(gfx, 217, 4, 33, 18, secRoll, &RH_MB12, true);') &&
  clockCpp.includes('drawSwissProgressBar(gfx, 75, 42, 174, 6, secFrac, true);') &&
  clockCpp.includes('drawOflDigitTelemetryRoll'));

check('PcMon 1/3 (A2), 2/3, 3/3 upgraded to 02 hatch rail + inverse banner + Swiss progress bars',
  pcmonCpp.includes('drawDiagHatch45(gfx, 0, 21, 22, 42, 6, 2, false);') &&
  pcmonCpp.includes('"HOST TELEMETRY"') &&
  pcmonCpp.includes('drawSwissProgressBar(gfx, 60, r.y + 1, 118, 9,'));

check('Audio 1/4 (A3), 2/4, 3/4 upgraded to top inverse banner + hatch badge + Bayer spectrum + y=59..61 bar',
  audioCpp.includes('"ACOUSTIC 03"') &&
  audioCpp.includes('drawDiagHatch45(gfx, 3, 16, 40, 6, 5, 2, false);') &&
  audioCpp.includes('drawBayer25Rect(gfx, 48, eqYBot - 11, 198, 12, true);') &&
  audioCpp.includes('drawSwissProgressBar(gfx, 3, 59, 247, 3, trackRatio, false);'));

check('Dashboard 1/2 (A4) & 2/2 (04B) upgraded to 04 poster rail + ALL OK/CHECK + 2x2 Bayer bars',
  dashCpp.includes('drawSwissPosterRail(gfx, 0, 0, 70, 63, "04", "SYS DIAG", true);') &&
  dashCpp.includes('allOk ? "ALL OK" : "CHECK"') &&
  dashCpp.includes('"04B LD2410D | ONLINE"'));

check('Pomodoro (05), Briefing header (01..06), Inbox banner+hatch, Astra menu Bayer rail wired',
  pomoCpp.includes('drawSwissPosterRail(gfx, 0, 0, 66, 63, "05",') &&
  pomoCpp.includes('drawSwissProgressBar(gfx, 73, 45, 174, 5,') &&
  briefCpp.includes('drawDiagHatch45(gfx, 58, 1, 62, 10, 6, 2, true);') &&
  inboxCpp.includes('"DISPATCH | %u UNREAD"') &&
  inboxCpp.includes('drawDiagHatch45(gfx, 2, y, 4, 11, 4, 2, true);') &&
  pagesCpp.includes('drawBayer25Rect(gfx, 244, 4, 5, 55, true);'));

check('Toast top-edge easeInCubic retract animation preserved (#UI-08)',
  astraH.includes('static float easeInCubic(float x)') &&
  astraH.includes('py = -14 + static_cast<int>(lroundf(16.0f * easeOutCubic(p)));') &&
  astraH.includes('py = 2 - static_cast<int>(lroundf(17.0f * easeInCubic(p)));'));

console.log(`\nFW-29 selfcheck: ${pass} passed, ${fail} failed`);
process.exit(fail === 0 ? 0 : 1);
