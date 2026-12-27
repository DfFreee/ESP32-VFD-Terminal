#!/usr/bin/env node
// ============================================================================
// #FW-31 + #STUDIO-04 offline self-check:
//   - RL-01 top-right seconds badge uses SAME-FAMILY Montserrat RH_M28 + rolling digits
//     strictly clipped inside the solid inverse badge
//   - Briefing header uses true 6-node strip (01/06..06/06) & Clock uses 3-node strip
//   - NVS v22 -> v23 lossless migration (summaryLayout + summaryOrder[4])
//   - 05/06 summary supports 3 layouts (0=dual side-by-side, 1=dual stacked, 2=single hero)
//     and replaces fake /100 bar with true 2/4-segment page indicator bar
//   - HTTP /api/status + /api/settings + USB SET_KV card0..3 wired
//   - Studio LayoutView integrates 3 layout cards + @dnd-kit 4-card drag-sort + inline edit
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

const appCfg   = readFw('include/app_config.h');
const mainCpp  = readFw('src/main.cpp');
const kitH     = readFw('src/ui/lone_trail_kit.h');
const kitCpp   = readFw('src/ui/lone_trail_kit.cpp');
const clockCpp = readFw('src/apps/app_clock.cpp');
const briefCpp = readFw('src/apps/app_briefing.cpp');
const pomoCpp  = readFw('src/apps/app_pomodoro.cpp');
const portal   = readFw('src/net/web_portal.cpp');
const typesTs  = readProj('studio/src/transport/types.ts');
const usbTs    = readProj('studio/src/transport/usbSerialTransport.ts');
const layoutTs = readProj('studio/src/views/LayoutView.tsx');

// [修-01] RL-01 Montserrat RH_M28 rolling seconds badge + clipped roll support
check('[修-01a] LoneTrailKit::drawOflDigitTelemetryRoll supports clipY0Override/clipY1Override',
  kitH.includes('clipY0Override = -1') &&
  kitCpp.includes('const int baseClipY0 = (clipY0Override >= 0) ? clipY0Override : y;'));

check('[修-01b] Clock RL-01 seconds badge uses same-family Montserrat RH_M28 + clipped black roll',
  clockCpp.includes('constexpr int secBx = 210, secBy = 2, secBw = 42, secBh = 23;') &&
  clockCpp.includes('drawRollDigit(RH_M28, 4, sx0, sy, +1, false, false, secBy + 1, secBy + secBh - 2);') &&
  clockCpp.includes('drawRollDigit(RH_M28, 5, sx0 + sAdv0, sy, +1, false, false, secBy + 1, secBy + secBh - 2);') &&
  !clockCpp.includes('&RH_JB15, true'));

// [修-02] True node counts across Briefing (6), Clock (3), Pomodoro (maxRounds)
check('[修-02a] Briefing header uses true 6-node progress strip (01/06..06/06)',
  briefCpp.includes('LoneTrailKit::drawRhineNodes(gfx, 246, 6, 6, static_cast<int>(card));') &&
  briefCpp.includes('gfx.drawText35(146, 4, hb, true, 4);'));

check('[修-02b] Clock RL-02/RL-03 use true 3-node strip (3 dials)',
  clockCpp.includes('LoneTrailKit::drawRhineNodes(gfx, 246, 6, 3, 1);') &&
  clockCpp.includes('LoneTrailKit::drawRhineNodes(gfx, 246, 5, 3, 2);'));

check('[修-02c] Pomodoro main timer nodes reflect real maxRounds / roundCur',
  pomoCpp.includes('drawRhineNodes(gfx, 246, 6, constrain(static_cast<int>(maxRounds), 2, 6)'));

// [修-03] NVS v22 -> v23 lossless migration + 3 summary layouts + discrete page bar
check('[修-03a] SETTINGS_SCHEMA_VERSION bumped to 23 with summaryLayout & summaryOrder[4]',
  appCfg.includes('SETTINGS_SCHEMA_VERSION = 23;') &&
  appCfg.includes('uint8_t  summaryLayout') &&
  appCfg.includes('uint8_t  summaryOrder[4]') &&
  appCfg.includes('isValidSummaryOrder('));

check('[修-03b] main.cpp lossless v22 -> v23 migration + tail clamps + full-len nvs_get_blob read',
  mainCpp.includes('} else if (oldVer == 22) {') &&
  mainCpp.includes('reloadPrefix(offsetof(DeviceSettings, summaryLayout));') &&
  mainCpp.includes('gPrefs.getBytes("cfg", raw, len) == len') &&
  mainCpp.includes('if (gCfg.summaryLayout > 2) gCfg.summaryLayout = 0;') &&
  mainCpp.includes('DeviceSettings::isValidSummaryOrder(gCfg.summaryOrder)'));

check('[修-03c] Briefing 05/06 implements 3 layouts + adaptive 2/4 pages + discrete segment bar (zero /100)',
  briefCpp.includes('const uint8_t pages = (cfg.summaryLayout == 2) ? 4u : 2u;') &&
  briefCpp.includes('drawSegPageBar(2, 59, 249, 3, 2, pageIdx);') &&
  briefCpp.includes('drawSegPageBar(2, 59, 249, 3, 4, pageIdx);') &&
  !briefCpp.includes('fv / 100.0f'));

check('[修-03d] WebPortal exposes summaryLayout, summaryOrder & cards in status/settings/USB SET_KV',
  portal.includes('\\"summaryLayout\\":%u,\\"summaryOrder\\":[%u,%u,%u,%u],\\"cards\\":[') &&
  portal.includes('strcmp(key, "summaryLayout") == 0') &&
  portal.includes('strcmp(key, "summaryOrder") == 0') &&
  portal.includes('strncmp(key, "card", 4) == 0') &&
  portal.includes('server_.hasArg("summaryLayout")') &&
  portal.includes('server_.hasArg("summaryOrder")'));

check('[修-03e] Studio types, USB /api/card mapping & LayoutView 05/06 editor integrated',
  typesTs.includes('summaryLayout?: number;') &&
  typesTs.includes('summaryOrder?: number[];') &&
  typesTs.includes('cards?: SummaryCardItem[];') &&
  usbTs.includes("path.startsWith('/api/card')") &&
  layoutTs.includes('summaryLayout') &&
  layoutTs.includes('summaryOrder'));

console.log(`\nFW-31 selfcheck: ${pass} passed, ${fail} failed`);
process.exit(fail === 0 ? 0 : 1);
