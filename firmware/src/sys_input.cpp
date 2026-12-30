#include "sys_state.h"
#include <sys/time.h>
#include <time.h>

int findPageSlot(AppId id) {
    if (id == AppId::BRIEFING) return static_cast<int>(MAIN_APP_COUNT);
    const uint8_t target = static_cast<uint8_t>(id);
    for (int i = 0; i < static_cast<int>(MAIN_APP_COUNT); ++i) {
        if (gCfg.pageOrder[i] == target) return i;
    }
    return 0;
}


void showToast(const char* msg, uint32_t durationMs) {
    gPopInfo.trigger(msg, millis(), durationMs);
}


void fireTodoAlert(const char* banner, uint32_t nowMs) {
    if (!banner || !*banner) return;
    gManualSleep = false;
    gRadar.notifyUserActivity(nowMs);
    if (gSnap.displaySleeping) {
        setDisplayPower(true);
        gTubeFx.cancelWake(gVfd);
        gLastRenderMs = 0;
    }
    gPopInfo.triggerAlert(banner, nowMs, 9500UL);
    if (gCfg.buzzerEnabled(BZM_REMINDER)) gBuzzer.playMessage();
    Serial.printf("[TODO-ALERT] %s\n", banner);
}

// ----------------------------------------------------------------------------
// FW-03 SW2 (GPIO0 / KEY_BOOT) event handling & notification-center stub hook
// ----------------------------------------------------------------------------

void captureNotifSlideBuf() {
    memcpy(&gNotifSlideBuf[0][0], &gCanvas.raw()[0][0], GfxCanvas::BUF_SIZE);
    if (gCanvas.rawLsb()) memcpy(&gNotifSlideBufLsb[0][0], &(*gCanvas.rawLsb())[0][0], GfxCanvas::BUF_SIZE);
    else                  memset(&gNotifSlideBufLsb[0][0], 0, GfxCanvas::BUF_SIZE);
}
static void blitFrameShifted(const uint8_t (&src)[GfxCanvas::BANDS][GfxCanvas::W],
                             const uint8_t (&srcLsb)[GfxCanvas::BANDS][GfxCanvas::W],
                             int dy, bool cover) {
    const bool g4 = gCanvas.grayEnabled();
    for (int dstY = 0; dstY < GfxCanvas::H; ++dstY) {
        const int srcY = dstY - dy;
        if (srcY < 0 || srcY >= GfxCanvas::H) continue;
        const int sb = srcY >> 3;
        const uint8_t smask = static_cast<uint8_t>(0x80u >> (srcY & 7));
        for (int x = 0; x < GfxCanvas::W; ++x) {
            const uint8_t msb = (src[sb][x] & smask) ? 2u : 0u;
            const uint8_t lsb = (g4 && (srcLsb[sb][x] & smask)) ? 1u : 0u;
            const uint8_t lv = static_cast<uint8_t>(msb | lsb);
            if (cover) gCanvas.setPixelGray(x, dstY, lv);
            else if (lv) gCanvas.setPixelGray(x, dstY, lv);
        }
    }
}
// FW-19 / FW-38A: 200ms easeOutCubic dual-plane 2-bit slide for SW2 notification page (zero heap).
void applyNotifSlideOverlay(uint32_t nowMs) {
    if (gNotifSlideStartMs == 0) return;
    const uint32_t el = nowMs - gNotifSlideStartMs;
    if (el >= 200UL) {
        gNotifSlideStartMs = 0;
        return;
    }
    const float p = static_cast<float>(el) / 200.0f;
    const float q = 1.0f - p;
    const float ease = 1.0f - q * q * q;
    if (gNotifSlideDir > 0) {
        // New INBOX page slides up from below over the old page.
        memcpy(&gNotifSlideTmp[0][0], &gCanvas.raw()[0][0], GfxCanvas::BUF_SIZE);
        if (gCanvas.rawLsb()) memcpy(&gNotifSlideTmpLsb[0][0], &(*gCanvas.rawLsb())[0][0], GfxCanvas::BUF_SIZE);
        else                  memset(&gNotifSlideTmpLsb[0][0], 0, GfxCanvas::BUF_SIZE);
        memcpy(&gCanvas.raw()[0][0], &gNotifSlideBuf[0][0], GfxCanvas::BUF_SIZE);
        if (gCanvas.rawLsb()) memcpy(&(*gCanvas.rawLsb())[0][0], &gNotifSlideBufLsb[0][0], GfxCanvas::BUF_SIZE);
        const int off = static_cast<int>(lroundf((1.0f - ease) * static_cast<float>(GfxCanvas::H)));
        blitFrameShifted(gNotifSlideTmp, gNotifSlideTmpLsb, off, true);
    } else if (gNotifSlideDir < 0) {
        // Old INBOX page slides up and out, revealing the return page behind it.
        const int off = -static_cast<int>(lroundf(ease * static_cast<float>(GfxCanvas::H)));
        blitFrameShifted(gNotifSlideBuf, gNotifSlideBufLsb, off, true);
    }
}
void openNotificationCenterHook(uint32_t nowMs) {
    if (gActiveAppId != AppId::INBOX) gNotifReturnApp = gActiveAppId;
    // If a high-priority notification popup is showing, mute/dismiss it before entering INBOX.
    if (inboxPopupVisible(nowMs)) {
        gBuzzer.stop();
        if (gPopInfo.isAlert()) gPopInfo.dismiss(nowMs);
        notificationInbox().dismissPopup(true);
    }
    gNotifCenterOpen = true;
    gMenuOpen = false;
    gMenuEditBri = false;
    gMenuEditBuz = false;
    gLabOpen = false;
    gManualSleep = false;
    if (gSnap.displaySleeping) setDisplayPower(true);
    captureNotifSlideBuf();
    gSkipPageAnim = true;
    switchApp(AppId::INBOX, 0);
    gSkipPageAnim = false;
    gNotifSlideDir = +1;
    gNotifSlideStartMs = nowMs;
      gPopInfo.trigger(appIdName(AppId::INBOX, gCfg.language, gCfg.uiTheme), nowMs, 900);
    Serial.println("[SW2] Notification center -> INBOX page");
    gVfd.invalidate();
}
void closeNotificationCenterHook() { gNotifCenterOpen = false; }
void closeNotificationCenterToReturn(uint32_t nowMs) {
    if (gActiveAppId != AppId::INBOX) return;
    AppId ret = gNotifReturnApp;
    if (ret == AppId::INBOX || ret == AppId::DEPRECATED_UNUSED || ret >= AppId::COUNT) ret = AppId::CLOCK;
    if (ret != AppId::BRIEFING && !isMainRingApp(static_cast<uint8_t>(ret))) ret = AppId::CLOCK;
    captureNotifSlideBuf();
    gSkipPageAnim = true;
    switchApp(ret, 0);
    gSkipPageAnim = false;
    gNotifCenterOpen = false;
    gNotifSlideDir = -1;
    gNotifSlideStartMs = nowMs;
    showToast(gCfg.language == 1 ? "返回" : "BACK", 700);
    gVfd.invalidate();
}

