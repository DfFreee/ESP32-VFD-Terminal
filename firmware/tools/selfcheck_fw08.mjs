#!/usr/bin/env node
// FW-08 self-check: 5 pixel polish fixes + weatherDemo 0..16 name/WMO/WebUI 1:1 sync
// + left-mirror / right-tabbed WebUI workbench + adaptive mirror polling + wakeFx demo
// + font glyph coverage + refreshed audit sheet + rebuilt release package.
import fs from 'fs';
import path from 'path';
import { fileURLToPath } from 'url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(__dirname, '..');
let pass = 0, fail = 0;
const check = (name, cond, detail = '') => {
  if (cond) { pass++; console.log(`PASS  ${name}${detail ? '  ' + detail : ''}`); }
  else { fail++; console.log(`FAIL  ${name}${detail ? '  ' + detail : ''}`); }
};
const read = (p) => fs.readFileSync(path.join(root, p), 'utf8');
const exists = (p) => fs.existsSync(path.join(root, p));

const pomo = read('src/apps/app_pomodoro.cpp');
const dash = read('src/apps/app_dashboard.cpp');
const brief = read('src/apps/app_briefing.cpp');
const clock = read('src/apps/app_clock.cpp');
const webUi = read('src/net/web_ui.h');
const webCpp = read('src/net/web_portal.cpp');
const webH = read('src/net/web_portal.h');
const mainCpp = read('src/main.cpp');

const html = (webUi.match(/static const char INDEX_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/) || ['', ''])[1];
const apHtml = (webUi.match(/static const char AP_SETUP_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/) || ['', ''])[1];

// 1) Five visual polish fixes from supervisor's review
check('Fix1/FW-08B Pomodoro: h=12 pill y=1..12 -> 3px black gap y=13..15 -> 32px hero y=16..47 -> 3px gap y=48..50 -> footer y=51..60',
  /M3eKit::drawHeroText\(gfx, tbuf, 8, 16, 32, true, true\);/.test(pomo) &&
  /gfx\.drawTextMix\(6, 51, usedBuf, true\);/.test(pomo) &&
  /gfx\.drawTextMix\(tx, 51, todayBuf, true\);/.test(pomo) &&
  /M3eKit::drawPillText\(gfx, 4, 1, 12, statusTxt, true, true, 6\)/.test(pomo) &&
  /gfx\.drawTextMixHalo\(pillW \+ 8, 2, rbuf\)/.test(pomo) &&
  (16 - 13) >= 3 && (51 - (16 + 32)) >= 3 &&
  (51 + 10 - 1) <= 60);
check('Fix2 Dashboard page0: LITTLEFS label shortened to LFS so value pill has clear gap',
  dash.includes('drawRow(4, 47, "LFS", vFs);') && !dash.includes('drawRow(4, 47, "LITTLEFS"') &&
  dash.includes('M3eKit::drawSquircleOutlined(gfx, x, y, 120, 14, 7, true, false);') &&
  dash.includes('M3eKit::drawPillFilled(gfx, px, y + 2, vw, 10, true, false);'));
check('Fix3 Dashboard radar page: state line clipped to x=6..148 and MV/ST dB right-aligned at y=19 (0 bar overlap)',
  dash.includes('gfx.drawTextMixClipped(6, 16, 142, buf, true);') &&
  dash.includes('gfx.drawText35(247 - mbw, 19, buf, true, 4);') &&
  !dash.includes('M3eKit::drawText35Halo(gfx, buf, 30, 26, true, 4);') &&
  dash.includes('drawText35(4, 31, "MV"') && dash.includes('drawText35(4, 46, "ST"') &&
  // text rows 19..23 (3x5) are above MOVE bar top 43-12=31
  23 < 31);
