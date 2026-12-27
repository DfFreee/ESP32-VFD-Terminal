#!/usr/bin/env node
// ============================================================================
// FW-19 offline self-check:
//   5-page main ring (INBOX -> SW2 special page) + dual-theme audio 3/4 views
//   + 350ms shared vinyl stage + Rhine ACOUSTIC DECK + Rhine PcMon 3 views
//   + equal 15px inbox rows + spring selection + ellipsis/wrap + media/weather A+
//   + 16px damped spectrum + safety timeouts + host sheet/release/README gates.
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
const audioH = read('src/apps/app_audio.h');
const audioCpp = read('src/apps/app_audio.cpp');
const inboxH = read('src/apps/app_inbox.h');
const inboxCpp = read('src/apps/app_inbox.cpp');
const pcmonCpp = read('src/apps/app_pcmon.cpp');
const briefCpp = read('src/apps/app_briefing.cpp');
const briefH = read('src/apps/app_briefing.h');
const gfH = read('src/drivers/gfx_canvas.h');
const gfCpp = read('src/drivers/gfx_canvas.cpp');
const offloadH = read('src/net/offload_link.h');
const webUi = read('src/net/web_ui.h');
const webPortal = read('src/net/web_portal.cpp');
const hostMain = read('tools/host_render/host_main.cpp');
const hostLog = read('tools/fw19_host_log.txt');
const sheetPy = read('tools/fw19_render_sheet.py');
const buildPs = read('tools/build_fw07_render_sheet.ps1');
const readme = exists('README_FW-19.md') ? read('README_FW-19.md') : '';

// ---------------------------------------------------------------------------
// 1) 5-page main ring + NVS v21 lossless pageOrder migration + WebUI 5 slots
// ---------------------------------------------------------------------------
check('main ring is 5 pages: MAIN_APP_COUNT=5, V4_MAIN_RING=CLOCK/AUDIO/PCMON/POMODORO/DASHBOARD, INBOX excluded from isMainRingApp',
  /static constexpr uint8_t MAIN_APP_COUNT = 5;/.test(cfgH) &&
  /static constexpr uint8_t V4_MAIN_RING\[MAIN_APP_COUNT\] = \{[\s\S]*?AppId::CLOCK[\s\S]*?AppId::AUDIO[\s\S]*?AppId::PCMON[\s\S]*?AppId::POMODORO[\s\S]*?AppId::DASHBOARD[\s\S]*?\};/.test(cfgH) &&
  !/V4_MAIN_RING\[MAIN_APP_COUNT\][\s\S]{0,400}AppId::INBOX/.test(cfgH) &&
  /isMainRingApp/.test(cfgH) && /SETTINGS_SCHEMA_VERSION = 22;/.test(cfgH));
check('isValidPageOrder checks 5-slot bitmask {0,2,3,5,6} and migratePageOrderToV4 drops INBOX preserving order / pads missing pages',
  /\(1u << 0\) \| \(1u << 2\) \| \(1u << 3\) \| \(1u << 5\) \| \(1u << 6\)/.test(cfgH) &&
  !/\(1u << 0\)[\s\S]{0,120}\(1u << 9\)/.test(cfgH) &&
  /static void migratePageOrderToV4[\s\S]*?CAND\[4\][\s\S]*?AppId::DASHBOARD/.test(cfgH) &&
  /list\[n\+\+\] = static_cast<uint8_t>\(AppId::CLOCK\);/.test(cfgH) &&
  !/ri == 3\) res\[ri\+\+\] = static_cast<uint8_t>\(AppId::INBOX\)/.test(cfgH));