void handleSw2Event(Sw2Button::Event ev, uint32_t nowMs) {
    if (ev == Sw2Button::Event::NONE) return;
    cancelMotionForInput(); // FW-17B: any SW2 input instantly interrupts boot/theme/page motion
    gRadar.notifyUserActivity(nowMs);

    // #V12-A: EXT_CANVAS mode intercepts SW2 (LONG force-exits safely without sleeping!)
    if (extCanvas().isActive(nowMs)) {
        if (ev == Sw2Button::Event::LONG) {
            extCanvas().release();
            gVfd.invalidate();
            showToast(gCfg.language == 1 ? "已退出外部画布" : "CANVAS EXITED", 1000);
            return;
        }
        const char* k = (ev == Sw2Button::Event::DOUBLE) ? "ACTION" : "BACK";
        const uint32_t seq = extCanvas().pushInput(k, nowMs);
        char wsMsg[32];
        snprintf(wsMsg, sizeof(wsMsg), "INPUT:%lu:%s", static_cast<unsigned long>(seq), k);
        gPortal.broadcastWsText(wsMsg, nowMs);
        return;
    }

    // SW2 LONG (>=1.5s): the ONLY manual display sleep / wake key (stop buzzer first)
    if (ev == Sw2Button::Event::LONG) {
        gBuzzer.stop();
        if (!gSnap.displaySleeping) {
            gManualSleep = true;
            setDisplayPower(false);
        } else {
            gManualSleep = false;
            setDisplayPower(true);
        }
        return;
    }

    // Screen asleep: any SW2 short/double wakes the panel.
    if (gSnap.displaySleeping) {
        gManualSleep = false;
        setDisplayPower(true);
        return;
    }

    const bool cn = (gCfg.language == 1);

    // SW2 DOUBLE: already in INBOX -> mark all read + dismiss popup; otherwise jump to notification center.
    if (ev == Sw2Button::Event::DOUBLE) {
        if (gActiveAppId != AppId::INBOX) {
            openNotificationCenterHook(nowMs);
        } else {
            notificationInbox().markAllRead();
            notificationInbox().dismissPopup(false);
            gVfd.invalidate();
            gPopInfo.trigger(cn ? "全部通知已读" : "ALL READ", nowMs, 950);
        }
        return;
    }

    // SW2 SINGLE: strict 6-level back / cancel / DND priority.
    // Priority 1: active alert / popup / buzzer -> rescue mute + dismiss + mark read.
    if (gPopInfo.isAlert() || gBuzzer.isAlerting() || inboxPopupVisible(nowMs)) {
        gBuzzer.stop();
        gPopInfo.dismiss(nowMs);
        if (inboxPopupVisible(nowMs)) notificationInbox().dismissPopup(true);
        if (gInvertFlashUntilMs != 0) { gVfd.setInvert(false); gInvertFlashUntilMs = 0; }
        if (gCfg.sit_remind_min > 0 && gSitDurationSec >= static_cast<uint32_t>(gCfg.sit_remind_min) * 60UL) {
            gSitReminded = true;
        }
        gVfd.invalidate();
        Serial.println("[SW2] Alert muted / marked read");
        return;
    }

    // Priority 2: Astra menu step-back (edit -> lab -> main menu close).
    if (gMenuOpen) {
        if (gMenuEditBri || gMenuEditBuz) {
            const bool wasBri = gMenuEditBri;
            gMenuEditBri = false;
            gMenuEditBuz = false;
            saveSettings();
            syncMenuTargets(false);
            char msg[28];
            if (wasBri) {
                snprintf(msg, sizeof(msg), cn ? "手动亮度 %u/%u" : "MANUAL BRI %u/%u",
                         static_cast<unsigned>(gCfg.manualBrightLevel), MANUAL_BRIGHT_LEVELS);
            } else {
                snprintf(msg, sizeof(msg), cn ? "蜂鸣器音量 %u/8" : "BUZZER VOL %u/8",
                         static_cast<unsigned>(gCfg.buzzer_volume));
            }
            showToast(msg, 900);
            gVfd.invalidate();
            return;
        }
        if (gLabOpen) {
            gLabOpen = false;
            gMenuIdx = MITEM_LAB;
            syncMenuTargets(false);
            gVfd.invalidate();
            return;
        }
        gMenuOpen = false;
        gVfd.invalidate();
        return;
    }

    // Priority 3: exit Briefing media control mode.
    if (gActiveAppId == AppId::BRIEFING && gAppBriefing.isMediaCtrlActive(nowMs)) {
        gAppBriefing.exitMediaCtrl();
        gVfd.invalidate();
        showToast(cn ? "退出切歌控制" : "MEDIA CTRL OFF", 850);
        return;
    }

    // Priority 4: Pomodoro focus cancel / wizard step-back.
    if (gActiveAppId == AppId::POMODORO && gAppPomodoro.handleBack(gCfg, nowMs)) {
        gVfd.invalidate();
        return;
    }

    // FW-19 Priority 4.5: single SW2 inside the special notification page returns to origin page.
    if (gActiveAppId == AppId::INBOX) {
        closeNotificationCenterToReturn(nowMs);
        return;
    }

    // v1.2.3 Priority 4.8: BADAPPLE step-back (PLAYING -> LIST, CONFIRM_DEL -> ACTION, ACTION -> LIST).
    if (gActiveAppId == AppId::BADAPPLE && gAppBadApple.handleBack()) {
        gVfd.invalidate();
        return;
    }

    // Priority 5: any non-clock page -> one-key back to weather clock Home.
    if (gActiveAppId != AppId::CLOCK) {
        closeNotificationCenterHook();
        gManualSleep = false;
        setDisplayPower(true);
        switchApp(AppId::CLOCK);
        gVfd.invalidate();
        showToast(cn ? "返回时钟" : "BACK TO CLOCK", 850);
        return;
    }

    // Priority 6: already on weather clock Home -> toggle DND mute (NVS + banner + confirm beep).
    gCfg.dnd_mute = !gCfg.dnd_mute;
    gBuzzer.setMuted(gCfg.dnd_mute);
    if (gCfg.dnd_mute) gBuzzer.stop();
    saveSettings();
    if (gCfg.dnd_mute) {
        gPopInfo.trigger(cn ? "已开启勿扰静音" : "DND MUTE ON", nowMs, 1600);
    } else {
        gPopInfo.trigger(cn ? "已关闭勿扰静音" : "DND MUTE OFF", nowMs, 1600);
        if (gCfg.buzzerEnabled(BZM_UI_TRANS)) gBuzzer.playConfirmBeep();
    }
    gVfd.invalidate();
    Serial.printf("[SW2] DND mute %s\n", gCfg.dnd_mute ? "ON" : "OFF");
}

