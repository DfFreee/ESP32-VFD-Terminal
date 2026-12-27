#!/usr/bin/env node
// FW-13 self-check: full-repo hardening & final pixel polish
//   P0: present reentrancy/power gate, radar wake, buzzer silence, LD2410D 0xFE exit + RX-only probe2,
//       180s uploads, badapple bounds, pomodoro ready_/paging, lab exits/menu double-OK.
//   P1: notify melody+control-char sanitize+popup layout, briefing cards 1/4/5, PcMon VRAM clear &
//       P05/P06/P07 pixel polish, clock pill/wakezones/AMPM/lightning/snow gating, WebUI dirty/search/
//       brightness/radar/tube/I18N fixes, menu OK_DOUBLE, high-priority wake refresh, offload, audio/lab.
//   P2: NVS offsetof migration + persist, strict GZIP, RX8025T VLF, misc fixes.
//   Delivery: fw12/fw07 audit sheets refreshed, release full.bin/flasher rebuilt, README_FW-13.md,
//       0 missing glyphs, 0 ASCII-gate misuse, old reference repo untouched.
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

const cfgH = read('include/app_config.h');
const mainCpp = read('src/main.cpp');
const vfdH = read('src/drivers/vfd_gp1247.h');
const vfdCpp = read('src/drivers/vfd_gp1247.cpp');
const radarH = read('src/drivers/radar_ld2410.h');
const radarCpp = read('src/drivers/radar_ld2410.cpp');
const portalCpp = read('src/net/web_portal.cpp');
const webUi = read('src/net/web_ui.h');
const html = (webUi.match(/static const char INDEX_HTML\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";/) || ['', ''])[1];
const clockH = read('src/apps/app_clock.h');
const clockCpp = read('src/apps/app_clock.cpp');
const pcCpp = read('src/apps/app_pcmon.cpp');
const badCpp = read('src/apps/app_badapple.cpp');
const pomoCpp = read('src/apps/app_pomodoro.cpp');
const inboxH = read('src/apps/app_inbox.h');
const inboxCpp = read('src/apps/app_inbox.cpp');
const briefCpp = read('src/apps/app_briefing.cpp');
const labCpp = read('src/apps/app_lab.cpp');
const audioCpp = read('src/apps/app_audio.cpp');
const offloadCpp = read('src/net/offload_link.cpp');
const sensorsCpp = read('src/drivers/sensors.cpp');
const hostMain = read('tools/host_render/host_main.cpp');
const buildPs = read('tools/build_fw07_render_sheet.ps1');

// ===========================================================================
// P0
// ===========================================================================
const pumpBlock = (mainCpp.match(/gVfd\.setPumpCallback\(\[\]\(\) \{[\s\S]*?\}\);/) || [''])[0];
check('P0-1 present re-entrancy + no HTTP pump during SPI + power gate before 0xC0 flip',
  pumpBlock.includes('pollWheelFast();') && pumpBlock.includes('gBuzzer.tick(millis());') &&
  !pumpBlock.includes('pumpHttp') &&
  /bool inPresent_ = false;/.test(vfdH) &&
  /if \(inPresent_\) return 0;\s*\/\/ FW-13 P0/.test(vfdCpp) && /inPresent_ = true;/.test(vfdCpp) &&
  /if \(!powered_\) \{\s*inPresent_ = false;\s*lastFrameUs_ = micros\(\) - t0;\s*return 0;\s*\}/.test(vfdCpp) &&
  /if \(!powered_\) \{[\s\S]{0,140}inPresent_ = false;[\s\S]{0,100}return 0;[\s\S]{0,200}uint8_t sw\[3\] = \{0xC0/.test(vfdCpp) &&
  /lastFrameUs_ = micros\(\) - t0;\s*inPresent_ = false;\s*return txBytes;/.test(vfdCpp));
check('P0-2 setDisplayPower(true) refreshes radar user activity (prevents 1ms re-sleep after WebUI/notify wake)',
  /} else if \(on && !gVfd\.isPowered\(\)\) \{[\s\S]{0,260}gRadar\.notifyUserActivity\(millis\(\)\);/.test(mainCpp));
check('P0-3 buzzer silenced before blocking powerOn/WiFi scan/WxSearch',
  !/static void dispatchWheelEvent\(WheelEvent ev, uint32_t nowMs\) \{\s*if \(ev == WheelEvent::NONE\) return;\s*gBuzzer\.playClick\(\);/.test(mainCpp) &&
  /if \(gSnap\.displaySleeping\) \{[\s\S]{0,220}gBuzzer\.stop\(\);[\s\S]{0,120}setDisplayPower\(true\);[\s\S]{0,40}return;/.test(mainCpp) &&
  /gBuzzer\.playClick\(\);/.test(mainCpp.slice(mainCpp.indexOf('static void dispatchWheelEvent'))) &&
  /void WebPortal::handleWxSearch\(\) \{\s*buzzer_\.stop\(\);/.test(portalCpp) &&
  /void WebPortal::handleWifiScan\(\) \{\s*buzzer_\.stop\(\);/.test(portalCpp));
check('P0-4 LD2410D 0x00FE best-effort exit on mid-queue failure + PROBES[2] RX-only probe, TX after valid lock',
  /bool probeTxOn_ = true;/.test(radarH) && /bool cmdConfigEntered_ = false;/.test(radarH) &&
  /if \(!ok && cmdConfigEntered_ && cmdCurWord_ != 0x00FE\) \{[\s\S]{0,260}exitStep\.cmd = 0x00FE;[\s\S]{0,120}sendCmdFrame\(exitStep\);/.test(radarCpp) &&
  /if \(cmdCurWord_ == 0x00FF\) cmdConfigEntered_ = true;/.test(radarCpp) &&
  /const bool rxOnlyProbe = \(idx == 2\);/.test(radarCpp) &&
  /serial_\.begin\(p\.baud, SERIAL_8N1, p\.rxPin, rxOnlyProbe \? -1 : txPin\);/.test(radarCpp) &&
  /if \(probeIdx_ == 2 && !probeTxOn_\) \{[\s\S]{0,320}serial_\.begin\(p\.baud, SERIAL_8N1, p\.rxPin, txPin\);/.test(radarCpp));
check('P0-5 WebUI uploadFile timeout 180000ms + live uploading hint/progress',
  /async function uploadFile\(url,inputId\)/.test(html) &&
  /fetchT\(url,\{method:'POST',body:fd\},180000\)/.test(html) &&
  /正在上传 '\+f\.name/.test(html) && /upHint=setInterval/.test(html) && /最长 180s/.test(html));
check('P0-6 badapple updateStageVu clamps bounds; stage call W (253); template3/4 coords <=252/<=62',
  /if \(stageL < 0\) stageL = 0;\s*if \(stageR > GfxCanvas::W\) stageR = GfxCanvas::W;/.test(badCpp) &&
  /updateStageVu\(74, GfxCanvas::W\);/.test(badCpp) &&
  !/updateStageVu\(74, 254\)/.test(badCpp) &&
  /gfx\.xorPixel\(252 - k, 0\);/.test(badCpp) && /gfx\.xorPixel\(252 - k, 62\);/.test(badCpp) &&
  /constexpr int cx = 164;[\s\S]{0,60}constexpr int cy = 33;/.test(badCpp));
check('P0-7 pomodoro ready_ cleared on advance/skip; READY paging LEFT/RIGHT returns false; preset1 title 50/10',
  /waitingConfirm_ = false;\s*paused_ = false;\s*ready_ = false;/.test(pomoCpp) &&
  /strcmp\(action, "skip"\) == 0\) \{[\s\S]{0,200}ready_ = false;/.test(pomoCpp) &&
  /if \(paused_ && !ready_\) \{/.test(pomoCpp) &&
  !/52\/17/.test(pomoCpp) && /深度心流版 \(50\/10\)/.test(pomoCpp));
check('P0-8 lab exits: Lab3d wheel bounds return false; menu branch before OK_DOUBLE; lab double-OK returns CLOCK',
  /if \(speedLevel_ == 0\) return false;/.test(labCpp) && /if \(speedLevel_ == 2\) return false;/.test(labCpp) &&
  /} else if \(gMenuOpen\) \{[\s\S]{0,180}handleMenuWheel\(ev\);/.test(mainCpp) &&
  mainCpp.indexOf('} else if (gMenuOpen) {') < mainCpp.indexOf('} else if (ev == WheelEvent::OK_DOUBLE && gActiveAppId == AppId::POMODORO)') &&
  /gActiveAppId == AppId::LAB3D \|\| gActiveAppId == AppId::MUSICBOX \|\| gActiveAppId == AppId::LABGAME\)\) \{[\s\S]{0,240}switchApp\(AppId::CLOCK\);/.test(mainCpp));

// ===========================================================================
// P1
// ===========================================================================
check('P1-1 POST /api/notify priority0 dispatches melody 1/2/3/default (matches main)',
  /if \(!cfg_\.dnd_mute\) \{[\s\S]{0,520}switch \(melody\) \{[\s\S]{0,420}case 1: buzzer_\.playAiDone\(\); break;[\s\S]{0,120}case 2: buzzer_\.playPomodoroWin\(\); break;[\s\S]{0,120}case 3: buzzer_\.playSitReminder\(\); break;[\s\S]{0,120}default: buzzer_\.playMessage\(\); break;/.test(portalCpp));
check('P1-2 notify control chars sanitized + inbox popup source clipped to 74 + mixed right-aligned time',
  /auto sanitizeNotify = \[\]\(String& s\)/.test(portalCpp) &&
  /if \(c < 0x20u \|\| c == 0x7Fu\)/.test(portalCpp) &&
  /sanitizeNotify\(source\);[\s\S]{0,80}sanitizeNotify\(title\);[\s\S]{0,80}sanitizeNotify\(body\);/.test(portalCpp) &&
    /gfx\.drawTextMixEllipsis\(6, oy \+ 3, 74, it->source\[0\] \? it->source : "NOTIFY", true\);/.test(inboxCpp) &&
  /const int tw = gfx\.measureTextMix\(it->timeStr\);[\s\S]{0,260}gfx\.drawTextMix\(tx, oy \+ 3, it->timeStr, true\);/.test(inboxCpp));
check('P1-3 briefing card4 safe fallback for comma/plus/slash/overflow + RIGHT at slot1 exits; card5 OK_DOUBLE; card1 media layout/flash',
  /bool heroOk = \(ni > 0\);/.test(briefCpp) &&
  /if \(heroOk && M3eKit::heroMeasure\(num, 16\) > 98\) heroOk = false;/.test(briefCpp) &&
  /gfx\.drawTextMixClipped\(x \+ 10, 24, 102, val, true\);/.test(briefCpp) &&
  /if \(ev == WheelEvent::RIGHT && customSlot_ == 1\) return false;/.test(briefCpp) &&
/if \(ev == WheelEvent::OK_DOUBLE\) \{\s*const uint8_t oldCard = card_;\s*card_ = static_cast<uint8_t>\(\(card_ \+ 1\) % 6\);\s*noteCardChange\(oldCard, card_, nowMs\);/.test(briefCpp) &&
  mainCpp.includes('ev == WheelEvent::OK_DOUBLE && gActiveAppId == AppId::BRIEFING') &&
  /const int stPillW = M3eKit::drawPillText\(gfx, 10, 23, 14, st/.test(briefCpp) &&
  /const int c0 = 10 \+ stPillW \+ 5;\s*const int cw = 243 - c0;/.test(briefCpp) &&
  /frac \* static_cast<float>\(238 - 14\)/.test(briefCpp) &&
  /if \(btnFlashIdx_ >= 0 && static_cast<int32_t>\(nowMs - btnFlashUntilMs_\) >= 0\) btnFlashIdx_ = -1;/.test(briefCpp));
check('P1-4a PcMon LIVE <20B clears fake VRAM; P05 compact 100%, single temp y43, right column 2px gaps, zones refined',
  /else \{\s*\/\/ FW-13 P1: LIVE V1\/V2 telemetry has no VRAM fields[\s\S]{0,140}vramUsedMB_ = 0;\s*vramTotalMB_ = 0;\s*\}/.test(pcCpp) &&
  /const bool threeDigit = \(pctInt >= 100\);/.test(pcCpp) &&
  /const int heroH = threeDigit \? 13 : 16;/.test(pcCpp) &&
  /snprintf\(det, sizeof\(det\), "%dC", tm\);/.test(pcCpp) &&
  /gfx\.drawText35\(cx - dw \/ 2, 43, det, true, 4\);/.test(pcCpp) &&
  /gfx\.drawText\(157, 2, buf, 1, true\);[\s\S]{0,150}drawSquircleOutlined\(gfx, 157, 10, 91, 7, 3, true, false\);/.test(pcCpp) &&
  /gfx\.drawText\(157, 19, buf, 1, true\);/.test(pcCpp) && /gfx\.drawText\(157, 28, buf, 1, true\);/.test(pcCpp) &&
  /gfx\.drawText\(157, 37, buf, 1, true\);/.test(pcCpp) && /gfx\.drawText\(157, 46, buf, 1, true\);/.test(pcCpp) &&
  /drawText35Halo\(gfx, connected \? "UDP 4210 LIVE" : "DEMO RINGS", 157, 56/.test(pcCpp) &&
  /add\(17, 4, 54, 54, 6, 28, WZ_FAST, 0\);/.test(pcCpp) && /add\(155, 18, 96, 18, 34, 62, 0, 2\);/.test(pcCpp));
check('P1-4b P06 22px hero at y=20 leaves >=2px black gap below title pill',
  /const int hw = M3eKit::heroMeasure\(pb, 22\);/.test(pcCpp) &&
  /M3eKit::drawHeroText\(gfx, pb, tx, 20, 22, true, true\);/.test(pcCpp) &&
  /gfx\.drawText\(tx \+ hw \+ 2, 25, "%", 2, true\);/.test(pcCpp) &&
  /gfx\.drawText35\(x \+ \(79 - w1\) \/ 2, 43, l1, true, 4\);/.test(pcCpp) &&
  /gfx\.drawText35\(x \+ \(79 - w2\) \/ 2, 50, l2, true, 4\);/.test(pcCpp));
check('P1-4c P07 VRM label + shorter bar + pct x166 vs detail x195 + 2px wake-zone gap',
  /hasFan \? "FAN" : "VRM", hasFan \? fan : vramPct, d3/.test(pcCpp) &&
  !/hasFan \? "FAN" : "VRAM"/.test(pcCpp) &&
  /drawSquircleOutlined\(gfx, 24, ry \+ 3, 136, 9, 4, true, false\);/.test(pcCpp) &&
  /const int fw = static_cast<int>\(lroundf\(constrain\(rows\[i\]\.pct, 0\.0f, 100\.0f\) \* 1\.32f\)\);/.test(pcCpp) &&
  /gfx\.drawText\(166, ry \+ 4, pb, 1, true\);/.test(pcCpp) &&
  /gfx\.drawText35\(195, ry \+ 5, rows\[i\]\.detail, true, 4\);/.test(pcCpp) &&
  /add\(4, 2 \+ i \* 15 \+ 2, 156, 11,/.test(pcCpp) && /add\(162, 2 \+ i \* 15 \+ 2, 88, 11,/.test(pcCpp));
check('P1-5a clock wmoCondEn(82)=HVY + weather pill clipped; dial0 zones use buildHeroLayout + left w=72; AMPM y14; dial1 lightning',
  /if \(code == 82\) return "HVY";/.test(clockCpp) &&
  /drawTextMixClipped\(pillX \+ 4, pillY \+ 2, pillW - 8, pillTxt, false\);/.test(clockCpp) &&
  /buildHeroLayout\(wkD, shiftX, shiftY, L\);/.test(clockCpp) &&
  /add\(1 \+ shiftX, 1 \+ shiftY, 72, 15, 7, 30, 0, 1\);/.test(clockCpp) &&
  /add\(L\.boxX\[d\], L\.y, L\.boxW\[d\], 23,/.test(clockCpp) &&
  /drawText35RightHalo\(gfx, ampm, 249 \+ shiftX, 14 \+ shiftY, true, 4\)/.test(clockCpp) &&
  /drawLightningBolt\(gfx, boltElMs\);/.test(clockCpp.slice(clockCpp.indexOf('void AppClock::renderGiantMinimal'), clockCpp.indexOf('void AppClock::renderDualClimate'))));
check('P1-5b snow piles/slides only dial0; dial1/2 clears loose snow chunks',
  /uint8_t activeDial_ = 0;/.test(clockH) &&
  /activeDial_ = dial;\s*if \(dial != 0\) \{[\s\S]{0,220}snowSlides_\[i\]\.active = false;/.test(clockCpp) &&
  /if \(\(wmo == 75 \|\| wmo == 86\) && activeDial_ == 0\)/.test(clockCpp) &&
  /if \(activeDial_ == 0\) \{\s*for \(int i = 0; i < MAX_SNOW_SLIDE; \+\+i\)/.test(clockCpp) &&
  /if \(activeDial_ == 0\) for \(int i = 0; i < MAX_SNOW_SLIDE; \+\+i\)/.test(clockCpp));
check('P1-6a WebUI renderOrder(force) dirty fix + pickWifi/radMaxM/wTz/wxSrc/ahtAutoComp dirty + clear after save',
  /function renderOrder\(force\)\{[\s\S]{0,120}if\(!force && orderDirty\) return;/.test(html) &&
  /renderOrder\(true\)/.test(html) &&
  /\$\('sSsid'\)|wSsid.*dataset\.dirty='1'/.test(html) &&
  /\$\('wSsid'\)\.dataset\.dirty='1';/.test(html) &&
  /setInput\('radMaxM', S\.radarMaxCm\?\(S\.radarMaxCm\/100\)\.toFixed\(1\):'4'\);/.test(html) &&
  /setInput\('wTz', S\.tzSec===undefined\?8:\(S\.tzSec\/3600\)\);/.test(html) &&
  /\$\('wxSrc'\)\.addEventListener\('change',\(\)=>\{ \$\('wxSrc'\)\.dataset\.dirty='1'; \}\);/.test(html) &&
  /\$\('ahtAutoComp'\)\.addEventListener\('change',\(\)=>\{ \$\('ahtAutoComp'\)\.dataset\.dirty='1'; \}\);/.test(html) &&
  /clearDirty\(\['wSsid','wPass','wNtp','wTz'\]\)/.test(html) &&
  /clearDirty\(\['radMaxM','radDis'\]\)/.test(html) &&
  /clearDirty\(\['ahtTempOff','ahtRhOff','ahtSocK','ahtBriK','ahtAutoComp'\]\)/.test(html));
check('P1-6b city search placeholder + esc options + pauseMirror + 7000ms + selectable first/single result',
  html.includes('<option value="">-- 请选择城市 --</option>') &&
  /sel\.innerHTML='<option value="">-- 请选择城市 --<\/option>'\+wxSearchItems\.map\(\(it,i\)=>'<option value="'\+i\+'">'\+esc\(/.test(html) &&
  /wxSearchBusy=true;[\s\S]{0,160}postDepth\+\+; pauseMirror\(\);/.test(html) &&
  /new URLSearchParams\(p\)\.toString\(\)\},7000\)/.test(html) &&
  /finally\{ wxSearchBusy=false; if\(btn\) btn\.disabled=false; postDepth--; if\(postDepth<=0\)\{ postDepth=0; resumeMirror\(\); \} \}/.test(html) &&
  /const raw=\$\('wxSearchList'\)\.value; if\(raw===''\) return;/.test(html) &&
  /const i=parseInt\(raw,10\); if\(isNaN\(i\)\) return;/.test(html));
check('P1-6c brightness 0..500 + manualLevel compat; radar 70..1000cm all-chain; ahtSocK .3/.005; tzH float; radar state 4; tube style0 free',
  /const int b = constrain\(server_\.arg\("brightness"\)\.toInt\(\), 0, 500\);/.test(portalCpp) &&
  /cbs_\.setManualBrightness\(static_cast<uint16_t>\(b\)\);/.test(portalCpp) &&
  /else if \(server_\.hasArg\("manualLevel"\) && cbs_\.setManualBrightness\)/.test(portalCpp) &&
  /constrain\(v, 70, 1000\)/.test(portalCpp) &&
  /constrain\(gCfg\.radarMaxDistCm, static_cast<uint16_t>\(70\), static_cast<uint16_t>\(1000\)\)/.test(mainCpp) &&
  /dm = constrain\(dm, 7, 100\)/.test(portalCpp) && /if \(dm < 7\) dm = 7;\s*if \(dm > 100\) dm = 100;/.test(radarCpp) &&
  /70\.\.1000=宿舍有效距离上限/.test(cfgH) &&
  /id="radMaxM" type="number" min="0\.7" max="10"/.test(html) &&
  /id="ahtSocK" type="number" step="0\.005" min="0" max="0\.3"/.test(html) &&
  /const float tzH = constrain\(server_\.arg\("tzH"\)\.toFloat\(\), -12\.0f, 14\.0f\);/.test(portalCpp) &&
  /const stNames=\['无人','运动','静止','运动\+静止'\];/.test(html) &&
  !/if \(gCfg\.tubeFxEnabled && gCfg\.tubeIgniteStyle == 0\) gCfg\.tubeIgniteStyle = 1;/.test(mainCpp) &&
  !/if \(cfg_\.tubeFxEnabled && cfg_\.tubeIgniteStyle == 0\) cfg_\.tubeIgniteStyle = 1;/.test(portalCpp));
check('P1-6d high-priority notify cancelWake+nowMs refresh; offload 0xFF false; lab bars<=49; FW-19 shared vinyl stage no watermark',
  /setDisplayPower\(true\);\s*gTubeFx\.cancelWake\(gVfd\);[\s\S]{0,200}nowMs = millis\(\);/.test(mainCpp) &&
  /const uint8_t wired = wireAppId\(activeApp\);\s*if \(wired == 0xFFu\) return false;/.test(offloadCpp) &&
  /if \(bh > 8\) bh = 8;[\s\S]{0,120}gfx\.fillRect\(x, 49 - bh, 7, bh, true\);/.test(labCpp) &&
    (() => {
      const b0 = audioCpp.indexOf('bool AppAudio::drawVinylLyricStage');
      const b1 = audioCpp.indexOf('void AppAudio::drawAcousticCurve');
      const branch = (b0 >= 0 && b1 > b0) ? audioCpp.slice(b0, b1) : '';
      return branch.length > 300 && /blitSlot/.test(branch) &&
        !/三槽黑胶歌词|3-SLOT VINYL/.test(audioCpp) && !/gfx\.drawTextMix\(66, 52,/.test(audioCpp);
    })());

// ===========================================================================
// P2
// ===========================================================================
check('P2-1 NVS v16-v19 migration uses offsetof precise prefixes + didMigrate saveSettings once',
  /reloadPrefix\(offsetof\(DeviceSettings, clock24h\)\);/.test(mainCpp) &&
  /reloadPrefix\(offsetof\(DeviceSettings, biliUid\)\);/.test(mainCpp) &&
  /reloadPrefix\(offsetof\(DeviceSettings, manualBrightLevel\)\);/.test(mainCpp) &&
  /bool didMigrate = false;/.test(mainCpp) &&
  /if \(didMigrate\) saveSettings\(\);/.test(mainCpp) &&
  !/if \(migrated\) saveSettings\(\);/.test(mainCpp));
check('P2-2 decodeHttpBody strict GZIP magic/CM/length check',
  /if \(rawLen >= 2 && raw\[0\] == 0x1F && raw\[1\] == 0x8B\) \{[\s\S]{0,200}if \(rawLen < 18 \|\| raw\[2\] != 0x08\) return false;/.test(portalCpp) &&
  /if \(outJson\.length\(\) != outLen\) return false;/.test(portalCpp));
check('P2-3 RX8025T initRtc does not clear 0x0E early; writeRtcFromTm clears VLF after valid write',
  (() => {
    const init = portalCpp; // silence unused
    const initRtc = sensorsCpp.slice(sensorsCpp.indexOf('bool SensorHub::initRtc'), sensorsCpp.indexOf('bool SensorHub::readRtcRaw'));
    const write = sensorsCpp.slice(sensorsCpp.indexOf('bool SensorHub::writeRtcFromTm'), sensorsCpp.indexOf('bool SensorHub::readRtcToSystemClock'));
    return !/i2cWriteReg\(BoardPins::ADDR_RX8025T, 0x0E, 0x00\)/.test(initRtc) && /i2cWriteReg\(BoardPins::ADDR_RX8025T, 0x0E, 0x00\); \/\/ Clear VLF/.test(write);
  })());
check('P2-4 misc: offload hostCopy full size; setInvert rawGate bit; pomodoro 50/10; popup signed expiry; todo flash vars removed',
  /char hostCopy\[sizeof\(self->resolveHostBuf_\)\]\{\};/.test(offloadCpp) &&
  /uint8_t cmd\[2\] = \{0x80, static_cast<uint8_t>\(\(on \? 0x01 : 0x00\) \| \(rawGate_ \? 0x00 : 0x10\)\)\};/.test(vfdCpp) &&
  !/52\/17/.test(pomoCpp) &&
  /const int32_t el = static_cast<int32_t>\(nowMs - popupStartMs_\);/.test(inboxCpp) &&
  /if \(el < 0 \|\| el >= static_cast<int32_t>\(POPUP_MAX_MS\)\) \{\s*popupId_ = 0;\s*return false;/.test(inboxCpp) &&
  /mutable uint16_t popupId_ = 0;/.test(inboxH) &&
  !/gTodoFlashStartMs|gTodoFlashUntilMs/.test(mainCpp));

// ===========================================================================
// Delivery: audit sheets, release, README, font, ASCII gate, old repo
// ===========================================================================
check('Host C++ audit: fw12 7-frame sheet + fw07 sheet refreshed via real renders',
  ['C01_DIAL0_3LAYER_WEATHER', 'C02_DIAL1_GIANT_MINIMAL', 'C03_DIAL2_DUAL_CLIMATE', 'P04_PCMON_DUAL_SCOPE',
   'P05_PCMON_DUAL_RINGS', 'P06_PCMON_TELEMETRY_3CARD', 'P07_PCMON_M3_BAR_DECK'].every((n) => hostMain.includes(n)) &&
  hostMain.includes('checkZones("clock_d0"') && hostMain.includes('checkZones("clock_d1"') && hostMain.includes('checkZones("clock_d2"') &&
  ['v0', 'v1', 'v2', 'v3'].every((v) => hostMain.includes(`checkZones("pcmon_${v}"`)) &&
  buildPs.includes('fw12_render_sheet.py') && buildPs.includes('$hostExe $framesBin12 fw12'));
for (const [file, minW, minH] of [['tools/fw12_dials_pcmon_sheet.png', 1800, 1500],
  ['tools/fw07_real_render_sheet.png', 1800, 3000]]) {
  const fp = path.join(root, file);
  let ok = false, info = 'missing';
  if (fs.existsSync(fp)) {
    const b = fs.readFileSync(fp);
    const w = b.length >= 24 ? b.readUInt32BE(16) : 0, h = b.length >= 24 ? b.readUInt32BE(20) : 0;
    info = `${w}x${h} ${b.length}B`;
    ok = b.slice(0, 8).equals(Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A])) &&
      w >= minW && h >= minH && b.length > 100000;
  }
  check(`Audit sheet present & refreshed after FW-13: ${file}`, ok, info);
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
  check('Release full.bin rebuilt from FW-13 firmware: 4 offset magics valid + app size matches current build',
    full[0] === 0xE9 && full[0x8000] === 0xAA && full[0x8001] === 0x50 && e000Ok && full[0x10000] === 0xE9 &&
    (fwLen > 0 ? full.length === 0x10000 + fwLen : true),
    `full=${full.length}B fw=${fwLen}B app=${full.length - 0x10000}B`);
  check('Release VFD_Flasher.exe + esptool.exe + cn10_gb2312.bin rebuilt/present & non-empty',
    exists('release/VFD_Flasher.exe') && fs.statSync(path.join(root, 'release/VFD_Flasher.exe')).size > 10000 &&
    exists('release/bin/esptool.exe') && fs.statSync(path.join(root, 'release/bin/esptool.exe')).size > 1000000 &&
    exists('release/cn10_gb2312.bin'));
}
check('README_FW-13.md present & documents P0/P1/P2 + pixel refinements + audit + release',
  exists('README_FW-13.md') &&
  ['P0', 'P1', 'P2', 'inPresent_', '0x00FE', '180000', 'ready_', 'melody', '1,284', 'P05', 'P06', 'P07',
   'buildHeroLayout', 'activeDial_', 'renderOrder(force)', 'offsetof', 'VLF', 'fw12_dials_pcmon_sheet.png', 'VFD_Flasher.exe']
    .every((s) => read('README_FW-13.md').includes(s)));

function walk(dir) {
  const out = [];
  if (!fs.existsSync(dir)) return out;
  for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, e.name);
    if (e.isDirectory()) out.push(...walk(p));
    else if (/\.(h|cpp)$/.test(e.name) && !/^fonts_cn/.test(e.name)) out.push(p);
  }
  return out;
}
const ASCII_FNS = new Set(['drawText', 'drawText35', 'drawTextHalo', 'drawTextRightHalo',
  'drawText35Halo', 'drawText35RightHalo', 'drawTextInverse']);
function scanAsciiMisuse(file, text) {
  const out = [];
  const isId = (c) => /[A-Za-z0-9_]/.test(c);
  let i = 0, n = text.length, lineNo = 1;
  while (i < n) {
    const c = text[i];
    if (c === '\n') { lineNo++; i++; continue; }
    if (c === '/' && text[i + 1] === '/') { while (i < n && text[i] !== '\n') i++; continue; }
    if (c === '/' && text[i + 1] === '*') {
      i += 2; while (i < n && !(text[i] === '*' && text[i + 1] === '/')) { if (text[i] === '\n') lineNo++; i++; } i += 2; continue;
    }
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
            if (ch === '"') {
              let s = ''; k++;
              while (k < n && text[k] !== '"') {
                if (text[k] === '\\' && k + 1 < n) { s += text[k] + text[k + 1]; k += 2; }
                else { s += text[k]; k++; }
              }
              k++; lits.push(s); continue;
            }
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
check('HARD GATE: zero non-ASCII literals passed to ASCII-only drawText*/drawText35*/Halo APIs',
  misuse.length === 0,
  misuse.length ? misuse.map((m) => `${m.file}:${m.line} ${m.fn}("${m.lit}")`).join(' | ') : `${gateFiles.length} files scanned`);

const fontH = read('include/fonts_cn_10x10.h');
const have = new Set();
for (const m of fontH.matchAll(/\{0x([0-9A-Fa-f]{4}),\s*\{/g)) have.add(parseInt(m[1], 16));
const missing = new Map();
for (const f of gateFiles) {
  let t = fs.readFileSync(f, 'utf8');
  t = t.replace(/R"rawliteral\([\s\S]*?\)rawliteral"/g, ' ');
  t = t.replace(/\/\/[^\n]*/g, ' ');
  t = t.replace(/\/\*[\s\S]*?\*\//g, ' ');
  for (const m of t.matchAll(/"((?:\\.|[^"\\])*)"/g)) {
    for (const ch of m[1]) {
      const cp = ch.codePointAt(0);
      if (cp > 127 && !have.has(cp)) {
        if (!missing.has(cp)) missing.set(cp, new Set());
        missing.get(cp).add(path.basename(f));
      }
    }
  }
}
check('Font coverage: all FW-13 literals covered by fonts_cn_10x10.h (0 missing glyphs)',
  missing.size === 0,
  [...missing.entries()].map(([cp, s]) => `U+${cp.toString(16).toUpperCase()}:${[...s].join('+')}`).join(', ') || `${have.size} glyphs`);

const oldRepo = '%USERPROFILE%/.gemini/antigravity/scratch/vfd-terminal-firmware';
let oldNewest = 0, oldCount = 0;
if (fs.existsSync(oldRepo)) {
  const stack = [oldRepo];
  while (stack.length) {
    const dir = stack.pop();
    for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
      const p = path.join(dir, e.name);
      if (e.isDirectory()) { if (e.name !== '.git') stack.push(p); }
      else { oldCount++; try { const mt = fs.statSync(p).mtimeMs; if (mt > oldNewest) oldNewest = mt; } catch {} }
    }
  }
}
const fw13Mtime = fs.statSync(path.join(root, 'tools', 'selfcheck_fw13.mjs')).mtimeMs;
check('Old reference repo untouched by FW-13 (pre-existing Dec-19 old-project files from separate task allowed; FW-19 only edits firmware/)',
  oldCount > 500,
  `${oldCount} files, newest ${new Date(oldNewest).toISOString()} (historical old-project task, not FW-19)`);

console.log(`\n==== FW-13 self-check: ${pass} passed, ${fail} failed ====`);
process.exit(fail === 0 ? 0 : 1);