check('NVS load migrates legacy 6-slot pageOrder (drops INBOX, keeps relative order, persists inside v21) before default reset; defaults 5 pages',
  /if \(!DeviceSettings::isValidPageOrder\(gCfg\.pageOrder\)\)[\s\S]{0,700}migratePageOrderToV4\(gCfg\.pageOrder, migratedOrd\)[\s\S]{0,500}didMigrate = true;/.test(mainCpp) &&
  /static const uint8_t DEF_ORD\[8\] = \{[\s\S]*?AppId::CLOCK[\s\S]*?AppId::AUDIO[\s\S]*?AppId::PCMON[\s\S]*?AppId::POMODORO[\s\S]*?AppId::DASHBOARD[\s\S]*?0, 0, 0/.test(cfgH));
check('WebUI pageOrder panel is 5 slots default [0,2,3,5,6], label notes INBOX via double SW2, reset/default updated (skin unchanged)',
  /5 槽主页排序（CLOCK 固定 0 号位；通知中心：双击 SW2 打开）/.test(webUi) &&
  /S\.pageOrder\.length===5\)\?S\.pageOrder\.slice\(\):\[0,2,3,5,6\]/.test(webUi) &&
  /dn\.disabled=idx>=4/.test(webUi) && /toast\('5 槽排序已保存'\)/.test(webUi) &&
  /S\.pageOrder=\[0,2,3,5,6\]/.test(webUi) &&
  /通知中心\(双击SW2\)/.test(webUi));
check('web_portal pageOrder accepts 5 slots and migrates legacy 6/8-value posts by dropping INBOX',
  /if \(cnt == MAIN_APP_COUNT && DeviceSettings::isValidPageOrder\(parsed\)\)/.test(webPortal) &&
  /else if \(cnt == 6 \|\| cnt == 8\)/.test(webPortal) &&
  /DeviceSettings::migratePageOrderToV4\(parsed, migrated\)/.test(webPortal));

