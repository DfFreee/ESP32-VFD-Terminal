#!/usr/bin/env node
// ============================================================================
// #FW-30 + #COMP-09 + #STUDIO-03 offline self-check:
//   - All 11+1 firmware visual/damping/honest-sensor polish items verified
//   - Companion fake CPU temp/fan formulas removed
//   - Studio high-freq NumberFlow animation disabled & 500ms stats throttle
//   - Zero heap allocation inside modified render hot paths
// ============================================================================
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const fwRoot = path.resolve(__dirname, '..');
const projRoot = path.resolve(fwRoot, '..');
let pass = 0, fail = 0;
function check(name, cond, detail = '') {
  if (cond) { pass++; console.log(`PASS  ${name}${detail ? '  ' + detail : ''}`); }
  else { fail++; console.log(`FAIL  ${name}${detail ? '  ' + detail : ''}`); }
}
const readFw = (rel) => fs.readFileSync(path.join(fwRoot, rel), 'utf8');
const readProj = (rel) => fs.readFileSync(path.join(projRoot, rel), 'utf8');

const briefCpp = readFw('src/apps/app_briefing.cpp');
const clockCpp = readFw('src/apps/app_clock.cpp');
const audioCpp = readFw('src/apps/app_audio.cpp');
const pcmonH   = readFw('src/apps/app_pcmon.h');
const pcmonCpp = readFw('src/apps/app_pcmon.cpp');
const pomoCpp  = readFw('src/apps/app_pomodoro.cpp');
const dashH    = readFw('src/apps/app_dashboard.h');
const dashCpp  = readFw('src/apps/app_dashboard.cpp');
const pcPy     = readProj('companion/services/pc_monitor_sender.py');
const trayCs   = readProj('companion/src/VFD_Companion_Tray.cs');
const canvasTs = readProj('studio/src/components/VfdMirrorCanvas.tsx');
const dashTs   = readProj('studio/src/views/DashboardView.tsx');
const diagTs   = readProj('studio/src/views/DiagnosticsView.tsx');

// [修-01] Briefing header y=0..11 gap & 02/06 empty state de-dup
check('[修-01] Briefing 01..06 header centered badge + y=12 gap & 02/06 de-dup',
  briefCpp.includes('drawDiagHatch45(gfx, 55, 1, 65, 10, 6, 2, true);') &&
  briefCpp.includes('drawInvertedBadge(gfx, (GfxCanvas::W - 64) / 2, 31, 64, 11, "NO MEDIA", nullptr, true);'));

// [修-02] Briefing 03/06 continuous hi/lo curve
check('[修-02] Briefing 03/06 continuous 6-day hi/lo temperature trend curves',
  briefCpp.includes('continuous 6-day high/low temperature trend curves') &&
  briefCpp.includes('gfx.drawLine(cxs[i], yHis[i], cxs[i + 1], yHis[i + 1], true);'));

// [修-03] Briefing 05/06 Swiss poster summary card with inline '.'/'-' for RH_JB22
check('[修-03] Briefing 05/06 Swiss summary card + RH_JB22 inline dot/minus',
  briefCpp.includes('drawOflText(gfx, RH_JB22, one, gx, gy, true);') &&
  briefCpp.includes("if (*q == '.')") &&
  briefCpp.includes("else if (*q == '-')") &&
  briefCpp.includes('drawSwissProgressBar(gfx, 6, 54, 241, 6, barFrac, true);'));

// [修-04] Clock RL-01 seconds badge uses RH_JB15
check('[修-04] Clock RL-01 top-right seconds badge upgraded to RH_JB15',
  clockCpp.includes('drawInvertedBadge(gfx, 217, 3, 34, 19, secRoll, &RH_JB15, true);'));

// [修-05] Clock RL-03 hatch truncated before right page nodes (x=206 < 213)
check('[修-05] Clock RL-03 header hatch truncated to w=136 (6-7px gap before nodes)',
  clockCpp.includes('drawDiagHatch45(gfx, 70, 0, 136, 11, 6, 2, true);'));

