#!/usr/bin/env node
// ============================================================================
// #FW-34 + #COMP-10 offline self-check:
//   1) Rhine Audio streamlined to 3 views (Ridge Wave removed), 3 black Worm dots
//   2) Audio 1/3 vertical isolation: lyrics y=13..40 (28px), moat y=41..42, EQ y=43..56
//   3) smtc_lyrics.py bilingual 0x05 (26px) + 0x08 2-line wrapped CN translation (no ...)
//   4) PcMon 60FPS EMA bar damping + renamed 3 Toasts + redesigned 3/3 POWER & NET
//   5) Briefing 02/06 PAUSED/PLAYING centered in h=12 badge
//   6) Briefing 03/06 stray 3x7 lump removed
//   7) Briefing 04/06 rich Swiss env layout with RH bar + DRY/OK/WET + GL5528 LIGHT Lux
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
const readFw = (r) => fs.readFileSync(path.join(fwRoot, r), 'utf8');
const readProj = (r) => fs.readFileSync(path.join(projRoot, r), 'utf8');

const audioC = readFw('src/apps/app_audio.cpp');
const pcmonH = readFw('src/apps/app_pcmon.h');
const pcmonC = readFw('src/apps/app_pcmon.cpp');
const briefC = readFw('src/apps/app_briefing.cpp');
const mainC  = readFw('src/main.cpp');
const smtcPy = readProj('companion/services/smtc_lyrics.py');

check('[FW34-01] Audio streamlined to 3 views (no Ridge Wave, 3 black Worm dots, 3/3 ACOUSTIC DECK)',
  audioC.includes('const uint8_t count = 3;') &&
  !audioC.includes('2/4 RIDGE WAVE') &&
  !audioC.includes('4/4 ACOUSTIC DECK') &&
  audioC.includes('3/3 ACOUSTIC DECK') &&
  (audioC.match(/drawWormDots\(gfx, (?:153|162), 6, 3,/g) || []).length === 2 &&
  mainC.includes('"1/3 词谱监测", "2/3 精密卷盘", "3/3 声学分析台"'));

check('[FW34-02] Audio 1/3 full-width 247px isolation (lyrics y=13..40, moat y=41..42, 32-bar EQ y=43..55)',
  audioC.includes('advanceMarquee(nowMs, (v == 0) ? 247 : 207);') &&
  audioC.includes('drawLyricStrip(13, 41, 3, 249);') &&
  audioC.includes('gfx.fillRect(3, 41, 247, 2, false);') &&
  audioC.includes('const int eqYTop = 43;') &&
  audioC.includes('const int eqYBot = 55;') &&
  audioC.includes('for (int i = 0; i < 32; ++i)'));

check('[COMP10-01] smtc_lyrics.py sends adaptive bilingual 0x05 (247px/640px) + 0x08 2-line wrapped CN translation',
  smtcPy.includes('def text_bitmap(text, trans=""):') &&
  smtcPy.includes('def compute_adaptive_scroll_pps(') &&
  smtcPy.includes('def send_bitmap(self, text, flags=0, scroll=0, trans="", rem_dur=None, line_dur=None):') &&
  smtcPy.includes('send_bitmap(cur_txt, flags=0, trans=cur_tr, rem_dur=rem_dur, line_dur=line_dur)') &&
  smtcPy.includes('tr_lines = wrap_text_pixels(tr_s, FONT_TINY9, max_w=w - 4, max_lines=2)'));

check('[FW34-04] PcMon 60FPS EMA bar damping + corrected 3 Toast names',
  pcmonH.includes('barEmaPct_[3]') &&
  pcmonC.includes('barEmaPct_[0] += (static_cast<float>(cpu) - barEmaPct_[0]) * 0.14f;') &&
  mainC.includes('"1/3 主机总览", "2/3 三卡趋势", "3/3 功耗网络"'));

check('[FW34-05] PcMon 3/3 redesigned as POWER & NET with dual DL/UL sparklines',
  pcmonH.includes('netRxSpark_[SPARK_N]') &&
  pcmonH.includes('netTxSpark_[SPARK_N]') &&
  pcmonC.includes('"3/3 POWER & NET"') &&
  pcmonC.includes('drawNetLane(47, "DL"') &&
  pcmonC.includes('drawNetLane(60, "UL"') &&
  !pcmonC.includes('"3/3 QUAD LOAD"'));

check('[FW34-06] Briefing 02/06 PLAYING/PAUSED uses h=12 centered drawInvertedBadge',
  briefC.includes('LoneTrailKit::drawInvertedBadge(gfx, 8, 38, tagW, 12, tag, nullptr, true);'));

check('[FW34-07] Briefing 03/06 removes stray 3x7 divider lump',
  !briefC.includes('gfx.fillRect(141, 25, 3, 7, true);'));

check('[FW34-08] Briefing 04/06 rich Swiss env layout with RH bar + comfort stamp + GL5528 LIGHT Lux',
  briefC.includes('"DRY"') &&
  briefC.includes('"WET"') &&
  briefC.includes('"LIGHT"') &&
  briefC.includes('snap.ldrLux'));

console.log(`\nFW-34 selfcheck: ${pass} passed, ${fail} failed`);
process.exit(fail === 0 ? 0 : 1);
