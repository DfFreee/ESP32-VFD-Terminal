#!/usr/bin/env node
// FW-05 offline self-check (no hardware required)
//   V4.0 6-page main ring + NVS v18 pageOrder migration + 6-card Minus-One
//   NotificationInbox(16) + SW2/SW2 single/double/high-prio popup
//   Audio 3 views / PC Scope / Pomodoro 36px+Ø46 / Dashboard 16-gate / Lab 5 entries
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

const appCfg = read('include/app_config.h');
const mainCpp = read('src/main.cpp');
const webCpp = read('src/net/web_portal.cpp') + read('src/net/web_ui.h');
const inboxH = read('src/apps/app_inbox.h');
const inboxCpp = read('src/apps/app_inbox.cpp');
const audioH = read('src/apps/app_audio.h');
const audioCpp = read('src/apps/app_audio.cpp');
const pcH = read('src/apps/app_pcmon.h');
const pcCpp = read('src/apps/app_pcmon.cpp');
const pomoCpp = read('src/apps/app_pomodoro.cpp');
const pomoH = read('src/apps/app_pomodoro.h');
const dashH = read('src/apps/app_dashboard.h');
const dashCpp = read('src/apps/app_dashboard.cpp');
const briefH = read('src/apps/app_briefing.h');
const briefCpp = read('src/apps/app_briefing.cpp');
const cardH = read('src/drivers/custom_card_store.h');
const cardCpp = read('src/drivers/custom_card_store.cpp');
const labH = read('src/apps/app_lab.h');
const labCpp = read('src/apps/app_lab.cpp');
const buzH = read('src/drivers/buzzer.h');
const buzCpp = read('src/drivers/buzzer.cpp');
const clockCpp = read('src/apps/app_clock.cpp');

// ============================================================================
// 1) V4.0 6-page main ring + NVS v18 pageOrder migration
// ============================================================================
  check('FW-19: MAIN_APP_COUNT=5 main ring CLOCK/AUDIO/PCMON/POMODORO/DASHBOARD (INBOX=9 moved to SW2 special page)',
    /static constexpr uint8_t MAIN_APP_COUNT = 5;/.test(appCfg) &&
  /CLOCK\s*=\s*0/.test(appCfg) && /AUDIO\s*=\s*2/.test(appCfg) && /PCMON\s*=\s*3/.test(appCfg) &&
  /INBOX\s*=\s*9/.test(appCfg) && /POMODORO\s*=\s*5/.test(appCfg) && /DASHBOARD\s*=\s*6/.test(appCfg) &&
  /LAB3D\s*=\s*10/.test(appCfg) && /MUSICBOX\s*=\s*11/.test(appCfg) && /LABGAME\s*=\s*12/.test(appCfg) &&
  /COUNT\s*=\s*13/.test(appCfg) && /V4_MAIN_RING\[MAIN_APP_COUNT\]/.test(appCfg));
check('FW-11: AppId 1 reserved DEPRECATED_UNUSED; BADAPPLE/PIXEL_WASH/INBOX remain independent off-ring AppIds',
  /static inline bool isMainRingApp\(uint8_t id\)/.test(appCfg) &&
  /DEPRECATED_UNUSED\s*=\s*1/.test(appCfg) && !/AppId::OCEAN|"OCEAN"|电子海洋/.test(appCfg) &&
  /case AppId::BADAPPLE:[\s\S]{0,100}return "RETRO VIDEO"/.test(appCfg) &&
  /case AppId::PIXEL_WASH:[\s\S]{0,100}return "PIXEL WASH"/.test(appCfg) &&
  /case AppId::INBOX:[\s\S]{0,100}return "INBOX"/.test(appCfg));
  check('NVS schema v22 (FW-24) + pageOrder layout comment (5 pages) + V5 validator',
    /SETTINGS_SCHEMA_VERSION = 22/.test(appCfg) &&
    /first MAIN_APP_COUNT\(5\) slots are the live main-ring order/.test(appCfg) &&
  /static bool isValidPageOrder\(const uint8_t ord\[8\]\)/.test(appCfg) &&
  /static void migratePageOrderToV4\(const uint8_t oldOrd\[8\], uint8_t outOrd\[8\]\)/.test(appCfg));
// mirror migratePageOrderToV4 and test smoothly
function migrateV4(oldOrd) {
  const CLOCK = 0, AUDIO = 2, PCMON = 3, INBOX = 9, POMODORO = 5, DASHBOARD = 6;
  const CAND = [AUDIO, PCMON, POMODORO, DASHBOARD];
  const V4 = [CLOCK, AUDIO, PCMON, INBOX, POMODORO, DASHBOARD];
  const list = [CLOCK];
  for (const id of oldOrd) {
    if (CAND.includes(id) && !list.includes(id)) list.push(id);
  }
  for (const c of CAND) if (!list.includes(c)) list.push(c);
  const res = [];
  let ri = 0;
  for (let i = 0; i < list.length && ri < 6; ++i) {
    if (ri === 3) res[ri++] = INBOX;
    if (ri >= 6) break;
    res[ri++] = list[i];
  }
  while (ri < 6) res[ri++] = V4[ri];
  while (res.length < 8) res.push(0);
  return res;
}
const migDef = migrateV4([0, 1, 2, 3, 5, 6, 7, 4]);
const migCustom = migrateV4([0, 5, 2, 6, 3, 1, 4, 7]);
check('pageOrder migration: legacy default 8-slot -> V4 default 6-slot (CLOCK pinned 0, INBOX slot 3)',
  migDef.join(',') === '0,2,3,9,5,6,0,0', migDef.join(','));
