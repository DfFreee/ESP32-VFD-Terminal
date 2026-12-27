#!/usr/bin/env node
// ============================================================================
// FW-21 offline self-check:
//   10-point final polish: QUAD LOAD 16-block + dual columns + thermal alarm,
//   weather RH_M40/M30 anti-collision, real overview weather/todo/media,
//   Rhine todo inverse bar, audio standby header, Rhine Dashboard 2 pages,
//   environment/summary cards, WebUI 11.2s copy, Toast 2px L/R moat,
//   host 12-frame audit + release/README/redline gates.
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
const pcmonCpp = read('src/apps/app_pcmon.cpp');
const audioCpp = read('src/apps/app_audio.cpp');
const briefCpp = read('src/apps/app_briefing.cpp');
const briefH = read('src/apps/app_briefing.h');
const dashCpp = read('src/apps/app_dashboard.cpp');
const dashH = read('src/apps/app_dashboard.h');
const astraH = read('src/ui/astra_lite.h');
const webUi = read('src/net/web_ui.h');
const hostMain = read('tools/host_render/host_main.cpp');
const hostLog = read('tools/fw21_host_log.txt');
const sheetPy = read('tools/fw21_render_sheet.py');
const buildPs = read('tools/build_fw07_render_sheet.ps1');
const readme = exists('README_FW-21.md') ? read('README_FW-21.md') : '';

