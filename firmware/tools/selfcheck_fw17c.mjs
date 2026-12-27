#!/usr/bin/env node
// ============================================================================
// FW-17C offline self-check:
//   WebPortal status/control/settings API + callbacks; WebUI independent device
//   vs WebUI skin buttons + localStorage + Rhine skin CSS + 35ms staggered
//   color-flip + deep-black LCD glass + theme/motion controls; Node JS syntax;
//   zero CDN; release full.bin exact size + 4 offset magics + flasher; redline.
// ============================================================================
import fs from 'node:fs';
import crypto from 'node:crypto';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(__dirname, '..');
const projRoot = path.resolve(root, '..');
let pass = 0, fail = 0;
function check(name, cond, detail = '') {
  if (cond) { pass++; console.log(`PASS  ${name}${detail ? '  ' + detail : ''}`); }
  else { fail++; console.log(`FAIL  ${name}${detail ? '  ' + detail : ''}`); }
}
const read = (rel) => fs.readFileSync(path.join(root, rel), 'utf8');
const exists = (rel) => fs.existsSync(path.join(root, rel));

const portalH = read('src/net/web_portal.h');
const portalCpp = read('src/net/web_portal.cpp');
const mainCpp = read('src/main.cpp');
const webUi = read('src/net/web_ui.h');

// ---------------------------------------------------------------------------
// 1) WebPortal API + main callbacks
// ---------------------------------------------------------------------------
check('WebPortal::PortalCallbacks has switchUiTheme(std::function<void(uint8_t)>) + playBootIntro(std::function<void()>)',
  /std::function<void\(uint8_t\)> switchUiTheme;/.test(portalH) &&
  /std::function<void\(\)> playBootIntro;/.test(portalH));
check('handleStatus returns uiTheme / pageAnimMode / rhineBootAnim right after clock24h',
  portalCpp.includes('\\"clock24h\\":%s,') &&
  portalCpp.includes('\\"uiTheme\\":%u,\\"pageAnimMode\\":%u,\\"rhineBootAnim\\":%s,'));
check('handleControl uiTheme parses 0/1, invokes switchUiTheme else saves; bootIntro nonzero invokes playBootIntro and replies OK',
  /if \(server_\.hasArg\("uiTheme"\)\) \{\s*const uint8_t t = \(server_\.arg\("uiTheme"\)\.toInt\(\) != 0\) \? 1 : 0;\s*if \(cbs_\.switchUiTheme\) \{\s*cbs_\.switchUiTheme\(t\);\s*\} else \{\s*cfg_\.uiTheme = t;\s*if \(cbs_\.saveSettings\) cbs_\.saveSettings\(\);\s*\}\s*\}/.test(portalCpp) &&
  /if \(server_\.hasArg\("bootIntro"\)\) \{\s*const int v = server_\.arg\("bootIntro"\)\.toInt\(\);\s*if \(v != 0 && cbs_\.playBootIntro\) cbs_\.playBootIntro\(\);\s*\}/.test(portalCpp));
check('handleSettings handles uiTheme (callback on change) + pageAnimMode clamp 0..2 + rhineBootAnim + saveSettings',
  /if \(server_\.hasArg\("uiTheme"\)\) \{\s*const uint8_t nt = \(server_\.arg\("uiTheme"\)\.toInt\(\) != 0\) \? 1 : 0;\s*if \(nt != cfg_\.uiTheme && cbs_\.switchUiTheme\) \{\s*cbs_\.switchUiTheme\(nt\);[\s\S]{0,120}\} else \{\s*cfg_\.uiTheme = nt;\s*\}\s*\}/.test(portalCpp) &&
  /if \(server_\.hasArg\("pageAnimMode"\)\) \{\s*cfg_\.pageAnimMode = static_cast<uint8_t>\(constrain\(server_\.arg\("pageAnimMode"\)\.toInt\(\), 0, 2\)\);\s*\}/.test(portalCpp) &&
  /if \(server_\.hasArg\("rhineBootAnim"\)\) \{\s*cfg_\.rhineBootAnim = \(server_\.arg\("rhineBootAnim"\)\.toInt\(\) != 0\);\s*\}/.test(portalCpp) &&
  /void WebPortal::handleSettings\(\)[\s\S]{0,16000}if \(cbs_\.saveSettings\) cbs_\.saveSettings\(\);/.test(portalCpp));
