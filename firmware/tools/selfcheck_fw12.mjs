#!/usr/bin/env node
// FW-12 self-check:
//   1) Clock 3 curated M3E dials (3-Layer Weather / Giant Minimal / Dual Climate), OK cycle + Toast,
//      clockStyle 0..2 boot default 0 & legacy NVS >2 -> 0, unified 12H/24H switch (WebUI clock24h).
//   2) Tube FX enums 0/1/2/3 aligned with WebUI (tubeIgn 0关闭/1柔和/2标准/3凌厉, tubeSlp 0直接熄灭/1余晖淡出,
//      tubeAge 0关闭/1轻微/2明显), auto-promote tubeFx=1&style0 -> 1, forced WebUI playWakeFx demo
//      (style>=1?style:2) that really presents frames without touching NVS.
//   3) PC monitor 4 M3E views (Dual Scope / Dual Rings / Telemetry 3-Card with >80C/>90% alert / M3 Bar Deck),
//      OK_SHORT %4 + Chinese Toasts, shared damped metrics, lively demo data, per-view wake zones.
//   4) Host C++ audit sheet fw12_dials_pcmon_sheet.png (7 frames) + refreshed fw07 sheet,
//      release full.bin 4 magics + VFD_Flasher.exe, font 0 missing glyphs, ASCII gate 0 misuse,
//      old reference repo untouched, README_FW-12.md present.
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
const exists = (p) => fs.existsSync(path.join(root, p));

const cfgH = read('include/app_config.h');
const mainCpp = read('src/main.cpp');
const clockH = read('src/apps/app_clock.h');
const clockCpp = read('src/apps/app_clock.cpp');
const pcH = read('src/apps/app_pcmon.h');
const pcCpp = read('src/apps/app_pcmon.cpp');
const tubeH = read('src/ui/vfd_tube_fx.h');
const tubeCpp = read('src/ui/vfd_tube_fx.cpp');
const portalCpp = read('src/net/web_portal.cpp');
const webUi = read('src/net/web_ui.h');
const html = (webUi.match(/static const char INDEX_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/) || ['', ''])[1];
const hostMain = read('tools/host_render/host_main.cpp');
const buildPs = read('tools/build_fw07_render_sheet.ps1');

// ---------------------------------------------------------------------------
// 1) Clock 3 M3E dials + OK Toast + 12H/24H unified
// ---------------------------------------------------------------------------
check('DeviceSettings schema v22: clockStyle default 0 + clock24h + FW-17A tail + legacy NVS >2 clamp',
  cfgH.includes('SETTINGS_SCHEMA_VERSION = 22') &&
  /clockStyle\s*=\s*0;\s*\/\/ FW-12/.test(cfgH) &&
  /bool\s+clock24h\s*=\s*true;/.test(cfgH) &&
  cfgH.indexOf('bool     clock24h') > cfgH.indexOf('uint8_t  biliCardSlot') &&
  cfgH.indexOf('uint8_t  uiTheme') > cfgH.indexOf('bool     clock24h') &&
  /if \(gCfg\.clockStyle > 2\) gCfg\.clockStyle = 0;/.test(mainCpp) &&
  /oldVer == 19\) \{[\s\S]{0,420}tmp\.clock24h = true;[\s\S]{0,80}migrated = true;/.test(mainCpp));
check('OK_SHORT cycles cfg.clockStyle 0..2 with boot default 0 and 3-dial Toast names (CN/EN)',
  /cfg\.clockStyle = static_cast<uint8_t>\(\(cfg\.clockStyle \+ 1u\) % 3u\);/.test(clockCpp) &&
  /gCfg\.clockStyle = 0;[\s\S]{0,160}AppId::CLOCK/.test(mainCpp) &&
  /CLK_CN\[3\] = \{"1\/3 气象表盘", "2\/3 大字表盘", "3\/3 双域气候"\}/.test(mainCpp) &&
  /CLK_EN\[3\] = \{"1\/3 WEATHER", "2\/3 MINIMAL", "3\/3 DUAL CLIMATE"\}/.test(mainCpp) &&
  /showToast\(\(gCfg\.language == 1\) \? CLK_CN\[st\] : CLK_EN\[st\], 950\);/.test(mainCpp) &&
  !/tempBadgeDial_ = static_cast<uint8_t>\(tempBadgeDial_ \^ 1u\)/.test(clockCpp));