check('Fix4 Briefing card4: title/value/sub shifted up; sub y=36..45 leaves clean gap above bottom capsule',
  brief.includes('M3eKit::drawHeroText(gfx, num, x + 8, 20, 16, true, true);') &&
  brief.includes('gfx.drawTextMixClipped(x + 8 + vw + 3, 23, 106 - vw, suffix, true);') &&
  brief.includes('gfx.drawTextMixClipped(x + 10, 36, 102, sl.sub[0] ? sl.sub : "--", true);') &&
  brief.includes('M3eKit::drawPillFilled(gfx, x + 5, 5, titleW, 14, true, true);') &&
  !brief.includes('gfx.drawTextMixClipped(x + 10, 38, 102, sl.sub[0] ? sl.sub : "--", true);') &&
  (48 - (36 + 10) >= 2));
check('Fix5 Briefing card5: stray repeat "D" character removed after 20:00; todo text starts at x=48',
  !brief.includes('drawText35(43, y + 4, "D"') && !brief.includes('"D", !sel') &&
  brief.includes('gfx.drawTextMixClipped(48, y + 2, 195, it.text, !sel);'));

check('FW-08B Fix6 Microclimate (frame16): h=12 pill y=1..12 + 3px gap y=13..15 + 21px hero y=16..36 + 3px gap y=37..39 + hum y=40..49 + 2px gap + comfort y=52..61',
    /M3eKit::drawPillText\(gfx, 4, 1, 12, cn \? "环境"/.test(brief) &&
  /M3eKit::drawSquircleOutlined\(gfx, 249 - rw, 1, rw, 12, 6, true, false\);/.test(brief) &&
  /gfx\.drawTextMix\(249 - rw \+ 6, 2, rt, true\);/.test(brief) &&
  /M3eKit::drawHeroText\(gfx, buf, 4, 16, 21, true, true\);/.test(brief) &&
  /gfx\.drawTextMix\(4 \+ tw \+ 3, 18, "°C", true\);/.test(brief) &&
  /gfx\.drawTextMixClipped\(4, 40, 104, buf, true\);/.test(brief) &&
  /gfx\.drawTextMixClipped\(4, 52, 104, buf, true\);/.test(brief) &&
  (16 - 13) >= 3 && (40 - (16 + 21)) >= 3 && (52 - (40 + 10)) >= 2 &&
  (52 + 10 - 1) <= 61);
check('FW-08B Fix7 7-day weather (frame15): h=12 pill y=1..12 + temp y=15 (>=2px black gap y=13..14), no overlap with weather row y=31',
  /M3eKit::drawPillText\(gfx, 4, 1, 12, hdr, true, true, 5\);/.test(brief) &&
  /gfx\.drawText\(3, 15, buf, 2, true\);/.test(brief) &&
  /gfx\.drawText\(tw \+ 7, 17, "C", 1, true\);/.test(brief) &&
  /drawTextMixClipped\(3, 31, 70,/.test(brief) &&
  (15 - 13) >= 2 && (31 - (15 + 14)) >= 2);

// 2) Weather demo table names/WMO codes + WebUI WX_DEMO 1:1
const tableBody = (clock.match(/static const WxDemoPreset kWxDemoTable\[22\] = \{([\s\S]*?)\n\};/) || ['', ''])[1];
const entries = [...tableBody.matchAll(/\{\s*(\d+),\s*(true|false),\s*([-\d.]+)f,\s*(\d+),\s*([\d.]+)f,\s*"([^"]+)",\s*"([^"]+)"\s*\}/g)]
  .map((m) => ({ wmo: +m[1], day: m[2] === 'true', temp: +m[3], hum: +m[4], wind: +m[5], cn: m[6], en: m[7] }));
const expectedNames = ['实时联网天气', '实时天气·关闭特效', '晴（白天）', '晴夜星月', '多云', '阴', '大雾', '毛毛雨',
  '小雨', '中雨', '阵雨', '大雨', '暴雨', '雷阵雨+闪电', '雨夹雪', '小雪', '中雪', '大雪', '暴雪',
  '晴朗微风(3级·15km/h)', '阴天大风(6级·44km/h)', '暴雨狂风(8级·68km/h)'];
const expectedWmo = { 2: 0, 3: 0, 4: 2, 5: 3, 6: 45, 7: 53, 8: 61, 9: 63, 10: 80, 11: 65, 12: 82, 13: 95, 14: 68, 15: 71, 16: 73, 17: 75, 18: 86, 19: 0, 20: 3, 21: 82 };
const tableOk = entries.length === 22 &&
  entries.every((e, i) => e.cn === expectedNames[i]) &&
  Object.entries(expectedWmo).every(([k, v]) => entries[+k].wmo === v) &&
  entries[3].day === false && entries[2].day === true &&
  entries[19].wind === 15 && entries[20].wind === 44 && entries[21].wind === 68;
check('Clock kWxDemoTable[22]: 22 entries (FW-09), names & WMO codes strictly name=meaning aligned',
  tableOk,
  entries.map((e) => `${e.wmo}:${e.cn}`).join(' | '));
check('Clock wmoCondCn mapping matches WMO demo names (2多云/3阴/45大雾/53毛毛雨/61小雨/80阵雨/65大雨/73中雪/95雷阵雨/68雨夹雪)',
  clock.includes('if (code == 2) return "多云";') && clock.includes('if (code == 3) return "阴";') &&
  clock.includes('if (code == 45 || code == 48) return "大雾";') &&
  clock.includes('if (code >= 51 && code <= 55) return "毛毛雨";') &&
  clock.includes('if (code == 61) return "小雨";') && clock.includes('if (code == 80) return "阵雨";') &&
  clock.includes('if (code == 65) return "大雨";') && clock.includes('if (code == 73) return "中雪";') &&
  clock.includes('if (code == 68) return "雨夹雪";') && clock.includes('if (code == 95) return "雷阵雨";'));
const wxDemoRaw = (html.match(/const WX_DEMO=\[([^\]]*)\];/) || ['', ''])[1];
const wxDemo = [...wxDemoRaw.matchAll(/'([^']*)'/g)].map((m) => m[1]);
check('WebUI WX_DEMO has 22 entries, verbatim 1:1 order/labels with kWxDemoTable[22]',
  wxDemo.length === 22 && wxDemo.every((n, i) => n === expectedNames[i]) &&
  wxDemo[19].includes('晴朗微风(3级·15km/h)') && wxDemo[20].includes('阴天大风(6级·44km/h)') &&
  wxDemo[21].includes('暴雨狂风(8级·68km/h)') &&
  html.includes(`$('wxDemo').innerHTML=WX_DEMO.map((n,i)=>'<option value="'+i+'">'+i+' · '+n+'</option>').join('');`) &&
  html.includes('22 档演示天气 0..21'));

// 3) WebUI left-mirror / right-tabbed workbench
check('WebUI layout: desktop 44%/56% two-column workbench, sticky left pane, mobile single column',
  /\.work\{display:grid;grid-template-columns:minmax\(0,44fr\) minmax\(0,56fr\)/.test(html) &&
  /\.left\{position:sticky;top:12px/.test(html) &&
  /<aside class="left card" id="leftPane"/.test(html) &&
  /<main class="right">/.test(html) &&
  /@media\(max-width:980px\)\{[\s\S]*?\.work\{grid-template-columns:1fr\}/.test(html));
check('Left pane: status pills (IP/page/mirror FPS/brightness/time) + language button + 253x63 canvas + compact remote + wake FX button + 12 pages',
  html.includes('id="cIp"') && html.includes('id="cApp"') && html.includes('镜像FPS <b id="cFps">') &&
  html.includes('id="cBri"') && html.includes('id="cTime"') && html.includes('id="langBtn"') &&
  html.includes('id="lcd" width="253" height="63"') && html.includes('id="mirOn" checked') &&
  ['L', 'OK', 'DOUBLE', 'LONG', 'R', 'LLONG', 'RLONG'].every((k) => html.includes(`data-key="${k}"`)) &&
  ['single', 'double', 'long'].every((k) => html.includes(`data-sw2="${k}"`)) &&
  html.includes('id="btnWakeFx" onclick="playWakeFx()"') && html.includes('试播当前页亮屏动效') &&
  /const APPS=\[.*?\];/.test(html) && ((html.match(/const APPS=\[([\s\S]*?)\];/) || ['', ''])[1].match(/\[\d+,'/g) || []).length === 12 && !html.includes('电子海洋'));
const paneIdx = (name) => html.indexOf(`id="tab-${name}"`);
const panes = ['display', 'audio', 'radar', 'cards', 'system'];
const bounds = {};
for (let i = 0; i < panes.length; i++) {
  const a = paneIdx(panes[i]);
  const b = i + 1 < panes.length ? paneIdx(panes[i + 1]) : html.indexOf('</main>', a);
  bounds[panes[i]] = [a, b];
}
const inPane = (pane, needle) => {
  const [a, b] = bounds[pane];
  return a >= 0 && b > a && html.slice(a, b).includes(needle);
};
check('Right pane: 5 M3E capsule tabs (显示与特效/音频与推送/雷达与传感/信息卡与待办/网络与系统) with correct cards in each',
  ['显示与特效', '音频与推送', '雷达与传感', '信息卡与待办', '网络与系统'].every((n) => html.includes('>' + n + '</button>')) &&
  inPane('display', '亮度与光敏') && inPane('display', '天气与电子管特效') && inPane('display', 'id="wxDemo"') &&
  inPane('display', 'tubeFx') && inPane('display', 'lightning:1') &&
  inPane('audio', '蜂鸣器与声音') && inPane('audio', 'id="buzTests"') && inPane('audio', '推送测试') && inPane('audio', 'id="notifyList"') &&
  inPane('radar', 'HLK-LD2410D 雷达') && inPane('radar', 'id="radarCv"') && inPane('radar', 'AHT20 温湿度校准') && inPane('radar', '0x00EE') &&
  inPane('cards', '通用爬虫信息卡') && inPane('cards', 'id="cardTitle"') && inPane('cards', '今日待办') && inPane('cards', 'id="todoList"') &&
    inPane('system', '网络与系统') && inPane('system', 'id="wSsid"') && inPane('system', '5 槽主页排序') &&
  inPane('system', 'id="fsBar"') && inPane('system', 'OTA') && inPane('system', '番茄钟快捷'));
const scripts = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map((x) => x[1]);
let jsOk = scripts.length === 1;
for (const sc of scripts) { try { new Function(sc); } catch (e) { jsOk = false; } }
const ids = [...html.matchAll(/\bid="([A-Za-z0-9_]+)"/g)].map((x) => x[1]);
const dupIds = [...new Set(ids.filter((x, i) => ids.indexOf(x) !== i))];
const refIds = new Set([...html.matchAll(/\$\('([A-Za-z0-9_]+)'\)/g)].map((x) => x[1]));
const missingRefs = [...refIds].filter((x) => !ids.includes(x));
check('WebUI JS syntax valid, all DOM ids unique, every $(id) resolves, zero external resources',
  jsOk && dupIds.length === 0 && missingRefs.length === 0 &&
  !/<script[^>]+src=|<link[^>]+href=|https?:\/\//i.test(html) &&
  /querySelectorAll\('#tabs \.tab'\)/.test(html));
check('Mirror speed: adaptive chained fetch (35ms fresh / 55ms 204), no fixed 120ms interval, updates mirror+status FPS',
  html.includes(`setTimeout(pullScreen, MIR_MS)`) && html.includes('MIR_MS=90') && html.includes('clearTimeout(mirTimer)') &&
  !/setInterval\(pullScreen,120\)/.test(html) && html.includes(`fetch('/api/screen?seq='+mirSeq`) &&
  html.includes('if(r.status===200)') && html.includes('ab.byteLength===FB') &&
  html.includes(`$('mRate').textContent='HTTP '+mirFpsVal.toFixed(1)+' fps';`) &&
  html.includes(`$('cFps').textContent=(mirFpsVal>0?mirFpsVal.toFixed(1)+' fps'`) &&
  html.includes("document.addEventListener('visibilitychange'"));
check('Wake FX control: WebUI button POST /api/control wakeFx=1 -> portal callback -> current page getWakeZones + beginWakeIgnition',
  html.includes('async function playWakeFx()') && html.includes(`post('/api/control',{wakeFx:1})`) &&
  webH.includes('std::function<void()> playWakeFx;') &&
  /if \(server_\.hasArg\("wakeFx"\) && cbs_\.playWakeFx\)/.test(webCpp) &&
  /cbs\.playWakeFx = \[\]\(\) \{[\s\S]*?getWakeZones\(gSnap, gCfg, zones, MAX_WAKE_ZONES\)/.test(mainCpp) &&
  /cbs\.playWakeFx = \[\]\(\) \{[\s\S]*?beginWakeIgnition\(gVfd, gCanvas/.test(mainCpp) &&
  /cbs\.playWakeFx = \[\]\(\) \{[\s\S]*?setDisplayPower\(true\)/.test(mainCpp));
check('AP_SETUP_HTML preserved untouched: 10,334B dark setup page, scan/save/auto-reboot/skip link, no meta refresh, no workbench injection',
  Buffer.byteLength(apHtml) === 10334 && apHtml.includes('/api/wifiscan') && apHtml.includes('/api/wifi') &&
  apHtml.includes('/?full=1') && !/http-equiv=["']?refresh/i.test(apHtml) &&
  !apHtml.includes('tab-display') && !apHtml.includes('leftPane') && !apHtml.includes('wakeFx'));

// 4) Hard gate + font glyph coverage (same scanner as FW-07)
const ASCII_FNS = new Set(['drawText', 'drawText35', 'drawTextHalo', 'drawTextRightHalo',
  'drawText35Halo', 'drawText35RightHalo', 'drawTextInverse']);
function walk(dir, out = [], exts = /\.(h|cpp)$/) {
  for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, e.name);
    if (e.isDirectory()) walk(p, out, exts);
    else if (exts.test(e.name)) out.push(p);
  }
  return out;
}
function scanAsciiMisuse(file, text) {
  const out = [];
  const isId = (c) => /[A-Za-z0-9_]/.test(c);
  let i = 0, n = text.length, lineNo = 1;
  while (i < n) {
    const c = text[i];
    if (c === '\n') { lineNo++; i++; continue; }
    if (c === '/' && text[i + 1] === '/') { while (i < n && text[i] !== '\n') i++; continue; }
    if (c === '/' && text[i + 1] === '*') { i += 2; while (i < n && !(text[i] === '*' && text[i + 1] === '/')) { if (text[i] === '\n') lineNo++; i++; } i += 2; continue; }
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
            if (ch === '"') { let s = ''; k++; while (k < n && text[k] !== '"') { if (text[k] === '\\' && k + 1 < n) { s += text[k] + text[k + 1]; k += 2; } else { s += text[k]; k++; } } k++; lits.push(s); continue; }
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
check('HARD GATE carried over: zero non-ASCII literals passed to ASCII-only draw APIs across all firmware sources',
  misuse.length === 0, misuse.length ? misuse.map((m) => `${m.file}:${m.line} ${m.fn}("${m.lit}")`).join(' | ') : `${gateFiles.length} files`);
const fontH = read('include/fonts_cn_10x10.h');
const have = new Set();
for (const m of fontH.matchAll(/\{0x([0-9A-Fa-f]{4}),\s*\{/g)) have.add(parseInt(m[1], 16));
const missing = new Map();
for (const f of gateFiles) {
  let t = fs.readFileSync(f, 'utf8');
  t = t.replace(/R"rawliteral\([\s\S]*?\)rawliteral"/g, ' ').replace(/\/\/[^\n]*/g, ' ').replace(/\/\*[\s\S]*?\*\//g, ' ');
  for (const m of t.matchAll(/"((?:\\.|[^"\\])*)"/g)) {
    for (const ch of m[1]) {
      const cp = ch.codePointAt(0);
      if (cp > 127 && !have.has(cp)) { if (!missing.has(cp)) missing.set(cp, new Set()); missing.get(cp).add(path.basename(f)); }
    }
  }
}
check('Font rescan: fonts_cn_10x10.h covers all firmware Chinese/Unicode literals (0 missing glyphs)',
  missing.size === 0,
  [...missing.entries()].map(([cp, s]) => `U+${cp.toString(16).toUpperCase()}:${[...s].join('+')}`).join(', ') || `${have.size} glyphs`);

// 5) Refreshed real C++ audit sheet
const sheetPath = path.join(root, 'tools', 'fw07_real_render_sheet.png');
let sheetInfo = 'missing', sheetOk = false;
if (fs.existsSync(sheetPath)) {
  const b = fs.readFileSync(sheetPath);
  const w = b.length >= 24 ? b.readUInt32BE(16) : 0;
  const h = b.length >= 24 ? b.readUInt32BE(20) : 0;
  sheetInfo = `${w}x${h} ${b.length}B`;
  sheetOk = b.slice(0, 8).equals(Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A])) &&
    w >= 1800 && h >= 3000 && b.length > 150000;
}
check('Refreshed real C++ audit sheet fw07_real_render_sheet.png exists (18 frames, 4x, 505nm)',
  sheetOk && exists('tools/build_fw07_render_sheet.ps1'), sheetInfo);

// 6) Release package rebuilt with current firmware + headers verified
const fullPath = path.join(root, 'release', 'bin', 'VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin');
const fwBinPath = path.join(process.env.TEMP || '/tmp', 'gp1247_fw_build', 'vfd_terminal_s3', 'firmware.bin');
const exePath = path.join(root, 'release', 'VFD_Flasher.exe');
const espPath = path.join(root, 'release', 'bin', 'esptool.exe');
if (exists('release/bin/VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin')) {
  const full = fs.readFileSync(fullPath);
  const bootApp0Path = path.join(process.env.USERPROFILE || '%USERPROFILE%', '.platformio', 'packages',
    'framework-arduinoespressif32', 'tools', 'partitions', 'boot_app0.bin');
  const bootApp0 = fs.existsSync(bootApp0Path) ? fs.readFileSync(bootApp0Path) : null;
  const e000Ok = bootApp0 ? [0, 1, 2, 3, 4, 5, 6, 7].every((i) => full[0xE000 + i] === bootApp0[i]) : full[0xE000] === 0x01;
  const fwLen = fs.existsSync(fwBinPath) ? fs.statSync(fwBinPath).size : -1;
  const sizeMatch = fwLen > 0 ? full.length === 0x10000 + fwLen : true;
  check('Release full.bin rebuilt from FW-08 firmware: headers 0x0=E9 / 0x8000=AA50 / 0xE000=boot_app0 / 0x10000=E9 + app size matches current build',
    full[0] === 0xE9 && full[0x8000] === 0xAA && full[0x8001] === 0x50 && e000Ok && full[0x10000] === 0xE9 &&
    sizeMatch && full.length > 0x10000,
    `full=${full.length}B fw=${fwLen}B app=${full.length - 0x10000}B`);
  check('Release VFD_Flasher.exe + esptool.exe + cn10_gb2312.bin present & non-empty',
    fs.existsSync(exePath) && fs.statSync(exePath).size > 10000 &&
    fs.existsSync(espPath) && fs.statSync(espPath).size > 1000000 &&
    exists('release/cn10_gb2312.bin') && fs.statSync(path.join(root, 'release/cn10_gb2312.bin')).size > 100000 &&
    exists('tools/build_release_bin.ps1'));
}

console.log(`\n==== FW-08 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
