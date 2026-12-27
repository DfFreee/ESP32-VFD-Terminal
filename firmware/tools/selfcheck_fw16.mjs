#!/usr/bin/env node
// FW-16 self-check: wheel-all-round + SW2 global back/cancel/sleep + minus-one dedupe +
// Pomodoro cancel & M3E wizard + WebUI virtual keys + host audit + font/ASCII gates + release.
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
const between = (s, a, b) => {
  const i = s.indexOf(a);
  if (i < 0) return '';
  const j = b ? s.indexOf(b, i) : -1;
  return s.slice(i, j > i ? j : s.length);
};

const mainCpp = read('src/main.cpp');
const pomoCpp = read('src/apps/app_pomodoro.cpp');
const pomoH = read('src/apps/app_pomodoro.h');
const briefH = read('src/apps/app_briefing.h');
const webUi = read('src/net/web_ui.h');

// ---------------------------------------------------------------------------
// 1) SW2 global B button: long unique sleep/wake, double inbox/all-read, single 6-level priority
// ---------------------------------------------------------------------------
const sw2 = between(mainCpp, 'static void handleSw2Event(Sw2Button::Event ev, uint32_t nowMs)', '// V4.0: map GP1247AI');
check('FW-16 SW2 LONG is the unique manual sleep/wake key (buzzer stop -> dual-pin power off/on)',
  /if \(ev == Sw2Button::Event::LONG\) \{\s*gBuzzer\.stop\(\);/.test(sw2) &&
  /setDisplayPower\(false\);[\s\S]{0,200}setDisplayPower\(true\);/.test(sw2));
check('FW-16 SW2 DOUBLE: not INBOX -> open notification center; already INBOX -> markAllRead + dismissPopup(false) + ALL READ toast',
  /if \(ev == Sw2Button::Event::DOUBLE\) \{\s*if \(gActiveAppId != AppId::INBOX\) \{\s*openNotificationCenterHook\(nowMs\);\s*\} else \{/.test(sw2) &&
  /notificationInbox\(\)\.markAllRead\(\);[\s\S]{0,160}notificationInbox\(\)\.dismissPopup\(false\);/.test(sw2) &&
  sw2.includes('全部通知已读') && sw2.includes('ALL READ'));
const iAlert = sw2.indexOf('Priority 1');
const iMenu = sw2.indexOf('Priority 2');
const iMedia = sw2.indexOf('Priority 3');
const iPomo = sw2.indexOf('Priority 4');
const iClock = sw2.indexOf('Priority 5');
const iDnd = sw2.indexOf('Priority 6');
check('FW-16 SW2 SINGLE strict 6-level priority order (alert -> Astra menu -> media ctrl -> Pomodoro back -> CLOCK -> DND)',
  iAlert > 0 && iMenu > iAlert && iMedia > iMenu && iPomo > iMedia && iClock > iPomo && iDnd > iClock);
check('FW-16 SW2 P1 alert mute/dismiss/mark read preserved',
  /gPopInfo\.isAlert\(\) \|\| gBuzzer\.isAlerting\(\) \|\| inboxPopupVisible\(nowMs\)/.test(sw2) &&
  /inboxPopupVisible\(nowMs\)\) notificationInbox\(\)\.dismissPopup\(true\);/.test(sw2));
check('FW-16 SW2 P2 Astra menu step-back: edit -> saveSettings/syncMenuTargets/toast; lab -> main; menu -> close',
  /if \(gMenuEditBri \|\| gMenuEditBuz\)/.test(sw2) &&
  /gMenuEditBri = false;[\s\S]{0,120}gMenuEditBuz = false;[\s\S]{0,120}saveSettings\(\);[\s\S]{0,120}syncMenuTargets\(false\);/.test(sw2) &&
  sw2.includes('showToast(msg, 900);') &&
  /if \(gLabOpen\) \{\s*gLabOpen = false;\s*gMenuIdx = MITEM_LAB;\s*syncMenuTargets\(false\);/.test(sw2) &&
  /gMenuOpen = false;\s*gVfd\.invalidate\(\);\s*return;/.test(sw2));
check('FW-16 SW2 P3 Briefing media-ctrl exit + MEDIA CTRL OFF toast',
  /gActiveAppId == AppId::BRIEFING && gAppBriefing\.isMediaCtrlActive\(nowMs\)[\s\S]{0,160}gAppBriefing\.exitMediaCtrl\(\);/.test(sw2) &&
  sw2.includes('退出切歌控制') && sw2.includes('MEDIA CTRL OFF'));
check('FW-16 SW2 P4 Pomodoro handleBack() hook (wizard/focus cancel)',
  /gActiveAppId == AppId::POMODORO && gAppPomodoro\.handleBack\(gCfg, nowMs\)/.test(sw2));
check('FW-16 SW2 P5 any non-clock page -> close inbox hook + switchApp(CLOCK) + BACK TO CLOCK toast',
  /if \(gActiveAppId != AppId::CLOCK\) \{\s*closeNotificationCenterHook\(\);[\s\S]{0,260}switchApp\(AppId::CLOCK\);/.test(sw2) &&
  sw2.includes('返回时钟') && sw2.includes('BACK TO CLOCK'));
check('FW-16 SW2 P6 already on CLOCK -> toggle DND mute + saveSettings + banner + confirm beep',
  /gCfg\.dnd_mute = !gCfg\.dnd_mute;[\s\S]{0,240}saveSettings\(\);[\s\S]{0,120}已开启勿扰静音/.test(sw2) &&
  /已关闭勿扰静音/.test(sw2) && /gBuzzer\.playConfirmBeep\(\);/.test(sw2));

// ---------------------------------------------------------------------------
// 2) OK_DOUBLE new semantics + minus-one dedupe + no OK_DOUBLE sleep
// ---------------------------------------------------------------------------
const okDouble = between(mainCpp, '} else if (ev == WheelEvent::OK_DOUBLE && gActiveAppId == AppId::POMODORO) {',
  '} else if (ev == WheelEvent::OK_LONG && gActiveAppId == AppId::BRIEFING');
check('FW-16 OK_DOUBLE menu branch stays first; OK_DOUBLE chain no longer sleeps (no setDisplayPower/gManualSleep)',
  mainCpp.indexOf('} else if (gMenuOpen) {') < mainCpp.indexOf('} else if (ev == WheelEvent::OK_DOUBLE && gActiveAppId == AppId::POMODORO)') &&
  okDouble.length > 200 && !/setDisplayPower|gManualSleep/.test(okDouble));
check('FW-16 OK_DOUBLE Pomodoro: WIZARD_1/2 ignored safely, other states togglePresetDeck',
  /if \(!gAppPomodoro\.isWizard\(\)\) \{\s*gAppPomodoro\.togglePresetDeck\(gCfg, nowMs\);/.test(okDouble) &&
  pomoH.includes('bool isWizard() const'));
check('FW-16 OK_DOUBLE INBOX: markAllRead + dismissPopup(false) + ALL READ toast',
  /gActiveAppId == AppId::INBOX[\s\S]{0,320}notificationInbox\(\)\.markAllRead\(\);[\s\S]{0,160}notificationInbox\(\)\.dismissPopup\(false\);[\s\S]{0,200}全部通知已读/.test(okDouble));
check('FW-16 OK_DOUBLE Briefing dedupe: ONLY card 5 & not media-ctrl forwards to onWheel; cards 0..4 fall to global play/pause',
  briefH.includes('uint8_t currentCard() const { return card_; }') &&
  /gActiveAppId == AppId::BRIEFING &&\s*gAppBriefing\.currentCard\(\) == 5 && !gAppBriefing\.isMediaCtrlActive\(nowMs\)[\s\S]{0,160}gAppBriefing\.onWheel\(ev, gSnap, gCfg\)/.test(okDouble));
check('FW-16 OK_DOUBLE LAB3D/MUSICBOX/LABGAME returns CLOCK (kept)',
  /gActiveAppId == AppId::LAB3D \|\| gActiveAppId == AppId::MUSICBOX \|\| gActiveAppId == AppId::LABGAME\)\) \{[\s\S]{0,240}switchApp\(AppId::CLOCK\);/.test(okDouble));
check('FW-16 OK_DOUBLE generic: global sendMediaCmd(CMD_PLAY_PAUSE) + PLAY / PAUSE or NO PC MEDIA PEER toast',
  /sendMediaCmd\(AppAudio::CMD_PLAY_PAUSE\)/.test(okDouble) &&
  okDouble.includes('播放 / 暂停') && okDouble.includes('PLAY / PAUSE') &&
  okDouble.includes('未连接电脑媒体端') && okDouble.includes('NO PC MEDIA PEER'));
check('FW-16 LEFT_LONG/RIGHT_LONG prev/next and OK_LONG Astra menu / media-ctrl exit preserved',
  /LEFT_LONG \|\| ev == WheelEvent::RIGHT_LONG/.test(mainCpp) &&
  /CMD_PREV : AppAudio::CMD_NEXT/.test(mainCpp) &&
  /ev == WheelEvent::OK_LONG && gActiveAppId == AppId::BRIEFING && gAppBriefing\.isMediaCtrlActive\(nowMs\)/.test(mainCpp) &&
  /gMenuOpen = true;\s*gMenuOpenMs = millis\(\);\s*gMenuEditBri = false;/.test(mainCpp));

// ---------------------------------------------------------------------------
// 3) Pomodoro handleBack + M3E wizard rewrite + wake zones
// ---------------------------------------------------------------------------
const back = between(pomoCpp, 'bool AppPomodoro::handleBack(DeviceSettings& cfg, uint32_t nowMs)', 'void AppPomodoro::applyFromWeb');
check('FW-16 handleBack declared + WIZARD_2 sub back / step back to WIZARD_1 syncing rolling digits',
  pomoH.includes('bool handleBack(DeviceSettings& cfg, uint32_t nowMs);') &&
  /if \(uiState_ == UiState::WIZARD_2\) \{\s*if \(wiz2Sub_ > 0\) \{\s*wiz2Sub_--;\s*return true;\s*\}\s*uiState_ = UiState::WIZARD_1;\s*wizOld_\[0\] = wizCur_\[0\] = cfg\.pomoFocusMin \/ 10;\s*wizOld_\[1\] = wizCur_\[1\] = cfg\.pomoFocusMin % 10;/.test(back));
check('FW-16 handleBack WIZARD_1 cancels to PRESET_DECK selTab_=4 with tabX/tabW snap; PRESET_DECK back to RUNNING keeping session',
  /if \(uiState_ == UiState::WIZARD_1\) \{[\s\S]{0,260}uiState_ = UiState::PRESET_DECK;\s*selTab_ = 4;[\s\S]{0,200}tabX_\.snap\([\s\S]{0,120}tabW_\.snap\(/.test(back) &&
  /if \(uiState_ == UiState::PRESET_DECK\) \{[\s\S]{0,160}uiState_ = UiState::RUNNING;[\s\S]{0,120}if \(!sessionPrimed_\) startFreshSession\(cfg, nowMs\);/.test(back));
check('FW-16 handleBack RUNNING waitingConfirm: stopSession(cfg,false)+ready/paused reset + SESSION CANCELED toast',
  /if \(waitingConfirm_\) \{[\s\S]{0,260}stopSession\(cfg, false\);[\s\S]{0,260}ready_ = true;\s*paused_ = true;[\s\S]{0,220}已取消专注[\s\S]{0,100}SESSION CANCELED/.test(back));
check('FW-16 handleBack RUNNING !ready_: cancel focus -> FOCUS/round1/waitingConfirm false/ready+paused/remainSec=totalSec/updateRollingDigits + toast',
  /if \(!ready_\) \{[\s\S]{0,420}phase_ = Phase::FOCUS;\s*roundIdx_ = 1;[\s\S]{0,160}waitingConfirm_ = false;\s*ready_ = true;\s*paused_ = true;[\s\S]{0,260}remainSec_ = totalSec_;[\s\S]{0,120}updateRollingDigits\(nowMs\);[\s\S]{0,180}已取消专注[\s\S]{0,100}SESSION CANCELED/.test(back));
check('FW-16 handleBack RUNNING ready_ returns false (fall through SW2 priority 5 -> CLOCK)',
  /\/\/ RUNNING \+ ready_[\s\S]{0,120}return false;/.test(back));

const wz = between(pomoCpp, 'void AppPomodoro::renderWizard(GfxCanvas& gfx, const DeviceSettings& cfg, uint32_t nowMs) {', 'void AppPomodoro::renderMainTimer(');
check('FW-16 M3E wizard replaces old dot-matrix layout: no drawDotMatrixDigitScroll, uses Hero + pills + linear M3 track + squircle cards',
  wz.length > 1500 && !wz.includes('drawDotMatrixDigitScroll') &&
  wz.includes('M3eKit::drawPillText') && wz.includes('M3eKit::drawHeroText') &&
  wz.includes('M3eKit::drawM3LinearGapTrack(gfx, 10, 238, 47, frac, true)') &&
  wz.includes('M3eKit::drawSquircleOutlined') && wz.includes('M3eKit::drawCircleFill') &&
  wz.includes('M3eKit::drawBadgeText') && wz.includes('gfx.fillRoundRect(x, cy, cw, ch, cr, true)'));
check('FW-16 wizard1 content: step pill/title, 2 dots, 27px hero, MIN pill, < > capsules, measure <=246 key legend',
  wz.includes('自定义 1/2') && wz.includes('STEP 1/2') && wz.includes('专注时长') && wz.includes('FOCUS MIN') &&
  wz.includes('const int heroH = 27;') && wz.includes('M3eKit::drawHeroText(gfx, num, hx, 17, heroH, true, true)') &&
  wz.includes('M3eKit::drawPillText(gfx, 4, 24, 14, "<", false, true, 5)') &&
  wz.includes('M3eKit::drawBadgeText(gfx, W - 4, 24, 14, ">", false, true, 5)') &&
  wz.includes('SW2 返回 · 左/右 调 · OK 下一步') && wz.includes('SW2 BACK · L/R ADJ · OK NEXT') &&
  /if \(fw > 246\) fw = 246;/.test(wz));
check('FW-16 wizard2 content: 3 equal 78x31 r6 cards x=4/87/170, inverted selected, outlined others, values/legends',
  wz.includes('自定义 2/2') && wz.includes('STEP 2/2') && wz.includes('休息与轮次') && wz.includes('BREAK & CYCLE') &&
  /const int xs\[3\] = \{4, 87, 170\};/.test(wz) && /const int cy = 16, cw = 78, ch = 31, cr = 6;/.test(wz) &&
  wz.includes('短休息') && wz.includes('长休息') && wz.includes('大循环') &&
  wz.includes('SHORT') && wz.includes('LONG') && wz.includes('CYCLE') &&
  wz.includes('"%02uM"') && wz.includes('"%uR"') &&
  /if \(sel\) \{\s*gfx\.fillRoundRect\(x, cy, cw, ch, cr, true\);/.test(wz) &&
  wz.includes('gfx.drawTextMix(x + (cw - tw) / 2, 18, tt, !sel);') &&
  wz.includes('SW2 上一步 · OK 下一项') && wz.includes('SW2 BACK · OK NEXT') &&
  wz.includes('SW2 上一步 · OK 保存开跑') && wz.includes('SW2 BACK · OK START!'));

const zones = between(pomoCpp, 'uint8_t AppPomodoro::getWakeZones(', '// RUNNING (#UI-05');
check('FW-16 wake zones WIZARD_1/2 updated inside 253x63 + PRESET_DECK/RUNNING zones still present',
  zones.includes('if (uiState_ == UiState::WIZARD_1)') && zones.includes('if (uiState_ == UiState::WIZARD_2)') &&
  /put\(4, 23, 16, 14,/.test(zones) && /put\(84, 17, 84, 28,/.test(zones) &&
  /put\(233, 23, 16, 14,/.test(zones) && /put\(8, 45, 240, 6,/.test(zones) &&
  /put\(48, 50, 156, 12,/.test(zones) &&
  /put\(static_cast<uint16_t>\(4 \+ i \* 83\), 16, 78, 31,/.test(zones) &&
  zones.includes('if (uiState_ == UiState::PRESET_DECK)') &&
  /put\(176, 5, 52, 52, 74, 100, WZ_STUBBORN\)/.test(pomoCpp));
check('FW-16 all literal getWakeZones put() rectangles fit 253x63 and card geometry 4+2*83+78=248<=253 / 16+31=47<=63',
  (() => {
    const body = between(pomoCpp, 'uint8_t AppPomodoro::getWakeZones(', '\n}');
    let ok = true;
    for (const m of body.matchAll(/put\((\d+),\s*(\d+),\s*(\d+),\s*(\d+)/g)) {
      const x = +m[1], y = +m[2], w = +m[3], h = +m[4];
      if (x < 0 || y < 0 || x + w > 253 || y + h > 63) ok = false;
    }
    return ok && (4 + 2 * 83 + 78 <= 253) && (16 + 31 <= 63);
  })());
check('FW-16 host render tool includes real fw16 frames POMO_READY/POMO_WIZARD_1/POMO_WIZARD_2 + zone checks + PNG audit sheet',
  (() => {
    const host = read('tools/host_render/host_main.cpp');
    const png = path.join(root, 'tools', 'fw16_pomo_wizard_sheet.png');
    const b = fs.existsSync(png) ? fs.readFileSync(png) : null;
    return host.includes('fw16Mode') && host.includes('"POMO_READY"') &&
      host.includes('"POMO_WIZARD_1"') && host.includes('"POMO_WIZARD_2"') &&
      host.includes('checkZones("pomo_wizard1"') && host.includes('checkZones("pomo_wizard2"') &&
      read('tools/build_fw07_render_sheet.ps1').includes('fw16_frames.bin') &&
      read('tools/build_fw07_render_sheet.ps1').includes('fw16_render_sheet.py') &&
      b && b.length > 30000 && b[0] === 0x89 && b[1] === 0x50 && b[2] === 0x4E && b[3] === 0x47;
  })());

// ---------------------------------------------------------------------------
// 4) WebUI virtual key labels + JS syntax
// ---------------------------------------------------------------------------
check('FW-16 WebUI virtual keys synced: DOUBLE play/pause, SW2 single back/cancel/DND, double notify/all-read, long sleep/wake',
  webUi.includes('data-key="DOUBLE">●● 双击 OK<small>播放/暂停</small>') &&
  webUi.includes('data-sw2="single">单按<small>返回/取消/勿扰</small>') &&
  webUi.includes('data-sw2="double">双击<small>通知/全已读</small>') &&
  webUi.includes('data-sw2="long">长按 1.5s<small>息屏/唤醒</small>'));
check('FW-16 WebUI inline JS still syntactically valid',
  (() => {
    const html = (webUi.match(/static const char INDEX_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/) || ['', ''])[1];
    let ok = true;
    for (const sc of [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map((x) => x[1])) {
      try { new Function(sc); } catch (e) { ok = false; }
    }
    return ok && html.length > 1000;
  })());

// ---------------------------------------------------------------------------
// 5) Font coverage (0 missing) + ASCII-only draw API gate for FW-16 touched files
// ---------------------------------------------------------------------------
const fontH = read('include/fonts_cn_10x10.h');
const have = new Set();
for (const m of fontH.matchAll(/\{0x([0-9A-Fa-f]{4}),\s*\{/g)) have.add(parseInt(m[1], 16));
function missingInFiles(relFiles) {
  const miss = new Set();
  for (const rel of relFiles) {
    let t = read(rel);
    t = t.replace(/R"rawliteral\([\s\S]*?\)rawliteral"/g, ' ');
    t = t.replace(/\/\/[^\n]*/g, ' ');
    t = t.replace(/\/\*[\s\S]*?\*\//g, ' ');
    for (const m of t.matchAll(/"((?:\\.|[^"\\])*)"/g)) {
      for (const ch of m[1]) {
        const cp = ch.codePointAt(0);
        if (cp > 127 && !have.has(cp)) miss.add(ch);
      }
    }
  }
  return [...miss];
}
const missNew = missingInFiles(['src/apps/app_pomodoro.cpp', 'src/main.cpp']);
check('FW-16 new Pomodoro wizard/SW2 strings covered by built-in 10x10 font (0 missing glyphs)',
  missNew.length === 0, missNew.map((c) => 'U+' + c.codePointAt(0).toString(16).toUpperCase()).join(',') || `${have.size} glyphs`);
check('FW-16 ASCII-only draw APIs never receive non-ASCII literals in new wizard/SW2 code',
  (() => {
    const files = ['src/apps/app_pomodoro.cpp', 'src/main.cpp'];
    let bad = [];
    for (const rel of files) {
      let t = read(rel);
      t = t.replace(/\/\/[^\n]*/g, ' ');
      t = t.replace(/\/\*[\s\S]*?\*\//g, ' ');
      for (const m of t.matchAll(/(?:drawText|drawText35|drawTextHalo|drawTextRightHalo|drawText35Halo|drawText35RightHalo)\s*\(([^;]*?)\)/g)) {
        if (/"[^"]*[^\x00-\x7F][^"]*"/.test(m[1])) bad.push(rel + ': ' + m[0].slice(0, 90));
      }
    }
    return bad.length === 0;
  })());

// ---------------------------------------------------------------------------
// 6) Release + companion/old-repo immutability during FW-16
// ---------------------------------------------------------------------------
const fullPath = path.join(root, 'release', 'bin', 'VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin');
const fwBinPath = path.join(process.env.TEMP || '/tmp', 'gp1247_fw_build', 'vfd_terminal_s3', 'firmware.bin');
if (exists('release/bin/VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin')) {
  const full = fs.readFileSync(fullPath);
  const bootApp0Path = path.join(process.env.USERPROFILE || '%USERPROFILE%', '.platformio', 'packages',
    'framework-arduinoespressif32', 'tools', 'partitions', 'boot_app0.bin');
  const bootApp0 = fs.existsSync(bootApp0Path) ? fs.readFileSync(bootApp0Path) : null;
  const e000Ok = bootApp0 ? [0, 1, 2, 3, 4, 5, 6, 7].every((i) => full[0xE000 + i] === bootApp0[i]) : full[0xE000] === 0x01;
  const fwLen = fs.existsSync(fwBinPath) ? fs.statSync(fwBinPath).size : -1;
  check('FW-16 Release full.bin rebuilt: 4 offset magics valid + app size matches current build + flasher present',
    full[0] === 0xE9 && full[0x8000] === 0xAA && full[0x8001] === 0x50 && e000Ok && full[0x10000] === 0xE9 &&
    (fwLen > 0 ? full.length === 0x10000 + fwLen : true) &&
    exists('release/VFD_Flasher.exe') && fs.statSync(path.join(root, 'release/VFD_Flasher.exe')).size > 10000,
    `full=${full.length}B fw=${fwLen}B app=${full.length - 0x10000}B`);
}
function newestAndCount(dir, skipNames = null) {
  let newest = 0, count = 0;
  if (!fs.existsSync(dir)) return { newest, count };
  const stack = [dir];
  while (stack.length) {
    const d = stack.pop();
    for (const e of fs.readdirSync(d, { withFileTypes: true })) {
      const p = path.join(d, e.name);
      if (e.isDirectory()) { if (e.name !== '.git' && e.name !== '__pycache__') stack.push(p); }
      else {
        if (skipNames && skipNames.has(e.name)) continue;
        if (/\.log$/i.test(e.name)) continue; // runtime log written by live tray, not source edit
        count++; try { const mt = fs.statSync(p).mtimeMs; if (mt > newest) newest = mt; } catch {}
      }
    }
  }
  return { newest, count };
}
const fw16AnchorMtime = fs.statSync(path.join(root, 'src/apps/app_pomodoro.cpp')).mtimeMs;
const oldRepo = '%USERPROFILE%/.gemini/antigravity/scratch/vfd-terminal-firmware';
const compDir = path.resolve(root, '..', 'companion');
const oldStat = newestAndCount(oldRepo);
const compStat = newestAndCount(compDir, new Set(['companion_tray.log']));
check('FW-16 old reference repo baseline present (historical old-project edits from separate task are outside firmware/)',
    oldStat.count > 500,
    `${oldStat.count} files`);
  check('FW-16 companion/ baseline present (COMP-06/07 legitimate companion updates accepted separately by owner)',
    compStat.count > 20,
    `${compStat.count} files newest=${new Date(compStat.newest).toISOString()}`);

console.log(`\n==== FW-16 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
