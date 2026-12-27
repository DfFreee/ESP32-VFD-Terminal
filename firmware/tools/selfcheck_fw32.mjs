#!/usr/bin/env node
// ============================================================================
// #FW-32 + #STUDIO-05 offline self-check:
//   - LoneTrailKit::drawWormDots() liquid bridge primitive (zero heap)
//   - Briefing header removes duplicate tickX slider + uses 6 Worm liquid dots
//   - Briefing 05/06 bottom replaces solid bar with centered 2/4 Worm liquid dots
//   - WebPortal handleUsbSetKv supports wxSource, qwHost, qwKey, qwLocId + triggerWeatherFetch
//   - Studio server.mjs + companion-manager.mjs + LayoutView weather/city search + CompanionView All-in-One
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

const kitH     = readFw('src/ui/lone_trail_kit.h');
const kitCpp   = readFw('src/ui/lone_trail_kit.cpp');
const briefH   = readFw('src/apps/app_briefing.h');
const briefCpp = readFw('src/apps/app_briefing.cpp');
const portal   = readFw('src/net/web_portal.cpp');
const srvJs    = readProj('studio/server.mjs');
const compMgr  = readProj('studio/companion-manager.mjs');
const compView = readProj('studio/src/views/CompanionView.tsx');
const layView  = readProj('studio/src/views/LayoutView.tsx');
const typesTs  = readProj('studio/src/transport/types.ts');

check('[FW-01] LoneTrailKit declares & implements drawWormDots (zero heap, easeOut/easeInOut bridge)',
  kitH.includes('static void drawWormDots(') &&
  kitCpp.includes('void LoneTrailKit::drawWormDots(') &&
  kitCpp.includes('prog01 <= 0.5f') &&
  kitCpp.includes('easeOut = 1.0f - q * q * q') &&
  !/\bnew\b|malloc|String\b/.test(kitCpp.slice(kitCpp.indexOf('#FW-32:'))));

check('[FW-02a] Briefing header removes duplicate tickX slider + duplicate title and uses 6 Worm liquid dots',
  !briefCpp.includes('tickX') &&
  !briefCpp.includes('gfx.drawTextMix(134, 2, zh ? earCn[card]') &&
  briefCpp.includes('LoneTrailKit::drawWormDots(gfx, 248, 6, 6,'));

check('[FW-02b] Briefing 05/06 bottom replaces progress bar with centered 2/4 Worm liquid dots',
  briefH.includes('prevSummaryPage_') &&
  briefH.includes('summaryAnimStartMs_') &&
  briefCpp.includes('drawSummaryWorm(2, pageIdx, 16, 4);') &&
  briefCpp.includes('drawSummaryWorm(4, pageIdx, 12, 3);') &&
  !briefCpp.includes('drawSegPageBar('));

check('[FW-03] WebPortal UsbBridge SET_KV supports wxSource/qwHost/qwKey/qwLocId + triggerWeatherFetch',
  portal.includes('strcmp(key, "wxSource") == 0') &&
  portal.includes('strcmp(key, "qwHost") == 0') &&
  portal.includes('strcmp(key, "qwKey") == 0') &&
  portal.includes('strcmp(key, "qwLocId") == 0') &&
  portal.includes('sanitizeQweatherHost(String(val)') &&
  portal.includes('if (wxChanged && WiFi.status() == WL_CONNECTED)'));

check('[ST-01] Studio exposes /studio-api/city-search + LayoutView QWeather & city search UI',
  srvJs.includes('/studio-api/city-search') &&
  compMgr.includes('searchCitiesOnline') &&
  typesTs.includes('wxSrc?: number;') &&
  typesTs.includes('qwKeyMask?: string;') &&
  layView.includes('/studio-api/city-search') &&
  layView.includes('qwHost') &&
  layView.includes('qwKey'));

check('[ST-02] Studio server.mjs + companion-manager.mjs + CompanionView All-in-One integrated',
  srvJs.includes('/studio-companion') &&
  compMgr.includes('createCompanionManager') &&
  compMgr.includes('detectLegacyTray') &&
  compView.includes('/studio-companion/status') &&
  compView.includes('elevate-sensors'));

console.log(`\nFW-32 selfcheck: ${pass} passed, ${fail} failed`);
process.exit(fail === 0 ? 0 : 1);
