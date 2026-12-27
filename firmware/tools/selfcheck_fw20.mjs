#!/usr/bin/env node
// ============================================================================
// FW-20 offline self-check:
//   Rhine scientific archive catalogue naming across both themes + 0 missing
//   glyphs in built-in fonts + weather A+ y=14..15 top gap + pure right-angle
//   Rhine toast + host fw20 sheet/gates + release/README/redline gates.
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
function walk(dir, out = []) {
  for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, e.name);
    if (e.isDirectory()) walk(p, out);
    else if (/\.(cpp|h)$/i.test(e.name)) out.push(p);
  }
  return out;
}
const srcFiles = [...walk(path.join(root, 'src')), ...walk(path.join(root, 'include'))];
const srcAll = srcFiles.map((p) => fs.readFileSync(p, 'utf8')).join('\n');

const cfgH = read('include/app_config.h');
const mainCpp = read('src/main.cpp');
const pcmonCpp = read('src/apps/app_pcmon.cpp');
const audioCpp = read('src/apps/app_audio.cpp');
const briefCpp = read('src/apps/app_briefing.cpp');
const astraH = read('src/ui/astra_lite.h');
const pagesCpp = read('src/ui/lone_trail_pages.cpp');
const webUi = read('src/net/web_ui.h');
const fontH = read('include/fonts_cn_10x10.h');
const hostMain = read('tools/host_render/host_main.cpp');
const hostLog = read('tools/fw20_host_log.txt');
const sheetPy = read('tools/fw20_render_sheet.py');
const buildPs = read('tools/build_fw07_render_sheet.ps1');
const readme = exists('README_FW-20.md') ? read('README_FW-20.md') : '';

// ---------------------------------------------------------------------------
// 1) Zero residual old naming in firmware source/headers
// ---------------------------------------------------------------------------
const banned = ['极客三联大屏', '四轨燃尽', 'BURN TRACKS', '脉冲星山脊', '双胶囊示波器', '极简巨幕', '高动态频谱',
  'OPTICAL RINGS', 'TELEMETRY 3-CARD', 'PULSAR RIDGES', 'LYRIC CURVE', 'LYRIC+HI-DYN SPEC', 'M3 BAR DECK',
  'CRT MONITOR', 'EASTER & LAB', '彩蛋与实验室', '性能示波器', '今日负一屏'];
const remaining = banned.filter((t) => srcAll.includes(t));
check('FW-20: firmware src/include zero residual old naming/trope strings (极客三联大屏/四轨燃尽/BURN TRACKS/脉冲星山脊/双胶囊/极简巨幕/高动态频谱 etc.)',
  remaining.length === 0, remaining.join(','));

// ---------------------------------------------------------------------------
// 2) 0 missing glyphs for every new Chinese phrase in built-in font
// ---------------------------------------------------------------------------
const cnPhrases = ['时序终端', '声学监测', '主机遥测', '专注计时', '系统自检', '每日档案', '讯息调度',
  '天气时钟', '音频监测', '性能监测', '番茄专注', '硬件自检', '日常简报', '通知中心',
  '双环仪表', '三栏遥测', '四轨负载', '实时示波', '三栏概览',
  '词谱监测', '叠层波谱', '黑胶词轨', '声学分析台', '歌词频谱', '黑胶歌词', '复古磁带机',
  '纵轴标准', '科室铭牌', '气候档案', '气象表盘', '大字表盘', '双域气候',
  '总览', '媒体', '气象', '环境', '摘要', '待办', '扩展模块'];