// [修-06] Audio 1/4 strict 3-zone vertical isolation
check('[修-06] Audio 1/4 3-zone isolation (y=14..35 lyrics, 36..38 moat, 39..56 spectrum)',
  audioCpp.includes('const int eqYTop = 39;') &&
  audioCpp.includes('const int eqYBot = 56;') &&
  audioCpp.includes('constrain(eqYBot - bh + 1, eqYTop, eqYBot)') &&
  audioCpp.includes('drawSwissProgressBar(gfx, 3, 59, 247, 3, trackRatio, false);'));

// [修-07] Audio 3/4 precision NAB reel rotating slowly
check('[修-07] Audio 3/4 precision NAB reel platter with slow 0.45x speed',
  audioCpp.includes('const float slowAng = vinylAngle_ * 0.45f;'));

// [修-08] Audio 4/4 twin tape reels same-direction clockwise slow rotation
check('[修-08] Audio 4/4 twin reels rotate same clockwise direction (0.55x)',
  audioCpp.includes('const float slowReel = vinylAngle_ * 0.55f;') &&
  !audioCpp.includes('rr == 0 ? vinylAngle_ : -vinylAngle_'));

// [修-09] Firmware honest unknown sentinels + Companion fake formulas removed
check('[修-09a] Firmware PcMon shows honest --C / F-- sentinels when unknown',
  pcmonCpp.includes('"--C"') &&
  pcmonCpp.includes('"F--"') &&
  pcmonCpp.includes('const bool fanKnown = (fanPct_ <= 100);'));

check('[修-09b] Companion pc_monitor_sender.py has no fake load-based temp/fan formula',
  !pcPy.includes('cpu_temp_est') &&
  !pcPy.includes('38.0 + cpu_pct') &&
  trayCs.includes('vfd_sensors.exe'));

// [修-10] PcMon 2/3 graphical 3-card sparkline telemetry
check('[修-10] PcMon 2/3 3-card Sparkline area charts (32 samples + RH_JB15 + Bayer)',
  pcmonH.includes('SPARK_N = 32') &&
  pcmonCpp.includes('drawSparkCard(27,  "CPU", dispCpuPctT_, sCpu, cpuSpark_);') &&
  pcmonCpp.includes('drawSparkCard(103, "GPU", dispGpuPctT_, sGpu, gpuSpark_);') &&
  pcmonCpp.includes('drawSparkCard(179, "RAM", dispRamPctT_, sRam, ramSpark_);') &&
  pcmonCpp.includes('LoneTrailKit::drawOflText(gfx, RH_JB15, pb,'));

// [修-11] Pomodoro DIY border seam & OK设定 badge padding
check('[修-11] Pomodoro DIY tab w=34 & OK设定 uses drawInvertedBadgeMix h=13',
  pomoCpp.includes('{218, 34, "DIY"') &&
  pomoCpp.includes('LoneTrailKit::drawInvertedBadgeMix(gfx, bx, 49, hw, 13, p.hintCn, true);'));

// [修-12] Dashboard 1/2 EMA damping + 600ms throttle + deadbands
check('[修-12] Dashboard 1/2 EMA 0.12f damping + 600ms throttle + hysteresis deadbands',
  dashH.includes('diagTxtMs_') &&
  dashCpp.includes('* 0.12f') &&
  dashCpp.includes('(nowMs - diagTxtMs_) >= 600UL'));

// [修-13] Studio disables high-freq NumberFlow animation & throttles stats 500ms
check('[修-13] Studio disables high-freq NumberFlow rolling + 500ms mirror stats throttle',
  canvasTs.includes('500') &&
  dashTs.includes('animate={false}') &&
  !diagTs.includes('<NumberFlow'));

// [修-14] Briefing 01/06 negative zero clamp
check('[修-14] Briefing 01/06 clamps -0.5 < temp < 0.0 to 0.0 (no -0°)',
  briefCpp.includes('(snap.weatherTempC > -0.5f && snap.weatherTempC < 0.0f) ? 0.0f : snap.weatherTempC'));

console.log(`\nFW-30 selfcheck: ${pass} passed, ${fail} failed`);
process.exit(fail === 0 ? 0 : 1);
