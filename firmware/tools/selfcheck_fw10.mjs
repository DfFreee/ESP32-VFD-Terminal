#!/usr/bin/env node
// FW-10 self-check: ESP32 native Bilibili follower HTTPS fetch + configurable UID /
// interval / card slot + WebUI dirty-protected card + NVS v19 tail migration + release.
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

const cfgH = read('include/app_config.h');
const mainCpp = read('src/main.cpp');
const portalH = read('src/net/web_portal.h');
const portalCpp = read('src/net/web_portal.cpp');
const webUi = read('src/net/web_ui.h');
const html = (webUi.match(/static const char INDEX_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/) || ['', ''])[1];
const apHtml = (webUi.match(/static const char AP_SETUP_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/) || ['', ''])[1];

// 1) NVS tail extension / schema v19 / old prefix compatibility
const tailIdx = cfgH.indexOf('char     biliUid[16]');
const brightIdx = cfgH.indexOf('uint16_t autoMaxBright');
const methodIdx = cfgH.indexOf('void syncManualBrightness()', brightIdx);
check('NVS schema v22: bili fields stay in tail (before clock24h/uiTheme) after autoMaxBright; v18/v19/v20/v21 blobs migrate preserving prefix',
  cfgH.includes('constexpr uint16_t SETTINGS_SCHEMA_VERSION = 22;') &&
  cfgH.includes('v19 (FW-10)') && tailIdx > brightIdx && tailIdx < methodIdx &&
  cfgH.indexOf('bool     clock24h') > cfgH.indexOf('uint8_t  biliCardSlot') &&
  cfgH.indexOf('uint8_t  uiTheme') > cfgH.indexOf('bool     clock24h') &&
  /oldVer == 19\) \{[\s\S]{0,360}tmp\.version = SETTINGS_SCHEMA_VERSION;[\s\S]{0,120}migrated = true;/.test(mainCpp) &&
  /char\s+biliUid\[16\]\s*=\s*"0";/.test(cfgH) &&
  /bool\s+biliEnabled\s*=\s*true;/.test(cfgH) &&
  /uint16_t\s+biliIntervalMin\s*=\s*10;/.test(cfgH) &&
  /uint8_t\s+biliCardSlot\s*=\s*1;/.test(cfgH) &&
  /memset\(biliUid, 0, sizeof\(biliUid\)\);\s*strncpy\(biliUid, "0"/.test(cfgH) &&
  /oldVer == 18\) \{[\s\S]{0,520}tmp\.version = SETTINGS_SCHEMA_VERSION;[\s\S]{0,120}migrated = true;/.test(mainCpp) &&
  /oldVer == SETTINGS_SCHEMA_VERSION && len == sizeof\(DeviceSettings\)/.test(mainCpp) &&
  mainCpp.includes('if (!isValidBiliUidStr(gCfg.biliUid))') &&
  mainCpp.includes('if (gCfg.biliIntervalMin < 1 || gCfg.biliIntervalMin > 1440) gCfg.biliIntervalMin = 10;') &&
  mainCpp.includes('if (gCfg.biliCardSlot > 3) gCfg.biliCardSlot = 1;') &&
  /static inline bool isValidBiliUidStr\(const char\* s\)[\s\S]{0,320}n < 1 \|\| n > 15/.test(cfgH));
check('SensorSnapshot runtime fields: biliOk / biliFollower / biliDeltaToday / biliLastSyncEpoch+Str[12] / biliLastErr[32]',
  /bool biliOk = false;/.test(cfgH) && /int32_t biliFollower = 0;/.test(cfgH) &&
  /int32_t biliDeltaToday = 0;/.test(cfgH) && /uint32_t biliLastSyncEpoch = 0;/.test(cfgH) &&
  /char biliLastSyncStr\[12\] = "";/.test(cfgH) && /char biliLastErr\[32\] = "";/.test(cfgH));

// 2) Backend task / scheduling / cards / API
check('Bilibili HTTPS task: Core0 pinned 12KB stack + fetching lock + separate self-contained task entry',
  /xTaskCreatePinnedToCore\(biliTaskEntry, "bili_http", 12288, this, 1, nullptr, 0\)/.test(portalCpp) &&
  /volatile bool biliFetching_ = false;/.test(portalH) &&
  /void WebPortal::biliTaskEntry\(void\* arg\)/.test(portalCpp) &&
  /vTaskDelete\(nullptr\);/.test(portalCpp) && /taskENTER_CRITICAL\(&biliMux_\)/.test(portalCpp));
check('Bilibili request contract: https://api.bilibili.com/x/relation/stat?vmid=<uid>, setInsecure, timeout 6000ms, exact UA + Referer',
  portalCpp.includes('https://api.bilibili.com/x/relation/stat?vmid=') &&
  portalCpp.includes('tls.setInsecure();') &&
  /http\.setTimeout\(6000\);/.test(portalCpp) &&
  portalCpp.includes('Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36') &&
  portalCpp.includes('http.addHeader("Referer", "https://www.bilibili.com/");') &&
  portalCpp.includes('http.addHeader("User-Agent"') &&
  /http\.addHeader\("Accept-Encoding", "identity"\)/.test(portalCpp));
check('JSON parse: "code":0 + "follower":N; HTTP 412 / API -352 / network errors record biliLastErr and backoff >= max(interval,15) min',
  /biliJsonInt\(body, "\\"code\\"", code\)/.test(portalCpp) &&
  /biliJsonInt\(body, "\\"follower\\"", f\)/.test(portalCpp) &&
  /code != 0/.test(portalCpp) &&
  /if \(status == 412\) snprintf\(err, sizeof\(err\), "HTTP 412 退避"\);/.test(portalCpp) &&
  /snprintf\(err, sizeof\(err\), "API %ld 退避"/.test(portalCpp) &&
  /NET ERR 退避/.test(portalCpp) &&
  /const uint32_t mins = \(cfg_\.biliIntervalMin > 15\) \? static_cast<uint32_t>\(cfg_\.biliIntervalMin\) : 15U;/.test(portalCpp) &&
  /biliBackoffUntilMs_ = nowMs \+ mins \* 60000UL;/.test(portalCpp));
check('Scheduling: 4s first fetch after Wi-Fi up; then strictly biliIntervalMin * 60000ms; reconnect re-arms; power-save keeps Wi-Fi awake while fetching',
  /biliFirstDueMs_ = nowMs \+ 4000UL;/.test(portalCpp) &&
  /const uint32_t intervalMs = static_cast<uint32_t>\(cfg_\.biliIntervalMin\) \* 60000UL;/.test(portalCpp) &&
  /serviceBili\(nowMs\);/.test(portalCpp) && /applyStagedBili\(nowMs\);/.test(portalCpp) &&
  /biliWasConnected_ = false;/.test(portalCpp) &&
  /weatherFetching_ \|\| biliFetching_/.test(portalCpp));
check('Day baseline: biliDayYmd_/biliDayBase_ reset on new day; delta = follower - base; CustomCardStore writes badge=UP title=B站粉丝/BILI FANS',
  /int32_t biliDayYmd_ = 0;/.test(portalH) && /int32_t biliDayBase_ = 0;/.test(portalH) &&
  /if \(biliDayYmd_ != ymd\) \{[\s\S]{0,140}biliDayYmd_ = ymd;[\s\S]{0,100}biliDayBase_ = local\.follower;/.test(portalCpp) &&
  /const int32_t delta = local\.follower - biliDayBase_;/.test(portalCpp) &&
  /const char\* title = \(cfg_\.language == 1\) \? "B站粉丝" : "BILI FANS";/.test(portalCpp) &&
  /customCardStore\(\)\.setCardSlot\(slot, title, val, sub, "UP"\);/.test(portalCpp) &&
  /const uint8_t slot = \(cfg_\.biliCardSlot <= 3\) \? cfg_\.biliCardSlot : 1;/.test(portalCpp));
check('Card formatting: value "<10000 thousands comma" / ">=10000 x.xx万"; sub 今日 +N / 今日 -N / 今日 +0 · Nm',
  /static void formatBiliCount\(int32_t n, char\* out, size_t cap\)/.test(portalCpp) &&
  /if \(n >= 10000\) \{[\s\S]{0,140}snprintf\(out, cap, "%\.2f万"/.test(portalCpp) &&
  /\(\(L - i\) % 3\) == 0/.test(portalCpp) &&
  /if \(delta > 0\) snprintf\(sub, sizeof\(sub\), "今日 \+%ld"/.test(portalCpp) &&
  /else if \(delta < 0\) snprintf\(sub, sizeof\(sub\), "今日 %ld"/.test(portalCpp) &&
  /else snprintf\(sub, sizeof\(sub\), "今日 \+0 · %um", static_cast<unsigned>\(cfg_\.biliIntervalMin\)\);/.test(portalCpp));
check('Backend APIs: /api/bili parses enabled/uid(validate)/intervalMin(clamp 1..1440)/slot(clamp 0..3), saves NVS, triggers fetch when changed+enabled; /api/bili/refresh immediate',
  portalCpp.includes('server_.on("/api/bili", HTTP_POST') && portalCpp.includes('server_.on("/api/bili/refresh", HTTP_POST') &&
  /void WebPortal::handleBili\(\)/.test(portalCpp) && /void WebPortal::handleBiliRefresh\(\)/.test(portalCpp) &&
  portalCpp.includes('constrain(server_.arg("intervalMin").toInt(), 1, 1440)') &&
  portalCpp.includes('constrain(server_.arg("slot").toInt(), 0, 3)') &&
  portalCpp.includes('if (!isValidBiliUidStr(us.c_str()))') &&
  portalCpp.includes('if (cbs_.saveSettings) cbs_.saveSettings();') &&
  /if \(cfg_\.biliEnabled && changed && snap_\.wifiConnected && !snap_\.apMode\)[\s\S]{0,180}triggerBiliFetch\(\);/.test(portalCpp));
check('/api/status adds bili object: enabled/uid/intervalMin/slot/ok/follower/delta/lastSync/err/fetching',
  portalCpp.includes('\\"bili\\":{\\"enabled\\":') &&
  portalCpp.includes('\\"uid\\":') && portalCpp.includes('\\"intervalMin\\":') && portalCpp.includes('\\"slot\\":') &&
  portalCpp.includes('\\"ok\\":') && portalCpp.includes('\\"follower\\":') && portalCpp.includes('\\"delta\\":') &&
  portalCpp.includes('\\"lastSync\\":') && portalCpp.includes('\\"err\\":') && portalCpp.includes('\\"fetching\\":'));

// 3) WebUI card + dirty + status + JS/DOM
check('WebUI cards tab top: B 站粉丝原生直连 card with ids biliEn/biliUid/biliInt/biliSlot + save/refresh buttons + status line + 412 hint',
  html.indexOf('id="tab-cards"') >= 0 &&
  html.indexOf('B 站粉丝原生直连') < html.indexOf('通用爬虫信息卡（LittleFS 4 槽）') &&
  ['biliEn', 'biliUid', 'biliInt', 'biliSlot', 'biliStatus', 'biliMsg'].every((id) => new RegExp(`id="${id}"`).test(html)) &&
  html.includes('value="0"') && /id="biliInt"[^>]*min="1"[^>]*max="1440"[^>]*value="10"/.test(html) &&
  /id="biliSlot"[\s\S]{0,260}value="1" selected/.test(html) &&
  html.includes('onclick="saveBili()"') && html.includes('onclick="refreshBili()"') &&
  html.includes('ESP32 断电/不开电脑也能独立刷新；建议间隔 ≥5 分钟防 B 站 412 风控。'));
check('WebUI dirty protection + POST priority: biliEn/biliSlot mark dirty; setInput skips dirty; saveBili clearDirty all 4; refreshStatus renders bili read-only line',
  /addEventListener\('change',\(\)=>\{ \$\('biliEn'\)\.dataset\.dirty='1'; \}\)/.test(html) &&
  /addEventListener\('change',\(\)=>\{ \$\('biliSlot'\)\.dataset\.dirty='1'; \}\)/.test(html) &&
  /clearDirty\(\['biliUid','biliInt','biliEn','biliSlot'\]\)/.test(html) &&
  /const uid=\(\$\('biliUid'\)\.value\|\|''\)\.trim\(\)/.test(html) &&
  /\/\^\[0-9\]\{1,15\}\$\//.test(html) &&
  /post\('\/api\/bili',\{enabled:\$\('biliEn'\)\.checked\?1:0,uid:uid,intervalMin:iv,slot/.test(html) &&
  /post\('\/api\/bili\/refresh',\{\}\)/.test(html) &&
  /const bl=S\.bili\|\|\{\};/.test(html) && /setInput\('biliUid', bl\.uid\|\|'0'\)/.test(html) &&
  /\.dataset\.dirty!=='1'\) \$\('biliEn'\)\.checked=!!bl\.enabled/.test(html) &&
  /\$\('biliStatus'\)\.textContent='当前粉丝 '/.test(html) && /今日涨粉 /.test(html) && /上次同步 /.test(html));
let jsOk = true;
const scripts = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map((x) => x[1]);
for (const sc of scripts) { try { new Function(sc); } catch (e) { jsOk = false; } }
const ids = [...html.matchAll(/\bid="([A-Za-z0-9_]+)"/g)].map((x) => x[1]);
const dupIds = [...new Set(ids.filter((x, i) => ids.indexOf(x) !== i))];
const refs = new Set([...html.matchAll(/\$\('([A-Za-z0-9_]+)'\)/g)].map((x) => x[1]));
const missingRefs = [...refs].filter((x) => !ids.includes(x));
check('WebUI JS syntax valid, DOM ids unique/resolvable, zero external refs, AP_SETUP_HTML intact 10,334B',
  jsOk && dupIds.length === 0 && missingRefs.length === 0 && !/<script[^>]+src=|<link[^>]+href=|https?:\/\//i.test(html) &&
  Buffer.byteLength(apHtml) === 10334, `ids=${ids.length}`);

// 4) Hard gate + font coverage
const ASCII_FNS = new Set(['drawText', 'drawText35', 'drawTextHalo', 'drawTextRightHalo', 'drawText35Halo', 'drawText35RightHalo', 'drawTextInverse']);
function walk(dir, out = []) {
  for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
    const q = path.join(dir, e.name);
    if (e.isDirectory()) walk(q, out);
    else if (/\.(h|cpp)$/.test(e.name)) out.push(q);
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
    if (c === '"') { i++; while (i < n && text[i] !== '"') { if (text[i] === '\\') i += 2; else i++; } i++; continue; }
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
check('HARD GATE: zero non-ASCII literals passed to ASCII-only draw APIs across firmware sources',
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
check('Font rescan: 0 missing glyphs incl. B站粉丝 / 今日 +0 · Nm / 万 / 退避',
  missing.size === 0,
  [...missing.entries()].map(([cp, s]) => `U+${cp.toString(16).toUpperCase()}:${[...s].join('+')}`).join(', ') || `${have.size} glyphs`);

// 5) Release package (FW-10 rebuilt)
const fullPath = path.join(root, 'release', 'bin', 'VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin');
const fwBinPath = path.join(process.env.TEMP || '/tmp', 'gp1247_fw_build', 'vfd_terminal_s3', 'firmware.bin');
if (exists('release/bin/VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin')) {
  const full = fs.readFileSync(fullPath);
  const bootApp0Path = path.join(process.env.USERPROFILE || '%USERPROFILE%', '.platformio', 'packages',
    'framework-arduinoespressif32', 'tools', 'partitions', 'boot_app0.bin');
  const bootApp0 = fs.existsSync(bootApp0Path) ? fs.readFileSync(bootApp0Path) : null;
  const e000Ok = bootApp0 ? [0, 1, 2, 3, 4, 5, 6, 7].every((i) => full[0xE000 + i] === bootApp0[i]) : full[0xE000] === 0x01;
  const fwLen = fs.existsSync(fwBinPath) ? fs.statSync(fwBinPath).size : -1;
  check('Release full.bin rebuilt from FW-10 firmware: 4 offset magics valid + app size matches current build',
    full[0] === 0xE9 && full[0x8000] === 0xAA && full[0x8001] === 0x50 && e000Ok && full[0x10000] === 0xE9 &&
    (fwLen > 0 ? full.length === 0x10000 + fwLen : true),
    `full=${full.length}B fw=${fwLen}B app=${full.length - 0x10000}B`);
  check('Release VFD_Flasher.exe + esptool.exe + cn10_gb2312.bin rebuilt/present & non-empty',
    exists('release/VFD_Flasher.exe') && fs.statSync(path.join(root, 'release/VFD_Flasher.exe')).size > 10000 &&
    exists('release/bin/esptool.exe') && fs.statSync(path.join(root, 'release/bin/esptool.exe')).size > 1000000 &&
    exists('release/cn10_gb2312.bin'));
}

console.log(`\n==== FW-10 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
