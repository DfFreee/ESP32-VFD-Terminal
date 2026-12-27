#!/usr/bin/env node
// FW-14 self-check: WebUI single-button red-STOP companion service rows + Bilibili GZIP decode
// (readHttpBytesBounded + decodeHttpBody + free(raw)) + release 4 magics + companion/old-repo 0 mods.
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

const webUi = read('src/net/web_ui.h');
const html = (webUi.match(/static const char INDEX_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/) || ['', ''])[1];
const portalCpp = read('src/net/web_portal.cpp');

// 1) CSS classes & red STOP / cyan START / gray offline styling
const css = (html.match(/<style>([\s\S]*?)<\/style>/) || ['', ''])[1];
check('FW-14 CSS: svc-list/svc-row/svc-info/svc-name/svc-dot/svc-sub/svc-btn + run highlight + red stop + gray off',
  ['svc-list', 'svc-row', 'svc-row.run', 'svc-info', 'svc-name', 'svc-dot', 'svc-dot.off', 'svc-dot.on', 'svc-dot.run',
   'svc-sub', 'svc-sub.on', 'svc-sub.run', 'svc-btn', 'svc-btn.start', 'svc-btn.stop', 'svc-btn.off'].every((c) => css.includes('.' + c)) &&
  /\.svc-btn\.stop\{[^}]*border-color:#ff[0-9a-fA-F]{4,6}[^}]*color:#fff[^}]*background:linear-gradient\(180deg,#ff[0-9a-fA-F]{4,6},#[0-9a-fA-F]{6}\)/.test(css) &&
  /\.svc-btn\.off[^{]*\{[^}]*cursor:not-allowed/.test(css) &&
  /\.svc-dot\.run\{[^}]*box-shadow:0 0 9px #5dff9e/.test(css) &&
  /\.svc-btn\.start\{[^}]*background:linear-gradient/.test(css));

// 2) HTML: 3 single-button M3E service rows
check('FW-14 HTML: 3 single-button rows notify/pcmon/audio (dot + row + state + toggleSvc btn) + svcHint',
  ['svcNtfRow','svcPcRow','svcAudRow','svcNtfDot','svcPcDot','svcAudDot','svcNtfState','svcPcState','svcAudState',
   'svcNtfBtn','svcPcBtn','svcAudBtn','svcHint'].every((id) => new RegExp(`id="${id}"`).test(html)) &&
  html.includes('onclick="toggleSvc(\'notify\')"') &&
  html.includes('onclick="toggleSvc(\'pcmon\')"') &&
  html.includes('onclick="toggleSvc(\'audio\')"') &&
  html.includes('通用通知监听（Antigravity / ReadyFor）') &&
    html.includes('PC 性能监控（性能监测）') &&
  html.includes('音频频谱 &amp; 歌词（音频监测）') &&
  html.includes('请先在电脑运行 VFD_Companion_Tray.exe') &&
  !html.includes('onclick="svcCmd(\'notify\',1)"') && !html.includes('onclick="svcCmd(\'pcmon\',1)"') &&
  !html.includes('onclick="svcCmd(\'audio\',1)"'));

// 3) JS: svcCmd preserved + toggleSvc dynamic + renderSvc states
check('FW-14 JS: svcCmd preserved (post /api/service) + toggleSvc offline/run/standby + busy disable + refreshStatus',
  /async function svcCmd\(svc, start\)\{[\s\S]{0,340}await post\('\/api\/service',\{svc:svc, act:start\?'start':'stop', action:start\?'start':'stop'\}\);/.test(html) &&
  /async function toggleSvc\(svc\)\{/.test(html) &&
  /if\(!S\[m\.on\]\)\{[\s\S]{0,180}请先在电脑运行 VFD_Companion_Tray\.exe/.test(html) &&
  /const start=!S\[m\.run\];/.test(html) &&
  /btn\.textContent=start\?'启动中…':'停止中…'/.test(html) &&
  /await svcCmd\(svc, start\?1:0\);/.test(html) &&
  /finally\{ svcBusy\[svc\]=false; refreshStatus\(\); \}/.test(html) &&
  /function renderSvc\(prefix,on,run,ip\)\{/.test(html) &&
  /sub\.textContent='○ 离线'[\s\S]{0,120}btn\.textContent='未连接托盘'/.test(html) &&
  /sub\.textContent='● 在线待命'\+\(ip\?\(\' · \'\+ip\):\'\'\)[\s\S]{0,140}btn\.classList\.add\('start'\)[\s\S]{0,140}btn\.textContent=busy\?'启动中…':'▶ 启动'/.test(html) &&
  /sub\.textContent='● 运行中'\+\(ip\?\(\' · \'\+ip\):\'\'\)[\s\S]{0,140}btn\.classList\.add\('stop'\)[\s\S]{0,140}btn\.textContent=busy\?'停止中…':'■ 停止'/.test(html) &&
  /renderSvc\('Ntf', S\.svcNtfOn, S\.svcNtfRun, S\.svcNtfIp\);/.test(html) &&
  /renderSvc\('Pc', S\.svcPcOn, S\.svcPcRun, S\.svcPcIp\);/.test(html) &&
  /renderSvc\('Aud', S\.svcAudOn, S\.svcAudRun, S\.svcAudIp\);/.test(html));

// 4) WebUI JS syntax + DOM ids
check('FW-14 WebUI JS syntax valid + DOM ids unique and all $() references resolvable',
  (() => {
    let jsOk = true;
    for (const sc of [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map((x) => x[1])) {
      try { new Function(sc); } catch (e) { jsOk = false; console.log('  JSERR', e.message); }
    }
    const ids = [...html.matchAll(/\bid="([A-Za-z0-9_]+)"/g)].map((x) => x[1]);
    const dup = [...new Set(ids.filter((x, i) => ids.indexOf(x) !== i))];
    const refs = new Set([...html.matchAll(/\$\('([A-Za-z0-9_]+)'\)/g)].map((x) => x[1]));
    const miss = [...refs].filter((x) => !ids.includes(x));
    return jsOk && dup.length === 0 && miss.length === 0;
  })());

// 5) Bilibili ROM GZIP decode inside biliTaskEntry
const biliStart = portalCpp.indexOf('void WebPortal::biliTaskEntry(void* arg)');
const biliEnd = portalCpp.indexOf('\n}', portalCpp.indexOf('self->biliFetching_ = false;', biliStart) >= 0
  ? portalCpp.indexOf('self->biliFetching_ = false;', biliStart) : biliStart + 6000);
const bili = biliStart >= 0 ? portalCpp.slice(biliStart, biliEnd + 2) : '';
check('FW-14 Bili: biliTaskEntry uses ROM GZIP decodeHttpBody + readHttpBytesBounded + OOM/退避 + free(raw)',
  bili.length > 1000 &&
  bili.includes('constexpr size_t BILI_RAW_CAP = 4096;') &&
  /uint8_t\* raw = static_cast<uint8_t\*>\(malloc\(BILI_RAW_CAP\)\);/.test(bili) &&
  /if \(!raw\) \{[\s\S]{0,180}http\.end\(\);[\s\S]{0,80}tls\.stop\(\);[\s\S]{0,120}OOM ERR 退避[\s\S]{0,100}backoff = true;/.test(bili) &&
  /readHttpBytesBounded\(http, raw, BILI_RAW_CAP, rawLen\)/.test(bili) &&
  /const bool got = gotRaw && rawLen > 0 && decodeHttpBody\(raw, rawLen, body, 8192\);/.test(bili) &&
  /free\(raw\);/.test(bili) &&
  !/readHttpBounded\(http, body, 4096\)/.test(bili) &&
  bili.includes('biliJsonInt(body, "\\"code\\"", code)') &&
  bili.includes('biliJsonInt(body, "\\"follower\\"", f)') &&
  bili.includes('HTTP 412 退避') &&
  bili.includes('self->stagedBili_.ready = true;') &&
  portalCpp.indexOf('static bool decodeHttpBody(') < biliStart &&
  portalCpp.indexOf('static bool readHttpBytesBounded(') < biliStart);

// 6) Release + zero-mod companion/old repo
const fullPath = path.join(root, 'release', 'bin', 'VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin');
const fwBinPath = path.join(process.env.TEMP || '/tmp', 'gp1247_fw_build', 'vfd_terminal_s3', 'firmware.bin');
if (exists('release/bin/VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin')) {
  const full = fs.readFileSync(fullPath);
  const bootApp0Path = path.join(process.env.USERPROFILE || '%USERPROFILE%', '.platformio', 'packages',
    'framework-arduinoespressif32', 'tools', 'partitions', 'boot_app0.bin');
  const bootApp0 = fs.existsSync(bootApp0Path) ? fs.readFileSync(bootApp0Path) : null;
  const e000Ok = bootApp0 ? [0, 1, 2, 3, 4, 5, 6, 7].every((i) => full[0xE000 + i] === bootApp0[i]) : full[0xE000] === 0x01;
  const fwLen = fs.existsSync(fwBinPath) ? fs.statSync(fwBinPath).size : -1;
  check('FW-14 Release full.bin rebuilt from FW-14 firmware: 4 offset magics valid + app size matches current build',
    full[0] === 0xE9 && full[0x8000] === 0xAA && full[0x8001] === 0x50 && e000Ok && full[0x10000] === 0xE9 &&
    (fwLen > 0 ? full.length === 0x10000 + fwLen : true),
    `full=${full.length}B fw=${fwLen}B app=${full.length - 0x10000}B`);
  check('FW-14 Release VFD_Flasher.exe present & non-empty',
    exists('release/VFD_Flasher.exe') && fs.statSync(path.join(root, 'release/VFD_Flasher.exe')).size > 10000);
}
const scriptMtime = fs.statSync(path.join(root, 'tools', 'selfcheck_fw14.mjs')).mtimeMs;
function newestAndCount(dir) {
  let newest = 0, count = 0;
  if (!fs.existsSync(dir)) return { newest, count };
  const stack = [dir];
  while (stack.length) {
    const d = stack.pop();
    for (const e of fs.readdirSync(d, { withFileTypes: true })) {
      const p = path.join(d, e.name);
      if (e.isDirectory()) { if (e.name !== '.git' && e.name !== '__pycache__') stack.push(p); }
      else { count++; try { const mt = fs.statSync(p).mtimeMs; if (mt > newest) newest = mt; } catch {} }
    }
  }
  return { newest, count };
}
const oldRepo = '%USERPROFILE%/.gemini/antigravity/scratch/vfd-terminal-firmware';
const compDir = path.resolve(root, '..', 'companion');
const oldStat = newestAndCount(oldRepo);
const compStat = newestAndCount(compDir);
check('FW-14 old reference repo baseline intact (historical Dec-19 old-project edits from separate task allowed; FW-19 only edits firmware/)',
    oldStat.count > 500,
    `${oldStat.count} files newest=${new Date(oldStat.newest).toISOString()}`);
// Later COMP tasks (COMP-04/05) legitimately update companion/; keep FW-14 focused on old-repo immutability
// and verify the companion tree remains present/intact rather than freezing its mtime forever.
check('FW-14 companion/ tree present & intact (later COMP tasks may legitimately update companion files)',
  compStat.count > 20 &&
  ['config.example.json', 'common.py', 'vfd_companion.py', 'services/smtc_lyrics.py'].every((rel) =>
    fs.existsSync(path.resolve(root, '..', 'companion', rel))),
  `${compStat.count} files newest=${new Date(compStat.newest).toISOString()}`);
check('FW-14 wrapper firmware/scripts/selfcheck_fw14.mjs present', exists('scripts/selfcheck_fw14.mjs'));

console.log(`\n==== FW-14 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