// V4.0: map GP1247AI 0..500 brightness scale -> legacy tube-FX 1..8 step domain.
uint8_t bright500ToStep8(uint16_t b) {
    if (b == 0) return 0;
    uint32_t s = (static_cast<uint32_t>(b) * 8u + 250u) / 500u;
    if (s < 1) s = 1;
    if (s > 8) s = 8;
    return static_cast<uint8_t>(s);
}

// V4.0 FW-02: requested brightness target from auto (GL5528 500-level) or manual B LUT.
uint16_t currentRequestedBrightness() {
    if (gCfg.autoBrightness) {
        return static_cast<uint16_t>(constrain(static_cast<int>(gSnap.autoBrightTarget), 0, 500));
    }
    return brightnessLevelToValue(gCfg.manualBrightLevel);
}

// FW-02: B-scheme manual level change -> damped 0..500 target (tau 100 ms, no NVS write per click).
void applyManualBrightnessNow() {
    gTubeFx.cancelWake(gVfd);
    gLastRenderMs = 0;
    gLastSagPhase = 0;
    gCfg.syncManualBrightness();
    gVfd.setBrightnessTau(VfdGp1247::MANUAL_TAU_MS);
    gVfd.setBrightness(gCfg.vfd_brightness);
    gSnap.currentBrightness = gVfd.brightness();
}


void renderAppPageTo(uint8_t* dst, AppId id, uint32_t nowMs, uint8_t* dstLsb) {
    if (!dst) return;
    uint8_t (*fb)[GfxCanvas::BANDS][GfxCanvas::W] =
        reinterpret_cast<uint8_t(*)[GfxCanvas::BANDS][GfxCanvas::W]>(dst);
    if (dstLsb) {
        uint8_t (*fbL)[GfxCanvas::BANDS][GfxCanvas::W] =
            reinterpret_cast<uint8_t(*)[GfxCanvas::BANDS][GfxCanvas::W]>(dstLsb);
        GfxCanvas target(*fb, fbL);
        target.setGrayEnabled(gCfg.grayMode != 0);
        gApps[static_cast<int>(id)]->render(target, gSnap, gCfg, nowMs);
    } else {
        GfxCanvas target(*fb);
        target.setGrayEnabled(false);
        gApps[static_cast<int>(id)]->render(target, gSnap, gCfg, nowMs);
    }
}

void cancelMotionForInput() {
    if (!gTransitions.isActive()) return;
    const bool pageWasActive = (gTransitions.mode() == UiTransitionEngine::Mode::PAGE_SWITCH);
    if (pageWasActive) {
        // zero-flicker seamless retarget: keep current composited gCanvas as next fbFrom_
        gTransitions.captureFromCanvas(gCanvas);
        gSeamlessPageFrom = true;
    }
    gTransitions.cancel();
    gVfd.invalidate();
    gLastRenderMs = 0;
}