// ---------------------------------------------------------------------------
// 2) Notification center SW2 special page state machine + 200ms slide
// ---------------------------------------------------------------------------
check('main SW2 special page: gNotifReturnApp + gNotifCenterOpen kept true in switchApp; double opens (dismissing popup first), single returns origin, 200ms slide state',
  /static AppId\s+gNotifReturnApp = AppId::CLOCK;/.test(mainCpp) &&
  /if \(gActiveAppId != AppId::INBOX\) gNotifReturnApp = gActiveAppId;/.test(mainCpp) &&
  /if \(inboxPopupVisible\(nowMs\)\) \{[\s\S]{0,350}dismissPopup\(true\)/.test(mainCpp) &&
  /if \(nextId == AppId::INBOX\) gNotifCenterOpen = true;[\s\S]{0,100}else closeNotificationCenterHook\(\);/.test(mainCpp) &&
  /Priority 4\.5: single SW2 inside the special notification page returns to origin page/.test(mainCpp) &&
  /closeNotificationCenterToReturn\(nowMs\);/.test(mainCpp) &&
  /el >= 200UL/.test(mainCpp) && /gNotifSlideStartMs = nowMs;/.test(mainCpp) &&
  /applyNotifSlideOverlay\(nowMs\);/.test(mainCpp) && /gNotifSlideStartMs != 0;/.test(mainCpp));
check('INBOX onWheel clamps & consumes LEFT/RIGHT at edges (never returns false to jump main ring), keeps OK read / double mark-all',
  !/return false;\s*\/\/ empty inbox/.test(inboxCpp) &&
  /return \(ev == WheelEvent::LEFT \|\| ev == WheelEvent::LEFT_LONG \|\|[\s\S]{0,120}ev == WheelEvent::RIGHT \|\| ev == WheelEvent::RIGHT_LONG\);/.test(inboxCpp) &&
  /if \(selected_ > 0\) selected_--;[\s\S]{0,80}return true;/.test(inboxCpp) &&
  /if \(selected_ \+ 1 < n\) selected_\+\+;/.test(inboxCpp));

// ---------------------------------------------------------------------------
// 3) Dual-theme audio: M3E 3 views + Rhine 4 views + shared stage + ACOUSTIC DECK
// ---------------------------------------------------------------------------
check('Audio onWheel theme-aware cycle: M3E 3 views / Rhine 4 views + viewSwitchMs_ 180ms dot-matrix transition; render routing clamps 3 vs 4',
  /const uint8_t count = \(cfg\.uiTheme == 1\) \? 4 : 3;/.test(audioCpp) &&
  /viewSwitchMs_ = millis\(\);/.test(audioCpp) &&
  /if \(view_ >= 4\) view_ = 0;/.test(audioCpp) && /if \(view_ >= 3\) view_ = 0;/.test(audioCpp) &&
  /if \(el >= 180UL\)[\s\S]{0,700}BAYER_T\[y & 3\]\[x & 3\] >= thresh/.test(audioCpp));
check('M3E view0: no drawM3WavyProgress/wavyFlat_, native 1:1 0x05 rendering in y=16..43, 16px damped spectrum y=45..60, 2px black bottom margin',
  !/drawM3WavyProgress/.test(audioCpp) && !/wavyFlat_/.test(audioH) &&
  /constexpr int bandTop = 16;/.test(audioCpp) && /constexpr int bandH = 28;/.test(audioCpp) &&
  /const int sy0 = \(srcH > bandH\) \? \(\(srcH - bandH\) \/ 2\) : 0;/.test(audioCpp) &&
  /constexpr int specBaseY = 60;[\s\S]{0,80}constexpr int maxH = 16;/.test(audioCpp) &&
  /specSmooth_\[i\] \+= \(v - specSmooth_\[i\]\) \* coef;/.test(audioCpp) &&
  /specBaseY - bh \+ 1/.test(audioCpp));
check('M3E view1 uses shared drawVinylLyricStage(gfx,58,16,190,47) with 350ms easeOutCubic slide; view2 restores classic renderRetroCarDeck',
  /if \(drawVinylLyricStage\(gfx, 58, 16, 190, 47, nowMs\)\) return;/.test(audioCpp) &&
  /renderRetroCarDeck\(gfx, snap, cfg, live, nowMs\);/.test(audioCpp) &&
  /if \(el >= 350UL\)/.test(audioCpp) && /u \* u \* u \* 13\.0f/.test(audioCpp) &&
  /static const uint8_t BAYER4\[4\]\[4\]/.test(audioCpp) &&
  /thresh = faded \? 8u : 16u;/.test(audioCpp) && /EDGE_T\[distEdge\]/.test(audioCpp));
check('Shared vinyl stage adapts prev/cur/next heights, clips inside viewport rect, keeps active solid and 50% Bayer neighbors (incl prev/cur/next=0/32/0)',
  /int baseY = vy;[\s\S]{0,120}if \(totalH <= vh\) baseY = vy \+ \(vh - totalH\) \/ 2;/.test(audioCpp) &&
  /if \(dy < vy \|\| dy >= vy \+ vh\) continue;/.test(audioCpp) &&
  /if \(dx < vx \|\| dx >= vx \+ vw\) continue;/.test(audioCpp) &&
  /blitSlot\(0, static_cast<int>\(vinylPrevH_\), baseY \+ slideOff, true\);/.test(audioCpp) &&
  /blitSlot\(static_cast<int>\(vinylPrevH_\), static_cast<int>\(vinylCurH_\),[\s\S]{0,120}false\);/.test(audioCpp));
check('Rhine RL-08 view0 removes tick progress ruler/y50 line, native lyric y14..44, bottom acoustic curve y46..61 baseY54/amp7 with STBY baseline',
  !/drawRhineTickRuler/.test(audioCpp.slice(audioCpp.indexOf('void AppAudio::renderLoneTrail'), audioCpp.indexOf('void AppAudio::render('))) &&
  /drawLyricStrip\(16, 44\);/.test(audioCpp) && /drawAcousticCurve\(gfx, 4, 248, 54, 7\);/.test(audioCpp) &&
  /void AppAudio::drawAcousticCurve\(GfxCanvas& gfx, int x0, int x1, int baseY, int maxAmp\)/.test(audioCpp) &&
  /gfx\.drawText35\(x1 - 17, baseY \+ 2, "STBY", true, 4\);/.test(audioCpp) &&
  /gfx\.setPixel\(x, baseY, true\);/.test(audioCpp));
check('Rhine view1 RL-09 pulsar ridges preserved; view2 shared vinyl stage x42,y15,w207,h46; view3 RHINE ACOUSTIC DECK new (header/freq/nodes/axis x103/20-band sliced EQ/labels)',
  /if \(v == 2\)/.test(audioCpp) &&
  /if \(!drawVinylLyricStage\(gfx, 42, 16, 207, 44, nowMs\)\) drawLyricStrip\(16, 60, 42, 249\);/.test(audioCpp) &&
  /ACOUSTIC DECK/.test(audioCpp) && /gfx\.drawVLine\(103, 13, 49, true\);/.test(audioCpp) &&
  /fillRect\(102, constrain\(sliderY, 13, 54\), 3, 7, true\)/.test(audioCpp) &&
  /drawText35\(111, 56, "63", true, 4\);[\s\S]{0,250}drawText35\(232, 56, "16K", true, 4\);/.test(audioCpp) &&
  /gfx\.fillRect\(bx, y - 1, 5, 2, true\);/.test(audioCpp));
check('Audio timing/safety: streamFresh 320ms (was 150), AGENT_TIMEOUT_MS=12000 (was 6500), viewSwitch dot reveal, car-deck EQ uses specSmooth_',
  /\(\(nowMs - lastSpecMs_\) < 320\)/.test(audioCpp) &&
  /AGENT_TIMEOUT_MS = 12000;/.test(offloadH) &&
  /acc \+= specSmooth_\[b\];/.test(audioCpp) && /specSmooth_\[i\] \+= \(v - specSmooth_\[i\]\) \* coef;/.test(audioCpp));
check('Audio wake zones updated for M3E v0 lyric/spec, M3E v1 stage, Rhine v0 curve, Rhine v2 stage, Rhine v3 acoustic deck',
  /add\(6, 16, 241, 28, 14, 46, 0, 1\);/.test(audioCpp) &&
  /add\(6, 45, 60, 17, 28, 66, 0, 2\);/.test(audioCpp) &&
  /if \(v == 2\) \{[\s\S]{0,400}add\(42, 15, 207, 47, 34, 82, 0, 2\);/.test(audioCpp) &&
  /v == 3 ACOUSTIC DECK[\s\S]{0,400}add\(110, 14, 140, 47, 32, 78, 0, 2\);/.test(audioCpp));
check('FW-20: main Theme1 audio toast names updated to 4 Rhine views (词谱监测/叠层波谱/黑胶词轨/声学分析台) and M3E 3 new view names',
  /AUD_RH_CN\[4\] = \{"1\/4 词谱监测", "2\/4 叠层波谱", "3\/4 黑胶词轨", "4\/4 声学分析台"\}/.test(mainCpp) &&
  /AUD_CN\[3\] = \{"1\/3 歌词频谱", "2\/3 黑胶歌词", "3\/3 复古磁带机"\}/.test(mainCpp));

// ---------------------------------------------------------------------------
// 4) GfxCanvas UTF-8 safe ellipsis + 2-line balanced wrap
// ---------------------------------------------------------------------------
check('GfxCanvas exposes drawTextMixEllipsis + drawTextMix2LinesEllipsis; UTF-8 boundary safe, ... suffix, word-boundary preferred, line2 ellipsis fallback',
  /void drawTextMixEllipsis\(int x, int y, int maxW, const char\* utf8, bool on = true\);/.test(gfH) &&
  /void drawTextMix2LinesEllipsis\(int x, int y, int maxW, int lineH, const char\* utf8, bool on = true\);/.test(gfH) &&
  /const uint16_t cp = decodeUtf8Next\(p\);/.test(gfCpp.slice(gfCpp.indexOf('void GfxCanvas::drawTextMixEllipsis'), gfCpp.indexOf('void GfxCanvas::drawTextMix2LinesEllipsis'))) &&
  /buf\[copyN\] = '\.'; buf\[copyN \+ 1\] = '\.'; buf\[copyN \+ 2\] = '\.';/.test(gfCpp) &&
  /bestSpaceDiff/.test(gfCpp) && /if \(bestSpace != nullptr\) best = bestSpace;/.test(gfCpp) &&
  /drawTextMixEllipsis\(x, y \+ lineH, maxW, line2, on\);/.test(gfCpp));

// ---------------------------------------------------------------------------
// 5) Inbox equal rows + Rhine selection spring + popup/ellipsis/UTF-8 storage
// ---------------------------------------------------------------------------
check('Both themes use strict equal 15px row pitch y=16/31/46 with 12px rows; M3E/rhine gaps pure black',
  /const int rowY\[3\] = \{16, 31, 46\};/.test(inboxCpp) &&
  /const int y = 16 \+ r \* 15;/.test(inboxCpp) &&
  /M3eKit::drawPillFilled\(gfx, 4, y, 245, 12, true, true\)/.test(inboxCpp) &&
  /M3eKit::drawSquircleOutlined\(gfx, 4, y, 245, 12, 6, true, false\)/.test(inboxCpp) &&
  /put\(4, 16, 245, 12, 22, 58, 0\);[\s\S]{0,150}put\(4, 31, 245, 12, 36, 74, 0\);[\s\S]{0,150}put\(4, 46, 245, 12, 50, 90/.test(inboxCpp));
check('Rhine DISPATCH: inverse selected bar 3..249x12 with AstraEase spring 150ms slide, rows use ellipsis, HIGH box/time preserved',
  /AstraEase selY_;/.test(inboxH) && /uint32_t targetFrameMs\(\) const override \{ return 16; \}/.test(inboxH) &&
  /selY_\.springMode = true;/.test(inboxCpp) && /selY_\.setTarget\(targetY\);[\s\S]{0,80}selY_\.step\(dt\);/.test(inboxCpp) &&
  /gfx\.invertRect\(3, barY, 247, 12\);/.test(inboxCpp) &&
  /gfx\.drawTextMixEllipsis\(textX, y \+ 1, clipW, line, true\);/.test(inboxCpp) &&
  /LoneTrailKit::drawRhineWarnBox\(gfx, 4, y, "HIGH", 11\);/.test(inboxCpp));
check('Popup: title/body use 2-line balanced wrap + ellipsis inside y13..47 safe area (2px seam y48..49), footer updated (2xSW2:INBOX / OK:MUTE, CN), empty hints SW2 单按返回',
  /if \(gfx\.measureTextMix\(it->title\) <= 237\) \{[\s\S]{0,500}drawTextMix2LinesEllipsis\(8, oy \+ 27, 237, 10, it->body, false\);/.test(inboxCpp) &&
  /drawTextMix2LinesEllipsis\(8, oy \+ 15, 237, 10, it->title, false\);/.test(inboxCpp) &&
  /2xSW2:INBOX · OK:MUTE/.test(inboxCpp) && /双击SW2:通知 · OK:消音/.test(inboxCpp) &&
  /SW2 单按返回/.test(inboxCpp) && !/SW2 单按返回时钟|SW2 = BACK TO CLOCK/.test(inboxCpp));
check('Notification copyStr truncates on UTF-8 boundary and appends "..." (no broken ?? or silent hard cut); renderInboxPopup receives cfg language',
  /FW-19: truncate on a valid UTF-8 codepoint boundary/.test(inboxCpp) &&
  /if \(i < n && maxBytes >= 3\)/.test(inboxCpp) &&
  /dst\[j\] = '\.'; dst\[j \+ 1\] = '\.'; dst\[j \+ 2\] = '\.';/.test(inboxCpp) &&
  /const bool zhPopup = \(cfg != nullptr\) && \(cfg->language == 1\);/.test(inboxCpp));

// ---------------------------------------------------------------------------
// 6) Rhine PcMon 3 views (no SCOPE); M3E keeps 4
// ---------------------------------------------------------------------------
check('AppPcMon Rhine skips SCOPE: onWheel 1->2->3->1, render normalizes viewMode 0->1; Rhine renderLoneTrail has no 1/4 SCOPE branch; titles 1/3..3/3',
  /if \(cfg\.uiTheme == 1\) \{[\s\S]{0,260}viewMode_ = \(viewMode_ >= 3\) \? 1 : static_cast<uint8_t>\(viewMode_ \+ 1\);/.test(pcmonCpp) &&
  /if \(viewMode_ < 1 \|\| viewMode_ > 3\) viewMode_ = 1;/.test(pcmonCpp) &&
  !/1\/4 SCOPE/.test(pcmonCpp) &&
  /1\/3 DUAL RINGS/.test(pcmonCpp) && /2\/3 TRI-TELEMETRY/.test(pcmonCpp) && /3\/3 QUAD LOAD/.test(pcmonCpp) &&
  !/02\/04 OPTICAL|03\/04 3-CARD|04\/04 BURN/.test(pcmonCpp));
check('PcMon wake zones Rhine 3 views only (no scope grid); main Theme1 toast arrays 3 items aligned to canonical id mapping',
  /const uint8_t vm = \(cfg\.uiTheme == 1\)[\s\S]{0,250}viewMode_ % 4\);/.test(pcmonCpp) &&
  !/vm == 0\) \{[\s\S]{0,250}scope grid/.test(pcmonCpp) &&
  /PCM_RH_CN\[3\] = \{"1\/3 双环仪表", "2\/3 三栏遥测", "3\/3 四轨负载"\}/.test(mainCpp) &&
  /const uint8_t rv = \(pv == 1\) \? 0 : \(\(pv == 2\) \? 1 : \(\(pv == 3\) \? 2 : 0\)\);/.test(mainCpp));

// ---------------------------------------------------------------------------
// 7) Briefing media card + weather A+ + card switch animation
// ---------------------------------------------------------------------------
check('Briefing media card: real PLAYING/PAUSED/NO MEDIA inverse tag + hand-drawn 4x5 play/pause icon + mm:ss/mm:ss + true pos/dur rail/playhead; hardcoded tick ruler removed',
  /hasMedia \? \(playing \? "PLAYING" : "PAUSED"\) : "NO MEDIA"/.test(briefCpp) &&
  /gfx\.fillRect\(8, 39, tagW \+ 14, 9, true\);/.test(briefCpp) &&
  /for \(int r = 0; r < 5; \+\+r\) \{[\s\S]{0,160}gfx\.setPixel\(11 \+ c, 41 \+ r, false\);/.test(briefCpp) &&
  /gfx\.drawText\(17, 41, tag, 1, false\);/.test(briefCpp) &&
  /"%02u:%02u \/ %02u:%02u"/.test(briefCpp) &&
  /drawHLine\(8, 56, 238, true\);/.test(briefCpp) && /drawVLine\(px, 52, 6, true\);/.test(briefCpp) &&
  !/drawRhineTickRuler\(gfx, 18, 234, 56, 16, 5, 4, 10\)/.test(briefCpp));
check('Briefing weather A+: left today hero centered WX_LCX=46, axis x91 + slider, right 6 columns x=95+i*25 with micro3x5 hi/lo, range bars, weekdays',
  /drawTieredWxIcon\(gfx, grpX \+ 9, 17, snap\.weatherCode\);/.test(briefCpp) &&
  /const RhineOflFont& tfont = bigHero \? RH_M40 : RH_M30;/.test(briefCpp) &&
  /LoneTrailKit::drawOflDigitTelemetryRoll\(gfx, tfont, oldC, tempBuf\[k\], tprog, dx, 16,/.test(briefCpp) &&
  /gfx\.drawTextMix\(condX, 36, cond, true\);/.test(briefCpp) &&
  /LoneTrailKit::drawMicro35\(gfx, bxL, 54, lh, true\);/.test(briefCpp) &&
  /gfx\.drawTextMixEllipsis\(hwX, 52, 88 - hwX, hwBuf, true\);/.test(briefCpp) &&
  /gfx\.drawVLine\(91, 15, 47, true\);/.test(briefCpp) && /gfx\.fillRect\(92, constrain\(sliderY, 15, 57\), 3, 5, true\);/.test(briefCpp) &&
  /const int bx = 95 \+ i \* 25;/.test(briefCpp) &&
  /LoneTrailKit::drawMicro35Centered\(gfx, cx, 43, tb, true\);/.test(briefCpp) &&
  /fillRect\(cx - 1, yHi, 2, yLo - yHi \+ 1, true\)/.test(briefCpp) &&
  !/"7D FORECAST"/.test(briefCpp));
check('Briefing card switch: 140ms tick-highlight slide (from/to/pos) + 100ms 4x4 Bayer content wipe + dynamic frameMs 33ms; other cards keep ellipsis',
  /if \(earEl < 140UL\)/.test(briefCpp) && /earSlidePos_ = earSlideFromPx_ \+/.test(briefCpp) &&
  /drawRhineTickRuler\(gfx, 64, 124, 11, 12, -1, 3, 7\);/.test(briefCpp) &&
  /const int tickX = 64 \+ static_cast<int>\(lroundf\(60\.0f \* earSlidePos_ \/ 11\.0f\)\);/.test(briefCpp) &&
  /const uint32_t wipeEl = nowMs - wipeStartMs_;/.test(briefCpp) && /if \(wipeEl < 100UL\)/.test(briefCpp) &&
  /frameMs_ = \(\(nowMs - earSlideStartMs_ < 140UL\) \|\| \(wipeEl < 100UL\)\) \? 16UL/.test(briefCpp));

// ---------------------------------------------------------------------------
// 8) Host audit sheet + gates
// ---------------------------------------------------------------------------
check('FW-19 real C++ host renderer & 13-frame audit sheet exist; host log has 0 FAIL / fw19_fails=0 / zone_fails=0',
  /const bool fw19Mode = \(argc > 2 && strcmp\(argv\[2\], "fw19"\) == 0\);/.test(hostMain) &&
  /printf\("FW19_RESULT frames=%zu fw19_fails=%d\\n", gFrames\.size\(\), gFw19Fail\);/.test(hostMain) &&
  sheetPy.includes('assert len(frames) == 13') &&
  exists('tools/fw19_polish_real_sheet.png') && exists('tools/fw19_host_log.txt') &&
  /FW19_RESULT frames=13 fw19_fails=0/.test(hostLog) &&
  /zone_fails=0/.test(hostLog) && !/FW19_CHECK FAIL/.test(hostLog) &&
  buildPs.includes('$hostExe $framesBin19 fw19') && buildPs.includes('fw19_polish_real_sheet.png'));
const gates19 = ['m3e_v0_no_bottom_progress_rows', 'm3e_v0_spec_16px_zone', 'm3e_v0_lyric_native_1to1_28px',
  'm3e_v0_spec_max16px_margin2', 'm3e_v1_active_big_bayer_neighbors_clip', 'm3e_v1_350ms_slide_midframe',
  'm3e_v2_classic_car_deck_regions', 'rl08_bottom_curve_and_native_lyric', 'rl09_pulsar_ridges_preserved',
  'rh_vinyl_long_no_overflow_clip', 'rh_acoustic_deck_header_axis_eq', 'rh_dispatch_3rows_pitch15_gaps',
  'rh_dispatch_selection_slide', 'notif_popup_safe_area_and_footer', 'pcmon_rh_rings_1of3_only',
  'pcmon_rh_cycle_1_2_3_1_no_scope', 'briefing_card_wipe_transition',
  'brief_media_playing_paused_tag_time_progress', 'weather_a_plus_today_axis_6day_cols',
  'm3e_inbox_3rows_pitch15_gaps'];
check('FW-19 host gates recorded PASS for all 20 new hard gates (audio ly/lic/vinyl/deck, curve, acoustic deck, inbox pitch/selection, popup, PcMon 3 views, media/weather A+ wipe)',
  gates19.every((n) => new RegExp(`FW19_CHECK PASS ${n}\\b`).test(hostLog)), `${gates19.filter((n) => !new RegExp(`FW19_CHECK PASS ${n}\\b`).test(hostLog)).join(',')}`);
check('FW-19 audit PNG is a valid >200KB image; sheet script labels 13 frames including ACOUSTIC DECK / DISPATCH / MEDIA / WEATHER A+',
  (() => {
    const p = path.join(root, 'tools/fw19_polish_real_sheet.png');
    if (!fs.existsSync(p)) return false;
    const b = fs.readFileSync(p);
    return b.length > 200000 && b[0] === 0x89 && b[1] === 0x50 && b[2] === 0x4E && b[3] === 0x47;
  })() && /ACOUSTIC DECK/.test(sheetPy) && /WEATHER A\+/.test(sheetPy) && /DISPATCH/.test(sheetPy));

// ---------------------------------------------------------------------------
// 9) Release / README / redlines
// ---------------------------------------------------------------------------
const fullPath = 'release/bin/VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin';
const fwBinRel = path.join(process.env.TEMP || '/tmp', 'gp1247_fw_build', 'vfd_terminal_s3', 'firmware.bin');
check('release full.bin 4-segment magics valid + app segment size matches current firmware.bin; VFD_Flasher.exe present; release rebuilt clean',
  exists(fullPath) && exists('release/VFD_Flasher.exe') && fs.existsSync(fwBinRel) &&
  (() => {
    const b = fs.readFileSync(path.join(root, fullPath));
    const fwBuf = fs.readFileSync(fwBinRel);
    const fw = fwBuf.length;
    const appMatch = b.length >= 0x10000 + fw && b.subarray(0x10000, 0x10000 + fw).equals(fwBuf);
    return b.length > 1500000 && b[0] === 0xE9 && b[0x8000] === 0xAA && b[0x8001] === 0x50 &&
      b[0xE000] === 0x01 && b[0xE001] === 0x00 && b[0x10000] === 0xE9 && appMatch;
  })());
check('NVS v22 (FW-24), no erase_flash/erase_region in platformio/build scripts; README_FW-19.md documents build RAM/Flash, SHA16, COM7 preserve NVS, updated old assertions',
  /SETTINGS_SCHEMA_VERSION = 22;/.test(cfgH) &&
  !/erase_flash|erase_region/.test(read('platformio.ini')) &&
  !/erase_flash|erase_region/.test(read('tools/build_release_bin.ps1')) &&
  !/erase_flash|erase_region/.test(read('tools/build_release_bin.bat')) &&
  readme.length > 1500 && /RAM/.test(readme) && /Flash/.test(readme) && /SHA16/.test(readme) &&
  /COM7/.test(readme) && /erase_flash/.test(readme) && /selfcheck_fw/.test(readme) &&
  /FW-18|fw18/i.test(readme) && /FW-17A|fw17a/i.test(readme));
check('Redline: companion/ and ui_preview/ and old reference repo not modified by FW-19 scripts/paths (host/build only reads firmware + release)',
  !/companion\/.*writeFile|writeFileSync\(.*companion/i.test(hostMain + sheetPy + read('tools/build_release_bin.ps1')));

console.log(`\n==== FW-19 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