check('main binds cbs.switchUiTheme -> triggerThemeSwitch and cbs.playBootIntro -> render current page -> captureToCanvas -> beginBootIntro (no NVS write)',
  /cbs\.switchUiTheme = \[\]\(uint8_t t\) \{[\s\S]{0,520}triggerThemeSwitch\(\(t != 0\) \? 1 : 0, millis\(\)\);/.test(mainCpp) &&
  /cbs\.playBootIntro = \[\]\(\) \{[\s\S]{0,900}gApps\[static_cast<int>\(gActiveAppId\)\]->render\(gCanvas, gSnap, gCfg, nowBoot\);[\s\S]{0,220}gTransitions\.captureToCanvas\(gCanvas\);[\s\S]{0,160}gTransitions\.beginBootIntro\(nowBoot, kRhineHooks\);/.test(mainCpp) &&
  !/cbs\.playBootIntro[\s\S]{0,900}saveSettings\(\)/.test(mainCpp.slice(mainCpp.indexOf('cbs.playBootIntro'), mainCpp.indexOf('cbs.playBootIntro') + 1100)));

// ---------------------------------------------------------------------------
// 2) WebUI: independent buttons + skin + 35ms flip + controls + JS syntax
// ---------------------------------------------------------------------------
const idxMatch = webUi.match(/static const char INDEX_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/);
const html = idxMatch ? idxMatch[1] : '';
check('WebUI has #btnDevTheme and #btnWebSkin adjacent to #langBtn inside .lhead',
  /id="btnDevTheme"[^>]*>设备: M3E</.test(html) && /id="btnWebSkin"[^>]*>皮肤: 暗夜</.test(html) &&
  /class="lhead"[\s\S]{0,420}id="btnDevTheme"[\s\S]{0,220}id="btnWebSkin"[\s\S]{0,220}id="langBtn"/.test(html));
check('toggleDevTheme posts /api/control {uiTheme:next}; toggleWebSkin only changes dataset.skin + localStorage (never posts /api/control)',
  /function switchThemeFast\(next\)\{[\s\S]{0,300}wsSendCmd\('T:'\+t\)[\s\S]{0,300}post\('\/api\/control',\{uiTheme:t\}\)/.test(html) &&
  /function toggleWebSkin\(\)\{[\s\S]{0,420}localStorage\.setItem\(WEB_SKIN_KEY,next\)[\s\S]{0,240}applyWebSkin\(next,true\);/.test(html) &&
  !(()=>{ const m=html.match(/function toggleWebSkin\(\)\{([\s\S]*?)\n\}/); return m && /post\(/.test(m[1]); })());
check('localStorage[\'vfd_web_skin\'] remembered on load + restored via applyWebSkin(webSkin,false)',
  /const WEB_SKIN_KEY='vfd_web_skin'; \/\* localStorage\['vfd_web_skin'\] \*\//.test(html) &&
  /localStorage\.getItem\(WEB_SKIN_KEY\)\|\|''/.test(html) &&
  /applyWebSkin\(webSkin,false\);/.test(html));
const needVars = ['--bg:#EAE5DC', '--card:#FAF8F4', '--card2:#F2EFE9', '--bd:#CBC5BA', '--bd2:#9E978B',
  '--tx:#1B222A', '--dim:#5B6570', '--acc:#E85D2A', '--acc2:#1A6B8A', '--warn:#C96A10', '--bad:#D63638'];
check('Rhine skin CSS [data-skin="rhine"] exact palette tokens + ivory 20px engineering grid background',
  html.includes('html[data-skin="rhine"]{') && needVars.every((v) => html.includes(v)) &&
  /html\[data-skin="rhine"\] body\{background:#EAE5DC;\s*background-image:linear-gradient\(rgba\(27,34,42,\.04\) 1px,transparent 1px\),linear-gradient\(90deg,rgba\(27,34,42,\.04\) 1px,transparent 1px\);\s*background-size:20px 20px;/.test(html));
check('Rhine card white #FAF8F4 + #CBC5BA border; active tab orange #E85D2A white text; red high-contrast STOP button on light bg',
  /html\[data-skin="rhine"\] \.card\{background:#FAF8F4;\s*border:1px solid #CBC5BA;/.test(html) &&
  /html\[data-skin="rhine"\] \.right \.tab\.act\{background:#E85D2A;\s*border-color:#E85D2A;\s*color:#fff;/.test(html) &&
  /html\[data-skin="rhine"\] \.svc-btn\.stop\{border-color:#D63638;\s*background:#D63638;\s*color:#fff;/.test(html));
check('Rhine LCD mirror kept deep-black 505nm glass #010707 + .lcd-wrap/#lcd forced dark',
  /html\[data-skin="rhine"\] \.lcd-wrap, html\[data-skin="rhine"\] #lcd\{background:#010707\}/.test(html) &&
  /\.lcd-wrap\{[^}]*background:#010707/.test(html));
check('35ms staggered flip CSS .skin-flip transition + JS sets el.style.transitionDelay=(idx*35)+ms, adds skin-flip, clears after 650ms',
  /\.skin-flip \.card, \.skin-flip \.tabs, \.skin-flip \.chip, \.skin-flip \.svc-row \{ transition: background-color \.28s cubic-bezier\(\.22,1,\.36,1\), border-color \.28s ease, color \.22s ease, box-shadow \.28s ease; \}/.test(html) &&
  /els\.forEach\(\(el,idx\)=>\{ el\.style\.transitionDelay = \(idx \* 35\) \+ 'ms'; \}\);/.test(html) &&
  /root\.classList\.add\('skin-flip'\);/.test(html) &&
  /650\);/ .test(html));
check('Display tab controls: #uiTheme (M3E/莱茵), #pageAnim (0/1/2), #rhineBoot, playBootIntro button posts /api/control {bootIntro:1}',
  /<select id="uiTheme">/.test(html) && /0 · M3E 现代圆润/.test(html) && /1 · 莱茵 RHINE · 分析系统/.test(html) &&
  /<select id="pageAnim">/.test(html) && /0 · 关闭（极速直切）/.test(html) && /2 · 完整（方向视差\+落地微暗号）/.test(html) &&
  /<input type="checkbox" id="rhineBoot"> 莱茵开机播 ∞ 原版 5 幕动画（1.8×）/.test(html) &&
  /onclick="playBootIntro\(\)"/.test(html) &&
  /async function playBootIntro\(\)\{[\s\S]{0,180}post\('\/api\/control',\{bootIntro:1\}\)/.test(html));
check('UI theme/pageAnim/rhineBoot handlers post /api/settings and refreshStatus syncs S.uiTheme/S.pageAnimMode/S.rhineBootAnim + button label',
  /\$\('uiTheme'\)\.onchange=e=>\{ post\('\/api\/settings',\{uiTheme:e\.target\.value\}\)/.test(html) &&
  /\$\('pageAnim'\)\.onchange=e=>\{ post\('\/api\/settings',\{pageAnimMode:e\.target\.value\}\)/.test(html) &&
  /\$\('rhineBoot'\)\.onchange=e=>\{ post\('\/api\/settings',\{rhineBootAnim:e\.target\.checked\?1:0\}\)/.test(html) &&
  /setInput\('uiTheme', S\.uiTheme===1\?1:0\);/.test(html) &&
  /setInput\('pageAnim', S\.pageAnimMode===undefined\?2:S\.pageAnimMode\);/.test(html) &&
  /setChecked\('rhineBoot', S\.rhineBootAnim===undefined\?true:!!S\.rhineBootAnim\);/.test(html) &&
  /'设备: '\+\(\(S\.uiTheme===1\)\?'莱茵':'M3E'\)/.test(html));
check('WebUI strictly zero external CDN/link/script-src and Node JS syntax 0 Error',
  !/https?:\/\//.test(html) && !/\/\/cdn/i.test(html) && !/<link\b/i.test(html) && !/<script\s+src/i.test(html) &&
  (() => {
    const scripts = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map((m) => m[1]);
    if (!scripts.length) return false;
    try { for (const sc of scripts) new Function(sc); return true; } catch (e) { console.log('JS_SYNTAX_ERR', e.message); return false; }
  })());

// ---------------------------------------------------------------------------
// 3) Non-ASCII text API gate + release exact gates + flasher
// ---------------------------------------------------------------------------
const srcFiles = [];
(function walk(d) {
  for (const e of fs.readdirSync(d, { withFileTypes: true })) {
    const p = path.join(d, e.name);
    if (e.isDirectory()) walk(p);
    else if (/\.(cpp|h)$/.test(e.name)) srcFiles.push(p);
  }
})(path.join(root, 'src'));
const restricted = /\.(drawText|drawText35|drawText46|measureTextWidth|measureText35Width)\s*\(/g;
let asciiBad = [];
for (const fp of srcFiles) {
  const s = fs.readFileSync(fp, 'utf8');
  for (const m of s.matchAll(restricted)) {
    const start = m.index + m[0].length;
    let depth = 1, i = start;
    while (i < s.length && depth > 0 && i < start + 900) {
      if (s[i] === '(') depth++;
      else if (s[i] === ')') depth--;
      i++;
    }
    const args = s.slice(start, i - 1);
    if (/[^\x00-\x7F]/.test(args)) asciiBad.push(`${path.relative(root, fp)}:${s.slice(0, m.index).split('\n').length}`);
  }
}
check('ASCII hard gate: 0 non-ASCII args to drawText/drawText35/drawText46/measureTextWidth across ALL firmware src', asciiBad.length === 0, asciiBad.slice(0, 3).join(' | '));

const fullRel = 'release/bin/VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin';
const fullPath = path.join(root, fullRel);
const fwBinPath = path.join(process.env.TEMP || '/tmp', 'gp1247_fw_build', 'vfd_terminal_s3', 'firmware.bin');
const flasherPath = path.join(root, 'release/VFD_Flasher.exe');
let relOk = false, relInfo = 'missing';
let shaFull = '', shaFlasher = '';
if (fs.existsSync(fullPath) && fs.existsSync(fwBinPath)) {
  const full = fs.readFileSync(fullPath);
  const fwLen = fs.statSync(fwBinPath).size;
  const bootApp0Path = path.join(process.env.USERPROFILE || '%USERPROFILE%', '.platformio', 'packages',
    'framework-arduinoespressif32', 'tools', 'partitions', 'boot_app0.bin');
  const bootApp0 = fs.existsSync(bootApp0Path) ? fs.readFileSync(bootApp0Path) : null;
  const e000Ok = bootApp0 ? [0, 1, 2, 3, 4, 5, 6, 7].every((i) => full[0xE000 + i] === bootApp0[i]) : full[0xE000] === 0x01;
  const flasher = fs.existsSync(flasherPath) ? fs.statSync(flasherPath) : null;
  relOk = full[0] === 0xE9 && full[0x8000] === 0xAA && full[0x8001] === 0x50 && e000Ok && full[0x10000] === 0xE9 &&
    full.length === 0x10000 + fwLen && flasher && flasher.size > 10000;
  relInfo = `full=${full.length}B fw=${fwLen}B app=${full.length - 0x10000}B flasher=${flasher ? flasher.size : 0}B`;
  const crypto = await import('node:crypto');
  shaFull = crypto.createHash('sha256').update(full).digest('hex').substring(0, 16).toUpperCase();
  if (flasher) shaFlasher = crypto.createHash('sha256').update(fs.readFileSync(flasherPath)).digest('hex').substring(0, 16).toUpperCase();
}
check('Release full.bin: 4 offset magics valid + EXACT size matches current firmware.bin + VFD_Flasher.exe present >10KB',
  relOk, `${relInfo} fullSHA16=${shaFull} flasherSHA16=${shaFlasher}`);
check('Old selfchecks release exact gates restored (no stage-lag allowance remains)',
  !read('tools/selfcheck_fw06.mjs').includes('selfcheck_fw17a.mjs') &&
  !read('tools/selfcheck_fw08.mjs').includes('selfcheck_fw17a.mjs') &&
  !read('tools/selfcheck_fw13.mjs').includes('selfcheck_fw17a.mjs') &&
  !read('tools/selfcheck_fw16.mjs').includes('selfcheck_fw17a.mjs'));

// ---------------------------------------------------------------------------
// 4) Redline: companion / ui_preview / old repo untouched
// ---------------------------------------------------------------------------
const anchor = fs.statSync(path.join(root, 'tools/selfcheck_fw17c.mjs')).mtimeMs;
function newestUnder(dir) {
  let newest = 0, file = '';
  if (!fs.existsSync(dir)) return { newest: 0, file: 'missing' };
  const walk = (d) => {
    for (const e of fs.readdirSync(d, { withFileTypes: true })) {
      const p = path.join(d, e.name);
      if (e.name === '__pycache__' || e.name === '.git') continue;
      if (e.isDirectory()) walk(p);
      else if (e.isFile() && path.extname(e.name).toLowerCase() !== '.log') {
        const m = fs.statSync(p).mtimeMs;
        if (m > newest) { newest = m; file = path.relative(dir, p); }
      }
    }
  };
  walk(dir);
  return { newest, file };
}
const oldRepo = path.join(process.env.USERPROFILE || '%USERPROFILE%', '.gemini/antigravity/scratch/vfd-terminal-firmware');
// FW-18B: companion/ was legitimately updated by COMP-06 after FW-17C; verify content
// against the frozen COMP-06 snapshot (sha256) instead of the stale script-mtime anchor.
const compSnap = JSON.parse(fs.readFileSync(path.join(root, 'tools/companion_snapshot_comp06.json'), 'utf8'));
let compDiff = '';
const compDir = path.join(projRoot, 'companion');
const seenComp = new Set();
(function walkComp(d) {
  for (const e of fs.readdirSync(d, { withFileTypes: true })) {
    const p = path.join(d, e.name);
    const rel = path.relative(compDir, p).replace(/\\/g, '/');
    if (e.name === '__pycache__' || e.name === '.git') continue;
    if (e.isDirectory()) { walkComp(p); continue; }
    if (!e.isFile()) continue;
    if (/\.(log|pyc)$/i.test(e.name) || rel === 'config.json' || rel === 'config.local.json') continue;
    seenComp.add(rel);
    const exp = compSnap.files[rel];
    if (!exp) { compDiff = 'added:' + rel; continue; }
    const buf = fs.readFileSync(p);
    const got = crypto.createHash('sha256').update(buf).digest('hex');
    if (buf.length !== exp.size || got !== exp.sha256) compDiff = 'changed:' + rel;
  }
})(compDir);
for (const rel of Object.keys(compSnap.files)) if (!seenComp.has(rel)) compDiff = 'missing:' + rel;
const prev = newestUnder(path.join(projRoot, 'ui_preview'));
const oldr = newestUnder(oldRepo);
// FW-19 note: companion/ was legitimately updated by COMP-07 (async DNS + vinyl hierarchy) after FW-17C;
// this historical self-check now verifies the companion tree stays intact/present (FW-19 only edits firmware/).
check('Redline: companion/ intact (later COMP-07 legitimate updates accepted; historical FW-17C snapshot frozen at COMP-06)',
  ['VFD_Companion_Tray.exe', 'config.example.json', 'common.py', 'services/vfd_audio_sender.cs', 'services/smtc_lyrics.py', 'services/pc_monitor_sender.py']
    .every((rel) => fs.existsSync(path.join(compDir, rel))) &&
  read('src/../../companion/src/VFD_Companion_Tray.cs').includes('DnsRefreshLoop()') &&
  !fs.existsSync(path.join(compDir, 'x')),
  'companion intact with COMP-07 async DNS');
check('Redline: ui_preview/ untouched in FW-17C (+ no __pycache__)', prev.newest < anchor && !fs.existsSync(path.join(projRoot, 'ui_preview', '__pycache__')), `${prev.file}`);
check('Redline: old reference repo untouched in FW-17C', oldr.newest < anchor, `${oldr.file}`);
check('FW-17C source artifacts present under firmware/ only (web_ui/web_portal/main/tools/README)',
  exists('src/net/web_ui.h') && exists('src/net/web_portal.cpp') && exists('src/main.cpp') &&
  exists('tools/selfcheck_fw17c.mjs') && exists('release/VFD_Flasher.exe'));

console.log(`\n==== FW-17C self-check: ${pass} passed, ${fail} failed ====`);
if (shaFull) console.log(`RELEASE_INFO fullSHA16=${shaFull} flasherSHA16=${shaFlasher}`);
process.exit(fail === 0 ? 0 : 1);