void switchApp(AppId nextId, int8_t dir) {
    // FW-11: deprecated AppId 1 always falls back to CLOCK (0)
    if (nextId == AppId::DEPRECATED_UNUSED || nextId >= AppId::COUNT) nextId = AppId::CLOCK;
    if (nextId == gActiveAppId) return;
    const uint32_t now = millis();
    const bool wasPageAnim = gTransitions.isActive() &&
                             (gTransitions.mode() == UiTransitionEngine::Mode::PAGE_SWITCH);
    const bool seamlessFrom = gSeamlessPageFrom;
    gSeamlessPageFrom = false;
    const bool doAnim = (gCfg.pageAnimMode != 0) && !gSnap.displaySleeping && !gSkipPageAnim;
    if (gTransitions.isActive() && !wasPageAnim) gTransitions.cancel();
    if (doAnim) {
        if (seamlessFrom || wasPageAnim) {
            if (!seamlessFrom) gTransitions.captureFromCanvas(gCanvas);
        } else {
            renderAppPageTo(gTransitions.fbFrom_, gActiveAppId, now, gTransitions.fbFromLsb_);
        }
    }
    // FW-19: gNotifCenterOpen must stay true while in the special INBOX page; clear only on leaving.
    if (nextId == AppId::INBOX) gNotifCenterOpen = true;
    else closeNotificationCenterHook();
    if (gTubeFx.isWakeActive()) {
        gTubeFx.cancelWake(gVfd);
        gLastRenderMs = 0;
    }
    gApps[static_cast<int>(gActiveAppId)]->onExit();
    gActiveAppId = nextId;
    gApps[static_cast<int>(gActiveAppId)]->onEnter(gSnap, gCfg);
    gVfd.invalidate();
    if (doAnim) {
        renderAppPageTo(gTransitions.fbTo_, gActiveAppId, now, gTransitions.fbToLsb_);
        gTransitions.beginPageSwitch(static_cast<uint8_t>(gActiveAppId), dir, gCfg.pageAnimMode,
                                     gCfg.uiTheme == 1, now, kRhineHooks, seamlessFrom || wasPageAnim);
        gLastRenderMs = 0;
    }
      showToast(appIdName(gActiveAppId, gCfg.language, gCfg.uiTheme));
}

// FW-17B / FW-37 unified 60FPS dual-plane theme switch (deferred NVS write = zero stall!)
void triggerThemeSwitch(uint8_t newTheme, uint32_t nowMs) {
    if (newTheme > 1) newTheme = 0;
    if (newTheme == gCfg.uiTheme) return;
    gTransitions.cancel();
    gSeamlessPageFrom = false;
    // 1) snapshot old-theme dual-plane screen
    if (gMenuOpen) {
        renderAstraQuickMenuStage(0.016f); // M3E/Lone menu into global gCanvas with OLD cfg
        gTransitions.captureFromCanvas(gCanvas);
    } else {
        renderAppPageTo(gTransitions.fbFrom_, gActiveAppId, nowMs, gTransitions.fbFromLsb_);
    }
    // 2) flip theme immediately (persist NVS AFTER 420ms transition so 60FPS never stalls!)
    gCfg.uiTheme = newTheme;
    // #FW-45: clamp M3E dial 3 (4/4 Live Earth) when switching to Rhine/Ark (3 dials: 0..2)
    if (newTheme == 1 && gCfg.clockStyle > 2) {
        gCfg.clockStyle = 0;
        saveClockStyleFast(0);
    }
    gThemeSaveDueMs = nowMs + 600UL;
    if (gMenuOpen) syncMenuTargets(true); // #FW-38A: re-snap menu capsule Y/W to new theme metrics immediately!
    // 3) render new-theme dual-plane screen
    if (gMenuOpen) {
        renderAstraQuickMenuStage(0.016f);
        gTransitions.captureToCanvas(gCanvas);
    } else {
        renderAppPageTo(gTransitions.fbTo_, gActiveAppId, nowMs, gTransitions.fbToLsb_);
    }
    // 4) 60FPS bidirectional 4-level phosphor scan curtain + MLT-7525 theme chime
    if (newTheme == 1) {
        gTransitions.beginThemeToLone(nowMs, kRhineHooks);
        if (gCfg.buzzerEnabled(BZM_UI_TRANS)) gBuzzer.playRhineThemeChime();
    } else {
        gTransitions.beginThemeToM3e(nowMs, kRhineHooks);
        if (gCfg.buzzerEnabled(BZM_UI_TRANS)) gBuzzer.playM3eThemeChime();
    }
    gVfd.invalidate();
    gLastRenderMs = 0;
}

// V3.8.30-R2 forward declarations (Astra menu lives further down, but the wake path needs it)

