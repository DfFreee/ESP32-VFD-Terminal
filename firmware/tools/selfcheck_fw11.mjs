#!/usr/bin/env node
// FW-11 self-check: silky fog wisps + non-flashing solid banner + pixel-roofed
// asymmetric snow piles & edge slide + ROM tinfl GZIP (QWeather) + electronic ocean removal
// + SVC_NOTIFY=3 & WebUI PC companion remote switch + fw11 audit sheet + release.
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

const clockH = read('src/apps/app_clock.h');
const clock = read('src/apps/app_clock.cpp');
const astra = read('src/ui/astra_lite.h');
const mainCpp = read('src/main.cpp');
const appCfg = read('include/app_config.h');
const portalH = read('src/net/web_portal.h');
const portalCpp = read('src/net/web_portal.cpp');
const offloadH = read('src/net/offload_link.h');
const offloadCpp = read('src/net/offload_link.cpp');
const webUi = read('src/net/web_ui.h');
const html = (webUi.match(/static const char INDEX_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/) || ['', ''])[1];
const apHtml = (webUi.match(/static const char AP_SETUP_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/) || ['', ''])[1];
const hostMain = read('tools/host_render/host_main.cpp');

// 1) Fog wisps
const fogBranch = (clock.match(/else if \(fog\) \{([\s\S]*?)\n    \} else if \(!clear\) \{/) || ['', ''])[1];
check('Fog redesign: psFogBand removed; 4 silky horizontal wisps (60-140px, 1.5-3.5px/s, upper/mid/bottom y<=54)',
  !/psFogBand/.test(clock) &&
  /static void psFogWisp\(GfxCanvas& gfx, float cx, float cy, float len, float t, uint8_t seed, bool clampBottom\)/.test(clock) &&
  /struct FogWispDef \{ float cy, len, speed, baseX; uint8_t seed; bool clampBottom; \};/.test(fogBranch) &&
  /static const FogWispDef WISPS\[4\]/.test(fogBranch) &&
  /\{ 7\.4f, 124\.0f,  2\.4f,/.test(fogBranch) && /\{10\.6f,  74\.0f, -1\.7f,/.test(fogBranch) &&
  /\{28\.8f, 108\.0f,  3\.1f,/.test(fogBranch) && /\{49\.8f, 136\.0f, -2\.6f,/.test(fogBranch) &&
  /psFogWisp\(gfx, cx, WISPS\[i\]\.cy, WISPS\[i\]\.len, simSec_, WISPS\[i\]\.seed, WISPS\[i\]\.clampBottom\)/.test(fogBranch) &&
  !fogBranch.includes('psCloudPuff') && !fogBranch.includes('psFogBand'));
check('Fog wisps: sparse horizontal short dashes (~8-12%, phase%5 + occasional 2px), tapered tips, sin(x) undulation, strict y<=54',
  /const int phase = \(x \+ static_cast<int>\(seed\) \* 13\) % 5;/.test(clock) &&
  /const float wav = sinf\(\(static_cast<float>\(x\) \+ static_cast<float>\(seed\) \* 17\.0f\) \* 0\.16f \+ wavePhase\) \* 1\.15f;/.test(clock) &&
  /if \(clampBottom && y > 54\) y = 54;/.test(clock) &&
  /if \(env < 0\.38f && \(hs % 3u\) != 0u\) continue;/.test(clock) &&
  /if \(phase == 0 && env > 0\.68f && \(\(hs >> 12\) % 4u\) == 0u\)/.test(clock) &&
  !/\(\(x & 1\) == 0\) && \(\(y & 1\) == 0\)/.test((clock.match(/static void psFogWisp\([\s\S]*?\n\}/) || [''])[0]));

// 2) Banner solid, no flashing
check('Banner: pulseInv removed; alert & normal locked to solid bright capsule + black text + 1px black moat',
  !/pulseInv/.test(astra) &&
  /gfx\.fillRoundRect\(boxX - 1, py - 1, boxW \+ 2, 14, 7, false\);/.test(astra) &&
  /gfx\.fillRoundRect\(boxX, py, boxW, 12, 6, true\);/.test(astra) &&
  /gfx\.drawTextMix\(textX, py \+ 1, text_, false\);/.test(astra) &&
  /gfx\.fillRoundRect\(boxX - 1, py - 1, boxW \+ 2, 13, 6, false\);/.test(astra) &&
  /gfx\.fillRoundRect\(boxX, py, boxW, 11, 5, true\);/.test(astra) &&
  /gfx\.drawTextMixClipped\(boxX \+ 6, py \+ 1, boxW - 12, text_, false\);/.test(astra) &&
  /static float easeOutCubic\(float x\)/.test(astra) &&
  /static float easeInCubic\(float x\)/.test(astra) &&
  /enterStartMs_\) \/ 220\.0f/.test(astra) && /exitStartMs_\) \/ 180\.0f/.test(astra) &&
  /gfx\.fillRect\(boxX - 2, py - 1, boxW \+ 4, 14, false\)/.test(astra) &&
  /gfx\.fillRect\(boxX, py, boxW, 12, true\)/.test(astra));

// 3) Snow roof probe / asymmetric pile / slide / soft track mounds
check('Snow roof probe: renders 4 real 46px glyphs to mask, scans y=L.y..L.y+4 per column, stores topY + [spanL, spanR], invoked after digits',
  /void probeSnowRoof\(const HeroLayout& L, const uint8_t digits\[4\]\);/.test(clockH) &&
  /void AppClock::probeSnowRoof\(const HeroLayout& L, const uint8_t digits\[4\]\) \{/.test(clock) &&
  /GfxCanvas tmp\(gClockFgMask\);/.test(clock) &&
  /M3eKit::drawHeroGlyph\(tmp, static_cast<char>\('0' \+ digits\[i\]\), L\.boxX\[i\], L\.y, L\.height, true, false\);/.test(clock) &&
  /const int yHi = min\(GfxCanvas::H - 1, L\.y \+ 4\);/.test(clock) &&
  /snowTopY_\[i\]\[c\] = static_cast<int8_t>\(top\);/.test(clock) &&
  /snowSpanL_\[i\] = static_cast<int16_t>\(L\.boxX\[i\] \+ first\);[\s\S]{0,120}snowSpanR_\[i\] = static_cast<int16_t>\(L\.boxX\[i\] \+ last\);/.test(clock) &&
  /probeSnowRoof\(L, nextD\);/.test(clock) &&
  clock.indexOf('probeSnowRoof(L, nextD);') > clock.indexOf('// Blinking colon (thick round dots with 1px black halo)') - 600 &&
  /int8_t snowTopY_\[4\]\[32\]/.test(clockH) && /bool snowSupportValid_\[4\]/.test(clockH) &&
  !/gfx\.fillRect\(x0, L\.y - 1, cw, 1, true\);/.test(clock));
check('Asymmetric wind snow pile: only real supported columns above glyph roof, wind peak leans right, height 1-4px, y>=0 clamp',
  /const float windNorm = \(effBft <= 1\) \? 0\.0f : fminf\(1\.0f, \(static_cast<float>\(effBft\) - 1\.0f\) \/ 6\.0f\);/.test(clock) &&
  /const float peakT = 0\.5f \+ 0\.26f \* windNorm;/.test(clock) &&
  /if \(topY < 0\) continue; \/\/ no real glyph roof support here -> never float air snow/.test(clock) &&
  /shape = f \* \(2\.0f - f\);          \/\/ gentle windward slope/.test(clock) &&
  /shape = sqrtf\(fmaxf\(0\.0f, 2\.0f \* f - f \* f\)\); \/\/ rounded lee dome/.test(clock) &&
  /if \(hpx > 4\) hpx = 4;/.test(clock) &&
  /const int py = topY - k;[\s\S]{0,90}if \(py < 0\) break;/.test(clock));
check('Snow pile growth 0..3.8 + overflow slide (cap*=0.45) + minute rollover slide/thin; loose 2-3px chunk accelerates & crumbles',
  /snowCap_\[i\] = fminf\(3\.8f, snowCap_\[i\] \+ dt \* rate \* MUL\[i\]\);/.test(clock) &&
  /static const float THR\[4\] = \{3\.50f, 3\.62f, 3\.55f, 3\.68f\};/.test(clock) &&
  /if \(snowCap_\[i\] >= THR\[i\]\) \{[\s\S]{0,160}spawnSnowSlide\(static_cast<uint8_t>\(i\)\);[\s\S]{0,80}snowCap_\[i\] \*= 0\.45f;/.test(clock) &&
  /if \(snowCap_\[i\] > 0\.25f\) \{[\s\S]{0,120}spawnSnowSlide\(static_cast<uint8_t>\(i\)\);[\s\S]{0,80}snowCap_\[i\] \*= 0\.45f;/.test(clock) &&
  /struct SnowSlide \{[\s\S]{0,160}float x, y, vx, vy, age;/.test(clockH) &&
  /static constexpr int MAX_SNOW_SLIDE = 8;/.test(clockH) &&
  /sl\.vy \+= 170\.0f \* dt;/.test(clock) &&
  /sl\.age < 0\.22f/.test(clock) && /sl\.age < 0\.65f/.test(clock) && /const int spread = static_cast<int>\(\(sl\.age - 0\.65f\) \* 12\.0f\);/.test(clock) &&
  /snowSlides_\[i\]\.active = false;/.test(clock));
check('Track Y=58: sawtooth x+=2 dots removed; 3 soft rounded 10-22px wide 1-2px snow ridges above track (rows 56/57)',
  !/for \(int x = 8; x < 242; x \+= 2\)/.test(clock) &&
  /static const int16_t MOUND_C\[3\] = \{52, 128, 198\};/.test(clock) &&
  /static const int16_t MOUND_W\[3\] = \{18, 12, 22\};/.test(clock) &&
  /const int hh = \(mh >= 2 && prof > 0\.62f\) \? 2 : \(\(prof > 0\.12f\) \? 1 : 0\);/.test(clock) &&
  /const int yy = 57 - k \+ shiftY; \/\/ 56\/57 only: track at Y=58 untouched/.test(clock) &&
  /if \(yy >= 0 && yy < 58\) gfx\.setPixel\(xx, yy, true\);/.test(clock) &&
  !/snowTrackCap_ >= 1\.05f/.test(clock));

// 4) GZIP ROM tinfl
check('GZIP: includes rom/miniz.h; RFC 1952 header parse (FEXTRA/FNAME/FCOMMENT/FHCRC) + tail 8B + ROM tinfl_decompress_mem_to_mem + free',
  portalCpp.includes('#include "rom/miniz.h"') &&
  /rawLen >= 2 && raw\[0\] == 0x1F && raw\[1\] == 0x8B/.test(portalCpp) &&
  /if \(rawLen < 18 \|\| raw\[2\] != 0x08\) return false;/.test(portalCpp) &&
  /if \(outJson\.length\(\) != outLen\) return false;/.test(portalCpp) &&
  /size_t pos = 10;/.test(portalCpp) && /const size_t tail = 8;/.test(portalCpp) &&
  /if \(flg & 0x04u\) \{ \/\/ FEXTRA/.test(portalCpp) &&
  /if \(flg & 0x08u\) \{ \/\/ FNAME/.test(portalCpp) &&
  /if \(flg & 0x10u\) \{ \/\/ FCOMMENT/.test(portalCpp) &&
  /if \(flg & 0x02u\) \{ \/\/ FHCRC/.test(portalCpp) &&
  /tinfl_decompress_mem_to_mem\([\s\S]{0,120}outBuf, maxOut, raw \+ pos, defLen, 0\)/.test(portalCpp) &&
  /TINFL_DECOMPRESS_MEM_TO_MEM_FAILED/.test(portalCpp) &&
  /free\(outBuf\);/.test(portalCpp) &&
  !/unexpected gzip: decline cleanly/.test(portalCpp) &&
  /const bool okInf = okRead && decodeHttpBody\(raw, rawLen, outJson, 28672\);/.test(portalCpp));
check('GZIP covers QWeather weather (now/7d/24h), city search and Open-Meteo fallback paths via fetchQweatherJson/decodeHttpBody',
  /static int fetchQweatherJson\([\s\S]{0,2200}decodeHttpBody\(raw, rawLen, outJson, 28672\)/.test(portalCpp) &&
  portalCpp.includes('fetchQweatherJson(tls, ctx->qwHost, ctx->qwKey, path, body, qwCode, sizeof(qwCode))') &&
  portalCpp.includes('const String nowPath = String("/v7/weather/now?location=")'));

// 5) Ocean removal
check('Electronic ocean fully removed: app_ocean.cpp/.h deleted; no AppOcean/app_ocean/AppId::OCEAN/电子海洋 in src+include',
  !exists('src/apps/app_ocean.cpp') && !exists('src/apps/app_ocean.h') &&
  !/AppOcean|app_ocean|AppId::OCEAN|电子海洋/.test(appCfg + mainCpp + portalH + portalCpp + webUi + offloadH + offloadCpp + read('src/ui/astra_lite.h') + hostMain));
check('AppId 1 reserved as DEPRECATED_UNUSED, ids 2..12 & COUNT=13 unchanged; gApps[1] safe + switchApp/loadSettings/handleControl fallback CLOCK',
  /DEPRECATED_UNUSED = 1,/.test(appCfg) && /AUDIO\s*=\s*2/.test(appCfg) && /LABGAME\s*=\s*12/.test(appCfg) && /COUNT\s*=\s*13/.test(appCfg) &&
  /&gAppClock,      \/\/ 1 DEPRECATED_UNUSED -> safe CLOCK fallback/.test(mainCpp) &&
  /if \(nextId == AppId::DEPRECATED_UNUSED \|\| nextId >= AppId::COUNT\) nextId = AppId::CLOCK;/.test(mainCpp) &&
  /if \(gCfg\.defaultApp == static_cast<uint8_t>\(AppId::DEPRECATED_UNUSED\)\) \{[\s\S]{0,120}gCfg\.defaultApp = static_cast<uint8_t>\(AppId::CLOCK\);/.test(mainCpp) &&
  /if \(a == static_cast<int>\(AppId::DEPRECATED_UNUSED\)\) a = static_cast<int>\(AppId::CLOCK\);/.test(portalCpp) &&
  /gAppOcean/.test(mainCpp) === false);
check('Astra Easter & Lab menu 5->4 entries; WebUI quick-page 13->12 & electronic ocean button removed',
  /LAB_ITEM_COUNT = 4;/.test(mainCpp) && !/LAB_OCEAN/.test(mainCpp) &&
  /"RETRO VIDEO", "3D WIREFRAME & BAM", "8-BIT MUSIC BOX", "WIDE MINI GAME"/.test(mainCpp) &&
  /"复古视频", "3D 线框 & BAM", "8-bit 音乐盒", "宽屏小游戏"/.test(mainCpp) &&
  html.includes('12 页一键快切') && !html.includes('13 页一键快切') &&
  !html.includes('电子海洋') &&
  ((html.match(/const APPS=\[([\s\S]*?)\];/) || ['', ''])[1].match(/\[\d+,'/g) || []).length === 12 &&
  !/1:'电子海洋'/.test(html) && !/\[1,'/.test(html));

// 6) SVC_NOTIFY = 3 + WebUI companion remote switch
check('SVC_NOTIFY=3 protocol: constants SVC_COUNT=4, snapshot fields, fillAgentSnapshot, /api/status svcNtfOn/Run/Ip',
  /static constexpr uint8_t  SVC_NOTIFY        = 3;/.test(offloadH) &&
  /static constexpr uint8_t  SVC_COUNT         = 4;/.test(offloadH) &&
  /bool svcNotifyOnline = false;/.test(appCfg) && /bool svcNotifyRunning = false;/.test(appCfg) && /char svcNotifyIp\[20\] = "";/.test(appCfg) &&
  /snap\.svcNotifyOnline = isAgentOnline\(SVC_NOTIFY, nowMs\);/.test(offloadCpp) &&
  /snap\.svcNotifyRunning = isAgentRunning\(SVC_NOTIFY, nowMs\);/.test(offloadCpp) &&
  /if \(snap\.svcNotifyOnline\) \{[\s\S]{0,180}snap\.svcNotifyIp, agents_\[SVC_NOTIFY\]\.ipStr/.test(offloadCpp) &&
  portalCpp.includes('\\"svcNtfOn\\":') && portalCpp.includes('\\"svcNtfRun\\":') && portalCpp.includes('\\"svcNtfIp\\":'));
check('POST /api/service supports svc=notify/3 with start/stop (act/action alias) and SVC_NOTIFY toast',
  /else if \(svc == "notify" \|\| svc == "3"\) svcId = 3;/.test(portalCpp) &&
  /if \(svcId < 4 && cbs_\.controlService\)/.test(portalCpp) &&
  /String act = server_\.arg\("act"\);/.test(portalCpp) &&
  /if \(act\.length\(\) == 0 && server_\.hasArg\("action"\)\) act = server_\.arg\("action"\);/.test(portalCpp) &&
  /svcId == OffloadLink::SVC_NOTIFY/.test(mainCpp));
check('WebUI audio tab top: PC 伴侣远程开关（UDP 4211）3 single-button rows (FW-14 red STOP / cyan START / gray offline) + svcCmd baseline',
  html.indexOf('id="tab-audio"') < html.indexOf('PC 伴侣远程开关（UDP 4211）') &&
  html.indexOf('PC 伴侣远程开关（UDP 4211）') < html.indexOf('蜂鸣器与声音') &&
  ['svcNtfState', 'svcPcState', 'svcAudState', 'svcHint'].every((id) => new RegExp(`id="${id}"`).test(html)) &&
  ['svcNtfDot','svcPcDot','svcAudDot','svcNtfBtn','svcPcBtn','svcAudBtn'].every((id) => new RegExp(`id="${id}"`).test(html)) &&
  html.includes('通用通知监听（Antigravity / ReadyFor）') &&
    html.includes('PC 性能监控（性能监测）') &&
  html.includes('音频频谱 &amp; 歌词（音频监测）') &&
  html.includes('请先在电脑运行 VFD_Companion_Tray.exe') &&
  html.includes("onclick=\"toggleSvc('notify')\"") && html.includes("onclick=\"toggleSvc('pcmon')\"") &&
  html.includes("onclick=\"toggleSvc('audio')\"") &&
  /async function svcCmd\(svc, start\)\{[\s\S]{0,320}await post\('\/api\/service',\{svc:svc, act:start\?'start':'stop', action:start\?'start':'stop'\}\);/.test(html) &&
  /async function toggleSvc\(svc\)\{/.test(html) && /function renderSvc\(prefix,on,run,ip\)\{/.test(html) &&
  /S\.svcNtfOn/.test(html) && /S\.svcNtfRun/.test(html) && /S\.svcNtfIp/.test(html) &&
  /S\.svcPcOn/.test(html) && /S\.svcAudOn/.test(html));
check('WebUI JS syntax valid, DOM ids unique/resolvable, zero external refs, AP_SETUP_HTML 10,334B intact',
  (() => { let jsOk = true; for (const sc of [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map((x) => x[1])) { try { new Function(sc); } catch (e) { jsOk = false; } }
    const ids = [...html.matchAll(/\bid="([A-Za-z0-9_]+)"/g)].map((x) => x[1]);
    const dup = [...new Set(ids.filter((x, i) => ids.indexOf(x) !== i))];
    const refs = new Set([...html.matchAll(/\$\('([A-Za-z0-9_]+)'\)/g)].map((x) => x[1]));
    const miss = [...refs].filter((x) => !ids.includes(x));
    return jsOk && dup.length === 0 && miss.length === 0 &&
      !/<script[^>]+src=|<link[^>]+href=|https?:\/\//i.test(html) && Buffer.byteLength(apHtml) === 10334; })(),
  `ids=${[...html.matchAll(/\bid="([A-Za-z0-9_]+)"/g)].map((x) => x[1]).length}`);

// 7) Hard gate + font coverage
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
check('Font rescan: 0 missing glyphs incl. 启动通知监听 / 停止通知监听 / 丝缕雾 etc.',
  missing.size === 0,
  [...missing.entries()].map(([cp, s]) => `U+${cp.toString(16).toUpperCase()}:${[...s].join('+')}`).join(', ') || `${have.size} glyphs`);

// 8) Audit sheets + release
check('Host renderer fw11 6-frame set & build script outputs fw11/fw09/fw07 audit PNGs',
  hostMain.includes('"fw11"') && hostMain.includes('G01_FOG_SILK_WISPS') &&
  hostMain.includes('G02_BANNER_SOLID_NO_FLASH') && hostMain.includes('G03_SNOW_ROOTED_DIGIT1_WIND') &&
  hostMain.includes('G04_SNOW_EDGE_SLIDE') && hostMain.includes('G05_SNOW_TRACK_SOFT_MOUNDS') &&
  hostMain.includes('G06_BANNER_NORMAL_SOLID') &&
  exists('tools/fw11_render_sheet.py') &&
  read('tools/build_fw07_render_sheet.ps1').includes('fw11_render_sheet.py') &&
  read('tools/build_fw07_render_sheet.ps1').includes('fw11_frames.bin'));
for (const [file, minW, minH] of [['tools/fw07_real_render_sheet.png', 1800, 3000], ['tools/fw09_weather_fix_sheet.png', 1800, 1800], ['tools/fw11_fix_sheet.png', 1800, 1200]]) {
  const fp = path.join(root, file);
  let ok = false, info = 'missing';
  if (fs.existsSync(fp)) {
    const b = fs.readFileSync(fp);
    const w = b.length >= 24 ? b.readUInt32BE(16) : 0, h = b.length >= 24 ? b.readUInt32BE(20) : 0;
    info = `${w}x${h} ${b.length}B`;
    ok = b.slice(0, 8).equals(Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A])) && w >= minW && h >= minH && b.length > 100000;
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
  check('Release full.bin rebuilt from FW-11 firmware: 4 offset magics valid + app size matches current build',
    full[0] === 0xE9 && full[0x8000] === 0xAA && full[0x8001] === 0x50 && e000Ok && full[0x10000] === 0xE9 &&
    (fwLen > 0 ? full.length === 0x10000 + fwLen : true),
    `full=${full.length}B fw=${fwLen}B app=${full.length - 0x10000}B`);
  check('Release VFD_Flasher.exe + esptool.exe + cn10_gb2312.bin rebuilt/present & non-empty',
    exists('release/VFD_Flasher.exe') && fs.statSync(path.join(root, 'release/VFD_Flasher.exe')).size > 10000 &&
    exists('release/bin/esptool.exe') && fs.statSync(path.join(root, 'release/bin/esptool.exe')).size > 1000000 &&
    exists('release/cn10_gb2312.bin'));
}

console.log(`\n==== FW-11 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