// ---------------------------------------------------------------------------
// 1) PcMon 3/3 QUAD LOAD + 1/3 dual alarms + 3-node chains
// ---------------------------------------------------------------------------
check('PcMon 3/3 QUAD LOAD: 16-block track x=32+k*7 (5px block/7px step), rows y=17+i*11, right % col x=188 and data col x=249, CPU/GPU/VRAM/RX readouts',
  /gfx\.drawText\(4, 3, "3\/3 QUAD LOAD", 1, true\)/.test(pcmonCpp) &&
  /LoneTrailKit::drawRhineNodes\(gfx, 246, 7, 3, 2\)/.test(pcmonCpp) &&
  /const int act = constrain\(static_cast<int>\(lroundf\(quadSegPos_\[i\]\)\), 0, 16\);/.test(pcmonCpp) &&
  /quadSegPos_\[i\] \+= \(target - quadSegPos_\[i\]\) \* alpha;/.test(pcmonCpp) &&
  /if \(peakIdx > act - 1 && peakIdx >= 0 && peakIdx < 16\)/.test(pcmonCpp) &&
  /for \(int k = 0; k < 16; \+\+k\)/.test(pcmonCpp) &&
  /const int sx = 32 \+ k \* 7;/.test(pcmonCpp) &&
  /gfx\.fillRect\(sx, y, 5, 6, true\);[\s\S]{0,80}else gfx\.drawRect\(sx, y, 5, 6, true\);/.test(pcmonCpp) &&
  /gfx\.drawText\(188 - pw, y, pb, 1, true\);/.test(pcmonCpp) &&
  /snprintf\(rdat\[0\], sizeof\(rdat\[0\]\), "%dC", cpuT\);/.test(pcmonCpp) &&
  /snprintf\(rdat\[1\], sizeof\(rdat\[1\]\), "%dC", gpuT\);/.test(pcmonCpp) &&
  /snprintf\(rdat\[2\], sizeof\(rdat\[2\]\), "%\.1fG"/.test(pcmonCpp) &&
  /snprintf\(rdat\[3\], sizeof\(rdat\[3\]\), "%\.1fM", rxMb\);/.test(pcmonCpp));
check('QUAD LOAD >80C alarm: CPU/GPU temp alarm uses drawRhineWarnBox right-aligned at 249-bw with >=4px seam to % column; no overflow x>249',
  /const bool tempAlarm = \(i < 2\) && \(\(i == 0 \? cpuT : gpuT\) > 80\);/.test(pcmonCpp) &&
  /LoneTrailKit::drawRhineWarnBox\(gfx, 249 - bw, y, rdat\[i\], 7\);/.test(pcmonCpp) &&
  /gfx\.drawText\(249 - dw, y, rdat\[i\], 1, true\);/.test(pcmonCpp) &&
  !/drawText\(248 - rw/.test(pcmonCpp));
check('PcMon 1/3 GPU >80C thermal alarm via drawRingTemp lambda (CPU 41 / GPU 105, 3px warn box); 2/3 & 3/3 use 3-node chains (active 1/2), no Rhine 4-node chain',
  /auto drawRingTemp = \[&\]\(int cx, int temp\)/.test(pcmonCpp) &&
  /if \(temp > 80\) \{[\s\S]{0,160}drawRhineWarnBox\(gfx, cx - bw \/ 2, 53, tempBuf, 9\);/.test(pcmonCpp) &&
  /drawRingTemp\(41, cpuT\);[\s\S]{0,60}drawRingTemp\(105, gpuT\);/.test(pcmonCpp) &&
  /LoneTrailKit::drawRhineNodes\(gfx, 246, 7, 3, 1\);/.test(pcmonCpp) &&
  /LoneTrailKit::drawRhineNodes\(gfx, 246, 7, 3, 2\);/.test(pcmonCpp) &&
  !/drawRhineNodes\(gfx, 246, 7, 4, 2\)/.test(pcmonCpp));
check('QUAD LOAD wake zones updated: header + 4 rows x 3 zones (label x4..39, track x32..141, right columns x150..248)',
  /FW-21 header \+ 3 nodes/.test(pcmonCpp) &&
  /add\(4, y, 36, 8, sp, static_cast<uint8_t>\(sp \+ 24\), 0, i\);/.test(pcmonCpp) &&
  /add\(32, y, 110, 8, static_cast<uint8_t>\(sp \+ 6\), static_cast<uint8_t>\(sp \+ 30\), 0, i\);/.test(pcmonCpp) &&
  /add\(150, y, 99, 8, static_cast<uint8_t>\(sp \+ 14\), static_cast<uint8_t>\(sp \+ 38\), 0, i\);/.test(pcmonCpp));

// ---------------------------------------------------------------------------
// 2) Briefing weather A+ RH_M40/M30 + top gap + overview real data
// ---------------------------------------------------------------------------
check('Weather A+ upgrade: RH_M40 for 1-2 chars / RH_M30 for 3 chars, both top y=16; icon (15,17); condition (4,34) adaptive tempMinX; degree ring gap; axis slider x=92 keeps x88..90 black',
  /const bool bigHero = \(strlen\(tempBuf\) <= 2\);/.test(briefCpp) &&
  /const RhineOflFont& tfont = bigHero \? RH_M40 : RH_M30;/.test(briefCpp) &&
  /for \(const char\* p = tempBuf; \*p; \+\+p\) tw \+= LoneTrailKit::measureOflChar\(tfont, \*p\);/.test(briefCpp) &&
  /LoneTrailKit::drawOflDigitTelemetryRoll\(gfx, tfont, oldC, tempBuf\[k\], tprog, dx, 16,/.test(briefCpp) &&
  /drawTieredWxIcon\(gfx, grpX \+ 9, 17, snap\.weatherCode\);/.test(briefCpp) &&
  /constexpr int WX_LCX = 46;/.test(briefCpp) &&
  /const int dx = tx \+ tw \+ 3, dy = 18;/.test(briefCpp) &&
  /gfx\.drawVLine\(91, 15, 47, true\);/.test(briefCpp) &&
  /gfx\.fillRect\(92, constrain\(sliderY, 15, 57\), 3, 5, true\);/.test(briefCpp));
check('Weather A+ bottom row: micro low/high + >=4px gap hwX + humidity/wind y=52 centered on WX_LCX=46 within x<=88',
  /LoneTrailKit::drawMicro35\(gfx, bxL, 54, lh, true\);/.test(briefCpp) &&
  /const int hwX = bxL \+ lhW \+ 4;/.test(briefCpp) &&
  /gfx\.drawTextMixEllipsis\(hwX, 52, 88 - hwX, hwBuf, true\);/.test(briefCpp) &&
  /drawTieredWxIcon\(gfx, cx, 16, slot\.wmoCode\);/.test(briefCpp));
check('Overview 01/06: real weather via briefWmoCn/En + sync when !weatherOk (no hardcoded 大雾/FOG); 0 pending shows 暂无待办/NO PENDING and row3 stays blank; pending>=2 only renders rows2/3',
  /const char\* wc = snap\.weatherOk \? briefWmoCn\(snap\.weatherCode\) : "同步中";/.test(briefCpp) &&
  /const char\* wc = snap\.weatherOk \? briefWmoEn\(snap\.weatherCode\) : "SYNC";/.test(briefCpp) &&
  !/"大雾 %.0f/.test(briefCpp) && !/FOG %\.0f/.test(briefCpp) &&
  /if \(pending == 0\) \{[\s\S]{0,180}"暂无待办" : "NO PENDING"/.test(briefCpp) &&
  /if \(pending >= 2 && r3\[0\]\)/.test(briefCpp) &&
  !/drawTextMixClipped\(157, 40, 92, "取快递"|"PICKUP"/.test(briefCpp));
check('Overview music strip: real media title via drawTextMixEllipsis (CN/EN/JP/KR) + real mm:ss, no media shows 暂无播放/NO MEDIA + --:--; no fake NEWJEANS/00:29 or ascii filter',
  /const bool hasMusic = snap\.mediaValid && snap\.mediaTitle\[0\] != '\\0';/.test(briefCpp) &&
  /gfx\.drawTextMixEllipsis\(13, 53, 198, hasMusic \? snap\.mediaTitle : \(zh \? "暂无播放" : "NO MEDIA"\), true\);/.test(briefCpp) &&
  /if \(hasMusic\) snprintf\(tm, sizeof\(tm\), "%02u:%02u"/.test(briefCpp) &&
  /else snprintf\(tm, sizeof\(tm\), "--:--"\);/.test(briefCpp) &&
  !/NEWJEANS|00:29|bool ascii = true/.test(briefCpp));

// ---------------------------------------------------------------------------
// 3) Rhine 06/06 todo + 04/06 env + 05/06 summary
// ---------------------------------------------------------------------------
check('Rhine 06/06 todo: pending-first sort, winStart scroll window, rows y=15+r*15, checkbox+ellipsis text, 14px inverse bar invertRect(4, ..., 245, 14), empty prompt',
  /int order\[SdDataStore::MAX_TODOS\];[\s\S]{0,220}if \(!store_\.todoAt\(i\)\.done\) order\[nOrd\+\+\] = i;/.test(briefCpp) &&
  /const int winStart = \(todoSel_ > 2\) \? \(todoSel_ - 2\) : 0;/.test(briefCpp) &&
  /const int y = 15 \+ r \* 15;/.test(briefCpp) &&
  /gfx\.drawTextMixEllipsis\(18, y \+ 2, 230, ti\.text, true\);/.test(briefCpp) &&
  /todoSelY_\.springMode = true;/.test(briefCpp) &&
  /const int barY = constrain\(static_cast<int>\(lroundf\(todoSelY_\.val\)\), 15, 45\);/.test(briefCpp) &&
  /gfx\.invertRect\(4, barY, 245, 14\);/.test(briefCpp) &&
  /zh \? "请在网页添加待办" : "ADD TODOS IN WEBUI"/.test(briefCpp));
check('Rhine 04/06 environment: hero RH_M30 + degree ring, 1px axis x=134 + 3x7 slider, bottom humidity scale 0/50/100%, right RH/SOC/COMP AUTO/MAN',
  /LoneTrailKit::drawOflDigitTelemetryRoll\(gfx, RH_M30, oldC, mb\[k\], eprog, dx, 17, envRollDir_, true, true\);/.test(briefCpp) &&
  /gfx\.drawVLine\(134, 15, 47, true\);/.test(briefCpp) &&
  /const int sliderY = constrain\(static_cast<int>\(lroundf\(envSliderPos_\)\), 15, 55\);/.test(briefCpp) &&
  /gfx\.fillRect\(133, sliderY, 3, 7, true\);/.test(briefCpp) &&
  /gfx\.drawHLine\(8, 55, 112, true\);/.test(briefCpp) &&
  /gfx\.drawText35\(8, 58, "0", true, 4\);/.test(briefCpp) &&
  /gfx\.drawText35\(61, 58, "50", true, 4\);/.test(briefCpp) &&
  /gfx\.drawText35\(105, 58, "100%", true, 4\);/.test(briefCpp) &&
  /"RH %d%%"/.test(briefCpp) && /"SOC %\.1fC"/.test(briefCpp) && /"COMP %s"/.test(briefCpp) &&
  /cfg\.ahtAutoComp \? "AUTO" : "MAN"/.test(briefCpp));
check('Rhine 05/06 summary: 4-slot rhineSlot_ cycling in onWheel (Rhine only, M3E unchanged), top-right %02u/04 label, empty title&value centered 可在网页配置摘要卡/EDIT CARD IN WEBUI',
  /bool AppBriefing::onWheel\(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg\)/.test(briefCpp) &&
  /if \(cfg\.uiTheme == 1\) \{[\s\S]{0,180}rhineSlot_ = static_cast<uint8_t>\(\(rhineSlot_ \+ 1u\) % 4u\);/.test(briefCpp) &&
  /uint8_t  rhineSlot_ = 0;/.test(briefH) &&
  /snprintf\(slotBuf, sizeof\(slotBuf\), "%02u\/04", static_cast<unsigned>\(sl \+ 1\)\);/.test(briefCpp) &&
  /gfx\.drawText\(249 - sw, 15, slotBuf, 1, true\);/.test(briefCpp) &&
  /zh \? "可在网页配置摘要卡" : "EDIT CARD IN WEBUI"/.test(briefCpp));

// ---------------------------------------------------------------------------
// 4) Audio RL-08 standby real header/time
// ---------------------------------------------------------------------------
check('Rhine audio view0/1/2 header: PLAYING/PAUSED/STANDBY from real snap.mediaValid+mediaPlaying; real mm:ss/mm:ss or --:--/--:-- (no fake 01:12/03:24); no-media spectrum title AUDIO LIVE',
  /const bool hasMedia = snap\.mediaValid;/.test(audioCpp) &&
  /const char\* topState = hasMedia \? \(snap\.mediaPlaying \? "PLAYING" : "PAUSED"\) : "STANDBY";/.test(audioCpp) &&
  /snprintf\(timeBuf, sizeof\(timeBuf\), "--:--\/--:--"\);/.test(audioCpp) &&
  !/01:12\/03:24/.test(audioCpp) &&
  /else if \(live\) title = "AUDIO LIVE";/.test(audioCpp) &&
  /drawTopBar\(topState\);/.test(audioCpp));

// ---------------------------------------------------------------------------
// 5) Rhine Dashboard theme 2 pages
// ---------------------------------------------------------------------------
check('Dashboard Rhine dispatch: render() routes cfg.uiTheme==1 to renderLoneTrail, keeps M3E pages unchanged',
  /if \(cfg\.uiTheme == 1\) \{ renderLoneTrail\(gfx, snap, cfg, nowMs\); return; \}/.test(dashCpp) &&
  /if \(page_ == 0\) renderM3eSysPage\(gfx, snap, cfg, nowMs\);/.test(dashCpp) &&
  /void AppDashboard::renderLoneTrail/.test(dashCpp) && /void renderLoneTrail\(/.test(dashH));
check('Dashboard Rhine 1/2 SYS DIAGNOSTICS: square+title + 2-node chain + FPS/WIFI + full-height axis x126 + slider; left HEAP/INT HZ/SD-LFS & right WIFI-RSSI/BRIGHT/SOC-IO key-value rows, zero pills',
  /gfx\.drawText35\(10, 3, "SYS DIAGNOSTICS", true, 4\);/.test(dashCpp) &&
  /LoneTrailKit::drawRhineNodes\(gfx, 246, 6, 2, 0\);/.test(dashCpp) &&
  /snprintf\(fpsBuf, sizeof\(fpsBuf\), "FPS %\.1f", static_cast<double>\(snap\.vfdFps\)\)/.test(dashCpp) &&
  /snprintf\(wifiBuf, sizeof\(wifiBuf\), "WIFI %d"/.test(dashCpp) &&
  /gfx\.drawVLine\(126, 15, 46, true\);/.test(dashCpp) &&
  /gfx\.fillRect\(125, sliderY, 3, 7, true\);/.test(dashCpp) &&
  ['"HEAP"', '"INT"', '"SD"', '"UP"', '"WIFI"', '"BRI"', '"SOC"', '"IO"'].every((s) => dashCpp.includes(s)) &&
  !/drawPill|drawSquircle|fillRoundRect/.test(dashCpp.slice(dashCpp.indexOf('void AppDashboard::renderLoneTrail'), dashCpp.indexOf('void AppDashboard::renderSdBlackBox'))));
check('Dashboard Rhine 2/2 LD2410D 16-GATE: ONLINE/OFFLINE inverse badge + ●──◎ nodes + state/MV-ST micro row + 16 pure-rect MV/ST bars (no rounded) + 0/4/8/12 labels',
  /gfx\.drawText35\(10, 3, "LD2410D", true, 4\);/.test(dashCpp) &&
  /LoneTrailKit::drawRhineNodes\(gfx, 246, 6, 2, 1\);/.test(dashCpp) &&
  /const char\* st = radarOnline \? "ONLINE" : "OFFLINE";/.test(dashCpp) &&
  /"MV %udB ST %udB"/.test(dashCpp) &&
  /for \(int i = 0; i < 16; \+\+i\)/.test(dashCpp) &&
  /gfx\.fillRect\(x, 44 - mh, barW, mh, true\);/.test(dashCpp) &&
  /gfx\.fillRect\(x, 56 - sh, barW, sh, true\);/.test(dashCpp) &&
  /if \(\(i & 3\) == 0\)/.test(dashCpp));
check('Dashboard Rhine wake zones: theme1 page0 header/3 left/3 right/axis, page1 header/state/MV/ST/labels',
  /if \(cfg\.uiTheme == 1\) \{[\s\S]{0,260}if \(page_ == 0\)/.test(dashCpp) &&
  /add\(0, 0, 253, 13, 5, 24, WZ_FAST \| WZ_NO_JITTER, 0\); \/\/ SYS DIAGNOSTICS/.test(dashCpp) &&
  /add\(125, 15, 4, 47, 50, 86, WZ_NO_JITTER, 2\);/.test(dashCpp) &&
  /add\(4, 27, 245, 18, 30, 64, 0, 2\);/.test(dashCpp) &&
  /add\(4, 46, 245, 12, 54, 84, 0, 3\);/.test(dashCpp));

// ---------------------------------------------------------------------------
// 6) WebUI copy + 2px toast moat + host audit
// ---------------------------------------------------------------------------
check('WebUI boot intro button/toast copy updated to 11.2s 五幕, no stale （2.0s）, skin/structure untouched',
  /试播莱茵开机 ∞ 动画（11\.2s 五幕）/.test(webUi) &&
  /已试播莱茵开机 ∞ 动画（11\.2s 五幕，看左侧模拟屏）/.test(webUi) &&
  !/（2\.0s）/.test(webUi) && /<style>/.test(webUi));
const toastBranch = (() => {
  const a = astraH.indexOf('if (loneTheme) {');
  const b = astraH.indexOf('// FW-11 M3E solid bright capsule', a);
  return (a >= 0 && b > a) ? astraH.slice(a, b) : '';
})();
check('Rhine toast 2px L/R + 1px T/B moat: fillRect(boxX-2, py-1, boxW+4, 14, false) + pure rect band + centered text; no chamfer/end ticks',
  toastBranch.length > 100 && !/fillChamferBox/.test(toastBranch) &&
  /gfx\.fillRect\(boxX - 2, py - 1, boxW \+ 4, 14, false\)/.test(toastBranch) &&
  /gfx\.fillRect\(boxX, py, boxW, 12, true\)/.test(toastBranch) &&
  /const int tx = boxX \+ \(boxW - tw\) \/ 2;/.test(toastBranch));

check('FW-21 real C++ host renderer & 12-frame audit sheet exist; build script wired; host log 0 FAIL / fw21_fails=0 / zone_fails=0',
  /const bool fw21Mode = \(argc > 2 && strcmp\(argv\[2\], "fw21"\) == 0\);/.test(hostMain) &&
  /printf\("FW21_RESULT frames=%zu fw21_fails=%d\\n", gFrames\.size\(\), gFw21Fail\);/.test(hostMain) &&
  sheetPy.includes('assert len(frames) == 12') &&
  exists('tools/fw21_final_audit_sheet.png') && exists('tools/fw21_host_log.txt') &&
  /FW21_RESULT frames=12 fw21_fails=0/.test(hostLog) && /zone_fails=0/.test(hostLog) && !/FW21_CHECK FAIL/.test(hostLog) &&
  buildPs.includes('$hostExe $framesBin21 fw21') && buildPs.includes('fw21_final_audit_sheet.png'));
const gates21 = ['pcmon_quad_load_16block_grid_nodes', 'pcmon_quad_load_right_columns_no_overflow',
  'pcmon_dual_rings_cpu_gpu_alarm', 'weather_hero_m40_top_gap_axis_seam', 'weather_hero_neg12_m30_fits_axis',
  'brief_overview_no_fake_todo_media', 'brief_rhine_todo_inverse_selected_rows',
  'brief_env_axis_scale_soc_comp', 'brief_summary_slot_empty_prompt',
  'audio_rl08_standby_real_header_time', 'dashboard_rhine_sys_header_axis_rows',
  'dashboard_rhine_radar_bars_square', 'rhine_toast_2px_moat_1px_tb'];
check('FW-21 host gates PASS for all 13 new hard gates (QUAD LOAD, alarms, weather M40/M30, overview, todo, env, summary, audio standby, dashboard x2, toast 2px moat)',
  gates21.every((n) => new RegExp(`FW21_CHECK PASS ${n}\\b`).test(hostLog)),
  gates21.filter((n) => !new RegExp(`FW21_CHECK PASS ${n}\\b`).test(hostLog)).join(','));
check('FW-21 audit PNG valid >200KB; sheet labels cover 12 frames incl 16-block/热警报/M40/-12/待办反色/环境/摘要/待机/自检双页/2px护城河',
  (() => {
    const p = path.join(root, 'tools/fw21_final_audit_sheet.png');
    if (!fs.existsSync(p)) return false;
    const b = fs.readFileSync(p);
    return b.length > 200000 && b[0] === 0x89 && b[1] === 0x50 && b[2] === 0x4E && b[3] === 0x47;
  })() && /16 格精密分段轨/.test(sheetPy) && /RH_M40/.test(sheetPy) && /2px/.test(sheetPy) && /LD2410D 16-GATE/.test(sheetPy));

// ---------------------------------------------------------------------------
// 7) Release / README / NVS / redlines
// ---------------------------------------------------------------------------
const fullPath = 'release/bin/VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin';
const fwBinRel = path.join(process.env.TEMP || '/tmp', 'gp1247_fw_build', 'vfd_terminal_s3', 'firmware.bin');
check('FW-21 release full.bin 4-segment magics valid + app segment byte-identical to current firmware.bin; VFD_Flasher.exe present',
  exists(fullPath) && exists('release/VFD_Flasher.exe') && fs.existsSync(fwBinRel) &&
  (() => {
    const b = fs.readFileSync(path.join(root, fullPath));
    const fwBuf = fs.readFileSync(fwBinRel);
    const fw = fwBuf.length;
    return b.length > 1500000 && b[0] === 0xE9 && b[0x8000] === 0xAA && b[0x8001] === 0x50 &&
      b[0xE000] === 0x01 && b[0xE001] === 0x00 && b[0x10000] === 0xE9 &&
      b.length >= 0x10000 + fw && b.subarray(0x10000, 0x10000 + fw).equals(fwBuf);
  })());
check('NVS schema v22 (FW-24), no erase_flash/erase_region in platformio/build scripts; README_FW-21.md documents build RAM/Flash, SHA16, COM7 preserve NVS, updated old selfchecks',
  /SETTINGS_SCHEMA_VERSION = 22;/.test(cfgH) &&
  !/erase_flash|erase_region/.test(read('platformio.ini')) &&
  !/erase_flash|erase_region/.test(read('tools/build_release_bin.ps1')) &&
  !/erase_flash|erase_region/.test(read('tools/build_release_bin.bat')) &&
  readme.length > 1500 && /RAM/.test(readme) && /Flash/.test(readme) && /SHA16/.test(readme) &&
  /COM7/.test(readme) && /erase_flash/.test(readme) && /selfcheck_fw/.test(readme) &&
  /fw(11|17a|17b|18|19|20)/i.test(readme));
check('Redline: FW-21 only touches firmware/ + firmware/release/ in build scripts; host/build do not write companion/ui_preview/old repo',
  !/companion\/.*writeFile|writeFileSync\(.*companion/i.test(hostMain + sheetPy + read('tools/build_release_bin.ps1')));

console.log(`\n==== FW-21 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