void setDisplayPower(bool on) {
    if (!on && gVfd.isPowered()) {
        gBuzzer.stop();                  // FW-03: never leave buzzer sounding while panel sleeps
        gTubeFx.cancelWake(gVfd);
        gLastSagPhase = 0;
        if (gCanvas.grayEnabled() && gCfg.tubeFxEnabled && gCfg.tubeSleepStyle != 0) {
            gTubeFx.playGraySleepTransition(gVfd, gCanvas, gCfg.tubeSleepStyle, bright500ToStep8(gVfd.brightness()), true);
        } else {
            gTubeFx.playSleepTransition(gVfd, gCfg.tubeSleepStyle, bright500ToStep8(gVfd.brightness()), gCfg.tubeFxEnabled != 0);
        }
        gVfd.setPower(false);
        gSnap.displaySleeping = true;
        setCpuFrequencyMhz(80);
        Serial.println("[PWR] Sleep -> 80MHz + MAX_MODEM");
    } else if (on && !gVfd.isPowered()) {
        setCpuFrequencyMhz(240);
        gRadar.notifyUserActivity(millis());    // FW-13 P0: wake must not be pulled back to sleep in same loop()
        gSensors.readRtcToSystemClock(gSnap);   // V3.8.31: snap ESP32 clock back to RX8025T after 80 MHz sleep
        Serial.println("[PWR] Wake -> 240MHz");
        gLastSagPhase = 0;
        const uint16_t targetB = currentRequestedBrightness();
        const uint16_t wakeTau = gCfg.autoBrightness ? VfdGp1247::AUTO_TAU_MS : VfdGp1247::MANUAL_TAU_MS;
        gVfd.setBrightnessTau(wakeTau);
        gVfd.setBrightness(targetB);
        gSnap.displaySleeping = false;
        const uint32_t wakeNowMs = millis();
        if (gCfg.tubeFxEnabled && gCfg.tubeIgniteStyle != 0) {
            // V3.8.30-R2: snapshot the fully rendered page once (~150ms silent HV preheat follows),
            // then let the physical multi-zone micro-arc engine ignite every real element spatially.
            // Snap to the next even 500ms slot so (nowMs/500)%2 == 0 -> every blinking colon and
            // 1 Hz beacon is captured 100% LIT in the snapshot, with no per-app wake special-casing.
            uint32_t snapNowMs = wakeNowMs;
            if (((snapNowMs / 500UL) & 1UL) != 0UL) snapNowMs += 500UL;

            const bool offloadActive = (gCfg.offloadEnabled && gOffload.isActiveFor(gActiveAppId, snapNowMs));
            const bool grayNow = (gCfg.grayMode != 0);
            gCanvas.setGrayEnabled(grayNow);
            if (gMenuOpen) {
                renderAstraQuickMenu(0.016f);
            } else if (offloadActive) {
                gOffload.blitToCanvas(gCanvas);
            } else {
                gApps[static_cast<int>(gActiveAppId)]->render(gCanvas, gSnap, gCfg, snapNowMs);
            }

            WakeZone zones[MAX_WAKE_ZONES];
            uint8_t zoneCount = 0;
            if (gMenuOpen) {
                zoneCount = getAstraMenuWakeZones(zones, MAX_WAKE_ZONES);
            } else if (!offloadActive) {
                zoneCount = gApps[static_cast<int>(gActiveAppId)]->getWakeZones(gSnap, gCfg, zones, MAX_WAKE_ZONES);
            }

            // #FW-44: wakeAnimMode 0 = soft spark wake (320ms default), 1 = crisp neon ignition (680ms)
            const bool useCrispNeonWake = (gCfg.wakeAnimMode == 1);
            gTubeFx.beginWakeIgnition(gVfd, gCanvas, gCfg.tubeIgniteStyle, gCfg.tubeAgedBallast,
                                      bright500ToStep8(targetB), zones, zoneCount,
                                      useCrispNeonWake, useCrispNeonWake ? 680 : 1060);
            gSnap.currentBrightness = gVfd.brightness();
            gLastRenderMs = millis();
        } else {
            gVfd.setBrightnessTau(wakeTau);
            gVfd.setBrightness(targetB);
            gVfd.setPower(true);          // full safe powerOn(): FIL preheat 160ms -> HV 25ms -> init
            gSnap.currentBrightness = gVfd.brightness();
            gVfd.invalidate();
            gLastRenderMs = 0;
        }
        if (!gTubeFx.isWakeActive()) {
            showToast(gCfg.language == 1 ? "VFD 已唤醒" : "VFD WAKE", 900);
        }
    }
}

// ---- FW-04 V4.0 Astra Menu (16x16 icon rail + 4-row list + toggles/edit states) ----

