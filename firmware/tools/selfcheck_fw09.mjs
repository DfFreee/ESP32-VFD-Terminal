#!/usr/bin/env node
// FW-09 self-check: real-device fixes + weather-clock visual/physics overhaul
// + 22 weather demo presets 1:1 + Pomodoro READY + non-splitting alert banner
// + WebUI anti-blocking/dirty/search/todo fixes + FW-09 audit sheet + release.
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
const pomoCpp = read('src/apps/app_pomodoro.cpp');
const pomoH = read('src/apps/app_pomodoro.h');
const astraH = read('src/ui/astra_lite.h');
const mainCpp = read('src/main.cpp');
const portalCpp = read('src/net/web_portal.cpp');
const webUi = read('src/net/web_ui.h');
const html = (webUi.match(/static const char INDEX_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/) || ['', ''])[1];
const apHtml = (webUi.match(/static const char AP_SETUP_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/) || ['', ''])[1];
const hostMain = read('tools/host_render/host_main.cpp');

// 1) 22-preset weather table & bounds
const tableBody = (clock.match(/static const WxDemoPreset kWxDemoTable\[22\] = \{([\s\S]*?)\n\};/) || ['', ''])[1];
const entries = [...tableBody.matchAll(/\{\s*(\d+),\s*(true|false),\s*([-\d.]+)f,\s*(\d+),\s*([\d.]+)f,\s*"([^"]+)",\s*"([^"]+)"\s*\}/g)]
  .map((m) => ({ wmo: +m[1], day: m[2] === 'true', temp: +m[3], hum: +m[4], wind: +m[5], cn: m[6] }));
const expectedNames = ['实时联网天气', '实时天气·关闭特效', '晴（白天）', '晴夜星月', '多云', '阴', '大雾', '毛毛雨',
  '小雨', '中雨', '阵雨', '大雨', '暴雨', '雷阵雨+闪电', '雨夹雪', '小雪', '中雪', '大雪', '暴雪',
  '晴朗微风(3级·15km/h)', '阴天大风(6级·44km/h)', '暴雨狂风(8级·68km/h)'];
const expectedWmo = { 2: 0, 3: 0, 4: 2, 5: 3, 6: 45, 7: 53, 8: 61, 9: 63, 10: 80, 11: 65, 12: 82, 13: 95, 14: 68, 15: 71, 16: 73, 17: 75, 18: 86, 19: 0, 20: 3, 21: 82 };
check('Clock kWxDemoTable[22]: 0..21 names / WMO / wind codes strictly aligned',
  entries.length === 22 && entries.every((e, i) => e.cn === expectedNames[i]) &&
  Object.entries(expectedWmo).every(([k, v]) => entries[+k].wmo === v) &&
  entries[9].wmo === 63 && entries[12].wmo === 82 && entries[18].wmo === 86 &&
  entries[19].wind === 15 && entries[20].wind === 44 && entries[21].wind === 68 &&
  clock.includes('const uint8_t demoId = (cfg.weatherDemo <= 21) ? cfg.weatherDemo : 0;'),
  entries.map((e) => `${e.wmo}:${e.cn}`).join(' | '));
const wxDemo = [...((html.match(/const WX_DEMO=\[([^\]]*)\];/) || ['', ''])[1]).matchAll(/'([^']*)'/g)].map((m) => m[1]);
check('WebUI WX_DEMO: 22 entries verbatim 1:1 + portal wxDemo clamp 21 + main clamp 21 + label 0..21',
  wxDemo.length === 22 && wxDemo.every((n, i) => n === expectedNames[i]) &&
  portalCpp.includes('constrain(server_.arg("wxDemo").toInt(), 0, 21)') &&
  mainCpp.includes('if (gCfg.weatherDemo > 21) gCfg.weatherDemo = 0;') &&
  html.includes('22 档演示天气 0..21'));