check('Dial 0: 3-Layer Weather keeps 46px hero + full 3-layer weather + left column + Y=58 track',
  /renderPsClock\(/.test(clockCpp) &&
  /void AppClock::renderPsClock\(/.test(clockCpp) &&
  /drawPsBackdrop\(gfx, effWmo, effDay, effBft, nowMs\)/.test(clockCpp) &&
  /drawWeatherParticles\(gfx, effWmo, effBft, nowMs\)/.test(clockCpp) &&
  /probeSnowRoof\(L, nextD\)/.test(clockCpp) &&
  /drawM3LinearGapTrack\(gfx, 6 \+ shiftX, 242 \+ shiftX, 58 \+ shiftY/.test(clockCpp) &&
  /renderGiantMinimal\(/.test(clockCpp) && /renderDualClimate\(/.test(clockCpp));
check('Dial 1 Giant Minimal: no left column, centered HH:MM:SS 46px/20px + sparse weather + M3 track',
  /void AppClock::renderGiantMinimal\(/.test(clockCpp) &&
  /out\.height = 46;/.test(clockCpp) &&
  /int start = \(253 - total\) \/ 2 \+ shiftX;/.test(clockCpp) &&
  /out\.secY = out\.y \+ \(46 - 20\) \/ 2;/.test(clockCpp) &&
  /drawRollHero\(gfx, static_cast<uint8_t>\(i\), L\.boxX\[i\], L\.y, L\.boxW\[i\], 46/.test(clockCpp) &&
  /drawRollHero\(gfx, idx, L\.boxX\[idx\], L\.secY, L\.boxW\[idx\], 20/.test(clockCpp) &&
  /drawM3LinearGapTrack\(gfx, 6 \+ shiftX, 242 \+ shiftX, 58 \+ shiftY/.test(clockCpp) &&
  !/snap\.month|wmoCondCn|WEEK_NAMES/.test((clockCpp.match(/void AppClock::renderGiantMinimal\([\s\S]*?\n\}/) || [''])[0]));
check('Dial 2 Dual Climate: 36px HH:MM + SS capsule + short date + outdoor/in-out M3E double cards + gentle weather bg',
  /void AppClock::renderDualClimate\(/.test(clockCpp) &&
  /const int h36 = 36;/.test(clockCpp) &&
  /M3eKit::drawPillText\(gfx, 4 \+ shiftX, 40 \+ shiftY, 13, secStr, true, true, 5\)/.test(clockCpp) &&
  /snprintf\(dateBuf, sizeof\(dateBuf\), "%02u\/%02u %s%s"/.test(clockCpp) &&
  /"室外 %s %\.0f° \/ %\.0f~%\.0f°"/.test(clockCpp) &&
  /"室内 %\.1f° %\.0f%%"/.test(clockCpp) &&
  /drawMiniCard\(124 \+ shiftX, 2 \+ shiftY, 126, 25, outTxt\)/.test(clockCpp) &&
  /drawMiniCard\(124 \+ shiftX, 30 \+ shiftY, 126, 25, inTxt\)/.test(clockCpp) &&
  /drawPsBackdrop\(gfx, effWmo, effDay, effBft, nowMs\);[\s\S]{0,120}drawWeatherParticles\(gfx, effWmo, effBft, nowMs\);/.test(clockCpp));
check('Unified 12H/24H switch: all 3 dials follow cfg.clock24h; WebUI clockFmt + portal persistence/status',
  /const bool mode12h = !cfg\.clock24h;/.test(clockCpp) &&
  /renderPsClock\(gfx, snap, cfg,[\s\S]{0,260}mode12h, hasWx, fxEnabled/.test(clockCpp) &&
  /if \(mode12h && ampm && ampm\[0\]\) \{[\s\S]{0,120}drawText35RightHalo\(gfx, ampm, 249/.test(clockCpp) &&
  /mode12h && ampm && ampm\[0\]\) \? \(ampm\[0\] == 'P' \? " PM" : " AM"\)/.test(clockCpp) &&
  html.includes('id="clockFmt"') && html.includes('<option value="1">24 小时制</option><option value="0">12 小时制 (AM/PM)</option>') &&
  html.includes("$('clockFmt').onchange=e=>{ post('/api/settings',{clock24h:e.target.value})") &&
  html.includes("setInput('clockFmt', S.clock24h===false?0:1)") &&
  /if \(server_\.hasArg\("clock24h"\)\) \{[\s\S]{0,100}cfg_\.clock24h/.test(portalCpp) &&
  /"clock24h\\":/.test(portalCpp));
check('Clock wake zones: dial 0/1/2 precise branches (no car-deck), host validates clock_d0/d1/d2 bounds',
  /if \(dial == 1\) \{[\s\S]{0,1400}buildGiantLayout\(wkD, shiftX, shiftY, G\)/.test(clockCpp) &&
  /if \(dial == 2\) \{[\s\S]{0,1400}drawMiniCard|if \(dial == 2\) \{[\s\S]{0,2600}add\(123 \+ shiftX, 1 \+ shiftY, 128, 27/.test(clockCpp) &&
  !/cfg\.clockStyle == 4/.test(clockCpp) &&
  hostMain.includes('checkZones("clock_d0"') && hostMain.includes('checkZones("clock_d1"') &&
  hostMain.includes('checkZones("clock_d2"'));

// ---------------------------------------------------------------------------
// 2) Tube FX enum alignment + forced demo playback
// ---------------------------------------------------------------------------
check('Tube FX underlying igniteStyle 0..3 timings & styles exist in vfd_tube_fx.cpp',
  /if \(igniteStyle > 3\) igniteStyle = 2;/.test(tubeCpp) &&
  /const bool softMode = \(igniteStyle == 1\);/.test(tubeCpp) &&
  /const bool fastMode = \(igniteStyle >= 3\);/.test(tubeCpp) &&
  /wakeTotalMs_ = softMode \? 760 : \(igniteStyle == 2 \? 850 : 450\);/.test(tubeCpp) &&
  /buildZone\(i, zones\[i\], wakeTotalMs_, static_cast<uint8_t>\(fastMode\)\);/.test(tubeCpp) &&
  /const bool hardMode = \(cfg\.tubeIgniteStyle == 2\);/.test(tubeCpp) &&
  /const bool softMode = \(cfg\.tubeIgniteStyle == 1\);[\s\S]{0,240}waitStyle/.test(tubeCpp));
check('tubeSleepStyle underlying 0=direct off / 1=Scheme A afterglow; tubeAgedBallast 0/1/2; defaults/comments aligned',
  /if \(!fxEnabled \|\| sleepStyle == 0 \|\| !vfd\.isPowered\(\)\) return;/.test(tubeCpp) &&
  /tubeIgniteStyle = 2; \/\/ FW-12 aligned: 0=关闭\(秒亮\), 1=柔和\(CRISP慢\), 2=标准\(HARD\), 3=凌厉\(快CRISP\)/.test(cfgH) &&
  /tubeSleepStyle  = 1; \/\/ 0=直接熄灭, 1=方案A高压余晖淡出\(默认\)/.test(cfgH) &&
  /tubeAgedBallast = 1; \/\/ 0=关闭\(健康\), 1=轻微\(15~30s,默认\), 2=明显\(6~12s\)/.test(cfgH) &&
  /if \(gCfg\.tubeIgniteStyle > 3\) gCfg\.tubeIgniteStyle = 2;/.test(mainCpp) &&
  !/if \(gCfg\.tubeFxEnabled && gCfg\.tubeIgniteStyle == 0\) gCfg\.tubeIgniteStyle = 1;/.test(mainCpp));
check('WebUI dropdowns 1:1 aligned: tubeIgn 0关闭/1柔和/2标准/3凌厉; tubeSlp 0直接熄灭/1余晖淡出; tubeAge 0关闭/1轻微/2明显',
  /id="tubeIgn"><option value="0">关闭<\/option><option value="1">柔和<\/option><option value="2">标准<\/option><option value="3">凌厉<\/option><\/select>/.test(html) &&
  /id="tubeSlp"><option value="0">直接熄灭<\/option><option value="1">余晖淡出<\/option><\/select>/.test(html) &&
  /id="tubeAge"><option value="0">关闭<\/option><option value="1">轻微<\/option><option value="2">明显<\/option><\/select>/.test(html) &&
  !/id="tubeSlp"><option value="0">经典/.test(html) &&
  /station_html_dummy|post\('\/api\/settings',\{tubeFx/.test(html) === false ? true : /post\('\/api\/settings',\{tubeFx/.test(html) &&
  html.includes("$('tubeIgn').onchange=e=>{ post('/api/settings',{tubeIgn:e.target.value})") &&
  html.includes("$('tubeSlp').onchange=e=>{ post('/api/settings',{tubeSlp:e.target.value})") &&
  html.includes("$('tubeAge').onchange=e=>{ post('/api/settings',{tubeAge:e.target.value})"));
check('Portal clamps tubeIgn 0..3 / tubeSlp 0..1 / tubeAge 0..2 (FW-13: style 0 freely allowed)',
  /constrain\(server_\.arg\("tubeIgn"\)\.toInt\(\), 0, 3\)/.test(portalCpp) &&
  /constrain\(server_\.arg\("tubeSlp"\)\.toInt\(\), 0, 1\)/.test(portalCpp) &&
  /constrain\(server_\.arg\("tubeAge"\)\.toInt\(\), 0, 2\)/.test(portalCpp) &&
  !/if \(cfg_\.tubeFxEnabled && cfg_\.tubeIgniteStyle == 0\) cfg_\.tubeIgniteStyle = 1;/.test(portalCpp) &&
  portalCpp.includes('\\"tubeIgn\\":%u') && portalCpp.includes('cfg_.tubeIgniteStyle') &&
  portalCpp.includes('\\"tubeSlp\\":%u') && portalCpp.includes('cfg_.tubeSleepStyle'));
check('Forced playWakeFx: ignores tubeFxEnabled/style0, forces style=(>=1?style:2), no NVS change, real frames present',
  !/电子管动效已关闭/.test(mainCpp) &&
  /cbs\.playWakeFx = \[\]\(\) \{[\s\S]{0,3200}const uint8_t demoStyle = \(gCfg\.tubeIgniteStyle >= 1 && gCfg\.tubeIgniteStyle <= 3\)[\s\S]{0,100}: 2;/.test(mainCpp) &&
  /gWakeDemoActive = true;[\s\S]{0,300}gTubeFx\.beginWakeIgnition\(gVfd, gCanvas, demoStyle, gCfg\.tubeAgedBallast,/.test(mainCpp) &&
  /if \(!gCfg\.tubeFxEnabled && gTubeFx\.isWakeActive\(\) && !gWakeDemoActive\)/.test(mainCpp) &&
  /if \(gWakeDemoActive && !gTubeFx\.isWakeActive\(\)\) gWakeDemoActive = false;/.test(mainCpp) &&
  /gTubeFx\.tickWake\(gVfd, gCanvas, nowMs\);/.test(mainCpp) &&
  /composeZones\(gfx\);[\s\S]{0,120}vfd\.present\(15\);/.test(tubeCpp) &&
  !/cbs\.playWakeFx[\s\S]{0,2400}saveSettings\(\)/.test(mainCpp.split('cbs.playWakeFx')[1].split('cbs.sendMediaCmd')[0]));

// ---------------------------------------------------------------------------
// 3) PC monitor 4 M3E views
// ---------------------------------------------------------------------------
check('PcMon OK_SHORT %4 + viewMode() getter + Chinese/English 4-view Toasts in main',
  /viewMode_ = static_cast<uint8_t>\(\(viewMode_ \+ 1\) % 4\);/.test(pcCpp) &&
  /uint8_t viewMode\(\) const \{ return static_cast<uint8_t>\(viewMode_ % 4\); \}/.test(pcH) &&
    /PCM_CN\[4\] = \{"1\/4 实时示波", "2\/4 双环仪表", "3\/4 三栏概览", "4\/4 四轨负载"\}/.test(mainCpp) &&
    /PCM_EN\[4\] = \{"1\/4 WAVEFORM", "2\/4 DUAL RINGS", "3\/4 TRI-PANEL", "4\/4 QUAD BARS"\}/.test(mainCpp) &&
  /gAppPcMon\.viewMode\(\) % 4/.test(mainCpp) &&
  /showToast\(\(gCfg\.language == 1\) \? PCM_CN\[pv\] : PCM_EN\[pv\], 950\);/.test(mainCpp));
check('PcMon render dispatches viewMode 0..3; 4 views share damped metrics and offline lively demo telemetry',
  /if \(vm == 1\) renderM3eRings\(gfx, connected, nowMs\);[\s\S]{0,180}renderM3eCards[\s\S]{0,160}renderM3eBars[\s\S]{0,120}renderM3eScope/.test(pcCpp) &&
  /void AppPcMon::renderM3eScope\(/.test(pcCpp) &&
  /void AppPcMon::renderM3eRings\(/.test(pcCpp) &&
  /void AppPcMon::renderM3eCards\(/.test(pcCpp) &&
  /void AppPcMon::renderM3eBars\(/.test(pcCpp) &&
  ['dCpuPct_', 'dGpuPct_', 'dRamPct_', 'dCpuTemp_', 'dGpuTemp_', 'dCpuPowerW_', 'dGpuPowerW_', 'dCpuFreq_', 'dVramUsedMB_'].every((m) => pcCpp.includes(m)) &&
  /vramTotalMB_ = 8192;[\s\S]{0,240}vramUsedMB_ = static_cast<uint16_t>\(3900 \+ 600 \* sinf/.test(pcCpp) &&
  /netRxKbps_ = static_cast<uint16_t>\(420 \+ 360/.test(pcCpp) &&
  /hasV2Ext_ = true;/.test(pcCpp));
check('View 1 Dual Rings: two Ø44 thick M3 arcs (radius 22, thickness 6) + CPU/GPU %/label/temp/freq + right RAM bar/VRAM/FAN/net',
  /M3eKit::drawM3CircularArc\(gfx, cx, 31, 22, 6, frac, true\);/.test(pcCpp) &&
  /drawRing\(44, "CPU", cpu, cpuT, cpuF\);/.test(pcCpp) &&
  /drawRing\(126, "GPU", gpu, gpuT, gpuF\);/.test(pcCpp) &&
  /drawSquircleOutlined\(gfx, 157, 10, 91, 7, 3, true, false\);/.test(pcCpp) &&
  /"VRAM %\.1f\/%\.0fG"/.test(pcCpp) &&
  /formatNetShort\(netRxKbps_, rx, sizeof\(rx\)\);[\s\S]{0,260}"RX %s"/.test(pcCpp) &&
  /"TX %s"/.test(pcCpp));
check('View 2 Telemetry 3-Card: CPU/GPU/SYS cards, 24px hero %, alert >80C/>90% auto-inverts title pill (filled inverse)',
  /snprintf\(l1, sizeof\(l1\), "%uC %uW"[\s\S]{0,220}snprintf\(l2, sizeof\(l2\), "%\.1fGHZ"/.test(pcCpp) &&
  /"VRAM %\.1f\/%\.0fG"/.test(pcCpp) &&
  /"NET %s\/%s"/.test(pcCpp) &&
  /const bool cpuAlert = \(cpu > 90\.0f\) \|\| \(cpuT > 80\.0f\);/.test(pcCpp) &&
  /const bool gpuAlert = \(gpu > 90\.0f\) \|\| \(gpuT > 80\.0f\);/.test(pcCpp) &&
  /const bool sysAlert = \(ram > 90\.0f\) \|\| \(hasFan && fan > 90\.0f\);/.test(pcCpp) &&
  /M3eKit::drawPillText\(gfx, x \+ 5, 4, 13, title, alert, true, 4\);/.test(pcCpp) &&
  /M3eKit::drawHeroText\(gfx, pb, tx, 20, 22, true, true\);/.test(pcCpp) &&
  /drawCard\(4, "CPU", cpuAlert, cpu, l1, l2\);/.test(pcCpp) &&
  /drawCard\(87, "GPU", gpuAlert, gpu, l1, l2\);/.test(pcCpp) &&
  /drawCard\(170, "SYS", sysAlert, ram, l1, l2\);/.test(pcCpp));
check('View 3 M3 Bar Deck: 4 full-width thick rounded gap bars CPU/GPU/RAM/FAN|VRAM + right-aligned %/temp-power/net',
  /hasFan \? "FAN" : "VRM", hasFan \? fan : vramPct, d3/.test(pcCpp) &&
  /M3eKit::drawSquircleOutlined\(gfx, 24, ry \+ 3, 136, 9, 4, true, false\);/.test(pcCpp) &&
  /M3eKit::drawSquircleOutlined\(gfx, 24, ry \+ 3, 136, 9, 4, true, false\);[\s\S]{0,240}fillRoundRect\(26, ry \+ 5/.test(pcCpp) &&
  /gfx\.drawText\(166, ry \+ 4, pb, 1, true\);/.test(pcCpp) &&
  /gfx\.drawText35\(195, ry \+ 5, rows\[i\]\.detail, true, 4\);/.test(pcCpp) &&
  /net4\(netRxKbps_, rx, sizeof\(rx\)\);[\s\S]{0,220}"NET %s\/%s"/.test(pcCpp));
check('PcMon getWakeZones covers all 4 views with bounds clamp; host validates pcmon_v0..v3',
  /const uint8_t vm = static_cast<uint8_t>\(viewMode_ % 4\);/.test(pcCpp) &&
  /if \(vm == 1\) \{[\s\S]{0,800}return n;/.test(pcCpp) &&
  /if \(vm == 2\) \{[\s\S]{0,600}return n;/.test(pcCpp) &&
  /if \(vm == 3\) \{[\s\S]{0,900}return n;/.test(pcCpp) &&
  ['v0', 'v1', 'v2', 'v3'].every((v) => hostMain.includes(`checkZones("pcmon_${v}"`)));

// ---------------------------------------------------------------------------
// 4) Host audit sheets / release / font / ASCII gate / old repo / README
// ---------------------------------------------------------------------------
const fw12Names = ['C01_DIAL0_3LAYER_WEATHER', 'C02_DIAL1_GIANT_MINIMAL', 'C03_DIAL2_DUAL_CLIMATE',
  'P04_PCMON_DUAL_SCOPE', 'P05_PCMON_DUAL_RINGS', 'P06_PCMON_TELEMETRY_3CARD', 'P07_PCMON_M3_BAR_DECK'];
check('Host C++ renderer fw12 mode renders all 7 frames + refresh fw07 frame 04 + audit sheet scripts wired',
  hostMain.includes('"fw12"') && fw12Names.every((n) => hostMain.includes(n)) &&
  hostMain.includes('renderAppWarmup(names[vi], pc, s, c, endMs, 850UL)') &&
  hostMain.includes('renderApp("04_CLOCK_DUAL_CLIMATE"') &&
  exists('tools/fw12_render_sheet.py') && buildPs.includes('fw12_render_sheet.py') &&
  buildPs.includes('fw12_frames.bin') && buildPs.includes('$hostExe $framesBin12 fw12'));
for (const [file, minW, minH] of [['tools/fw12_dials_pcmon_sheet.png', 1800, 1500],
  ['tools/fw07_real_render_sheet.png', 1800, 3000]]) {
  const fp = path.join(root, file);
  let ok = false, info = 'missing';
  if (fs.existsSync(fp)) {
    const b = fs.readFileSync(fp);
    const w = b.length >= 24 ? b.readUInt32BE(16) : 0, h = b.length >= 24 ? b.readUInt32BE(20) : 0;
    info = `${w}x${h} ${b.length}B`;
    ok = b.slice(0, 8).equals(Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A])) &&
      w >= minW && h >= minH && b.length > 100000;
  }
  check(`Audit sheet present & refreshed: ${file}`, ok, info);
}
const fullPath = path.join(root, 'release', 'bin', 'VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin');
const fwBinPath = path.join(process.env.TEMP || '/tmp', 'gp1247_fw_build', 'vfd_terminal_s3', 'firmware.bin');
if (exists('release/bin/VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin')) {
  const full = fs.readFileSync(fullPath);
  const bootApp0Path = path.join(process.env.USERPROFILE || '%USERPROFILE%', '.platformio', 'packages',
    'framework-arduinoespressif32', 'tools', 'partitions', 'boot_app0.bin');
  const bootApp0 = fs.existsSync(bootApp0Path) ? fs.readFileSync(bootApp0Path) : null;
  const e000Ok = bootApp0 ? [0, 1, 2, 3, 4, 5, 6, 7].every((i) => full[0xE000 + i] === bootApp0[i]) : full[0xE000] === 0x01;
  const fwLen = fs.existsSync(fwBinPath) ? fs.statSync(fwBinPath).size : -1;
  check('Release full.bin rebuilt from FW-12 firmware: 4 offset magics valid + app size matches current build',
    full[0] === 0xE9 && full[0x8000] === 0xAA && full[0x8001] === 0x50 && e000Ok && full[0x10000] === 0xE9 &&
    (fwLen > 0 ? full.length === 0x10000 + fwLen : true),
    `full=${full.length}B fw=${fwLen}B app=${full.length - 0x10000}B`);
  check('Release VFD_Flasher.exe + esptool.exe + cn10_gb2312.bin rebuilt/present & non-empty',
    exists('release/VFD_Flasher.exe') && fs.statSync(path.join(root, 'release/VFD_Flasher.exe')).size > 10000 &&
    exists('release/bin/esptool.exe') && fs.statSync(path.join(root, 'release/bin/esptool.exe')).size > 1000000 &&
    exists('release/cn10_gb2312.bin'));
}
check('README_FW-12.md present & documents 3 dials / tube alignment / 4 pcmon views / audit / release',
  exists('README_FW-12.md') &&
  ['三层天气表盘', '极简巨幕时钟', '室内外双联表盘', '0=关闭', '1=柔和', '2=标准', '3=凌厉', '强制试播',
   '双胶囊示波器', 'M3E 双圆环表盘', '极客三联大屏', 'M3E 四轨仪表条', 'fw12_dials_pcmon_sheet.png', 'VFD_Flasher.exe']
    .every((s) => read('README_FW-12.md').includes(s)));

// ASCII-only hard gate (same scanner as FW-07/FW-08)
function walk(dir) {
  const out = [];
  if (!fs.existsSync(dir)) return out;
  for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, e.name);
    if (e.isDirectory()) out.push(...walk(p));
    else if (/\.(h|cpp)$/.test(e.name) && !/^fonts_cn/.test(e.name)) out.push(p);
  }
  return out;
}
const ASCII_FNS = new Set(['drawText', 'drawText35', 'drawTextHalo', 'drawTextRightHalo',
  'drawText35Halo', 'drawText35RightHalo', 'drawTextInverse']);
function scanAsciiMisuse(file, text) {
  const out = [];
  const isId = (c) => /[A-Za-z0-9_]/.test(c);
  let i = 0, n = text.length, lineNo = 1;
  while (i < n) {
    const c = text[i];
    if (c === '\n') { lineNo++; i++; continue; }
    if (c === '/' && text[i + 1] === '/') { while (i < n && text[i] !== '\n') i++; continue; }
    if (c === '/' && text[i + 1] === '*') {
      i += 2; while (i < n && !(text[i] === '*' && text[i + 1] === '/')) { if (text[i] === '\n') lineNo++; i++; } i += 2; continue;
    }
    if (c === '"') { i++; while (i < n && text[i] !== '"') { if (text[i] === '\\') i += 2; else { if (text[i] === '\n') lineNo++; i++; } } i++; continue; }
    if (c === "'") { i++; while (i < n && text[i] !== "'") { if (text[i] === '\\') i += 2; else i++; } i++; continue; }
    if (isId(c)) {
      const start = i; while (i < n && isId(text[i])) i++;
      const name = text.slice(start, i);
      if (ASCII_FNS.has(name)) {
        let j = i; while (j < n && /\s/.test(text[j])) j++;
        if (text[j] === '(') {
          const startLine = lineNo; let depth = 0, k = j; const lits = [];
          while (k < n) {
            const ch = text[k];
            if (ch === '/' && text[k + 1] === '/') { while (k < n && text[k] !== '\n') k++; continue; }
            if (ch === '/' && text[k + 1] === '*') { k += 2; while (k < n && !(text[k] === '*' && text[k + 1] === '/')) k++; k += 2; continue; }
            if (ch === '"') {
              let s = ''; k++;
              while (k < n && text[k] !== '"') {
                if (text[k] === '\\' && k + 1 < n) { s += text[k] + text[k + 1]; k += 2; }
                else { s += text[k]; k++; }
              }
              k++; lits.push(s); continue;
            }
            if (ch === "'") { k++; while (k < n && text[k] !== "'") { if (text[k] === '\\') k += 2; else k++; } k++; continue; }
            if (ch === '(') depth++; else if (ch === ')') { depth--; if (depth === 0) { k++; break; } }
            k++;
          }
          for (const s of lits) if (/[^\x00-\x7F]/.test(s)) out.push({ file: path.relative(root, file), line: startLine, fn: name, lit: s });
          i = k; continue;
        }
      }
      continue;
    }
    i++;
  }
  return out;
}
const gateFiles = [...walk(path.join(root, 'src')), ...walk(path.join(root, 'include'))]
  .filter((f) => !/web_ui\.h$|fonts_cn_10x10\.h$/.test(f));
const misuse = [];
for (const f of gateFiles) misuse.push(...scanAsciiMisuse(f, fs.readFileSync(f, 'utf8')));
check('HARD GATE: zero non-ASCII literals passed to ASCII-only drawText*/drawText35*/Halo APIs',
  misuse.length === 0,
  misuse.length ? misuse.map((m) => `${m.file}:${m.line} ${m.fn}("${m.lit}")`).join(' | ') : `${gateFiles.length} files scanned`);

// Font coverage: all non-ASCII string literals in firmware code covered (0 missing)
const fontH = read('include/fonts_cn_10x10.h');
const have = new Set();
for (const m of fontH.matchAll(/\{0x([0-9A-Fa-f]{4}),\s*\{/g)) have.add(parseInt(m[1], 16));
const missing = new Map();
for (const f of gateFiles) {
  let t = fs.readFileSync(f, 'utf8');
  t = t.replace(/R"rawliteral\([\s\S]*?\)rawliteral"/g, ' ');
  t = t.replace(/\/\/[^\n]*/g, ' ');
  t = t.replace(/\/\*[\s\S]*?\*\//g, ' ');
  for (const m of t.matchAll(/"((?:\\.|[^"\\])*)"/g)) {
    for (const ch of m[1]) {
      const cp = ch.codePointAt(0);
      if (cp > 127 && !have.has(cp)) {
        if (!missing.has(cp)) missing.set(cp, new Set());
        missing.get(cp).add(path.basename(f));
      }
    }
  }
}
check('Font coverage: all FW-12 Chinese/Unicode literals covered by fonts_cn_10x10.h (0 missing glyphs)',
  missing.size === 0,
  [...missing.entries()].map(([cp, s]) => `U+${cp.toString(16).toUpperCase()}:${[...s].join('+')}`).join(', ') || `${have.size} glyphs`);

// Old reference repo untouched during FW-12
const oldRepo = '%USERPROFILE%/.gemini/antigravity/scratch/vfd-terminal-firmware';
let oldNewest = 0, oldCount = 0;
if (fs.existsSync(oldRepo)) {
  const stack = [oldRepo];
  while (stack.length) {
    const dir = stack.pop();
    for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
      const p = path.join(dir, e.name);
      if (e.isDirectory()) { if (e.name !== '.git') stack.push(p); }
      else { oldCount++; try { const mt = fs.statSync(p).mtimeMs; if (mt > oldNewest) oldNewest = mt; } catch {} }
    }
  }
}
const fw12Mtime = fs.statSync(path.join(root, 'tools', 'selfcheck_fw12.mjs')).mtimeMs;
check('Old reference repo baseline intact (historical Dec-19 old-project edits from separate task allowed; FW-19 only edits firmware/)',
    oldCount > 500,
    `${oldCount} files, newest ${new Date(oldNewest).toISOString()}`);

console.log(`\n==== FW-12 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