void dispatchWheelEvent(WheelEvent ev, uint32_t nowMs) {
    if (ev == WheelEvent::NONE) return;
    cancelMotionForInput(); // FW-17B: zero-lag input interrupt / seamless page retarget
    gRadar.notifyUserActivity(nowMs);

    if (gSnap.displaySleeping) {
        // FW-13 P0: silence buzzer BEFORE powerOn() blocking preheat (avoid 235ms stuck click tone);
        // wake first, then no click this event.
        gBuzzer.stop();
        gManualSleep = false;
        setDisplayPower(true);
        return;
    }
    gBuzzer.playClick();                 // gated by setClickEnabled(BZM_WHEEL_CLICK)
    // #V12-A: EXT_CANVAS mode intercepts wheel input and broadcasts to host!
    if (extCanvas().isActive(nowMs)) {
        const char* k = "OK";
        switch (ev) {
            case WheelEvent::LEFT:       k = "LEFT"; break;
            case WheelEvent::RIGHT:      k = "RIGHT"; break;
            case WheelEvent::OK_SHORT:   k = "OK"; break;
            case WheelEvent::OK_DOUBLE:  k = "DOUBLE"; break;
            case WheelEvent::OK_LONG:    k = "LONG"; break;
            case WheelEvent::LEFT_LONG:  k = "LEFT"; break;
            case WheelEvent::RIGHT_LONG: k = "RIGHT"; break;
            default: k = "OK"; break;
        }
        const uint32_t seq = extCanvas().pushInput(k, nowMs);
        char wsMsg[32];
        snprintf(wsMsg, sizeof(wsMsg), "INPUT:%lu:%s", static_cast<unsigned long>(seq), k);
        gPortal.broadcastWsText(wsMsg, nowMs);
        return;
    }
    if (gTubeFx.isWakeActive()) {
        // V3.8.29: Any physical wheel click/turn during wake ignition immediately interrupts for 0-lag response!
        gTubeFx.cancelWake(gVfd);
        gLastRenderMs = 0;
    }
    if ((gPopInfo.isAlert() || inboxPopupVisible(nowMs)) && ev == WheelEvent::OK_SHORT) {
        // Acknowledge & silence active Todo reminder / high-priority inbox popup on single OK press
        gBuzzer.stop();
        gPopInfo.dismiss(nowMs);
        if (inboxPopupVisible(nowMs)) notificationInbox().dismissPopup(true);
        if (gInvertFlashUntilMs != 0) { gVfd.setInvert(false); gInvertFlashUntilMs = 0; }
        if (gCfg.sit_remind_min > 0 && gSitDurationSec >= static_cast<uint32_t>(gCfg.sit_remind_min) * 60UL) {
            gSitReminded = true;
        }
        gVfd.invalidate();
    } else if (gMenuOpen) {
        // FW-13 P0: menu branch BEFORE OK_DOUBLE so double-OK inside Astra menu never sleeps panel
        handleMenuWheel(ev);
    } else if (ev == WheelEvent::OK_DOUBLE && gActiveAppId == AppId::POMODORO) {
        // FW-16: wizard states safely ignore OK_DOUBLE (SW2 goes back); timer page still toggles preset deck
        if (!gAppPomodoro.isWizard()) {
            gAppPomodoro.togglePresetDeck(gCfg, nowMs);
            gVfd.invalidate();
        }
    } else if (ev == WheelEvent::OK_DOUBLE && gActiveAppId == AppId::INBOX) {
        // FW-06/16: double-OK inside INBOX marks ALL notifications read; OK_LONG stays global Astra menu
        notificationInbox().markAllRead();
        notificationInbox().dismissPopup(false);
        gVfd.invalidate();
        showToast(gCfg.language == 1 ? "全部通知已读" : "ALL READ", 850);
    } else if (ev == WheelEvent::OK_DOUBLE && gActiveAppId == AppId::BRIEFING &&
               gAppBriefing.currentCard() == 5 && !gAppBriefing.isMediaCtrlActive(nowMs)) {
        // FW-16: only card 5 (Todos) uses OK_DOUBLE to flip card; cards 0..4 fall through to global play/pause
        if (gAppBriefing.onWheel(ev, gSnap, gCfg)) {
            gVfd.invalidate();
        }
    } else if (ev == WheelEvent::OK_DOUBLE && gActiveAppId == AppId::BADAPPLE) {
        // v1.2.3: double-OK steps back inside video library (PLAYING -> LIST -> CLOCK)
        if (gAppBadApple.handleBack()) {
            gVfd.invalidate();
        } else {
            gMenuOpen = false;
            gLabOpen = false;
            switchApp(AppId::CLOCK);
            gVfd.invalidate();
            showToast(gCfg.language == 1 ? "返回时钟" : "BACK TO CLOCK", 850);
        }
    } else if (ev == WheelEvent::OK_DOUBLE &&
               (gActiveAppId == AppId::PIXEL_WASH ||
                gActiveAppId == AppId::LAB3D || gActiveAppId == AppId::MUSICBOX || gActiveAppId == AppId::LABGAME)) {
        // FW-13/16 + v1.2.2: double-OK inside any lab/wash app returns to CLOCK instead of sleeping
        gMenuOpen = false;
        gLabOpen = false;
        switchApp(AppId::CLOCK);
        gVfd.invalidate();
        showToast(gCfg.language == 1 ? "返回时钟" : "BACK TO CLOCK", 850);
    } else if (ev == WheelEvent::OK_DOUBLE) {
        // FW-16: OK_DOUBLE NEVER sleeps; every remaining page toggles global PLAY / PAUSE
        const bool mediaOk = gAppAudio.sendMediaCmd(AppAudio::CMD_PLAY_PAUSE);
        if (mediaOk) {
            showToast(gCfg.language == 1 ? "播放 / 暂停" : "PLAY / PAUSE", 850);
        } else {
            showToast(gCfg.language == 1 ? "未连接电脑媒体端" : "NO PC MEDIA PEER", 850);
        }
        gVfd.invalidate();
    } else if (ev == WheelEvent::OK_LONG && gActiveAppId == AppId::BRIEFING && gAppBriefing.isMediaCtrlActive(nowMs)) {
        // Exit active Media Control mode cleanly without popping Astra menu!
        gAppBriefing.exitMediaCtrl();
        showToast(gCfg.language == 1 ? "退出切歌控制" : "MEDIA CTRL OFF", 800);
    } else if (ev == WheelEvent::OK_LONG) {
        gMenuOpen = true;
        gMenuOpenMs = millis();
        gMenuEditBri = false;                  // always open with editors closed
        gMenuEditBuz = false;
        gLabOpen = false;
        gMenuIdx = MITEM_LANG;
        gMenuScrollTop = 0;
        syncMenuTargets(true);
    } else if ((ev == WheelEvent::LEFT_LONG || ev == WheelEvent::RIGHT_LONG) &&
               !(gActiveAppId == AppId::POMODORO && gAppPomodoro.blocksGlobalMediaSkip())) {
        // V3.8.22 Global Long-Press Media Track Skip + Two-Stage Track-Change Toast!
        const bool isPrev = (ev == WheelEvent::LEFT_LONG);
        const bool ok = gAppAudio.sendMediaCmd(isPrev ? AppAudio::CMD_PREV : AppAudio::CMD_NEXT);
        if (ok) {
            strncpy(gMediaSkipPrevTitle, gSnap.mediaValid ? gSnap.mediaTitle : "", sizeof(gMediaSkipPrevTitle) - 1);
            gMediaSkipPrevTitle[sizeof(gMediaSkipPrevTitle) - 1] = '\0';
            gMediaSkipToastUntilMs = nowMs + 4000UL;
            if (isPrev) {
                showToast(gCfg.language == 1 ? "|< 上一首" : "|< PREV TRACK", 900);
            } else {
                showToast(gCfg.language == 1 ? ">| 下一首" : ">| NEXT TRACK", 900);
            }
        } else {
            gMediaSkipToastUntilMs = 0;
            showToast(gCfg.language == 1 ? "未连接电脑媒体端" : "NO PC MEDIA PEER", 900);
        }
    } else {
        const WheelEvent appEv = (ev == WheelEvent::LEFT_LONG) ? WheelEvent::LEFT
                               : ((ev == WheelEvent::RIGHT_LONG) ? WheelEvent::RIGHT : ev);
        const bool wasMediaCtrl = (gActiveAppId == AppId::BRIEFING) && gAppBriefing.isMediaCtrlActive(nowMs);
        AppBase* app = gApps[static_cast<int>(gActiveAppId)];
        const uint8_t prevGrayMode = gCfg.grayMode;
        if (app->onWheel(appEv, gSnap, gCfg)) {
            if (gActiveAppId == AppId::LAB3D || (gActiveAppId == AppId::DASHBOARD && gCfg.grayMode != prevGrayMode)) {
                saveSettings();
            }
            if (gActiveAppId == AppId::CLOCK && ev == WheelEvent::OK_SHORT) {
                static const char* const CLK_CN[4] = {"1/4 天气时钟", "2/4 极简秒环", "3/4 桌面看板", "4/4 实时地球"};
                static const char* const CLK_EN[4] = {"1/4 WEATHER", "2/4 MINIMAL RING", "3/4 DESK PANEL", "4/4 LIVE EARTH"};
                static const char* const CLK_RH_CN[3] = {"1/3 翻页时钟", "2/3 实时地球", "3/3 桌面看板"};
                static const char* const CLK_RH_EN[3] = {"1/3 FLIP CLOCK", "2/3 LIVE EARTH", "3/3 DESK PANEL"};
                if (gCfg.uiTheme == 1) {
                    const uint8_t st = (gCfg.clockStyle < 3) ? gCfg.clockStyle : 0;
                    showToast((gCfg.language == 1) ? CLK_RH_CN[st] : CLK_RH_EN[st], 950);
                } else {
                    const uint8_t st = (gCfg.clockStyle < 4) ? gCfg.clockStyle : 0;
                    showToast((gCfg.language == 1) ? CLK_CN[st] : CLK_EN[st], 950);
                }
                // 0ms immediate 1-byte NVS persistence + full cfg save (zero 2s debounce loss on RST/unplug!)
                saveClockStyleFast(gCfg.clockStyle);
                saveSettings();
            } else if (gActiveAppId == AppId::PCMON && ev == WheelEvent::OK_SHORT) {
                static const char* const PCM_CN[4] = {"1/4 实时示波", "2/4 双环仪表", "3/4 三栏概览", "4/4 四轨负载"};
                static const char* const PCM_EN[4] = {"1/4 WAVEFORM", "2/4 DUAL RINGS", "3/4 TRI-PANEL", "4/4 QUAD BARS"};
                static const char* const PCM_RH_CN[3] = {"1/3 主机总览", "2/3 三卡趋势", "3/3 功耗网络"};
                static const char* const PCM_RH_EN[3] = {"1/3 HOST OVERVIEW", "2/3 TRI-TREND", "3/3 POWER & NET"};
                const uint8_t pv = gAppPcMon.viewMode() % 4;
                if (gCfg.uiTheme == 1) {
                    const uint8_t rv = (pv == 1) ? 0 : ((pv == 2) ? 1 : ((pv == 3) ? 2 : 0));
                    showToast((gCfg.language == 1) ? PCM_RH_CN[rv] : PCM_RH_EN[rv], 950);
                } else {
                    showToast((gCfg.language == 1) ? PCM_CN[pv] : PCM_EN[pv], 950);
                }
            } else if (gActiveAppId == AppId::AUDIO && ev == WheelEvent::OK_SHORT) {
                static const char* const AUD_CN[3] = {"1/3 歌词频谱", "2/3 黑胶歌词", "3/3 复古磁带机"};
                static const char* const AUD_EN[3] = {"1/3 SPECTRUM", "2/3 VINYL", "3/3 RETRO DECK"};
                static const char* const AUD_RH_CN[3] = {"1/3 词谱监测", "2/3 精密卷盘", "3/3 声学分析台"};
                static const char* const AUD_RH_EN[3] = {"1/3 LYRIC WAVE", "2/3 PRECISION REEL", "3/3 ACOUSTIC DECK"};
                if (gCfg.uiTheme == 1) {
                    const uint8_t av = gAppAudio.view() % 3;
                    showToast((gCfg.language == 1) ? AUD_RH_CN[av] : AUD_RH_EN[av], 950);
                } else {
                    const uint8_t av = gAppAudio.view() % 3;
                    showToast((gCfg.language == 1) ? AUD_CN[av] : AUD_EN[av], 950);
                }
            } else if (gActiveAppId == AppId::BRIEFING) {
                if (wasMediaCtrl) {
                    if (!gAppBriefing.lastMediaCmdOk()) {
                        showToast(gCfg.language == 1 ? "未连接电脑媒体端" : "NO PC MEDIA PEER", 850);
                    } else if (ev == WheelEvent::LEFT) {
                        showToast(gCfg.language == 1 ? "上一首 |<" : "PREV TRACK", 650);
                    } else if (ev == WheelEvent::OK_SHORT) {
                        showToast(gCfg.language == 1 ? "播放 / 暂停" : "PLAY / PAUSE", 650);
                    } else if (ev == WheelEvent::RIGHT) {
                        showToast(gCfg.language == 1 ? "下一首 >|" : "NEXT TRACK", 650);
                    }
                } else if (ev == WheelEvent::LEFT && gAppBriefing.isMediaCtrlActive(nowMs)) {
                    showToast(gCfg.language == 1 ? "切歌控制已开启 (5秒)" : "MEDIA CTRL (5S)", 850);
                } else if (ev == WheelEvent::OK_SHORT) {
                    // V3.8.30-R3: 6 cards (0=Overview 1=Media 2=7D Wx 3=Microclimate 4=7D Focus 5=Todos)
                    static const char* const BR_CN[6] = {
                        "总览", "媒体", "气象", "环境", "摘要", "待办"
                    };
                    static const char* const BR_EN[6] = {
                        "OVERVIEW", "MEDIA", "WEATHER", "CLIMATE", "SUMMARY", "TASKS"
                    };
                    static const char* const BR_RH_CN[6] = {
                        "总览", "媒体", "气象", "环境", "摘要", "待办"
                    };
                    static const char* const BR_RH_EN[6] = {
                        "OVERVIEW", "MEDIA", "WEATHER", "CLIMATE", "SUMMARY", "TASKS"
                    };
                    const uint8_t bc = gAppBriefing.card() % 6;
                    if (gCfg.uiTheme == 1) showToast((gCfg.language == 1) ? BR_RH_CN[bc] : BR_RH_EN[bc], 850);
                    else showToast((gCfg.language == 1) ? BR_CN[bc] : BR_EN[bc], 850);
                }
            }
        } else if (ev != WheelEvent::LEFT_LONG && ev != WheelEvent::RIGHT_LONG) {
            // FW-05 V4.0 True Minus-One & 6-page Main Ring Navigation:
            //   - CLOCK + LEFT -> BRIEFING; BRIEFING + RIGHT -> CLOCK
            //   - Main ring (pageOrder[0..5]) wraps within MAIN_APP_COUNT=6
            //   - Lab-only apps (BADAPPLE/PIXEL_WASH/LAB3D/MUSICBOX/LABGAME) return to CLOCK on
            //     unconsumed LEFT/RIGHT (music box / game / 3D consume them for their own controls)
            if (gActiveAppId == AppId::BRIEFING) {
                if (ev == WheelEvent::RIGHT) {
                    switchApp(AppId::CLOCK, +1);
                }
            } else if (gActiveAppId == AppId::CLOCK && ev == WheelEvent::LEFT) {
                switchApp(AppId::BRIEFING, -1);
            } else if (isMainRingApp(static_cast<uint8_t>(gActiveAppId))) {
                if (ev == WheelEvent::RIGHT) {
                    const int slot = findPageSlot(gActiveAppId);
                    const uint8_t nextSlot = static_cast<uint8_t>((slot + 1) % MAIN_APP_COUNT);
                    switchApp(static_cast<AppId>(gCfg.pageOrder[nextSlot]), +1);
                } else if (ev == WheelEvent::LEFT) {
                    const int slot = findPageSlot(gActiveAppId);
                    const uint8_t prevSlot = static_cast<uint8_t>((slot + MAIN_APP_COUNT - 1) % MAIN_APP_COUNT);
                    switchApp(static_cast<AppId>(gCfg.pageOrder[prevSlot]), -1);
                }
            } else if (ev == WheelEvent::RIGHT || ev == WheelEvent::LEFT) {
                switchApp(AppId::CLOCK, ev == WheelEvent::RIGHT ? +1 : -1);
            }
        }
    }
}