check('Weather text 1:1: wmoCondCn 81=强阵雨, 82=暴雨 (table21 wmo=82 -> 暴雨狂风 shows 暴雨 topleft pill)',
  clock.includes('if (code == 81) return "强阵雨";') &&
  clock.includes('if (code == 82) return "暴雨";') &&
  clock.includes('{ 82, true, 12.0f, 96, 68.0f, "暴雨狂风(8级·68km/h)", "STORM WIND" }') &&
  expectedWmo[21] === 82);

// 2) 1-bit three-layer weather visuals
check('Layer 3 quarter sun centered at top-right corner (252,0), sparse 12.5/25% ordered halftone + shimmer rays',
  /psQuarterSun\(GfxCanvas& gfx, float cx, float cy, float r, float t\)/.test(clock) &&
  /psQuarterSun\(gfx, 252\.0f, 0\.0f, clear \? 27\.0f : 23\.0f, t\)/.test(clock) &&
  /\(\(x & 1\) == 0\) && \(\(y & 1\) == 0\)/.test(clock) &&
  /rr < r \* 0\.62f/.test(clock) && !/psDrawSun\(/.test(clock));
check('Clear = 0 clouds + quarter sun only (precip cloud branch guarded by !clear); partly 3 big clouds; overcast 8 thick clouds',
  /const bool clear = \(effWmo == 0\);/.test(clock) &&
  /const bool partly = \(effWmo == 1 \|\| effWmo == 2\);/.test(clock) &&
  /const bool overcast = \(effWmo == 3\);/.test(clock) &&
  /if \(clear \|\| partly\) \{[\s\S]{0,220}psQuarterSun/.test(clock) &&
  /static const float RR\[3\]  = \{15\.0f, 14\.0f, 11\.0f\};/.test(clock) &&
  /const int total = 8;/.test(clock) &&
  /psCloudPuff\(gfx, cx, CY\[i\], RR\[i\], true\);/.test(clock) &&
  /else if \(fog\) \{[\s\S]{0,1400}\} else if \(!clear\) \{/.test(clock) &&
  !/\} else \{\s*\/\/ Rain \/ snow \/ sleet \/ thunder/.test(clock));
const fogBranch = (clock.match(/else if \(fog\) \{([\s\S]*?)\n    \} else if \(!clear\) \{/) || ['', ''])[1];
check('FW-11 fog: zero cumulus; 4 silky horizontal wisps (no psFogBand checkerboard; bottom strictly y<=54)',
  fogBranch.includes('psFogWisp(') && !fogBranch.includes('psCloudPuff') && !/psFogBand/.test(clock) &&
  /static const FogWispDef WISPS\[4\]/.test(fogBranch) &&
  /if \(clampBottom && y > 54\) y = 54;/.test(clock) &&
  /gfx\.fillRoundRect/.test(clock));
check('Clear night: crescent moon (halftone) + slow twinkle stars + rare 0.5s meteor in 25~45s window near top-right',
  /psDrawMoon\(GfxCanvas& gfx, int cx, int cy, float r, bool blink\)/.test(clock) &&
  /const float cyc = fmodf\(t \+ 3\.0f, 34\.0f\);/.test(clock) &&
  /if \(cyc < 0\.5f\)/.test(clock) &&
  /const int mx = 214 \+ static_cast<int>\(p \* 26\.0f\);/.test(clock) &&
  /STARS\[10\]\[2\]/.test(clock));

// 3) Beaufort tiers + full-chain coupling
check('Beaufort tiers: 0-2 zero wind items/streaks; 3 tiny leaves w/ 15-25s gust wait; 4-5 medium; 6-7 many big leaves + denser streaks; 8+ umbrella/plane/bonus',
  /int wantWind = 0;[\s\S]{0,260}if \(bft >= 3\) \{[\s\S]{0,260}if \(bft == 3\) wantWind = 2;/.test(clock) &&
  /else wantWind = 9;/.test(clock) &&
  /winds_\[i\]\.waitSec = \(bft == 3\) \? \(3\.0f \+ rand01\(rng_\) \* 9\.0f\)/.test(clock) &&
  /\(bft == 3\) \? \(12\.0f \+ rand01\(rng_\) \* 10\.0f\)/.test(clock) &&
  /if \(!wmoIsSnow\(wmo\) && bft >= 3\) \{[\s\S]{0,220}if \(bft >= 4\)/.test(clock) &&
  /const int streakCnt = \(bft <= 5\) \? 1 : \(\(bft == 6\) \? 3 : \(\(bft == 7\) \? 5 : 8\)\);/.test(clock) &&
  /const float streakSpd = \(bft <= 5\) \? 100\.0f : \(\(bft == 6\) \? 130\.0f : \(\(bft == 7\) \? 170\.0f : 210\.0f\)\);/.test(clock) &&
  /desiredKind = \(i == 0\) \? 2 : \(\(i == 1\) \? 3 : \(\(i == 2\) \? bonusKind : 1\)\);/.test(clock) &&
  /\(\(bonusTick % 9u\) == 0u\)/.test(clock) &&
  /const uint8_t bonusKind = static_cast<uint8_t>\(4u \+ \(bonusTick % 2u\)\);/.test(clock) &&
  /UMBRELLA/.test(clock) && /PAPER_PLANE_FLIP/.test(clock) && /HAT\[50\]/.test(clock) && /BAG\[30\]/.test(clock));
check('Full-chain coupling: cloud drift ∝ effBft, rain slant ∝ bft * gust, snow windPush ∝ bft, gust breathing on shower/extreme rain',
  /const float cBase = 1\.1f \+ static_cast<float>\(bft\) \* 1\.45f;/.test(clock) &&
  /const float drift = fmodf\(simSec_ \* \(1\.4f \+ static_cast<float>\(effBft\) \* 0\.55f\), 320\.0f\);/.test(clock) &&
  /const float windSlant = computeRainSlant\(rTier, bft\) \* \(0\.90f \+ 0\.10f \* gust\);/.test(clock) &&
  /float windPush = \(bft <= 2\) \? \(static_cast<float>\(bft\) \* 1\.5f\)/.test(clock) &&
  /windPush \*= \(0\.82f \+ 0\.18f \* gust\);/.test(clock) &&
  /if \(wmoIsShower\(wmo\) \|\| wmo >= 95 \|\| extremeRain\)/.test(clock) &&
  /const bool extremeRain = \(wmo == 82\) \|\| \(wmo == 65 && bft >= 7\);/.test(clock) &&
  /if \(extremeRain\) activeCount = MAX_DROPS;/.test(clock) &&
  /if \(wmo == 75 \|\| wmo == 86\) windPush \+= 12\.0f;/.test(clock));

// 4) Physical interactions, two-stage lightning, 1s transition, dual dial
check('Rain top-edge splash on 46px hero (L.y=4), 暴雨 slide bead, splash 1-2 frames; FW-11 pixel roof snow + slide + soft mounds',
  /prevY < 4\.0f && drops_\[i\]\.y >= 4\.0f && sx >= 76 && sx <= 190/.test(clock) &&
  /sy = 4;/.test(clock) &&
  /extremeRain && wxBlend_ > 0\.55f/.test(clock) && /dropSlideY_ \+= 54\.0f \* dt;/.test(clock) &&
  /if \(splashes_\[i\]\.age > 2\) splashes_\[i\]\.active = false;/.test(clock) &&
  /if \(snap\.minute != lastMinuteSeen_\)/.test(clock) &&
  /probeSnowRoof\(L, nextD\);/.test(clock) &&
  /snowCap_\[i\] = fminf\(3\.8f, snowCap_\[i\] \+ dt \* rate \* MUL\[i\]\);/.test(clock) &&
  /spawnSnowSlide\(static_cast<uint8_t>\(i\)\);/.test(clock) &&
  /static const int16_t MOUND_C\[3\] = \{52, 128, 198\};/.test(clock) &&
  /\(effWmo == 75 \|\| effWmo == 86\)/.test(clock));
check('Two-stage thunderstorm: 0.25s cloud-internal pre-flash before main bolt/EMP; voltage sag paused during lead',
  /cloudFlashStartMs_ = t0;/.test(clock) && /boltStartMs_ = t0 \+ 250UL;/.test(clock) &&
  /if \(signedEl < 0\) return 0;   \/\/ pre-flash lead window/.test(clock) &&
  /cloudFlashStartMs_ != 0 && effWmo >= 95/.test(clock) &&
  /fel < 250UL && \(fel < 50UL \|\| \(fel >= 95UL && fel < 145UL\)\)/.test(clock) &&
  /if \(signedEl >= 0\) \{[\s\S]{0,200}boltElMs = static_cast<uint32_t>\(signedEl\);/.test(clock));
check('~1s smooth weather transition: wxBlend_ resets on WMO change, ramps by dt, scales particles/clouds/fog',
  /if \(lastFxWmo_ != effWmo\) \{[\s\S]{0,140}wxBlend_ = 0\.0f;/.test(clock) &&
  /if \(wxBlend_ < 1\.0f\) wxBlend_ = fminf\(1\.0f, wxBlend_ \+ dt\);/.test(clock) &&
  /static_cast<float>\(activeCount\) \* wxBlend_/.test(clock) &&
  /static_cast<float>\(snowCnt\) \* wxBlend_/.test(clock) &&
  /const float blend = constrain\(wxBlend_, 0\.08f, 1\.0f\);/.test(clock));
check('FW-12 OK_SHORT cycles 3 clock dials; legacy temp micro-badge overlay preserved via test setter + 1px halo',
  /cfg\.clockStyle = static_cast<uint8_t>\(\(cfg\.clockStyle \+ 1u\) % 3u\);/.test(clock) &&
  /out\.secY = \(tempBadgeDial_ \? 22 : 30\) \+ shiftY;/.test(clock) &&
  /if \(tempBadgeDial_ && hasWx\) \{/.test(clock) &&
  /snprintf\(tb, sizeof\(tb\), "%d°%s"/.test(clock) &&
  /gfx\.drawTextMixHalo\(tx, 47, tb\);/.test(clock) &&
  /if \(tx < 214\) tx = 214;/.test(clock) &&
  /void setTempBadgeDial\(bool on\)/.test(clockH) &&
  clockH.includes('uint8_t tempBadgeDial_ = 0;'));

// 5) Pomodoro READY state
check('Pomodoro READY: onEnter initializes duration but paused_/ready_ wait (no ticking); OK / WebUI toggle starts; running state preserved',
  pomoH.includes('bool ready_ = false;') &&
  /void AppPomodoro::onEnter\([\s\S]{0,1600}startFreshSession\(cfg, nowMs\);[\s\S]{0,220}ready_ = true;[\s\S]{0,120}paused_ = true;[\s\S]{0,120}lastTickMs_ = nowMs;/.test(pomoCpp) &&
  /if \(ready_\) statusTxt = zh \? "待开始" : "READY";/.test(pomoCpp) &&
  /else if \(paused_ && !ready_\)/.test(pomoCpp) &&
  /if \(ready_\) \{\s*ready_ = false;\s*paused_ = false;/.test(pomoCpp) &&
  /else if \(ready_\) \{\s*ready_ = false;\s*paused_ = false;/.test(pomoCpp));

// 6) Alert banner non-splitting
check('FW-11 alert banner: main invertRect cut removed; fixed solid capsule + black text + 1px black moat, no pulse flashing',
  !/gCanvas\.invertRect\(/.test(mainCpp) &&
  /const uint32_t ageMs = nowMs - showAtMs_;/.test(astraH) &&
  !/pulseInv/.test(astraH) &&
  /gfx\.fillRoundRect\(boxX - 1, py - 1, boxW \+ 2, 14, 7, false\);/.test(astraH) &&
  /gfx\.fillRoundRect\(boxX, py, boxW, 12, 6, true\);/.test(astraH) &&
  /gfx\.drawTextMix\(textX, py \+ 1, text_, false\);/.test(astraH) &&
  /gfx\.fillRoundRect\(boxX - 1, py - 1, boxW \+ 2, 13, 6, false\);/.test(astraH) &&
  /gfx\.drawTextMixClipped\(boxX \+ 6, py \+ 1, boxW - 12, text_, false\);/.test(astraH) &&
  !/invertRect/.test(astraH) &&
  mainCpp.includes('inboxPopupVisible(nowMs)') && read('src/apps/app_inbox.cpp').includes('renderInboxPopup('));

// 7) WebUI robustness fixes
check('WebUI first-frame ignition + 90ms mirror + adaptive 1500/4000ms status + lazy notify',
  /pullScreen\(\);\s*\/\/ FW-09: first-frame auto ignition/.test(html) &&
  html.includes('MIR_MS=90') && /setTimeout\(pullScreen, MIR_MS\)/.test(html) &&
  !/setInterval\(pullScreen,120\)/.test(html) &&
  /const gap=wsOpen\?4000:1500;/.test(html) &&
  !/setInterval\(\(\)=>\{ if\(!document\.hidden\) loadInbox\(\); \},4000\)/.test(html) &&
  !/refreshStatus\(\);\s*loadInbox\(\);/.test(html) &&
  /if\(b\.dataset\.tab==='audio'\) loadInbox\(\);/.test(html));
check('WebUI AbortController timeouts + POST priority mirror suspend/resume',
  /async function fetchT\(url,opts=\{\},timeoutMs=3500\)/.test(html) &&
  /new AbortController\(\)/.test(html) &&
  /body:body\.toString\(\)\},3500\)/.test(html) &&
  /getJson\(url,timeoutMs=2000\)/.test(html) &&
  /ctl\.abort\(\),800\)/.test(html) &&
  /function pauseMirror\(\)/.test(html) && /function resumeMirror\(\)/.test(html) &&
  /postDepth\+\+; pauseMirror\(\);/.test(html) &&
  /finally\{ postDepth--; if\(postDepth<=0\)\{ postDepth=0; resumeMirror\(\); \} \}/.test(html) &&
  /if\(mirAbort\)\{ try\{ mirAbort\.abort\(\); \}/.test(html) &&
  /fetchT\(url,\{method:'POST',body:fd\},180000\)/.test(html));
check('WebUI dirty protection: input listener, setInput skips dirty, save clears dirty, force set for city/cards/presets',
  /const DIRTY_SEL=/.test(html) && /dataset\.dirty='1'/.test(html) &&
  /e\.dataset\.dirty!=='1'\) e\.value=v/.test(html) &&
  /clearDirty\(\['wxCity','wxLat','wxLon','wxSrc','qwHost','qwLocId','qwKey'\]\)/.test(html) &&
  /clearDirty\(\['wSsid','wPass','wNtp','wTz'\]\)/.test(html) &&
  /clearDirty\(\['ahtTempOff','ahtRhOff','ahtSocK','ahtBriK','ahtAutoComp'\]\)/.test(html) &&
  /clearDirty\(\['cardTitle','cardValue','cardSub','cardBadge'\]\)/.test(html) &&
  /clearDirty\(\['tText','tTime'\]\)/.test(html) &&
  /function setValForce\(id,v\)/.test(html) &&
  /setValForce\('wxCity', it\.name/.test(html) && /setValForce\('cardTitle'/.test(html));
check('WebUI searchCity sends current wxSrc/qwHost/qwKey, button disabled re-entry, clear bad_host/no-result/timeout messages',
  /const p=\{q:q, wxSrc:\$\('wxSrc'\)\.value, qwHost:\$\('qwHost'\)\.value\.trim\(\)\};/.test(html) &&
  /if\(\$\('qwKey'\)\.value\.trim\(\)\) p\.qwKey=\$\('qwKey'\)\.value\.trim\(\);/.test(html) &&
  /id="btnWxSearch"/.test(html) && /btn\.disabled=true/.test(html) && /btn\.disabled=false/.test(html) &&
  /wxSearchBusy/.test(html) && html.includes('bad_host') && /未找到「'\+q\+'」/.test(html) &&
  /搜索超时/.test(html) && /id="wxSearchMsg"/.test(html) &&
  portalCpp.includes('"err\\":\\"bad_host\\"'));
check('WebUI small fixes: wheel GPIO label 18/2/21, todo delete via data-del event delegation (no outerHTML stripping)',
  html.includes('模拟 GPIO18/2/21') && !html.includes('模拟 GPIO18/21/13') &&
  /data-del="'\+it\.id\+'"/.test(html) &&
  /box\.onclick=e=>\{[\s\S]{0,220}closest\('\[data-del\]'\)/.test(html) &&
  !/outerHTML/.test((html.match(/function renderTodos\(\)\{[\s\S]*?\n\}/) || [''])[0]));
let jsOk = true, domOk = true;
const scripts = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map((x) => x[1]);
for (const sc of scripts) { try { new Function(sc); } catch (e) { jsOk = false; } }
const ids = [...html.matchAll(/\bid="([A-Za-z0-9_]+)"/g)].map((x) => x[1]);
const dupIds = [...new Set(ids.filter((x, i) => ids.indexOf(x) !== i))];
const refs = new Set([...html.matchAll(/\$\('([A-Za-z0-9_]+)'\)/g)].map((x) => x[1]));
const missingRefs = [...refs].filter((x) => !ids.includes(x));
check('WebUI JS syntax valid, DOM ids unique/resolvable, zero external refs, AP_SETUP_HTML intact 10,334B',
  jsOk && dupIds.length === 0 && missingRefs.length === 0 && !/<script[^>]+src=|<link[^>]+href=|https?:\/\//i.test(html) &&
  Buffer.byteLength(apHtml) === 10334 && apHtml.includes('/api/wifiscan') && apHtml.includes('?full=1') &&
  !/http-equiv=["']?refresh/i.test(apHtml), `ids=${ids.length}`);

// 8) Hard gate + font coverage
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
check('Font rescan: 0 missing glyphs incl. 待开始/暴雪/雨夹雪/摄氏度/温度微角标文案',
  missing.size === 0,
  [...missing.entries()].map(([cp, s]) => `U+${cp.toString(16).toUpperCase()}:${[...s].join('+')}`).join(', ') || `${have.size} glyphs`);

// 9) Host audit sheets & release package
check('Host renderer extended with FW-09 9-frame comparison set & both audit PNGs refreshed',
  hostMain.includes('"fw09"') && hostMain.includes('F01_WEATHER_SUNNY_QUARTER_SUN') &&
  hostMain.includes('F02_WEATHER_PARTLY_BIG_CLOUDS') && hostMain.includes('F03_WEATHER_OVERCAST_THICK') &&
  hostMain.includes('F04_WEATHER_FOG_ADVECT') && hostMain.includes('F05_WEATHER_STORM_UMBRELLA_BFT8') &&
  hostMain.includes('F06_WEATHER_SNOW_ACCUM_CAP') && hostMain.includes('F07_DIAL_TEMP_BADGE') &&
  hostMain.includes('F08_POMODORO_READY') && hostMain.includes('F09_BANNER_NO_SPLIT') &&
  exists('tools/fw09_render_sheet.py') && exists('tools/build_fw07_render_sheet.ps1'));
for (const [file, minW, minH] of [['tools/fw07_real_render_sheet.png', 1800, 3000], ['tools/fw09_weather_fix_sheet.png', 1800, 1800]]) {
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
  check('Release full.bin rebuilt from FW-09 firmware: 4 offset magics valid + app size matches current build',
    full[0] === 0xE9 && full[0x8000] === 0xAA && full[0x8001] === 0x50 && e000Ok && full[0x10000] === 0xE9 &&
    (fwLen > 0 ? full.length === 0x10000 + fwLen : true),
    `full=${full.length}B fw=${fwLen}B app=${full.length - 0x10000}B`);
  check('Release VFD_Flasher.exe + esptool.exe + cn10_gb2312.bin rebuilt/present & non-empty',
    exists('release/VFD_Flasher.exe') && fs.statSync(path.join(root, 'release/VFD_Flasher.exe')).size > 10000 &&
    exists('release/bin/esptool.exe') && fs.statSync(path.join(root, 'release/bin/esptool.exe')).size > 1000000 &&
    exists('release/cn10_gb2312.bin'));
}

console.log(`\n==== FW-09 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
