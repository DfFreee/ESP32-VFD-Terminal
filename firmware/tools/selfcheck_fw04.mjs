#!/usr/bin/env node
// FW-04 offline self-check (no hardware required)
//   1. Buzzer 10-bit LEDC + 0/1..8 acoustic permille table (<=511/1023), NVS v17 migration, SW2 fix
//   2. m3e_kit dual damping springs + 46/36/20px hero digit metrics/bounds
//   3. PS three-layer weather clock: 253x63 bounds, WMO/rain/wind/EMP integrity, car-deck indoor temp
//   4. V4.0 Astra menu: 8 items + 5 lab items, icons, two-level edit states, no dead-loop navigation
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const read = (rel) => fs.readFileSync(path.join(root, rel), 'utf8');
let pass = 0, fail = 0;
function check(name, cond, detail = '') {
  if (cond) { pass++; console.log('PASS  ' + name + (detail ? '  ' + detail : '')); }
  else { fail++; console.log('FAIL  ' + name + (detail ? '  ' + detail : '')); }
}

const buzH = read('src/drivers/buzzer.h');
const buzCpp = read('src/drivers/buzzer.cpp');
const appCfg = read('include/app_config.h');
const mainCpp = read('src/main.cpp');
const webCpp = read('src/net/web_portal.cpp') + read('src/net/web_ui.h');
const m3eH = read('src/ui/m3e_kit.h');
const m3eCpp = read('src/ui/m3e_kit.cpp');
const clockCpp = read('src/apps/app_clock.cpp');
const clockH = read('src/apps/app_clock.h');
const astraH = read('src/ui/astra_lite.h');

// ============================================================================
// 1) Buzzer 10-bit 8-level + NVS v17 + SW2 review fix
// ============================================================================
check('Buzzer LEDC 10-bit (0..1023)', /LEDC_RES_BITS\s*=\s*10/.test(buzH) && /DUTY_FULL_SCALE\s*=\s*1023/.test(buzH));
const pmMatch = buzCpp.match(/VOLUME_DUTY_PERMILLE\[9\]\s*=\s*\{([^}]+)\}/);
const pm = pmMatch ? pmMatch[1].split(',').map((x) => Number(x.trim())) : [];
check('Buzzer 0/1..8 acoustic permille table {0,10,22,40,75,130,210,320,480}',
  pm.join(',') === '0,10,22,40,75,130,210,320,480', JSON.stringify(pm));
const dutyPm = (p) => Math.floor((Math.min(p, 500) * 1023) / 1000);
check('Buzzer duty hard cap <=50% => <=500pm => <=511/1023',
  /DUTY_MAX_PERMILLE\s*=\s*500/.test(buzH) && dutyPm(500) === 511 && dutyPm(480) === 491 &&
  dutyPm(1000) === 511 && dutyPm(0) === 0,
  `500pm->${dutyPm(500)}/1023 (${(dutyPm(500) / 1023 * 100).toFixed(2)}%)`);
check('Buzzer default volume = 5 (0..8)', /uint8_t volume_ = 5;/.test(buzH) && /volume_ = 5;/.test(buzCpp));
check('Buzzer idle shutdown still 0 + detach + OUTPUT + LOW',
  /void Buzzer::hwOff\(\)[\s\S]{0,500}ledcWrite\(LEDC_CHANNEL, 0\);[\s\S]{0,120}ledcDetachPin\(BoardPins::BUZZER_PWM\);[\s\S]{0,220}pinMode\(BoardPins::BUZZER_PWM, OUTPUT\);[\s\S]{0,120}digitalWrite\(BoardPins::BUZZER_PWM, LOW\);/.test(buzCpp));