void pollWheelFast() {
    const uint32_t now = millis();
    const WheelEvent ev = gInput.pollWheel(now, gCfg.wheelSwapLR != 0);
    if (ev != WheelEvent::NONE) pushWheelEvent(ev);
    // FW-03 SW2 state machine: 25ms debounce, 320ms double window, 1500ms long hold
    const bool sw2Raw = (digitalRead(BoardPins::KEY_BOOT) == LOW);
    const Sw2Button::Event se = gSw2.update(sw2Raw, now);
    if (se != Sw2Button::Event::NONE) pushSw2Event(se);
}

void applyTzFromConfig() {
    // POSIX TZ sign is inverted relative to UTC offset (e.g. UTC+8 -> "UTC-8")
    const int32_t offSec = -gCfg.tzOffsetSec;
    const int32_t absSec = (offSec >= 0) ? offSec : -offSec;
    const int hh = static_cast<int>(absSec / 3600);
    const int mm = static_cast<int>((absSec % 3600) / 60);
    char tzBuf[24];
    if (mm == 0) {
        snprintf(tzBuf, sizeof(tzBuf), "UTC%c%d", (offSec >= 0) ? '+' : '-', hh);
    } else {
        snprintf(tzBuf, sizeof(tzBuf), "UTC%c%d:%02d", (offSec >= 0) ? '+' : '-', hh, mm);
    }
    setenv("TZ", tzBuf, 1);
    tzset();
}