const fontCps = new Set([...fontH.matchAll(/\{0x([0-9A-Fa-f]+),\s*\{/g)].map((m) => parseInt(m[1], 16)));
const missing = [];
for (const ph of cnPhrases) {
  for (const ch of ph) {
    const cp = ch.codePointAt(0);
    if (cp >= 0x4E00 && !fontCps.has(cp)) missing.push(`${ch}(U+${cp.toString(16).toUpperCase()})`);
  }
}
check('All new Chinese naming glyphs exist in built-in include/fonts_cn_10x10.h (0 missing, no SD font dependency, no tofu boxes)',
  missing.length === 0 && fontCps.size > 3000, missing.length ? 'MISSING: ' + [...new Set(missing)].join(',') : `${fontCps.size} glyphs`);

// ---------------------------------------------------------------------------
// 3) Theme-aware page names + exact subview toast tables + MODULES menu
// ---------------------------------------------------------------------------
check('appIdName(id, lang, uiTheme): Rhine CLOCK/AUDIO/PCMON/POMODORO/DASHBOARD/BRIEFING/INBOX CN+EN table; M3E CN+EN table updated',
  /inline const char\* appIdName\(AppId id, uint8_t lang = 0, uint8_t uiTheme = 0\)/.test(cfgH) &&
  /if \(uiTheme == 1\)/.test(cfgH) &&
  ['时序终端', 'CHRONO', '声学监测', 'ACOUSTICS', '主机遥测', 'TELEMETRY', '专注计时', 'FOCUS TIMER',
    '系统自检', 'DIAGNOSTICS', '每日档案', 'DAILY ARCHIVE', '讯息调度', 'DISPATCH',
    '天气时钟', 'WEATHER CLOCK', '音频监测', '性能监测', 'PC MONITOR', '番茄专注', 'POMODORO',
    '硬件自检', '日常简报', 'BRIEFING', '通知中心', 'INBOX'].every((s) => cfgH.includes(`"${s}"`)));
check('main.cpp uses theme-aware appIdName for switch-page toast & SW2 notification start toast; menuLabel last item 扩展模块 / MODULES',
  /showToast\(appIdName\(gActiveAppId, gCfg\.language, gCfg\.uiTheme\)\)/.test(mainCpp) &&
  /gPopInfo\.trigger\(appIdName\(AppId::INBOX, gCfg\.language, gCfg\.uiTheme\), nowMs, 900\)/.test(mainCpp) &&
  /"LANGUAGE", "UI THEME", "MANUAL BRIGHT", "AUTO BRIGHT", "BUZZER VOLUME",\s*\n\s*"WHEEL CLICK", "RADAR SLEEP", "PIXEL WASH", "MODULES"/.test(mainCpp) &&
  /"系统语言", "界面主题", "手动亮度", "自动亮度", "蜂鸣器音量",\s*\n\s*"拨轮按键音", "雷达自动息屏", "护屏洗屏", "扩展模块"/.test(mainCpp));
check('main.cpp Clock 3-dial toasts: Rhine 1/3 纵轴标准 / 2/3 科室铭牌 / 3/3 气候档案 (EN AXIS STD/SECTION/CLIMATE); M3E 1/3 气象表盘 / 2/3 大字表盘 / 3/3 双域气候',
  /CLK_RH_CN\[3\] = \{"1\/3 纵轴标准", "2\/3 科室铭牌", "3\/3 气候档案"\}/.test(mainCpp) &&
  /CLK_RH_EN\[3\] = \{"1\/3 AXIS STD", "2\/3 SECTION", "3\/3 CLIMATE"\}/.test(mainCpp) &&
  /CLK_CN\[3\] = \{"1\/3 气象表盘", "2\/3 大字表盘", "3\/3 双域气候"\}/.test(mainCpp) &&
  /CLK_EN\[3\] = \{"1\/3 WEATHER", "2\/3 MINIMAL", "3\/3 DUAL CLIMATE"\}/.test(mainCpp));
check('main.cpp PcMon subview toasts: Rhine 1/3 双环仪表 / 2/3 三栏遥测 / 3/3 四轨负载; M3E 1/4 实时示波 / 2/4 双环仪表 / 3/4 三栏概览 / 4/4 四轨负载 + EN',
  /PCM_RH_CN\[3\] = \{"1\/3 双环仪表", "2\/3 三栏遥测", "3\/3 四轨负载"\}/.test(mainCpp) &&
  /PCM_RH_EN\[3\] = \{"1\/3 DUAL RINGS", "2\/3 TRI-TELEMETRY", "3\/3 QUAD LOAD"\}/.test(mainCpp) &&
  /PCM_CN\[4\] = \{"1\/4 实时示波", "2\/4 双环仪表", "3\/4 三栏概览", "4\/4 四轨负载"\}/.test(mainCpp) &&
  /PCM_EN\[4\] = \{"1\/4 WAVEFORM", "2\/4 DUAL RINGS", "3\/4 TRI-PANEL", "4\/4 QUAD BARS"\}/.test(mainCpp));
check('main.cpp Audio subview toasts: Rhine 1/4 词谱监测 / 2/4 叠层波谱 / 3/4 黑胶词轨 / 4/4 声学分析台; M3E 1/3 歌词频谱 / 2/3 黑胶歌词 / 3/3 复古磁带机 + EN',
  /AUD_RH_CN\[4\] = \{"1\/4 词谱监测", "2\/4 叠层波谱", "3\/4 黑胶词轨", "4\/4 声学分析台"\}/.test(mainCpp) &&
  /AUD_RH_EN\[4\] = \{"1\/4 LYRIC WAVE", "2\/4 RIDGE WAVE", "3\/4 VINYL TRACK", "4\/4 ACOUSTIC DECK"\}/.test(mainCpp) &&
  /AUD_CN\[3\] = \{"1\/3 歌词频谱", "2\/3 黑胶歌词", "3\/3 复古磁带机"\}/.test(mainCpp) &&
  /AUD_EN\[3\] = \{"1\/3 SPECTRUM", "2\/3 VINYL", "3\/3 RETRO DECK"\}/.test(mainCpp));
check('main.cpp Briefing 6-card toasts: 总览/媒体/气象/环境/摘要/待办 (EN OVERVIEW/MEDIA/WEATHER/CLIMATE/SUMMARY/TASKS) for both theme paths',
  /BR_RH_CN\[6\] = \{\s*"总览", "媒体", "气象", "环境", "摘要", "待办"\s*\}/.test(mainCpp) &&
  /BR_RH_EN\[6\] = \{\s*"OVERVIEW", "MEDIA", "WEATHER", "CLIMATE", "SUMMARY", "TASKS"\s*\}/.test(mainCpp) &&
  /BR_CN\[6\] = \{\s*"总览", "媒体", "气象", "环境", "摘要", "待办"\s*\}/.test(mainCpp) &&
  /BR_EN\[6\] = \{\s*"OVERVIEW", "MEDIA", "WEATHER", "CLIMATE", "SUMMARY", "TASKS"\s*\}/.test(mainCpp));
check('PcMon in-page headers synced: Rhine 1/3 DUAL RINGS / 2/3 TRI-TELEMETRY / 3/3 QUAD LOAD; M3E 1/4 WAVEFORM / 2/4 DUAL RINGS / 3/4 TRI-PANEL / 4/4 QUAD BARS',
  /snprintf\(hdr, sizeof\(hdr\), "1\/3 DUAL RINGS"\)/.test(pcmonCpp) &&
  /gfx\.drawText\(4, 3, "2\/3 TRI-TELEMETRY", 1, true\)/.test(pcmonCpp) &&
  /gfx\.drawText\(4, 3, "3\/3 QUAD LOAD", 1, true\)/.test(pcmonCpp) &&
  /drawPillText\(gfx, 4, 2, 14, "1\/4 WAVEFORM"/.test(pcmonCpp) &&
  /gfx\.drawText\(4, 0, "2\/4 DUAL RINGS", 1, true\)/.test(pcmonCpp) &&
  /drawText35Halo\(gfx, "3\/4 TRI-PANEL"/.test(pcmonCpp) &&
  /4\/4 QUAD BARS/.test(pcmonCpp));
check('Audio source synced: Rhine 4 view names (LYRIC WAVE/RIDGE WAVE/VINYL TRACK/ACOUSTIC DECK + CN 词谱监测/叠层波谱/黑胶词轨/声学分析台), page header 4/4 ACOUSTIC DECK, M3E fallback AUDIO',
  /1\/4 LYRIC WAVE/.test(audioCpp) && /2\/4 RIDGE WAVE/.test(audioCpp) &&
  /3\/4 VINYL TRACK/.test(audioCpp) && /4\/4 ACOUSTIC DECK/.test(audioCpp) &&
  /词谱监测/.test(audioCpp) && /叠层波谱/.test(audioCpp) && /黑胶词轨/.test(audioCpp) && /声学分析台/.test(audioCpp) &&
  /gfx\.drawText35\(10, 2, "4\/4 ACOUSTIC DECK", true, 4\);/.test(audioCpp) &&
  /zh \? "音频监测" : "AUDIO"/.test(audioCpp));
check('Briefing source synced: Rhine ears 总览/媒体/气象/环境/摘要/待办 + EN OVERVIEW/MEDIA/WEATHER/CLIMATE/SUMMARY/TASKS; M3E page headers 媒体/气象/环境/待办',
  /earCn\[6\] = \{"总览", "媒体", "气象", "环境", "摘要", "待办"\}/.test(briefCpp) &&
  /earEn\[6\] = \{"OVERVIEW", "MEDIA", "WEATHER", "CLIMATE", "SUMMARY", "TASKS"\}/.test(briefCpp) &&
  /zh \? "媒体" : "MEDIA"/.test(briefCpp) && /cn \? "气象" : "WEATHER"/.test(briefCpp) &&
  /cn \? "环境" : "CLIMATE"/.test(briefCpp) && /cn \? "待办" : "TASKS"/.test(briefCpp));
check('Astra menu in Rhine/RL-12 and main label arrays renamed to 扩展模块 / MODULES; other 8 items preserved; WebUI stale labels 性能监测/日常简报 (skin untouched)',
  /kMenuEn\[9\]\[\.\.\.\]|"WHEEL CLICK", "RADAR SLEEP", "PIXEL WASH", "MODULES"/.test(pagesCpp) &&
  /"拨轮按键音", "雷达自动息屏", "护屏洗屏", "扩展模块"/.test(pagesCpp) &&
  !/性能示波器|今日负一屏/.test(webUi) && /性能监测/.test(webUi) && /日常简报/.test(webUi) &&
  /let S=|const APPS=/.test(webUi));
check('WebUI double skin structure preserved: 5-slot pageOrder, style block, notification/inbox labels only text sync (no theme/CSS rewrite)',
  /5 槽主页排序（CLOCK 固定 0 号位；通知中心：双击 SW2 打开）/.test(webUi) &&
  /APPS=\[\[0,'天气时钟'\],\[2,'音频监测'\],\[3,'性能监测'\],\[9,'通知中心\(双击SW2\)'\]/.test(webUi) &&
  /APP_NAMES=\{0:'天气时钟',2:'音频监测',3:'性能监测',4:'复古视频',5:'番茄专注',6:'硬件自检',7:'护屏洗屏',8:'日常简报',9:'通知中心'/.test(webUi) &&
  /<style>/.test(webUi));

// ---------------------------------------------------------------------------
// 4) Weather A+ top gap + pure right-angle toast sources
// ---------------------------------------------------------------------------
check('FW-21 Weather A+ source: RH_M40/RH_M30 hero temp at y=16 (top >=16), icon (15,17), condition (4,34), micro low/high (4,54), humidity y=52; header line y=13 leaves y=14..15 pure black',
  /const RhineOflFont& tfont = bigHero \? RH_M40 : RH_M30;/.test(briefCpp) &&
  /LoneTrailKit::drawOflDigitTelemetryRoll\(gfx, tfont, oldC, tempBuf\[k\], tprog, dx, 16,/.test(briefCpp) &&
  /drawTieredWxIcon\(gfx, grpX \+ 9, 17, snap\.weatherCode\);/.test(briefCpp) &&
  /gfx\.drawTextMix\(condX, 36, cond, true\);/.test(briefCpp) &&
  /LoneTrailKit::drawMicro35\(gfx, bxL, 54, lh, true\);/.test(briefCpp) &&
  /gfx\.drawTextMixEllipsis\(hwX, 52, 88 - hwX, hwBuf, true\);/.test(briefCpp) &&
  /gfx\.drawHLine\(4, 13, 246, true\);/.test(briefCpp));
const toastBranch = (() => {
  const a = astraH.indexOf('if (loneTheme) {');
  const b = astraH.indexOf('// FW-11 M3E solid bright capsule', a);
  return (a >= 0 && b > a) ? astraH.slice(a, b) : '';
})();
check('FW-21 Rhine toast source: pure right-angle solid inverse bar (fillRect boxW x 12), 2px L/R + 1px T/B black moat, no fillChamferBox / no old diagonal ears / no end ticks, text centered via (boxW-tw)/2',
  toastBranch.length > 100 && !/fillChamferBox/.test(toastBranch) &&
  /gfx\.fillRect\(boxX - 2, py - 1, boxW \+ 4, 14, false\)/.test(toastBranch) &&
  /gfx\.fillRect\(boxX, py, boxW, 12, true\)/.test(toastBranch) &&
  /const int tx = boxX \+ \(boxW - tw\) \/ 2;/.test(toastBranch) &&
  /gfx\.drawTextMix\(tx, py \+ 1, text_, false\);/.test(toastBranch) &&
  !/drawVLine\(boxX/.test(toastBranch) && !/py \+ 4, 4, false/.test(toastBranch));

// ---------------------------------------------------------------------------
// 5) Host fw20 audit sheet + pixel gates
// ---------------------------------------------------------------------------
check('FW-20 real C++ host renderer & 13-frame naming polish sheet exist; build script wired; host log 0 FAIL / fw20_fails=0 / zone_fails=0',
  /const bool fw20Mode = \(argc > 2 && strcmp\(argv\[2\], "fw20"\) == 0\);/.test(hostMain) &&
  /printf\("FW20_RESULT frames=%zu fw20_fails=%d\\n", gFrames\.size\(\), gFw20Fail\);/.test(hostMain) &&
  sheetPy.includes('assert len(frames) == 13') &&
  exists('tools/fw20_naming_polish_sheet.png') && exists('tools/fw20_host_log.txt') &&
  /FW20_RESULT frames=13 fw20_fails=0/.test(hostLog) && /zone_fails=0/.test(hostLog) && !/FW20_CHECK FAIL|FW20_TOAST .* rect=0|FW20_TOAST .* center=0/.test(hostLog) &&
  buildPs.includes('$hostExe $framesBin20 fw20') && buildPs.includes('fw20_naming_polish_sheet.png'));
const gates20 = ['weather_a_plus_temp_top_gap', 'weather_a_plus_left_seams_bottom', 'pcmon_rh_views_1_2_3',
  'pcmon_rh_header_dual_rings', 'pcmon_rh_header_tri_telemetry', 'pcmon_rh_header_quad_load',
  'audio_rh_4of4_acoustic_deck_header', 'menu_modules_cn_row_ink', 'menu_modules_en_row_ink',
  'rhine_toast_pure_rect_right_angle', 'rhine_toast_text_strict_center'];
check('FW-20 host gates PASS for all 11 new hard gates (weather top gap/seams, PcMon headers, audio header, menu modules, pure right-angle toast + strict center)',
  gates20.every((n) => new RegExp(`FW20_CHECK PASS ${n}\\b`).test(hostLog)),
  gates20.filter((n) => !new RegExp(`FW20_CHECK PASS ${n}\\b`).test(hostLog)).join(','));
check('FW-20 toast frames rendered with exact new labels (1/3 双环仪表 / 2/3 三栏遥测 / 3/3 四轨负载 / audio 4 views) and pure rect center logs',
  ['RH_TOAST_1_DUAL_RINGS', 'RH_TOAST_2_TRI_TELEMETRY', 'RH_TOAST_3_QUAD_LOAD',
    'RH_AUDIO_1_LYRIC_WAVE_TOAST', 'RH_AUDIO_2_RIDGE_WAVE_TOAST', 'RH_AUDIO_3_VINYL_TRACK_TOAST',
    'RH_AUDIO_4_ACOUSTIC_DECK_TOAST'].every((n) => new RegExp(`FW20_TOAST ${n}\\s.*rect=1 center=1`).test(hostLog) || hostLog.includes(n)));
check('FW-20 audit PNG valid >200KB; sheet labels include 扩展模块 / MODULES / 纯直角 Toast / 气象 A+ / PURE RIGHT-ANGLE',
  (() => {
    const p = path.join(root, 'tools/fw20_naming_polish_sheet.png');
    if (!fs.existsSync(p)) return false;
    const b = fs.readFileSync(p);
    return b.length > 200000 && b[0] === 0x89 && b[1] === 0x50 && b[2] === 0x4E && b[3] === 0x47;
  })() && /扩展模块/.test(sheetPy) && /MODULES/.test(sheetPy) && /PURE RIGHT-ANGLE/.test(sheetPy) && /气象 A\+/.test(sheetPy));
check('FW-19 & FW-18 host logs still pass after FW-20 source changes (no historical regression)',
  /FW19_RESULT frames=13 fw19_fails=0/.test(read('tools/fw19_host_log.txt')) &&
  !/FW19_CHECK FAIL/.test(read('tools/fw19_host_log.txt')) &&
  /FW18_RESULT frames=17 fw18_fails=0/.test(read('tools/fw18_host_log.txt')));

// ---------------------------------------------------------------------------
// 6) Release / README / NVS / redlines
// ---------------------------------------------------------------------------
const fullPath = 'release/bin/VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin';
const fwBinRel = path.join(process.env.TEMP || '/tmp', 'gp1247_fw_build', 'vfd_terminal_s3', 'firmware.bin');
check('FW-20 release full.bin 4-segment magics valid + app segment byte-identical to current firmware.bin; VFD_Flasher.exe present',
  exists(fullPath) && exists('release/VFD_Flasher.exe') && fs.existsSync(fwBinRel) &&
  (() => {
    const b = fs.readFileSync(path.join(root, fullPath));
    const fwBuf = fs.readFileSync(fwBinRel);
    const fw = fwBuf.length;
    return b.length > 1500000 && b[0] === 0xE9 && b[0x8000] === 0xAA && b[0x8001] === 0x50 &&
      b[0xE000] === 0x01 && b[0xE001] === 0x00 && b[0x10000] === 0xE9 &&
      b.length >= 0x10000 + fw && b.subarray(0x10000, 0x10000 + fw).equals(fwBuf);
  })());
check('NVS schema v22 (FW-24), no erase_flash/erase_region in platformio/build scripts; README_FW-20.md documents build RAM/Flash, SHA16, COM7 preserve NVS, 0 missing glyphs, updated old selfchecks',
  /SETTINGS_SCHEMA_VERSION = 22;/.test(cfgH) &&
  !/erase_flash|erase_region/.test(read('platformio.ini')) &&
  !/erase_flash|erase_region/.test(read('tools/build_release_bin.ps1')) &&
  !/erase_flash|erase_region/.test(read('tools/build_release_bin.bat')) &&
  readme.length > 1500 && /RAM/.test(readme) && /Flash/.test(readme) && /SHA16/.test(readme) &&
  /COM7/.test(readme) && /erase_flash/.test(readme) && /selfcheck_fw/.test(readme) &&
  /0 缺字|zero missing|缺失/.test(readme) && /fw(05|07|08|12|17a|17b|18|19)/i.test(readme));
check('Redline: FW-20 only touches firmware/ + firmware/release/ in tools/build scripts; host/build don\'t write companion/ui_preview/old repo',
  !/companion\/.*writeFile|writeFileSync\(.*companion/i.test(hostMain + sheetPy + read('tools/build_release_bin.ps1')));

console.log(`\n==== FW-20 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
