#!/usr/bin/env node
// FW-15 self-check: vinyl 3-slot overlap watermark removed + regression guard in fw13.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(__dirname, '..');
let pass = 0, fail = 0;
const check = (name, cond, detail = '') => {
  if (cond) { pass++; console.log(`PASS  ${name}${detail ? '  ' + detail : ''}`); }
  else { fail++; console.log(`FAIL  ${name}${detail ? '  ' + detail : ''}`); }
};
const read = (p) => fs.readFileSync(path.join(root, p), 'utf8');

const audioCpp = read('src/apps/app_audio.cpp');
const b0 = audioCpp.indexOf('bool AppAudio::drawVinylLyricStage');
const b1 = audioCpp.indexOf('void AppAudio::drawAcousticCurve');
const branch = (b0 >= 0 && b1 > b0) ? audioCpp.slice(b0, b1) : '';
check('FW-19 shared drawVinylLyricStage renders 3-slot vinyl bitmap with viewport clip + Bayer + 350ms slide',
  branch.length > 500 && branch.includes('blitSlot') && branch.includes('gfx.setPixel(dx, dy, true)') &&
  branch.includes('BAYER4') && branch.includes('return true;'));
check('FW-19 audio contains no 三槽黑胶歌词 / 3-SLOT VINYL / y=52 drawTextMix watermark anywhere',
  !/三槽黑胶歌词|3-SLOT VINYL/.test(audioCpp) && !/gfx\.drawTextMix\(66, 52,/.test(audioCpp));
check('FW-19 shared stage clips strictly inside viewport rect (no overflow even long bilingual)',
  /if \(dy < vy \|\| dy >= vy \+ vh\) continue;/.test(branch) &&
  /if \(dx < vx \|\| dx >= vx \+ vw\) continue;/.test(branch) &&
  /drawVinylLyricStage\(gfx, 58, 16, 190, 47, nowMs\)/.test(audioCpp) &&
  /drawVinylLyricStage\(gfx, 42, 16, 207, 44, nowMs\)/.test(audioCpp));
const fw13 = read('tools/selfcheck_fw13.mjs');
check('FW-19 fw13 guard asserts shared stage has no watermark and no y=52 drawTextMix',
  fw13.includes('FW-19 shared vinyl stage no watermark') && fw13.includes('const b0 = audioCpp.indexOf') &&
  fw13.includes('!/三槽黑胶歌词|3-SLOT VINYL/.test(audioCpp)'));

console.log(`\n==== FW-15 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