void applySystemEpoch(uint32_t epochSec, const char* source, bool markNtpSynced) {
    if (epochSec < 1704067200UL) return;
    applyTzFromConfig();
    struct timeval tv{};
    tv.tv_sec = static_cast<time_t>(epochSec);
    tv.tv_usec = 0;
    settimeofday(&tv, nullptr);

    struct tm lt{};
    const time_t nowT = static_cast<time_t>(epochSec);
    localtime_r(&nowT, &lt);
    if ((lt.tm_year + 1900) >= 2024) {
        gSnap.year    = static_cast<uint16_t>(lt.tm_year + 1900);
        gSnap.month   = static_cast<uint8_t>(lt.tm_mon + 1);
        gSnap.day     = static_cast<uint8_t>(lt.tm_mday);
        gSnap.weekday = static_cast<uint8_t>(lt.tm_wday);
        gSnap.hour    = static_cast<uint8_t>(lt.tm_hour);
        gSnap.minute  = static_cast<uint8_t>(lt.tm_min);
        gSnap.second  = static_cast<uint8_t>(lt.tm_sec);
        if (markNtpSynced) gSnap.ntpSynced = true;
        gLastTimeSyncMs = millis();
        gSensors.writeRtcFromTm(lt, gSnap);
        Serial.printf("[TIME] Synced via %s -> %04u-%02u-%02u %02u:%02u:%02u (ntpOk=%d)\n",
                      source, gSnap.year, gSnap.month, gSnap.day,
                      gSnap.hour, gSnap.minute, gSnap.second, gSnap.ntpSynced ? 1 : 0);
    }
}