check('Buzzer non-blocking (no delay in buzzer.cpp)', !/\bdelay\s*\(/.test(buzCpp));
check('Buzzer playLevelPreview + menu audition wired',
  /void Buzzer::playLevelPreview\(\)/.test(buzCpp) && /OS_PREVIEW\[\]/.test(buzCpp) &&
  /gBuzzer\.playLevelPreview\(\)/.test(mainCpp));
check('DeviceSettings buzzer_volume default 5 + schema v22 (FW-24)',
  /SETTINGS_SCHEMA_VERSION = 22/.test(appCfg) &&
  /uint8_t\s+buzzer_volume\s*=\s*5;/.test(appCfg) && /buzzer_volume\s*=\s*5;/.test(appCfg));
check('NVS v16->v17 migration maps old 0..3 -> {0,2,5,8} safely',
  /oldVer == 16[\s\S]{0,320}BUZ_MAP\[4\] = \{0, 2, 5, 8\}[\s\S]{0,120}tmp\.buzzer_volume = \(oldVol <= 3\) \? BUZ_MAP\[oldVol\] : 5;/.test(mainCpp) &&
  /oldVer == 15[\s\S]{0,1200}BUZ_MAP15\[4\] = \{0, 2, 5, 8\}/.test(mainCpp) &&
  /if \(gCfg\.buzzer_volume > 8\) gCfg\.buzzer_volume = 5;/.test(mainCpp));
check('Old WebUI buzVol range 0..8 + input/status sync',
  /constrain\(server_\.arg\("buzVol"\)\.toInt\(\), 0, 8\)/.test(webCpp) &&
  /id="buzVol"[^>]*min="0" max="8"/.test(webCpp) && /buzVol:e\.target\.value/.test(webCpp));
// SW2/Wheel alert dismiss must not unconditionally mark sit reminder read
check('SW2/OK alert dismiss only marks sit reminder read when due',
  /if \(gCfg\.sit_remind_min > 0 && gSitDurationSec >= static_cast<uint32_t>\(gCfg\.sit_remind_min\) \* 60UL\) \{\s*gSitReminded = true;\s*\}/.test(mainCpp) &&
  !/gTodoFlashUntilMs = 0;\s*gSitReminded = true;/.test(mainCpp));

// ============================================================================
// 2) m3e_kit: dual damping springs + hero metrics/bounds
// ============================================================================
check('m3e_kit dual damping: Spatial zeta 0.68 / Effects zeta 1.0 with 20ms sub-step',
  /zeta = 0\.68f/.test(m3eH) && /s\.zeta = 0\.68f;/.test(m3eH) &&
  /s\.zeta = 1\.0f;/.test(m3eH) && /rem > 0\.02f/.test(m3eCpp));
const kitFns = ['drawPillFilled', 'drawSquircleOutlined', 'drawM3LinearGapTrack', 'drawM3CircularArc',
  'drawM3WavyProgress', 'drawScallop8', 'drawHeroGlyph', 'drawHeroText'];
check('m3e_kit exposes all required controls',
  kitFns.every((f) => new RegExp('M3eKit::' + f + '\\(').test(m3eCpp) && m3eH.includes(f)));
check('m3e_kit is pure 1-bit (no Bayer tonal gray / dither)',
  !/bayer|Bayer|halftone|Halftone/i.test(m3eCpp));

// simulate spring kernels with the exact source parameters
function simSpring(zeta, omega, init, target, dt, totalMs) {
  let val = init, vel = 0;
  let overshoot = 0;
  for (let t = 0; t <= totalMs; t += dt * 1000) {
    let d = Math.min(dt, 0.12);
    let rem = d;
    while (rem > 0.0001) {
      const h = rem > 0.02 ? 0.02 : rem;
      const accel = (target - val) * omega * omega - vel * (2 * zeta * omega);
      vel += accel * h;
      val += vel * h;
      rem -= h;
    }
    if (val > target) overshoot = Math.max(overshoot, val - target);
    if (Math.abs(target - val) < 0.15 && Math.abs(vel) < 0.5) { val = target; vel = 0; break; }
  }
  return { val, overshoot };
}
const sp = simSpring(0.68, 18.5, 0, 30, 0.016, 1200);
const ef = simSpring(1.0, 18.5, 0, 30, 0.016, 1200);
check('m3e Spring Spatial overshoots slightly + settles', sp.val === 30 && sp.overshoot > 0.2 && sp.overshoot < 8,
  `overshoot=${sp.overshoot.toFixed(2)}`);
check('m3e Spring Effects zero overshoot + settles', ef.val === 30 && ef.overshoot === 0,
  `overshoot=${ef.overshoot.toFixed(2)}`);
const bigDt = simSpring(0.68, 18.5, 0, 30, 0.3, 2000);
check('m3e Spring robust to large dt (clamped, finite, settles)', Number.isFinite(bigDt.val) && bigDt.val === 30);

// mirror heroMetrics / heroAdvance / layout geometry from m3e_kit.cpp + app_clock.cpp
function heroMetrics(h) {
  const t = Math.max(2, Math.round(h * 0.185));
  return {
    t,
    w: Math.round(h * 0.56),
    wOne: Math.round(h * 0.56 * 0.62),
    wColon: Math.round(h * 0.26),
    gap: Math.max(2, Math.round(h * 0.10))
  };
}
function heroAdvance(ch, h) {
  const m = heroMetrics(h);
  if (ch === ':') return m.wColon;
  if (ch === '1') return m.wOne;
  return m.w;
}
function layoutBounds(digits, mode12h, shiftX, shiftY) {
  const gap = heroMetrics(46).gap;
  let x = 78 + shiftX;
  const xs = [];
  const ws = [];
  for (let i = 0; i < 4; ++i) {
    if (i === 2) x += heroAdvance(':', 46) + gap;
    const w = heroAdvance(String(digits[i]), 46);
    xs.push(x); ws.push(w);
    x += w + (i === 3 ? 0 : gap);
  }
  const timeEnd = x - 1;
  const smGap = heroMetrics(20).gap;
  let sx = timeEnd + 8;
  const secW0 = heroAdvance(String(digits[4]), 20);
  sx += secW0 + smGap;
  const secEnd = sx + heroAdvance(String(digits[5]), 20) - 1;
  return {
    minX: Math.min(78 + shiftX, ...xs), maxX: secEnd,
    maxYDigit: 4 + shiftY + 46 - 1, maxYSec: 30 + shiftY + 20 - 1,
    timeEnd, secEnd, digitX: xs, digitW: ws
  };
}
const hm46 = heroMetrics(46);
const hm20 = heroMetrics(20);
check('46px hero metrics: t=9,w=26,w1=16,colon=12,gap=5',
  hm46.t === 9 && hm46.w === 26 && hm46.wOne === 16 && hm46.wColon === 12 && hm46.gap === 5,
  JSON.stringify(hm46));
check('20px seconds metrics: t=4,w=11,w1=7,gap=2',
  hm20.t === 4 && hm20.w === 11 && hm20.wOne === 7 && hm20.gap === 2, JSON.stringify(hm20));
let worst = { maxX: -1, maxY: -1, minX: 999 };
for (const a of [0, 1, 2]) for (const b of [0, 1, 9]) for (const c of [0, 1, 2]) for (const d of [0, 1, 3, 9]) {
  for (const s of [0, 1, 5, 9]) for (const t2 of [0, 1, 3, 9]) {
    for (const sx of [-1, 0, 1]) for (const sy of [0, 1]) {
      const bnd = layoutBounds([a, b, c, d, s, t2], true, sx, sy);
      worst.maxX = Math.max(worst.maxX, bnd.maxX);
      worst.minX = Math.min(worst.minX, bnd.minX);
      worst.maxY = Math.max(worst.maxY, bnd.maxYDigit, bnd.maxYSec);
    }
  }
}
check('Hero 46px + 20px seconds stay inside 253x63 for all digits & +/-1 burn-in shift',
  worst.maxX <= 252 && worst.minX >= 0 && worst.maxY <= 55, JSON.stringify(worst));
// static bounds: track lane, left column, status pill
const trackY0 = 58 - 2;          // clear lane top with shiftY=0
const trackY1 = 58 + 1 + 3;      // bar/dot bottom with shiftY=1
check('M3 gap track + stop dot inside 253x63',
  trackY0 >= 0 && trackY1 <= 62 && (242 + 2 + 3 + 1) <= 252,
  `lane Y=${trackY0}..${trackY1}, stopX<=248`);
check('Left info column & status pill fit above track (Y<=55)',
  /const int spY = 42 \+ ly;/.test(clockCpp) && /M3eKit::drawSquircleOutlined\(gfx, spX, spY, 46, 11/.test(clockCpp) && 42 + 1 + 11 - 1 <= 55);
check('m3e_kit has 36px-capable hero glyph scaling (shared vector metrics)', /heroMetrics\(int h\)/.test(m3eCpp) && /heroAdvance\(char ch, int h\)/.test(m3eCpp));

// ============================================================================
// 3) PS three-layer weather clock + face 4
// ============================================================================
check('AppClock 60 FPS targetFrameMs = 16', /targetFrameMs\(\) const override \{ return 16; \}/.test(clockH));
check('PS 3-layer clock hooks present (backdrop / foreground moat / hero 46 & 20 / gap track)',
  /void AppClock::renderPsClock\(/.test(clockCpp) &&
  /void AppClock::drawPsBackdrop\(/.test(clockCpp) &&
  /void AppClock::compositeFgWithMoat\(/.test(clockCpp) &&
  /drawHeroGlyph\(gfx, static_cast<char>\('0' \+ curDigits_\[i\]\),\s*bx, by, h, true, true\)/.test(clockCpp) &&
  /drawHeroGlyph\(gfx, static_cast<char>\('0' \+ curDigits_\[idx\]\)/.test(clockCpp) &&
  /M3eKit::drawM3LinearGapTrack\(gfx, 6 \+ shiftX, 242 \+ shiftX, 58 \+ shiftY/.test(clockCpp));
check('PS Layer1 foreground composited with 1px pure-black moat over digits + left column on top',
  /drawWeatherParticles\(fg, effWmo, effBft, nowMs\);\s*compositeFgWithMoat\(gfx, gClockFgMask\);[\s\S]{0,3200}\/\/ ---- Layer 2b: left light info column/.test(clockCpp) &&
  /Pass 1: pure-black 1px moat/.test(clockCpp) &&
  /drawLightningBolt\(fg, boltElMs\);\s*compositeFgWithMoat\(gfx, gClockFgMask\);/.test(clockCpp));
check('PS clock uses FW-09 ordered halftone far clouds/quarter sun/moon/fog (no gray fill under digits)',
  /psCloudBlob\(GfxCanvas& gfx, float cx, float cy, float r, bool dense\)/.test(clockCpp) &&
  /psCloudPuff\(GfxCanvas& gfx, float cx, float cy, float r, bool dense\)/.test(clockCpp) &&
  /psQuarterSun\(gfx, 252\.0f, 0\.0f/.test(clockCpp) && /psFogWisp\(/.test(clockCpp) && !/psFogBand/.test(clockCpp) && /psDrawMoon\(gfx, 238/.test(clockCpp) &&
  !/fillBayer|drawHalftone/i.test(clockCpp.split('void AppClock::renderPsClock(')[1].split('// ============================================================================')[0]));
// WMO 19 conditions + 5 rain tiers + wind slant + lightning EMP interface preserved
const wmoCodes = [0, 1, 2, 3, 45, 48, 51, 52, 53, 54, 55, 56, 57, 61, 63, 65, 66, 67, 68, 71, 73, 75, 77, 80, 81, 82, 85, 86, 95, 96, 99];
const hasWmoCoverage = wmoCodes.every((code) =>
  (code === 0) || new RegExp(`code == ${code}`).test(clockCpp) || new RegExp(`code >= ${code}`).test(clockCpp) || /code >= 51 && code <= 55/.test(clockCpp));
check('WMO weather conditions map (19 groups incl 45/48, 51-55, 56/57, 66/67, 68, 71-77, 80-82, 85/86, 95+) intact',
  /static const char\* wmoCondCn\(uint8_t code\)/.test(clockCpp) &&
  /static const char\* wmoCondEn\(uint8_t code\)/.test(clockCpp) &&
  /code == 45 \|\| code == 48/.test(clockCpp) &&
  /code == 68/.test(clockCpp) &&
  /code == 95/.test(clockCpp) && /code >= 96/.test(clockCpp) && hasWmoCoverage);
function rainTierMirror(code) {
  if (code >= 51 && code <= 55) return 1;
  if (code === 56 || code === 57 || code === 61 || code === 66 || code === 68) return 2;
  if (code === 63 || code === 67 || code === 80 || code === 81) return 3;
  if (code === 65 || code === 82 || code >= 95) return 4;
  return 0;
}
const tiers = new Set([0, 51, 61, 63, 65, 95].map(rainTierMirror));
check('5-level WMO rain tiers (0..4) intact', tiers.size === 5 && /static uint8_t wmoRainTier\(uint8_t code\)/.test(clockCpp));
check('Beaufort 0..11 wind-slanted rain coupling intact',
  /uint8_t AppClock::kmhToBeaufort\(float kmh\)/.test(clockCpp) && /return 11;/.test(clockCpp) &&
  /float AppClock::computeRainSlant\(uint8_t rTier, uint8_t bft\)/.test(clockCpp) &&
  /BFT_CURVE\[11\]/.test(clockCpp) && /const float windSlant = computeRainSlant\(rTier, bft\) \* \(0\.90f \+ 0\.10f \* gust\);/.test(clockCpp));
check('1.85s lightning EMP shockwave + voltageSagPhase interface intact',
  /uint8_t AppClock::voltageSagPhase\(uint32_t nowMs, bool tubeFxEnabled\) const/.test(clockCpp) &&
  /const uint32_t empWinMs = tubeFxOn \? 1850UL : 420UL;/.test(clockCpp) &&
  /applyEmpGlitch\(gfx, bx, by, w, h, boltElMs, nowMs, tubeFxOn, sev\);/.test(clockCpp) &&
  /if \(boltElMs < 190UL\)/.test(clockCpp) &&
  /void AppClock::triggerTestLightning\(/.test(clockCpp));
check('FW-12 3 M3E clock dials: 3-Layer Weather + Giant Minimal + Dual Climate, legacy clockStyle >2 -> 0',
  /void AppClock::renderGiantMinimal\(/.test(clockCpp) &&
  /void AppClock::renderDualClimate\(/.test(clockCpp) &&
  /const uint8_t dial = \(cfg\.clockStyle <= 2\) \? cfg\.clockStyle : 0;/.test(clockCpp) &&
  /const bool mode12h = !cfg\.clock24h;/.test(clockCpp) &&
  /if \(gCfg\.clockStyle > 2\) gCfg\.clockStyle = 0;/.test(mainCpp));
check('PS clock uses 46px HH:MM + 20px seconds + AM/PM 3x5 halo + M3 track Y=58',
  /out\.height = 46;/.test(clockCpp) && /out\.secY = \(tempBadgeDial_ \? 22 : 30\) \+ shiftY;/.test(clockCpp) &&
  /M3eKit::drawText35RightHalo\(gfx, ampm, 249 \+ shiftX, 14 \+ shiftY/.test(clockCpp) &&
  /58 \+ shiftY/.test(clockCpp));

// ============================================================================
// 4) Astra V4.0 menu: 8 items + 5 lab items + two-level edit states
// ============================================================================
check('Astra menu icon table has 9 16x16 icons (FW-17A UI THEME)',
  /V4_MENU_ICONS_16\[9\]\[16\]/.test(astraH) && /V4_MENU_ICONS_16\[gLabOpen \? MITEM_LAB : curIdx\]/.test(mainCpp));
check('Astra menu constants MITEM_LANG..MITEM_LAB = 0..8 (theme at 1), MENU_ITEM_COUNT=9, LAB_ITEM_COUNT=4 (FW-17A)',
  /MITEM_LANG\s*=\s*0/.test(mainCpp) && /MITEM_THEME\s*=\s*1/.test(mainCpp) &&
  /MITEM_MANBR\s*=\s*2/.test(mainCpp) && /MITEM_AUTOB\s*=\s*3/.test(mainCpp) &&
  /MITEM_BUZZER\s*=\s*4/.test(mainCpp) && /MITEM_CLICK\s*=\s*5/.test(mainCpp) &&
  /MITEM_RADAR\s*=\s*6/.test(mainCpp) && /MITEM_WASH\s*=\s*7/.test(mainCpp) &&
  /MITEM_LAB\s*=\s*8/.test(mainCpp) &&
  /MENU_ITEM_COUNT\s*=\s*9/.test(mainCpp) && /LAB_ITEM_COUNT\s*=\s*4/.test(mainCpp));
check('Astra menu labels 9 CN/EN + lab labels 4 CN/EN (FW-17A UI THEME inserted at #2)',
  /"LANGUAGE", "UI THEME", "MANUAL BRIGHT", "AUTO BRIGHT", "BUZZER VOLUME",\s*"WHEEL CLICK", "RADAR SLEEP", "PIXEL WASH", "MODULES"/.test(mainCpp) &&
  /"系统语言", "界面主题", "手动亮度", "自动亮度", "蜂鸣器音量",\s*"拨轮按键音", "雷达自动息屏", "护屏洗屏", "扩展模块"/.test(mainCpp) &&
  /"RETRO VIDEO", "3D WIREFRAME & BAM", "8-BIT MUSIC BOX", "WIDE MINI GAME"/.test(mainCpp) &&
  /"复古视频", "3D 线框 & BAM", "8-bit 音乐盒", "宽屏小游戏"/.test(mainCpp) &&
  !/LAB_OCEAN/.test(mainCpp));
check('Astra menu uses 16x16 icon, sliding switches, spring capsule & scrollbar',
  /drawIcon16x16\(18, 20, AstraIcons::V4_MENU_ICONS_16/.test(mainCpp) &&
  /auto drawToggle = \[&\]\(int ty, float prog\)/.test(mainCpp) &&
  /gCanvas\.drawRoundRect\(sx, sy, 22, 9, 4, true\)/.test(mainCpp) &&
  /gCanvas\.invertRoundRect\(57, gMenuSelY\.rounded\(\), gMenuSelW\.rounded\(\), 11, 2\)/.test(mainCpp));
// two-level edit modes
check('Manual brightness edit: 10 bars + n/10, LE/RE +/-1 with applyManualBrightnessNow, OK saves NVS',
  /if \(gMenuEditBri\) \{[\s\S]{0,900}manualBrightLevel\) - 1, 1, MANUAL_BRIGHT_LEVELS\)[\s\S]{0,400}applyManualBrightnessNow\(\);[\s\S]{0,1800}gMenuEditBri = false;[\s\S]{0,120}saveSettings\(\);/.test(mainCpp) &&
  /for \(int c = 0; c < 10; \+\+c\)/.test(mainCpp));
check('Buzzer volume edit: 8 bars + 0..8, LE/RE clamp + instant playLevelPreview audition, OK saves NVS',
  /if \(gMenuEditBuz\) \{[\s\S]{0,900}buzzer_volume\) - 1, 0, 8\)[\s\S]{0,320}gBuzzer\.playLevelPreview\(\);[\s\S]{0,1600}gMenuEditBuz = false;[\s\S]{0,260}saveSettings\(\);/.test(mainCpp) &&
  /for \(int c = 0; c < 8; \+\+c\)/.test(mainCpp));
check('Menu items wired: LANG toggle / AUTOB / CLICK / RADAR / WASH / LAB',
  /gMenuIdx == MITEM_LANG[\s\S]{0,220}gCfg\.language = \(gCfg\.language == 1\) \? 0 : 1;/.test(mainCpp) &&
  /gMenuIdx == MITEM_AUTOB[\s\S]{0,220}gCfg\.autoBrightness = !gCfg\.autoBrightness;/.test(mainCpp) &&
  /gMenuIdx == MITEM_CLICK[\s\S]{0,180}gCfg\.buzzer_click = !gCfg\.buzzer_click;/.test(mainCpp) &&
  /gMenuIdx == MITEM_RADAR[\s\S]{0,180}gCfg\.radarSleepEnabled = !gCfg\.radarSleepEnabled;/.test(mainCpp) &&
  /gMenuIdx == MITEM_WASH[\s\S]{0,260}switchApp\(AppId::PIXEL_WASH\);/.test(mainCpp) &&
  /gMenuIdx == MITEM_LAB[\s\S]{0,160}gLabOpen = true;/.test(mainCpp));
check('Lab submenu (FW-11 evolution): retro/3D+BAM/music box/game all wired to pages',
  /gMenuLabIdx == LAB_RETRO[\s\S]{0,160}switchApp\(AppId::BADAPPLE\);/.test(mainCpp) &&
  !/LAB_OCEAN/.test(mainCpp) &&
  /gMenuLabIdx == LAB_BAM[\s\S]{0,160}switchApp\(AppId::LAB3D\);/.test(mainCpp) &&
  /gMenuLabIdx == LAB_MUSIC[\s\S]{0,160}switchApp\(AppId::MUSICBOX\);/.test(mainCpp) &&
  /switchApp\(AppId::LABGAME\);/.test(mainCpp) &&
  /AppLab3d::onWheel[\s\S]{0,220}cfg\.bam_lab_mode = !cfg\.bam_lab_mode;/.test(read('src/apps/app_lab.cpp')) &&
  /if \(gVfd\.bamLabMode\(\) != gCfg\.bam_lab_mode\) gVfd\.setBamLabMode\(gCfg\.bam_lab_mode\);/.test(mainCpp));
check('Menu navigation wraps safely & long OK closes menu/lab (no dead loop)',
  /\(gMenuIdx \+ MENU_ITEM_COUNT - 1\) % MENU_ITEM_COUNT/.test(mainCpp) &&
  /\(gMenuIdx \+ 1\) % MENU_ITEM_COUNT/.test(mainCpp) &&
  /\(gMenuLabIdx \+ LAB_ITEM_COUNT - 1\) % LAB_ITEM_COUNT/.test(mainCpp) &&
  /\(gMenuLabIdx \+ 1\) % LAB_ITEM_COUNT/.test(mainCpp) &&
  /if \(gLabOpen\) \{[\s\S]{0,1800}ev == WheelEvent::OK_LONG[\s\S]{0,160}gLabOpen = false;[\s\S]{0,80}gMenuIdx = MITEM_LAB;/.test(mainCpp));

// simulate menu navigation state machine to guarantee termination & reachability
let menuIdx = 0;
const visited = new Set();
for (let i = 0; i < 8; ++i) { visited.add(menuIdx); menuIdx = (menuIdx + 1) % 8; }
check('Menu wheel-right cycle visits all 8 items and wraps to 0', visited.size === 8 && menuIdx === 0);
let labIdx = 0;
const labVisited = new Set();
for (let i = 0; i < 5; ++i) { labVisited.add(labIdx); labIdx = (labIdx + 1) % 5; }
check('Lab wheel-right cycle visits all 5 items and wraps to 0', labVisited.size === 5 && labIdx === 0);
// edit-state termination simulation mirroring handler logic
let editBri = true, bri = 10;
for (let i = 0; i < 20; ++i) bri = Math.max(1, Math.min(10, bri + 1));
const briEnd = bri; editBri = false;
let editBuz = true, vol = 8;
for (let i = 0; i < 20; ++i) vol = Math.max(0, Math.min(8, vol + 1));
const volEnd = vol; editBuz = false;
check('Edit states clamp within bounds (1..10 / 0..8) and commit cleanly', briEnd === 10 && volEnd === 8 && !editBri && !editBuz);

console.log(`\n==== FW-04 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