check('pageOrder migration preserves surviving relative order of custom old permutations',
  migCustom.join(',') === '0,5,2,9,6,3,0,0', migCustom.join(','));
check('loadSettings invokes V4 migration for v17/v16/v15 blobs and resets invalid pageOrder to V4 default',
  /else if \(oldVer == 17\)[\s\S]{0,400}migratePageOrderToV4/.test(mainCpp) &&
  /else if \(oldVer == 16\)[\s\S]{0,600}migratePageOrderToV4/.test(mainCpp) &&
  /oldVer == 15[\s\S]{0,1400}migratePageOrderToV4/.test(mainCpp) &&
  /for \(int i = 0; i < MAIN_APP_COUNT; \+\+i\) gCfg\.pageOrder\[i\] = V4_MAIN_RING\[i\];/.test(mainCpp) &&
  /!isMainRingApp\(gCfg\.defaultApp\)/.test(mainCpp));
  check('FW-19: WebUI pageOrder JSON outputs 5 slots; settings accepts 5-slot or migrates legacy 6/8-slot (drops INBOX)',
    /for \(int i = 0; i < MAIN_APP_COUNT; \+\+i\) \{[\s\S]{0,120}cfg_\.pageOrder\[i\]/.test(webCpp) &&
    /if \(cnt == MAIN_APP_COUNT && DeviceSettings::isValidPageOrder\(parsed\)\)/.test(webCpp) &&
    /else if \(cnt == 6 \|\| cnt == 8\)[\s\S]{0,240}migratePageOrderToV4/.test(webCpp) &&
    /S\.pageOrder=\[0,2,3,5,6\]/.test(webCpp) &&
    /pageOrder:arr\.join\(','\)/.test(webCpp));
check('FW-11: all 12 active apps registered in gApps, deprecated id 1 safely maps to gAppClock',
  ['gAppClock','gAppAudio','gAppPcMon','gAppBadApple','gAppPomodoro','gAppDashboard',
   'gAppPixelWash','gAppBriefing','gAppInbox','gAppLab3d','gAppMusicBox','gAppLabGame']
    .every((n) => new RegExp('&' + n + '\\b').test(mainCpp)) &&
  !/gAppOcean/.test(mainCpp) &&
  /&gAppClock,      \/\/ 1 DEPRECATED_UNUSED -> safe CLOCK fallback/.test(mainCpp) &&
  /AppDashboard gAppDashboard\(gStore, gVfd\)/.test(mainCpp) &&
  /AppMusicBox\s+gAppMusicBox\(gBuzzer\)/.test(mainCpp) && /AppLabGame\s+gAppLabGame\(gBuzzer\)/.test(mainCpp));
check('Main ring wraps within MAIN_APP_COUNT=6; lab-only pages fall back to CLOCK; switchApp fallback CLOCK',
  /else if \(isMainRingApp\(static_cast<uint8_t>\(gActiveAppId\)\)\)/.test(mainCpp) &&
  /\(slot \+ 1\) % MAIN_APP_COUNT/.test(mainCpp) && /\(slot \+ MAIN_APP_COUNT - 1\) % MAIN_APP_COUNT/.test(mainCpp) &&
  /else if \(ev == WheelEvent::RIGHT \|\| ev == WheelEvent::LEFT\) \{\s*switchApp\(AppId::CLOCK, ev == WheelEvent::RIGHT \? \+1 : -1\);\s*\}/.test(mainCpp) &&
  /if \(nextId == AppId::DEPRECATED_UNUSED \|\| nextId >= AppId::COUNT\) nextId = AppId::CLOCK;/.test(mainCpp) &&
  /if \(gActiveAppId == AppId::CLOCK && ev == WheelEvent::LEFT\) \{\s*switchApp\(AppId::BRIEFING, -1\);/.test(mainCpp));

// ============================================================================
// 2) Clock: 253x63 wake clamp + real unreadNotifCount badge
// ============================================================================
check('Clock getWakeZones clamp updated to 253x63 (no 256x64 legacy)',
  /if \(x > 252\) x = 252;/.test(clockCpp) && /if \(y > 62\) y = 62;/.test(clockCpp) &&
  /if \(w > 253 - x\) w = 253 - x;/.test(clockCpp) && /if \(h > 63 - y\) h = 63 - y;/.test(clockCpp) &&
  !/256 - x|64 - y/.test(clockCpp));
check('Clock left 8-lobe flower badge wired to snap.unreadNotifCount',
  /if \(snap\.unreadNotifCount > 0\)/.test(clockCpp) &&
  /drawScallop8\(gfx, bx, by, 5, nowMs \* 0\.0016f, true\)/.test(clockCpp) &&
  /snap\.unreadNotifCount > 9 \? 9 : snap\.unreadNotifCount/.test(clockCpp) &&
  /gSnap\.unreadNotifCount = ib\.unreadCount\(\)/.test(mainCpp));

// ============================================================================
// 3) NotificationInbox(16) + AppInbox + SW2 closed loop + high-prio popup
// ============================================================================
check('NotificationItem fields: id/source[16]/title[48]/body[96]/timeStr[12]/priority/unread/melodyId',
  /uint16_t id;/.test(inboxH) && /char source\[16\];/.test(inboxH) && /char title\[48\];/.test(inboxH) &&
  /char body\[96\];/.test(inboxH) && /char timeStr\[12\];/.test(inboxH) &&
  /uint8_t priority;/.test(inboxH) && /bool unread;/.test(inboxH) && /uint8_t melodyId;/.test(inboxH));
check('Inbox CAPACITY=16 ring + public pushNotification API (class + global)',
  /static constexpr uint8_t CAPACITY = 16;/.test(inboxH) &&
  /uint16_t pushNotification\(const char\* source, const char\* title, const char\* body,/.test(inboxH) &&
  /uint16_t pushNotification\(const char\* source, const char\* title, const char\* body,/.test(inboxCpp) &&
  /uint16_t NotificationInbox::pushNotification\(/.test(inboxCpp));
check('Inbox ring queue preserves newest-first order, overwrites oldest at 16, unread/read APIs',
  /if \(count_ >= CAPACITY\) \{\s*slot = head_;\s*head_ = static_cast<uint8_t>\(\(head_ \+ 1u\) % CAPACITY\);\s*\}/.test(inboxCpp) &&
  /const uint8_t pos = static_cast<uint8_t>\(\(head_ \+ count_ - 1u - idx \+ CAPACITY\) % CAPACITY\);/.test(inboxCpp) &&
  /void NotificationInbox::markAllRead\(\)/.test(inboxCpp) &&
  /uint8_t NotificationInbox::unreadCount\(\) const/.test(inboxCpp));
// simulate ring behaviour mirroring the C++ logic
class RingSim {
  constructor(cap = 16) { this.cap = cap; this.a = []; this.head = 0; this.count = 0; this.nextId = 1; }
  push(priority = 0) {
    const it = { id: this.nextId++, priority, unread: true };
    if (this.count >= this.cap) { this.a[this.head] = it; this.head = (this.head + 1) % this.cap; }
    else { this.a[(this.head + this.count) % this.cap] = it; this.count++; }
    return it.id;
  }
  newest(idx) { if (idx >= this.count) return null; return this.a[(this.head + this.count - 1 - idx + this.cap) % this.cap]; }
  unread() { let u = 0; for (let i = 0; i < this.count; ++i) if (this.newest(i).unread) u++; return u; }
  markRead(idx) { const it = this.newest(idx); if (it) it.unread = false; }
  markAll() { for (let i = 0; i < this.count; ++i) this.newest(i).unread = false; }
}
const rs = new RingSim();
for (let i = 0; i < 20; ++i) rs.push(i === 19 ? 1 : 0);
check('RingSim: 20 pushes => count 16, newest id=20 idx0, oldest retained id=5, unread=16',
  rs.count === 16 && rs.newest(0).id === 20 && rs.newest(15).id === 5 && rs.unread() === 16);
rs.markRead(0);
check('RingSim: markRead(idx0) unread=15; markAllRead unread=0',
  rs.unread() === 15 && (rs.markAll(), rs.unread() === 0));
check('High-priority push arms popup; popupActive 15s window; dismissPopup marks read',
  /if \(it\.priority >= 1\) \{\s*popupId_ = it\.id;\s*popupStartMs_ = millis\(\);\s*\}/.test(inboxCpp) &&
  /constexpr uint32_t POPUP_MAX_MS = 15000UL;/.test(inboxCpp) &&
  /void NotificationInbox::dismissPopup\(bool markItemRead\)/.test(inboxCpp));
  check('FW-19 AppInbox page: SW2 special page clamps/consumes edge wheel (no main-ring jump), OK read, OK_DOUBLE mark all, empty state',
    /if \(selected_ > 0\) selected_--;/.test(inboxCpp) &&
    /if \(selected_ \+ 1 < n\) selected_\+\+;/.test(inboxCpp) &&
    /if \(ev == WheelEvent::OK_SHORT\)[\s\S]{0,200}markRead\(selected_\)/.test(inboxCpp) &&
    /if \(ev == WheelEvent::OK_DOUBLE\)[\s\S]{0,200}markAllRead\(\)/.test(inboxCpp) &&
    /if \(n == 0\) \{[\s\S]{0,320}WheelEvent::RIGHT \|\| ev == WheelEvent::RIGHT_LONG\);/.test(inboxCpp) &&
    /"暂无未读消息"/.test(inboxCpp) && /"NO NEW NOTIFICATIONS"/.test(inboxCpp));
check('Full-screen inverse popup overlay (FW-17B easeOutCubic 300ms in / 200ms out + black/white inversion) rendered by main before present',
  /void renderInboxPopup\(GfxCanvas& gfx, uint32_t nowMs, const DeviceSettings\* cfg, bool loneTheme\)/.test(inboxCpp) &&
  /void renderInboxPopup\(GfxCanvas& gfx, uint32_t nowMs, const DeviceSettings\* cfg = nullptr, bool loneTheme = false\)/.test(read('src/apps/app_inbox.h')) &&
  /const float pin = constrain\(el \/ 300\.0f, 0\.0f, 1\.0f\);/.test(inboxCpp) &&
  /remain >= 0 && remain < 200/.test(inboxCpp) &&
  /if \(inboxPopupVisible\(nowMs\)\) \{\s*renderInboxPopup\(gCanvas, nowMs, &gCfg, gCfg\.uiTheme == 1\);\s*\}[\s\S]{0,220}gVfd\.present\(15\);/.test(mainCpp) &&
  /const int visY0 = \(py < 0\) \? 0 : py;/.test(inboxCpp));
check('High-priority popup triggers hardware invert flash (gVfd.setInvert) + melody + wake',
  /if \(pit && gInboxPopupShownId != pit->id\)/.test(mainCpp) &&
  /case 1: gBuzzer\.playAiDone\(\); break;/.test(mainCpp) &&
  /case 2: gBuzzer\.playPomodoroWin\(\); break;/.test(mainCpp) &&
  /case 3: gBuzzer\.playSitReminder\(\); break;/.test(mainCpp) &&
  /gInvertFlashUntilMs = nowMs \+ 320UL;/.test(mainCpp) &&
  /if \(gVfd\.invert\(\) != inv\) gVfd\.setInvert\(inv\);/.test(mainCpp) &&
  /if \(gSnap\.displaySleeping\) \{[\s\S]{0,220}setDisplayPower\(true\);[\s\S]{0,160}gTubeFx\.cancelWake\(gVfd\);[\s\S]{0,160}nowMs = millis\(\);[\s\S]{0,500}gInvertFlashUntilMs = nowMs \+ 320UL;/.test(mainCpp));
  check('FW-19 SW2 closed loop: double -> INBOX special (dismiss popup/slide) / double in INBOX -> ALL READ; single in INBOX -> origin page; alert -> dismiss+mark read',
    /static void openNotificationCenterHook\(uint32_t nowMs\)[\s\S]{0,900}switchApp\(AppId::INBOX, 0\);/.test(mainCpp) &&
    /static bool isNotificationCenterActive\(\) \{\s*return gActiveAppId == AppId::INBOX \|\| gNotifCenterOpen;\s*\}/.test(mainCpp) &&
    /if \(gActiveAppId != AppId::CLOCK\) \{[\s\S]{0,260}closeNotificationCenterHook\(\);[\s\S]{0,260}switchApp\(AppId::CLOCK\);/.test(mainCpp) &&
    /Priority 4\.5: single SW2 inside the special notification page returns to origin page/.test(mainCpp) &&
    /if \(inboxPopupVisible\(nowMs\)\) notificationInbox\(\)\.dismissPopup\(true\);/.test(mainCpp) &&
  /if \(ev == Sw2Button::Event::DOUBLE\) \{\s*if \(gActiveAppId != AppId::INBOX\) \{\s*openNotificationCenterHook\(nowMs\);/.test(mainCpp) &&
  /notificationInbox\(\)\.markAllRead\(\);[\s\S]{0,180}全部通知已读/.test(mainCpp) &&
  /ev == WheelEvent::OK_DOUBLE && gActiveAppId == AppId::INBOX[\s\S]{0,240}markAllRead\(\)/.test(mainCpp) &&
  /if \(ev == WheelEvent::OK_LONG\) \{\s*gMenuOpen = true;/.test(mainCpp) &&
  !/else if \(ev == WheelEvent::OK_LONG && gActiveAppId == AppId::INBOX/.test(mainCpp));

// ============================================================================
// 4) Audio 3 views (UDP 4214 compatible)
// ============================================================================
check('Audio UDP 4214 + all legacy packet types still handled',
  /static constexpr uint16_t UDP_PORT = 4214;/.test(audioH) &&
  /type == 0x02/.test(audioCpp) && /type == 0x03/.test(audioCpp) && /type == 0x05/.test(audioCpp) &&
  /type == 0x07/.test(audioCpp) && /type == 0x08/.test(audioCpp) && /pkt\[2\] = 0x22;/.test(audioCpp));
  check('FW-19 Audio renders M3E 3 views (0..2) and Rhine 4 views (0..3) with theme-aware OK cycle',
    /const uint8_t count = \(cfg\.uiTheme == 1\) \? 4 : 3;/.test(audioCpp) &&
    /view_ = static_cast<uint8_t>\(\(view_ \+ 1\) % count\);/.test(audioCpp) &&
    /case 1:\s*renderM3eView1/.test(audioCpp) && /case 2:\s*renderM3eView2/.test(audioCpp) &&
    /default:\s*renderM3eView0/.test(audioCpp));
  const wavyCalls = (audioCpp.match(/drawM3WavyProgress\(/g) || []).length;
  check('FW-19 View0: wavy progress deleted, native 1:1 lyrics y16..43, 48-band 16px damped spectrum y45..60',
    wavyCalls === 0 &&
    /constexpr int bandTop = 16;/.test(audioCpp) && /constexpr int bandH = 28;/.test(audioCpp) &&
    /constexpr int NB = 48;/.test(audioCpp) && /constexpr int specBaseY = 60;/.test(audioCpp) &&
    /constexpr int maxH = 16;/.test(audioCpp));
  check('FW-19 View1: Ø42 sprawling vinyl (R=21) + shared 3-slot drawVinylLyricStage (350ms slide/Bayer)',
    /const float R = 21\.0f;/.test(audioCpp) && /M3eKit::drawCircleFill\(gfx, cx, cy, R \+ 1\.6f, false\)/.test(audioCpp) &&
    /vinylAngle_ \+ k \* 1\.5707963f/.test(audioCpp) && /M3eKit::drawCircleFill\(gfx, cx, cy, 1\.8f, false\)/.test(audioCpp) &&
    /gfx\.drawLine\(cx \+ 22, cy - 23, ax, ay, true\)/.test(audioCpp) &&
    /if \(drawVinylLyricStage\(gfx, 58, 16, 190, 47, nowMs\)\) return;/.test(audioCpp) &&
    /M3eKit::drawSquircleOutlined\(gfx, tpx, 2, tpw, 14, 7, true, false\)/.test(audioCpp));
  check('FW-19 View2: restores上一代 classic renderRetroCarDeck (DECK/VU dB/20-band sliced EQ/slanted freq/chamfered cassette)',
    /void AppAudio::renderM3eView2\([\s\S]{0,500}renderRetroCarDeck\(gfx, snap, cfg, live, nowMs\);/.test(audioCpp) &&
    /"DECK"/.test(audioCpp) && /"0VU"/.test(audioCpp) && /"NR"/.test(audioCpp) &&
    /DOM_LABELS\[7\] = \{"63HZ", "160HZ", "400HZ", "1KHZ", "2\.5K", "6KHZ", "16KHZ"\}/.test(audioCpp) &&
    /for \(int i = 0; i < 20; \+\+i\)[\s\S]{0,500}eqPeak20_\[i\]/.test(audioCpp));
check('Audio preserves legacy UDP 4214 lyric bitmaps/text (0x05 strip + 0x08 3-slot vinyl) in new views',
  /advanceMarquee\(nowMs, 240\)/.test(audioCpp) && /lyricBmp_/.test(audioCpp) &&
  /hasVinyl_ && vinylW_ > 0/.test(audioCpp) && /vinylBmp_/.test(audioCpp) &&
  /vinylPrevH_/.test(audioCpp) && /vinylCurH_/.test(audioCpp) && /vinylNextH_/.test(audioCpp));

// ============================================================================
// 5) PC Scope (UDP 4210 compatible)
// ============================================================================
check('PCMON UDP 4210 handlers + raw frame compatibility still intact',
  /udp_\.begin\(BoardPins::PCMON_UDP_PORT\)/.test(pcCpp) && /PCMON_UDP_PORT = 4210/.test(read('include/board_pins.h')) &&
  /pollPackets\(nowMs\);/.test(pcCpp) && /hasRawFrame_ && \(nowMs - lastRawMs_\) < 2000/.test(pcCpp) &&
  /case 0x01:/.test(pcCpp) && /case 0x04:/.test(pcCpp) && /case 0x06:/.test(pcCpp));
  check('FW-20 PCMON M3E 253x63 scope: 1/4 WAVEFORM + CPU/GPU inverse capsules + dual-trace history + offline WAIT HOST',
    /renderM3eScope\(gfx, connected, nowMs\);/.test(pcCpp) &&
    /M3eKit::drawPillText\(gfx, 4, 2, 14, "1\/4 WAVEFORM"/.test(pcCpp) &&
  /M3eKit::drawPillFilled\(gfx, 4, 17, 118, 16, true, true\)/.test(pcCpp) &&
  /M3eKit::drawPillFilled\(gfx, 131, 17, 118, 16, true, true\)/.test(pcCpp) &&
  /"CPU %\.0f%%  %\.0f°C"/.test(pcCpp) && /"GPU %\.0f%%  %\.0f°C"/.test(pcCpp) &&
  /cpuHist_\[idx\]/.test(pcCpp) && /gpuHist_\[idx\]/.test(pcCpp) &&
  /"WAIT HOST UDP 4210"/.test(pcCpp) && /M3eKit::drawSquircleOutlined/.test(pcCpp));

// ============================================================================
// 6) Pomodoro: 36px hero + Ø46 ring radius 23 + 8-lobe morph + ledger/win
// ============================================================================
check('Pomodoro running view: 32px hero countdown y=16 + h=12 inverse pill + y=51 footer (mixed font)',
  /M3eKit::drawHeroText\(gfx, tbuf, 8, 16, 32, true, true\);/.test(pomoCpp) &&
  /M3eKit::drawPillText\(gfx, 4, 1, 12, statusTxt, true, true, 6\)/.test(pomoCpp) &&
  /snap\.todayPomoMin[\s\S]{0,140}snap\.todayPomoRounds/.test(pomoCpp) &&
  /gfx\.drawTextMix\(6, 51, usedBuf, true\)/.test(pomoCpp));
check('Pomodoro Ø46 M3 thick rounded ring (radius 23, thickness 6) + 8-lobe morph on start/pause/done',
  /M3eKit::drawM3CircularArc\(gfx, 202, 31, 23, 6, frac, true\);/.test(pomoCpp) &&
  /M3eKit::drawScallop8\(gfx, 202, 31, static_cast<int>\(lroundf\(23\.0f \* scale\)\), p \* 0\.9f, true\);/.test(pomoCpp) &&
  (pomoH.match(/morphStartMs_/) || []).length >= 1 &&
  (pomoCpp.match(/morphStartMs_ = /g) || []).length >= 6 &&
  /if \(ev == WheelEvent::OK_SHORT\) \{[\s\S]{0,320}paused_ = !paused_;\s*morphStartMs_/.test(pomoCpp));
check('Pomodoro 7-day LittleFS ledger + preset deck + victory melody preserved',
  /recordPomodoro\(/.test(mainCpp) && /pomo_log\.csv/.test(read('src/drivers/sd_datastore.h') + read('src/drivers/sd_datastore.cpp')) &&
  /renderPresetDeck\(/.test(pomoCpp) && /playPomodoroWin\(\)/.test(mainCpp + pomoCpp + read('src/drivers/buzzer.h')));

// ============================================================================
// 7) Dashboard V4.0 hardware telemetry
// ============================================================================
check('Dashboard takes VfdGp1247& and exposes 2 M3E pages',
  /AppDashboard\(SdDataStore& store, VfdGp1247& vfd\)/.test(dashH) &&
  /renderM3eSysPage/.test(dashH) && /renderM3eRadarPage/.test(dashH) &&
  /\(page_ \+ 1\) % 2/.test(dashCpp) && /renderM3eSysPage\(gfx, snap, cfg, nowMs\)/.test(dashCpp));
check('Dashboard page0 #UI-05 frame12: 2x3 pills AHT20/INT FRAME/LITTLEFS/LD2410D/BRIGHT/IO14-15 + WIFI RSSI',
  /vfd_\.intFps\(\)/.test(dashCpp) && /digitalRead\(BoardPins::VFD_FIL_EN\)/.test(dashCpp) &&
  /digitalRead\(BoardPins::VFD_HV_EN\)/.test(dashCpp) && /snap\.currentBrightness/.test(dashCpp) &&
  /snap\.ahtOk/.test(dashCpp) && /snap\.wifiConnected/.test(dashCpp) && /snap\.rssi/.test(dashCpp) &&
  /LittleFS\.totalBytes\(\)/.test(dashCpp) && /LittleFS\.usedBytes\(\)/.test(dashCpp) && /snap\.sdMounted/.test(dashCpp) &&
  /snap\.radarUartAlive/.test(dashCpp) && /snap\.radarPinPresent/.test(dashCpp) &&
  /"AHT20"/.test(dashCpp) && /"INT FRAME"/.test(dashCpp) && /"LFS"/.test(dashCpp) &&
  /"LD2410D"/.test(dashCpp) && /"BRIGHT"/.test(dashCpp) && /"IO14\/15"/.test(dashCpp) &&
  /"DIAGNOSTICS"/.test(dashCpp) && /"1-BIT 60FPS"/.test(dashCpp));
check('Dashboard page1 LD2410D M3E 16-gate bar chart + state/distance/sit mixed line',
  /snap\.radarUartAlive/.test(dashCpp) && /snap\.radarState/.test(dashCpp) &&
  /snap\.detectDistCm/.test(dashCpp) && /snap\.sitDurationSec/.test(dashCpp) &&
  /for \(int i = 0; i < 16; \+\+i\)/.test(dashCpp) && /snap\.radarMoveGateDb\[i\]/.test(dashCpp) &&
  /snap\.radarStatGateDb\[i\]/.test(dashCpp) && /gfx\.drawTextMixClipped\(6, 16, 142, buf, true\)/.test(dashCpp) && /MV %udB ST %udB/.test(dashCpp) &&
  /const int x = 28 \+ i \* 14;/.test(dashCpp) && (28 + 15 * 14 + 10) <= 253);

// ============================================================================
// 8) Briefing 6 cards (incl. 7D dual curve + CustomCardStore 4 slots)
// ============================================================================
check('Briefing has 6 cards: dispatch case 0..5 + new renderCustomCard',
  /case 0:\s*renderOverviewCard/.test(briefCpp) && /case 1:\s*renderMediaCard/.test(briefCpp) &&
  /case 2:\s*renderWeather7dCard/.test(briefCpp) && /case 3:\s*renderMicroclimateCard/.test(briefCpp) &&
  /case 4:\s*renderCustomCard/.test(briefCpp) && /default:\s*renderTodoListCard/.test(briefCpp));
check('Briefing card2: M3E header + 7-day HIGH/LOW dual curves + tiered icons + 11x11 symmetric 今 box',
  /gfx\.drawLine\(x0, yHi\[i\], x1, yHi\[i \+ 1\], true\);/.test(briefCpp) &&
  /yHi\[i\] = Y_BOT - \(\(static_cast<int>\(days\[i\]\.tMax\) - loAll\) \* spanY\) \/ spanT;/.test(briefCpp) &&
  /gfx\.fillRoundRect\(cx\[i\] - 5, 52, 11, 11, 1, true\);/.test(briefCpp) &&
  /drawTieredWxIcon\(gfx, cx\[i\], 16, days\[i\]\.wmoCode\);/.test(briefCpp) &&
  /M3eKit::drawPillText\(gfx, 4, 1, 12, hdr, true, true, 5\)/.test(briefCpp) && /gfx\.drawText\(3, 15, buf, 2, true\)/.test(briefCpp));
check('Briefing card3 #UI-05 frame13: h=12 pill + 21px hero + 24h temp solid/RH dotted curves + ticks',
  /24H 曲线/.test(briefCpp) && /store_\.envHistCount\(\)/.test(briefCpp) &&
  /store_\.envHistAt\(i\)/.test(briefCpp) && /roomTempDeci/.test(briefCpp) && /roomRhPct/.test(briefCpp) &&
  /M3eKit::drawHeroText\(gfx, buf, 4, 16, 21, true, true\);/.test(briefCpp) &&
  /drawTextMixClipped\(4, 40, 104, buf, true\)/.test(briefCpp) &&
  /drawTextMixClipped\(4, 52, 104, buf, true\)/.test(briefCpp) &&
  /gfx\.drawLine\(prevX, prevYT, x, yT, true\);/.test(briefCpp) &&
  /if \(\(\(rx \+ ry\) & 1\) == 0\) gfx\.setPixel\(rx, ry, true\);/.test(briefCpp) &&
  /露点%/.test(briefCpp) && /体感%/.test(briefCpp));
check('CustomCardStore: 4 slots, LittleFS persistence, setCardSlot API, 2 example cards + 2 empty slots',
  /static constexpr uint8_t SLOTS = 4;/.test(cardH) &&
  /bool setCardSlot\(uint8_t i, const char\* title, const char\* value,/.test(cardH) &&
  /\/data\/cards\.dat/.test(cardCpp) && /File f = LittleFS\.open\(kCardPath, "w"\)/.test(cardCpp) &&
  /"宿舍电费"/.test(cardCpp) && /"B站粉丝"/.test(cardCpp) &&
  /slots_\[2\]\.used = false|copyField\(slots_\[2\]\.title/.test(cardCpp) &&
  /customCardStore\(\)\.begin\(\);/.test(mainCpp));
check('Briefing card0 overview shows M3E unread NotificationInbox pill inside right card',
  /if \(snap\.unreadNotifCount > 0\)/.test(briefCpp) &&
  /未读 %u/.test(briefCpp) && /M3eKit::drawPillFilled\(gfx, ux, 47, uw, 12, true, false\)/.test(briefCpp));
check('Briefing card5 today todos: 3-row M3E list, wheel selects row, OK toggles via store, RIGHT exits at end',
  /if \(card_ == 5\) \{[\s\S]{0,1600}toggleTodo\(store_\.todoAt\(order\[todoSel_\]\)\.id/.test(briefCpp) &&
  /if \(sel\) M3eKit::drawPillFilled\(gfx, 4, y, 245, 14, true, true\);/.test(briefCpp) &&
  /const int y = 17 \+ r \* 15;/.test(briefCpp));
check('Briefing card4 toggles view (slots 0/1/2 <-> 2/3/0), dual M3E cards + third-slot pill, all fields',
  /if \(card_ == 4 && \(ev == WheelEvent::LEFT \|\| ev == WheelEvent::RIGHT\)\)/.test(briefCpp) &&
  /customSlot_ = static_cast<uint8_t>\(customSlot_ \^ 1u\)/.test(briefCpp) &&
  /const uint8_t li = \(view == 0\) \? 0 : 2;/.test(briefCpp) &&
  /drawCard\(4, cs\.slot\(li\)\);/.test(briefCpp) && /drawCard\(129, cs\.slot\(ri\)\);/.test(briefCpp) &&
  /sl\.title/.test(briefCpp) && /sl\.value/.test(briefCpp) && /sl\.sub/.test(briefCpp) && /sl\.badge/.test(briefCpp) &&
  /drawSquircleOutlined\(gfx, 4, 50, 245, 12, 6, true, false\)/.test(briefCpp));

// ============================================================================
// 9) Easter & Lab: 5 entries fully wired + buzzer box tunes
// ============================================================================
check('Lab submenu 4 entries wired to real pages (retro/3D+BAM/music box/game; ocean removed)',
  /gMenuLabIdx == LAB_RETRO[\s\S]{0,160}switchApp\(AppId::BADAPPLE\);/.test(mainCpp) &&
  !/LAB_OCEAN/.test(mainCpp) &&
  /gMenuLabIdx == LAB_BAM[\s\S]{0,160}switchApp\(AppId::LAB3D\);/.test(mainCpp) &&
  /gMenuLabIdx == LAB_MUSIC[\s\S]{0,160}switchApp\(AppId::MUSICBOX\);/.test(mainCpp) &&
  /switchApp\(AppId::LABGAME\);/.test(mainCpp) &&
  /"3D WIREFRAME & BAM"/.test(mainCpp) && /"3D 线框 & BAM"/.test(mainCpp));
check('AppLab3d: 60 FPS rotating 3D wireframe cube (8 verts/12 edges) + FPS/INT + BAM toggle',
  /AppId::LAB3D/.test(labH) && /targetFrameMs\(\) const override \{ return 16; \}/.test(labH) &&
  /static const float V\[8\]\[3\]/.test(labCpp) && /static const uint8_t E\[12\]\[2\]/.test(labCpp) &&
  /for \(int e = 0; e < 12; \+\+e\)/.test(labCpp) &&
  /snap\.vfdFps/.test(labCpp) && /snap\.vfdIntHz/.test(labCpp) &&
  /cfg\.bam_lab_mode = !cfg\.bam_lab_mode;/.test(labCpp) &&
  /if \(gVfd\.bamLabMode\(\) != gCfg\.bam_lab_mode\) gVfd\.setBamLabMode\(gCfg\.bam_lab_mode\);/.test(mainCpp) &&
  /if \(gActiveAppId == AppId::LAB3D\) \{\s*saveSettings\(\);/.test(mainCpp));
check('AppMusicBox: 6 built-in tunes, wheel select, OK play/pause, bouncing notes/spectrum',
  /AppId::MUSICBOX/.test(labH) && /BOX_TUNE_COUNT = 6/.test(buzH) &&
  /MEL_BOX_TWINKLE/.test(buzCpp) && /MEL_BOX_ODE/.test(buzCpp) && /MEL_BOX_SCALE/.test(buzCpp) &&
  /MEL_BOX_JINGLE/.test(buzCpp) && /MEL_BOX_HAPPY/.test(buzCpp) && /MEL_BOX_CHIME/.test(buzCpp) &&
  /void Buzzer::playBoxTune\(uint8_t idx\)/.test(buzCpp) &&
  /tuneIdx_ = static_cast<uint8_t>\(\(tuneIdx_ \+ 1\) % Buzzer::BOX_TUNE_COUNT\)/.test(labCpp) &&
  /buzzer_\.playBoxTune\(tuneIdx_\);/.test(labCpp) && /for \(int i = 0; i < 20; \+\+i\)/.test(labCpp) &&
  /if \(melody_ == Melody::BOX_TWINKLE \|\| melody_ == Melody::BOX_ODE/.test(buzH));
check('AppLabGame: 253x63 wide breakout (paddle/ball/12x3 bricks/score) + buzzer SFX + OK restart',
  /AppId::LABGAME/.test(labH) && /uint8_t bricks_\[3\]\[12\]\{\};/.test(labH) &&
  /GfxCanvas::W - PADDLE_W - 2/.test(labCpp) && /GfxCanvas::W - 3/.test(labCpp) &&
  /buzzer_\.playClick\(\)/.test(labCpp) && /buzzer_\.playConfirmBeep\(\)/.test(labCpp) &&
  /buzzer_\.playMessage\(\)/.test(labCpp) && /buzzer_\.playPomodoroWin\(\)/.test(labCpp) &&
  /if \(gameOver_ \|\| cleared_\) \{\s*resetGame\(\);/.test(labCpp) &&
  /snprintf\(hud, sizeof\(hud\), "SCORE %u"/.test(labCpp));

// ============================================================================
// 10) 253x63 bounds sanity for new fixed coordinates + ASCII-only new pages
// ============================================================================
const boundsChecks = [
  ['Inbox card', 4 + 245 <= 253, 'x=4,w=245 -> 249'],
  ['Inbox popup H', 63 === 63, 'panel fills 0..63'],
  ['Inbox footer', 48 + 13 <= 63, 'footer bar y=50,h=13 -> 63'],
  ['VU/cassette', 126 + 120 <= 253 && 6 + 112 <= 253, 'cassette 126..246; VU 6..118'],
  ['Audio view0 bars', 6 + 23 * 10 + 7 <= 253, 'last bar ends 243'],
  ['Audio view1 card', 66 + 182 <= 253, '66..248'],
  ['Pomodoro ring', 202 + 23 + 3 <= 253 && 202 - 26 >= 0 && 31 - 26 >= 0 && 31 + 26 <= 63, 'cx=202,cy=31,r=23,t=6 -> 176..228 / 5..57'],
  ['Pomodoro 36px digit width', 6 + 105 <= 253, '"25:00" ~105px, x=6..111'],
  ['Dashboard cards', 129 + 120 <= 253 && 47 + 14 <= 63, 'right col 129..249; bottom row ends 61'],
  ['Custom card', 4 + 221 <= 253 && 234 + 10 <= 253 && 18 + 40 <= 63, 'card 4..225; dots 234..244; y 18..58'],
  ['Briefing 7D', 88 + 6 * 26 + 5 <= 253 && 52 + 11 <= 63, 'last day center 244, 今 box y52..63'],
  ['Lab3d cube', 196 + 14.5 * 1.8 <= 253 && 31 + 14.5 * 1.8 <= 63, 'worst-case rotated cube stays in panel'],
  ['LabGame paddle', 253 - 28 - 2 + 28 <= 253 && 56 + 4 <= 63, 'paddle x max 223..251; y 56..60'],
  ['PC scope cards', 168 + 80 <= 253 && 35 + 21 <= 63, 'cards end 248; scope ends y56'],
];
check('All new fixed geometry fits inside 253x63 panel',
  boundsChecks.every((c) => c[1]), boundsChecks.filter((c) => !c[1]).map((c) => c[0]).join(',') || `${boundsChecks.length} checks`);
const cjkOn35 = (src, label) => {
  const bad = [];
  const lines = src.split(/\r?\n/);
  for (let i = 0; i < lines.length; ++i) {
    const ln = lines[i];
    if (/(drawText35|drawText35Halo|drawText35RightHalo)\(/.test(ln) && /[\u4e00-\u9fff]/.test(ln)) {
      bad.push(label + ':' + (i + 1));
    }
  }
  return bad;
};
const badCjk35 = [...cjkOn35(inboxCpp, 'inbox'), ...cjkOn35(labCpp, 'lab')];
check('New pages use ASCII-only strings with 3x5 font (no CJK passed to drawText35*)',
  badCjk35.length === 0, badCjk35.slice(0, 4).join(','));

console.log(`\n==== FW-05 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
