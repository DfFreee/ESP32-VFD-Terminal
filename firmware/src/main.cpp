#include "sys_state.h"

// ---- Global Hardware & App Instances ----
DeviceSettings gCfg;
SensorSnapshot gSnap;
Preferences    gPrefs;

VfdGp1247       gVfd;
GfxCanvas       gCanvas(gVfd.framebuffer(), &gVfd.framebufferLsb());
Buzzer          gBuzzer;
Sw2Button       gSw2;
SensorHub       gSensors;
RadarLd2410     gRadar;
InputController gInput;
StorageSd       gSd;
SdDataStore     gStore;

AppClock     gAppClock;
AppPomodoro  gAppPomodoro;
AppBadApple  gAppBadApple(gSd);
AppPcMon     gAppPcMon;
AppDashboard gAppDashboard(gStore, gVfd);
AppPixelWash gAppPixelWash;
AppAudio     gAppAudio;
AppBriefing  gAppBriefing(gStore, gAppPomodoro, [](uint8_t cmd) { return gAppAudio.sendMediaCmd(cmd); });
AppInbox     gAppInbox;
AppLab3d     gAppLab3d;
AppMusicBox  gAppMusicBox(gBuzzer);
AppLabGame   gAppLabGame(gBuzzer);

AppBase* gApps[static_cast<int>(AppId::COUNT)] = {
    &gAppClock,
    nullptr,
    &gAppAudio,
    &gAppPcMon,
    &gAppBadApple,
    &gAppPomodoro,
    &gAppDashboard,
    &gAppPixelWash,
    &gAppBriefing,
    &gAppInbox,
    &gAppLab3d,
    &gAppMusicBox,
    &gAppLabGame
};

WebPortal   gPortal(gVfd, gSd, gStore, gAppBadApple, gAppPomodoro, gRadar, gBuzzer, gCfg, gSnap);
OffloadLink gOffload;

static void rhineHookTypeTick(uint8_t step) { if (gCfg.buzzerEnabled(BZM_UI_TRANS)) gBuzzer.playRhineTypeTick(step); }
static void rhineHookConfirm() { if (gCfg.buzzerEnabled(BZM_UI_TRANS)) gBuzzer.playRhineConfirm(); }
static void rhineHookDecrypt() { if (gCfg.buzzerEnabled(BZM_UI_TRANS)) gBuzzer.playRhineDecrypt(); }
static void rhineHookMuelsyseDrop() { if (gCfg.buzzerEnabled(BZM_UI_TRANS)) gBuzzer.playMuelsyseDrop(); }
const UiTransitionEngine::Hooks kRhineHooks = {
    rhineHookTypeTick, rhineHookConfirm, rhineHookDecrypt, rhineHookMuelsyseDrop
};
UiTransitionEngine gTransitions;
AstraPopInfo       gPopInfo;
VfdTubeFx          gTubeFx;

uint32_t gMenuOpenMs = 0;
bool     gSeamlessPageFrom = false;
AppId    gActiveAppId = AppId::CLOCK;
uint32_t gLastRenderMs = 0;
bool     gManualSleep = false;
uint32_t gMediaSkipToastUntilMs = 0;
char     gMediaSkipPrevTitle[64]{};
uint32_t gLastSleepSensorMs = 0;
uint32_t gLastSleepDrainMs = 0;
uint16_t gInboxPopupShownId = 0;
uint32_t gInvertFlashStartMs = 0;
uint32_t gInvertFlashUntilMs = 0;

Sw2Button::Event gSw2Q[SW2_Q_SIZE]{};
uint8_t          gSw2QHead = 0;
uint8_t          gSw2QTail = 0;

uint32_t gSitDurationSec = 0;
uint32_t gSitLastTickMs = 0;
bool     gSitReminded = false;

bool     gNotifCenterOpen = false;
AppId    gNotifReturnApp = AppId::CLOCK;
bool     gSkipPageAnim = false;
uint32_t gNotifSlideStartMs = 0;
int8_t   gNotifSlideDir = 0;
uint8_t  gNotifSlideBuf[GfxCanvas::BANDS][GfxCanvas::W];
uint8_t  gNotifSlideTmp[GfxCanvas::BANDS][GfxCanvas::W];
uint8_t  gNotifSlideBufLsb[GfxCanvas::BANDS][GfxCanvas::W];
uint8_t  gNotifSlideTmpLsb[GfxCanvas::BANDS][GfxCanvas::W];
uint16_t gRadarAppliedMaxCm = 0xFFFF;

WheelEvent gWheelQ[WHEEL_Q_SIZE]{};
uint8_t    gWheelQHead = 0;
uint8_t    gWheelQTail = 0;

uint32_t gPendingPluginRestartMs = 0;
uint8_t  gLastSagPhase = 0;
uint16_t gSagBaseBri = 0;

bool      gMenuOpen = false;
bool      gMenuEditBri = false;
bool      gMenuEditBuz = false;
uint8_t   gMenuIdx = 0;
uint8_t   gMenuScrollTop = 0;
bool      gLabOpen = false;
uint8_t   gMenuLabIdx = 0;
uint8_t   gMenuLabScrollTop = 0;
AstraEase gMenuSelY;
AstraEase gMenuSelW;
AstraEase gMenuBarY;
AstraEase gToggleLang;
AstraEase gToggleAutoB;
AstraEase gToggleClick;
AstraEase gToggleRadar;
AstraEase gToggleTheme;
uint32_t  gLastTimeSyncMs = 0;
uint32_t  gThemeSaveDueMs = 0;
bool      gWakeDemoActive = false;

void setup() {
    Serial.begin(115200);
    delay(80);
    Serial.println("\n[VFD-TERMINAL] Booting ESP32-S3-N16R8 V4.0.0 FW-03 (LD2410D Dual-Duplex + Buzzer MLT-7525 + SW2 State Machine)...");
    pinMode(BoardPins::KEY_BOOT, INPUT_PULLUP);

    // V4.0: passive buzzer low-side driver MUST be forced LOW at boot / idle.
    // (Tone playback / 4-level volume arrives with FW-04.)
    pinMode(BoardPins::BUZZER_PWM, OUTPUT);
    digitalWrite(BoardPins::BUZZER_PWM, LOW);
    gBuzzer.begin();

    loadSettings();
    applyTzFromConfig();
    // Apply persisted buzzer/DND settings immediately after NVS load
    gBuzzer.setVolume(gCfg.buzzer_volume);
    gBuzzer.setClickEnabled(gCfg.buzzer_click && gCfg.buzzerEnabled(BZM_WHEEL_CLICK));
    gBuzzer.setMuted(gCfg.dnd_mute);
    gVfd.setBamLabMode(gCfg.bam_lab_mode);
    gVfd.setGrayMode(gCfg.grayMode != 0);
    gCanvas.setGrayEnabled(gCfg.grayMode != 0);
    gSw2.reset();

    // Init Astra-Lite easing springs
    gPopInfo.init();
    gMenuSelY.springMode = true;
    gMenuSelW.springMode = false;
    gMenuSelW.alpha = 0.28f;
    gMenuBarY.alpha = 0.26f;
    gToggleLang.alpha = 0.30f;
    gToggleAutoB.alpha = 0.30f;
    gToggleClick.alpha = 0.30f;
    gToggleRadar.alpha = 0.30f;
    gToggleTheme.alpha = 0.30f;

    // 1. Display first so boot diagnostics show immediately on VFD
    Serial.println("[BOOT] 1/5 VFD init...");
    gVfd.begin();
    gVfd.powerOn();                 // safe dual-pin power-up + GP1247AI hardwareInit()
    gVfd.setBrightnessTau(gCfg.autoBrightness ? VfdGp1247::AUTO_TAU_MS : VfdGp1247::MANUAL_TAU_MS);
    gVfd.setBrightness(currentRequestedBrightness());
    gSnap.currentBrightness = gVfd.brightness();

    // 2. Peripherals
    Serial.println("[BOOT] 2/5 Input/I2C/Radar/SD init...");
    gInput.begin();
    gSensors.begin(gSnap);
    gRadar.begin();
    gSd.begin(gSnap);
    customCardStore().begin();
    gStore.begin(gSnap.sdMounted, gSnap);
    GfxCanvas::setExtCn10Lookup([](uint16_t cp, uint16_t outRows[10]) {
        return gStore.lookupExtCn10(cp, outRows);
    });
    Serial.printf("[BOOT] Peripherals: AHT=%d RTC=%d FS=%d FONT=%d\n",
                  gSnap.ahtOk, gSnap.rtcOk, gSnap.sdMounted, gStore.fontReady() ? 1 : 0);

    Serial.println("[BOOT] 3/5 Tube FX hooks ready (legacy boot cold-start removed in #FW-38A)");
    gTubeFx.setSparkCallback([](uint8_t intensity) {
        if (gCfg.bootSfxEn && gCfg.buzzerEnabled(BZM_TUBE_ARC)) gBuzzer.playArcPulse(intensity);
    });
    gTubeFx.setTickCallback([]() {
        gBuzzer.tick(millis());              // keep non-blocking arc one-shots terminating during waits
    });
    gVfd.setBrightnessTau(gCfg.autoBrightness ? VfdGp1247::AUTO_TAU_MS : VfdGp1247::MANUAL_TAU_MS);
    gVfd.setBrightness(currentRequestedBrightness());
    gVfd.setPower(true);
    gSnap.displaySleeping = false;
    gSnap.currentBrightness = gVfd.brightness();

    // 3. Wi-Fi, mDNS, NTP, OTA & WebUI (init lwIP before UDP socket bind)
    Serial.println("[BOOT] 4/5 Starting Wi-Fi & WebPortal...");
    PortalCallbacks cbs;
    cbs.setApp = [](AppId id) {
        gManualSleep = false;
        gMenuOpen = false;
        setDisplayPower(true);
        switchApp(id);
    };
    cbs.getApp = []() { return gActiveAppId; };
    cbs.setPower = [](bool on) {
        gManualSleep = !on;
        setDisplayPower(on);
    };
    cbs.setManualBrightness = [](uint16_t b) {
        if (b > 500) b = 500;
        gCfg.manualBrightLevel = brightnessValueToLevel(b);
        gCfg.autoBrightness = false;
        gTubeFx.cancelWake(gVfd);
        gLastRenderMs = 0;
        gLastSagPhase = 0;
        gCfg.syncManualBrightness();
        gVfd.setBrightnessTau(VfdGp1247::MANUAL_TAU_MS);
        gVfd.setBrightness(gCfg.vfd_brightness);
        gSnap.currentBrightness = gVfd.brightness();
        saveSettings();
        char msg[28];
        snprintf(msg, sizeof(msg), gCfg.language == 1 ? "亮度 %u/%u" : "BRIGHTNESS %u/%u",
                 static_cast<unsigned>(gCfg.manualBrightLevel), MANUAL_BRIGHT_LEVELS);
        showToast(msg, 900);
    };
    cbs.setLanguage = [](uint8_t lang) {
        gCfg.language = (lang == 1) ? 1 : 0;
        saveSettings();
        if (gMenuOpen) syncMenuTargets(false);
        gVfd.invalidate();
        showToast(gCfg.language == 1 ? "语言: 简体中文" : "LANG: ENGLISH", 950);
    };
    cbs.injectWheel = [](WheelEvent ev) {
        dispatchWheelEvent(ev, millis());
    };
    // FW-17C: WebUI dual-UI hot theme switch + Rhine boot intro preview (no NVS write)
    cbs.switchUiTheme = [](uint8_t t) {
        gManualSleep = false;
        gRadar.notifyUserActivity(millis());
        if (gSnap.displaySleeping) setDisplayPower(true);
        if (gTubeFx.isWakeActive()) {
            gTubeFx.cancelWake(gVfd);
            gWakeDemoActive = false;
        }
        triggerThemeSwitch((t != 0) ? 1 : 0, millis());
    };
    cbs.playBootIntro = []() {
        gManualSleep = false;
        gRadar.notifyUserActivity(millis());
        if (gSnap.displaySleeping) setDisplayPower(true);
        if (gTubeFx.isWakeActive()) {
            gTubeFx.cancelWake(gVfd);
            gWakeDemoActive = false;
        }
        gMenuOpen = false;
        gMenuEditBri = false;
        gMenuEditBuz = false;
        gLabOpen = false;
        gTransitions.cancel();
        gSeamlessPageFrom = false;
        const uint32_t nowBoot = millis();
        gApps[static_cast<int>(gActiveAppId)]->render(gCanvas, gSnap, gCfg, nowBoot);
        gTransitions.captureToCanvas(gCanvas);
        gTransitions.beginBootIntro(nowBoot, kRhineHooks);
        gVfd.invalidate();
        gLastRenderMs = 0;
    };
    cbs.rebootDevice = []() {
        Serial.println("[SYS] Remote reboot requested via WebUI.");
        delay(120);
        ESP.restart();
    };
    cbs.resetOffloadCache = []() { gOffload.resetTargetCache(); };
    cbs.controlService = [](uint8_t svcId, bool start) -> bool {
        if (svcId == OffloadLink::SVC_OFFLOAD && start && !gCfg.offloadEnabled) {
            gCfg.offloadEnabled = true;
            saveSettings();
        }
        const bool ok = gOffload.sendServiceCommand(svcId, start, millis());
        if (ok) {
            if (svcId == OffloadLink::SVC_OFFLOAD) {
                showToast(gCfg.language == 1
                              ? (start ? "启动算力服务" : "停止算力服务")
                              : (start ? "START OFFLOAD" : "STOP OFFLOAD"),
                          1000);
            } else if (svcId == OffloadLink::SVC_AUDIO) {
                showToast(gCfg.language == 1
                              ? (start ? "启动音频频谱" : "停止音频频谱")
                              : (start ? "START AUDIO" : "STOP AUDIO"),
                          1000);
            } else if (svcId == OffloadLink::SVC_NOTIFY) {
                showToast(gCfg.language == 1
                              ? (start ? "启动通知监听" : "停止通知监听")
                              : (start ? "START NOTIFY" : "STOP NOTIFY"),
                          1000);
            } else {
                showToast(gCfg.language == 1
                              ? (start ? "启动性能监控" : "停止性能监控")
                              : (start ? "START PC MON" : "STOP PC MON"),
                          1000);
            }
        }
        return ok;
    };
    cbs.setUnixTime = [](uint32_t epochSec) {
        applySystemEpoch(epochSec, "WEBUI");
    };
    cbs.applyTimezone = []() {
        applyTzFromConfig();
        const time_t nowSec = time(nullptr);
        if (nowSec >= 1704067200L) {
            struct tm lt{};
            localtime_r(&nowSec, &lt);
            if ((lt.tm_year + 1900) >= 2024) {
                gSensors.writeRtcFromTm(lt, gSnap);
            }
        }
    };
    cbs.saveSettings = []() {
        saveSettings();
        // V3.8.30 (NVS v14): a WebUI slider must be visible on the very next frame.
        gSensors.applyAhtCalibration(gSnap, gCfg);
    };
    cbs.onNtpTime = [](const struct tm& t) {
        gLastTimeSyncMs = millis();
        gSensors.writeRtcFromTm(t, gSnap);
    };
    cbs.saveWeatherCache = [](const WeatherCacheBlob& b) { saveWeatherCacheToNvs(b); };
    cbs.loadWeatherCache = [](WeatherCacheBlob& b) { return loadWeatherCacheFromNvs(b); };
    cbs.saveWeatherDaily = [](const WeatherDailyBlob& b) { saveWeatherDailyToNvs(b); };
    cbs.loadWeatherDaily = [](WeatherDailyBlob& b) { return loadWeatherDailyFromNvs(b); };
    cbs.triggerAlert = [](const char* msg) { fireTodoAlert(msg, millis()); };
    cbs.triggerLightning = [](int16_t fx) {
        gAppClock.triggerTestLightning(millis(), fx);
        gLastRenderMs = 0;
    };
    // #FW-39: runtime-only weather FX preview (zero NVS writes!), auto-switch to Clock dial 0!
    cbs.setWxDemo = [](const char* key) {
        const uint8_t id = AppClock::wxDemoIdFromKey(key);
        gAppClock.setRuntimeWxDemo(id);
        if (id != 0) {
            gManualSleep = false;
            gRadar.notifyUserActivity(millis());
            if (gSnap.displaySleeping || !gVfd.isPowered()) setDisplayPower(true);
            gMenuOpen = false;
            gCfg.clockStyle = 0; // ensure full-screen 4-level volumetric weather dial (runtime only)
            if (gActiveAppId != AppId::CLOCK) {
                gSkipPageAnim = true;
                switchApp(AppId::CLOCK, 0);
                gSkipPageAnim = false;
            }
            if (id == 13) gAppClock.triggerTestLightning(millis(), 146);
            showToast(gCfg.language == 1 ? "天气试播已开启" : "WX PREVIEW ON", 900);
        } else {
            showToast(gCfg.language == 1 ? "已恢复真实天气" : "LIVE WEATHER", 900);
        }
        gVfd.invalidate();
        gLastRenderMs = 0;
    };
    cbs.getWxDemoKey = []() -> const char* {
        return AppClock::wxDemoKeyFromId(gAppClock.runtimeWxDemo());
    };
    // #FW-42: runtime-only neon cold-start (11-step + EMP) & standalone EMP pulse (zero NVS writes!)
    cbs.playColdStart = []() {
        gManualSleep = false;
        gRadar.notifyUserActivity(millis());
        if (gSnap.displaySleeping || !gVfd.isPowered()) {
            setDisplayPower(true);
            if (gTubeFx.isWakeActive()) gTubeFx.cancelWake(gVfd);
        }
        if (gTubeFx.isWakeActive()) gTubeFx.cancelWake(gVfd);
        gTransitions.cancel();
        uint32_t snapNowMs = millis();
        if (((snapNowMs / 500UL) & 1UL) != 0UL) snapNowMs += 500UL;
        const bool offloadActive = (gCfg.offloadEnabled && gOffload.isActiveFor(gActiveAppId, snapNowMs));
        if (gMenuOpen) renderAstraQuickMenu(0.016f);
        else if (offloadActive) gOffload.blitToCanvas(gCanvas);
        else gApps[static_cast<int>(gActiveAppId)]->render(gCanvas, gSnap, gCfg, snapNowMs);
        const uint16_t targetB = currentRequestedBrightness();
        gWakeDemoActive = true;
        gTubeFx.beginWakeIgnition(gVfd, gCanvas, 2, 2, bright500ToStep8(targetB), nullptr, 0, true);
        gSnap.currentBrightness = gVfd.brightness();
        gLastRenderMs = millis();
    };
    cbs.triggerEmp = []() {
        gManualSleep = false;
        gRadar.notifyUserActivity(millis());
        if (gSnap.displaySleeping || !gVfd.isPowered()) {
            setDisplayPower(true);
        }
        gTubeFx.triggerEmpPulse(millis());
        gVfd.invalidate();
        gLastRenderMs = 0;
    };
    // FW-12: WebUI "试播当前页亮屏动效" -> ALWAYS force a real current-page getWakeZones ignition,
    // even when tubeFxEnabled is off or tubeIgniteStyle==0 (style fallback = 2), without touching NVS.
    cbs.playWakeFx = []() {
        if (gSnap.displaySleeping || !gVfd.isPowered()) {
            setDisplayPower(true);
            if (gTubeFx.isWakeActive()) gTubeFx.cancelWake(gVfd);
        }
        if (gTubeFx.isWakeActive()) gTubeFx.cancelWake(gVfd);
        gTransitions.cancel();
        const uint8_t demoStyle = (gCfg.tubeIgniteStyle >= 1 && gCfg.tubeIgniteStyle <= 3)
                                ? gCfg.tubeIgniteStyle : 2;
        const uint32_t nowFx = millis();
        uint32_t snapNowMs = nowFx;
        if (((snapNowMs / 500UL) & 1UL) != 0UL) snapNowMs += 500UL;
        const bool offloadActive = (gCfg.offloadEnabled && gOffload.isActiveFor(gActiveAppId, snapNowMs));
        if (gMenuOpen) renderAstraQuickMenu(0.016f);
        else if (offloadActive) gOffload.blitToCanvas(gCanvas);
        else gApps[static_cast<int>(gActiveAppId)]->render(gCanvas, gSnap, gCfg, snapNowMs);
        WakeZone zones[MAX_WAKE_ZONES];
        uint8_t zoneCount = 0;
        if (gMenuOpen) zoneCount = getAstraMenuWakeZones(zones, MAX_WAKE_ZONES);
        else if (!offloadActive) zoneCount = gApps[static_cast<int>(gActiveAppId)]->getWakeZones(gSnap, gCfg, zones, MAX_WAKE_ZONES);
        const uint16_t targetB = currentRequestedBrightness();
        gWakeDemoActive = true;
        gTubeFx.beginWakeIgnition(gVfd, gCanvas, demoStyle, gCfg.tubeAgedBallast,
                                  bright500ToStep8(targetB), zones, zoneCount,
                                  gCfg.tubeAgedBallast >= 1);
        gSnap.currentBrightness = gVfd.brightness();
        gLastRenderMs = millis();
        showToast(gCfg.language == 1 ? "亮屏动效 试播" : "WAKE FX DEMO");
    };
    cbs.sendMediaCmd = [](uint8_t cmd) { return gAppAudio.sendMediaCmd(cmd); };
    cbs.injectDemoMedia = [](const char* title, const char* artist, bool playing, uint16_t pos, uint16_t dur) {
        gAppAudio.injectDemoMedia(title, artist, playing, pos, dur, millis());
    };
    // FW-06: virtual SW2 (same queue as physical GPIO0), normal-notify top banner, radar max sync
    cbs.injectSw2 = [](uint8_t ev) {
        const Sw2Button::Event e = (ev == 1) ? Sw2Button::Event::DOUBLE
                                  : ((ev == 2) ? Sw2Button::Event::LONG : Sw2Button::Event::SINGLE);
        pushSw2Event(e);
    };
    cbs.showBanner = [](const char* msg) {
        if (msg && msg[0]) {
            gPopInfo.trigger(msg, millis(), 1800);
            gVfd.invalidate();
        }
    };
    cbs.noteRadarAppliedMax = [](uint16_t cm) {
        gRadarAppliedMaxCm = cm;
    };
    gAppBadApple.setClipsChangedCallback([]() {
        saveSettings();
        gPortal.refreshClipCache();
    });
    gAppBadApple.setToastCallback([](const char* msg, uint16_t ms) {
        showToast(msg, ms);
    });
    gPortal.begin(cbs);
    // V3.8.27: ultra-light >=4ms wheel sampler during UART waits + band-level HTTP pump
    gVfd.setFastTickCallback([]() {
        pollWheelFast();
    });
    gVfd.setPumpCallback([]() {
        pollWheelFast();
        gBuzzer.tick(millis());
        // FW-13 P0: never re-enter HTTP server mid-SPI transaction (only wheel + buzzer tick)
    });
    AppClock::setShortEmpTrigger([](float strength) {
        gTubeFx.triggerShortEmp(millis(), strength); // #FW-44: restrained short EMP on real lightning bolt
    });
    gAppPcMon.beginNetwork();
    gAppAudio.beginNetwork();
    AppClock::setPcDashGetter([](uint32_t ms, bool& conn, uint8_t& cpu, uint8_t& gpu,
                                 uint8_t& gpuT, uint8_t* cs, uint8_t* gs, uint8_t& sn) {
        AppPcMon::DashSnapshot ds;
        gAppPcMon.getDashSnapshot(ms, ds);
        conn = ds.connected; cpu = ds.cpuPct; gpu = ds.gpuPct; gpuT = ds.gpuTempC;
        sn = ds.sparkCount;
        if (sn > 0) {
            memcpy(cs, ds.cpuSpark, sn);
            memcpy(gs, ds.gpuSpark, sn);
        }
    });
    // Legacy 4210 spectrum/lyric packets also drive the AUDIO page.
    AppPcMon::audioInject = [](uint8_t t, const uint8_t* p, uint16_t n, uint32_t ms) {
        gAppAudio.injectPacket(t, p, n, ms);
    };
    gOffload.begin();
    Serial.printf("[BOOT] 5/5 Ready! IP=%s AP=%d HTTP=80\n", gSnap.ipStr, gSnap.apMode ? 1 : 0);

    if (gCfg.buzzerEnabled(BZM_BOOT_CHORD)) gBuzzer.playBootChord();

    {
        if (gCfg.uiTheme > 1) gCfg.uiTheme = 0;
        const uint8_t maxClock = (gCfg.uiTheme == 0) ? 3 : 2;
        if (gCfg.clockStyle > maxClock) {
            gCfg.clockStyle = 0;
            saveClockStyleFast(0);
        }
    }
    gActiveAppId = AppId::CLOCK;
    gApps[static_cast<int>(gActiveAppId)]->onEnter(gSnap, gCfg);
    gVfd.invalidate();
    gLastRenderMs = millis();
    // #FW-44: Unified 4-level Rhine Lab cold-boot film whenever rhineBootAnim is enabled (M3E OR Rhine!)
    if (gCfg.rhineBootAnim) {
        gCanvas.setGrayEnabled(gCfg.grayMode != 0);
        renderAppPageTo(gTransitions.fbTo_, AppId::CLOCK, millis(), gTransitions.fbToLsb_);
        gTransitions.beginBootIntro(millis(), kRhineHooks);
        gLastRenderMs = 0;
    }
    Serial.println("[BOOT] Entering main loop().");
}

void loop() {
    uint32_t nowMs = millis();
    const uint32_t _lt0Us = micros();
    uint32_t _lsUs = 0, _lpUs = 0, _lrUs = 0, _lvUs = 0;

    // 0. FW-03 non-blocking buzzer engine + live volume / click / DND sync
    gBuzzer.setVolume(gCfg.buzzer_volume);
    gBuzzer.setClickEnabled(gCfg.buzzer_click && gCfg.buzzerEnabled(BZM_WHEEL_CLICK));
    gBuzzer.setMuted(gCfg.dnd_mute);
    gBuzzer.tick(nowMs);
    if (gVfd.bamLabMode() != gCfg.bam_lab_mode) gVfd.setBamLabMode(gCfg.bam_lab_mode);
    if (gVfd.grayMode() != (gCfg.grayMode != 0)) gVfd.setGrayMode(gCfg.grayMode != 0);
    gCanvas.setGrayEnabled(gCfg.grayMode != 0);

    // 1. Poll sensors, radar, wheel, ambient light, and network non-blockingly
    const uint32_t _ts0 = micros();
    if (!gSnap.displaySleeping) {
        gSensors.poll(gSnap, gCfg, nowMs);
    } else if ((nowMs - gLastSleepSensorMs) >= 100UL) {
        // 10 Hz low-rate RTC tick while VFD is sleeping
        gLastSleepSensorMs = nowMs;
        gSensors.poll(gSnap, gCfg, nowMs);
    }
    _lsUs = micros() - _ts0;
    gRadar.poll(gSnap, gCfg, nowMs);
    // FW-03: if user configured a valid desktop max range, sync it to the LD2410D DSP
    // via 0x0007 (runtime-only, never rewrites the radar flash) once locked in eng mode.
    if (gRadar.isLd2410D() && !gRadar.configBusy()) {
        if (gCfg.radarMaxDistCm > 0) {
            if (gRadarAppliedMaxCm != gCfg.radarMaxDistCm) {
                if (gRadar.applyConfigFromSettings(gCfg)) {
                    gRadarAppliedMaxCm = gCfg.radarMaxDistCm;
                    Serial.printf("[RADAR] max distance sync -> %u cm (0x0007)\n", static_cast<unsigned>(gCfg.radarMaxDistCm));
                }
            }
        } else {
            gRadarAppliedMaxCm = 0;
        }
    }
    if (!gSnap.displaySleeping) {
        gInput.pollLightSensor(gSnap, gCfg, nowMs);
    }
    const bool highRateNet = !gSnap.displaySleeping &&
                             (gSnap.offloadActive ||
                              gPortal.hasWsClients() ||
                              (gActiveAppId == AppId::AUDIO) ||
                              (gActiveAppId == AppId::PCMON));
    const uint32_t _tp0 = micros();
    gPortal.loop(nowMs, highRateNet, gSnap.displaySleeping);
    _lpUs = micros() - _tp0;
    // V3.8.31 #5: HTTP callbacks (injectDemoMedia / media packets) stamp fresh millis()
    // timestamps; re-sample so the media sync below never sees a nowMs older than them.
    nowMs = millis();

    // 1.2 FW-05 NotificationInbox unread sync + high-priority popup / invert flash / melody
    {
        NotificationInbox& ib = notificationInbox();
        gSnap.unreadNotifCount = ib.unreadCount();
        const bool popupOn = ib.popupActive(nowMs);
        if (popupOn) {
            const NotificationItem* pit = ib.popupItem();
            if (pit && gInboxPopupShownId != pit->id) {
                gInboxPopupShownId = pit->id;
                gMenuOpen = false;
                gMenuEditBri = false;
                gMenuEditBuz = false;
                gLabOpen = false;
                if (gSnap.displaySleeping) {
                    gManualSleep = false;
                    setDisplayPower(true);
                    gTubeFx.cancelWake(gVfd);   // FW-13 P1: high-priority popup owns the panel; cancel boot/wake ignition
                }
                nowMs = millis();               // FW-13 P1: refresh after blocking powerOn so 320ms flash window is real
                gPopInfo.dismiss(nowMs);
                switch (pit->melodyId) {
                    case 1: if (gCfg.buzzerEnabled(BZM_NOTIFY))   gBuzzer.playAiDone(); break;
                    case 2: if (gCfg.buzzerEnabled(BZM_POMODORO)) gBuzzer.playPomodoroWin(); break;
                    case 3: if (gCfg.buzzerEnabled(BZM_REMINDER)) gBuzzer.playSitReminder(); break;
                    default: if (gCfg.buzzerEnabled(BZM_NOTIFY))  gBuzzer.playMessage(); break;
                }
                gInvertFlashStartMs = nowMs;
                gInvertFlashUntilMs = nowMs + 320UL;
                gLastRenderMs = 0;
            }
            if (gInvertFlashUntilMs != 0) {
                if (nowMs < gInvertFlashUntilMs) {
                    const uint32_t el = nowMs - gInvertFlashStartMs;
                    const bool inv = (((el / 70UL) & 1UL) == 0UL);
                    if (gVfd.invert() != inv) gVfd.setInvert(inv);
                } else {
                    if (gVfd.invert()) gVfd.setInvert(false);
                    gInvertFlashUntilMs = 0;
                }
            }
        } else if (gInvertFlashUntilMs != 0) {
            if (gVfd.invert()) gVfd.setInvert(false);
            gInvertFlashUntilMs = 0;
        }
    }

    // 1.3 FW-03 Continuous sit reminder: accumulate while present, reset after >=2 min real absence
    {
        const bool sitPresent = gSnap.userPresent && (gSnap.radarUartAlive || gSnap.radarPinPresent);
        if (sitPresent) {
            if (gSitLastTickMs == 0) gSitLastTickMs = nowMs;
            const uint32_t elapsed = nowMs - gSitLastTickMs;
            if (elapsed >= 1000UL) {
                const uint32_t whole = elapsed / 1000UL;
                gSitLastTickMs += whole * 1000UL;
                gSitDurationSec += whole;
            }
        } else {
            gSitLastTickMs = nowMs;
            if (gSnap.absenceSec >= 120UL) {
                gSitDurationSec = 0;
                gSitReminded = false;
            }
        }
        gSnap.sitDurationSec = gSitDurationSec;
        if (gCfg.sit_remind_min == 0) {
            gSitReminded = false;
        } else if (sitPresent && !gSitReminded &&
                   gSitDurationSec >= static_cast<uint32_t>(gCfg.sit_remind_min) * 60UL) {
            gSitReminded = true;
            char sitBanner[96];
            const unsigned sitMin = static_cast<unsigned>(gSitDurationSec / 60UL);
            if (gCfg.language == 1) {
                snprintf(sitBanner, sizeof(sitBanner), "久坐提醒：已连续在席 %u 分钟，起来活动一下", sitMin);
            } else {
                snprintf(sitBanner, sizeof(sitBanner), "SIT REMINDER: %u min seated, stretch!", sitMin);
            }
            if (gSnap.displaySleeping) {
                gManualSleep = false;
                setDisplayPower(true);
                gTubeFx.cancelWake(gVfd);
                gLastRenderMs = 0;
            }
            gPopInfo.triggerAlert(sitBanner, nowMs, 9000UL);
            if (gCfg.buzzerEnabled(BZM_REMINDER)) gBuzzer.playSitReminder();
            Serial.printf("[SIT] %s\n", sitBanner);
        }
    }

    if (!gSnap.displaySleeping) {
        gAppAudio.pollPackets(nowMs); // Always accept the live audio/lyric/media stream (UDP 4214)
        gAppAudio.syncMediaTo(gSnap, nowMs);
        // V3.8.22 Two-Stage Track-Change Toast watcher (shows new song title on ANY page!)
        if (gMediaSkipToastUntilMs != 0) {
            if (static_cast<int32_t>(nowMs - gMediaSkipToastUntilMs) >= 0) {
                gMediaSkipToastUntilMs = 0;
            } else if (gSnap.mediaValid && gSnap.mediaTitle[0] != '\0' &&
                       strcmp(gSnap.mediaTitle, gMediaSkipPrevTitle) != 0) {
                gMediaSkipToastUntilMs = 0;
                char trackToast[61];
                if (gSnap.mediaArtist[0] != '\0') {
                    snprintf(trackToast, sizeof(trackToast), "♪ %s - %s", gSnap.mediaTitle, gSnap.mediaArtist);
                } else {
                    snprintf(trackToast, sizeof(trackToast), "♪ %s", gSnap.mediaTitle);
                }
                trimUtf8Tail(trackToast);
                showToast(trackToast, 1900);
            }
        }
        gAppPcMon.pollPackets(nowMs); // Always accept live PC Monitor UDP/COM6 stream!

        // 1.1 Edge-Offload bidirectional UDP 4211 link (LAN host <-> ESP32-S3 1.5s automatic failover!)
        uint8_t curSubMode = 0;
        if (gActiveAppId == AppId::CLOCK) curSubMode = gCfg.clockStyle;
        const int8_t offTrans = gOffload.loop(nowMs, gActiveAppId, curSubMode, gMenuOpen, gSnap, gCfg);
        gOffload.fillAgentSnapshot(gSnap, nowMs);
        uint32_t agentEpoch = 0;
        if (gOffload.consumeAgentEpoch(agentEpoch)) {
            // V3.8.31: Never let a drifting LAN host (N100/PC) overwrite a valid RX8025T or
            // spoof ntpSynced=true (which blocked real SNTP retries). Only accept LAN_AGENT
            // once as an offline emergency seed when the RTC has no valid time.
            const bool rtcInvalid = (!gSnap.rtcOk || gSnap.rtcPowerLost || gSnap.year < 2024);
            if (rtcInvalid && !gSnap.ntpSynced && gLastTimeSyncMs == 0U) {
                applySystemEpoch(agentEpoch, "LAN_AGENT", false);
            }
        }
        gSnap.offloadActive = gCfg.offloadEnabled && gOffload.isActiveFor(gActiveAppId, nowMs);
        gSnap.offloadFps = gOffload.measuredFps();
        gOffload.copyPeerIpStr(gSnap.offloadPeer, sizeof(gSnap.offloadPeer));
        if (offTrans == 1) {
            showToast(gCfg.language == 1 ? "主机算力已接管" : "HOST OFFLOAD ON", 1100);
        } else if (offTrans == -1) {
            showToast(gCfg.language == 1 ? "主机离线 · 切回本地" : "HOST LOST -> LOCAL", 1100);
        }

    } else {
        // V3.8.22/FW-11 Sleep power-save: skip N100 offload, LDR & background math; drain UDP sockets at 2 Hz
        gSnap.offloadActive = false;
        gMediaSkipToastUntilMs = 0;
        if ((nowMs - gLastSleepDrainMs) >= 500UL) {
            gLastSleepDrainMs = nowMs;
            gAppAudio.drainPackets();
            gAppPcMon.drainPackets();
        }
    }

    // 1.5 Background Pomodoro Timer Tick + SD Focus Ledger + Todo Reminder Engine
    if (gAppPomodoro.tickBackground(nowMs, gCfg)) {
        if (gAppPomodoro.consumePhaseDone()) {
            if (gCfg.buzzerEnabled(BZM_POMODORO)) gBuzzer.playPomodoroWin();
        }
        const uint16_t doneMin = gAppPomodoro.consumeCompletedFocusMin();
        if (doneMin > 0) {
            gStore.recordPomodoro(gSnap, doneMin);
            gStore.syncSnapshotSummary(gSnap);
        }
        gManualSleep = false;
        gRadar.notifyUserActivity(nowMs);
        setDisplayPower(true);
        gMenuOpen = false;
        if (gActiveAppId != AppId::POMODORO) {
            switchApp(AppId::POMODORO);
        }
        showToast(gCfg.language == 1
            ? (gCfg.pomoAutoNext ? "阶段完成 已翻沙漏" : "时间到! 请按OK继续")
            : (gCfg.pomoAutoNext ? "NEXT PHASE!" : "TIME UP! PRESS OK"), 1600);
    }

    // SD Black-Box environment logger (every 10 min) & global scheduled Todo reminder checker (1 Hz)
    gStore.tickEnvLogger(gSnap, nowMs);
    static uint32_t sLastStoreSyncMs = 0;
    if (sLastStoreSyncMs == 0 || (nowMs - sLastStoreSyncMs) >= 1000UL) {
        sLastStoreSyncMs = nowMs;
        gStore.refreshDailyStats(gSnap);
        gStore.syncSnapshotSummary(gSnap);
    }
    {
        char alertBanner[96];
        if (gStore.checkDueReminder(gSnap, gCfg.language, alertBanner, sizeof(alertBanner))) {
            fireTodoAlert(alertBanner, nowMs);
        }
    }

    char pomoToast[48];
    if (gAppPomodoro.consumeToast(pomoToast, sizeof(pomoToast))) {
        showToast(pomoToast, 1150);
    }
    if (gAppPomodoro.consumeSettingsDirty()) {
        saveSettings();
    }

    // 2. Drain SW3 wheel & FW-03 SW2 event queues (sampled at >=250Hz even during VFD waits!)
    pollWheelFast();
    WheelEvent ev = WheelEvent::NONE;
    while (popWheelEvent(ev)) {
        dispatchWheelEvent(ev, millis());
    }
    Sw2Button::Event sw2Ev = Sw2Button::Event::NONE;
    while (popSw2Event(sw2Ev)) {
        handleSw2Event(sw2Ev, millis());
    }
    gSeamlessPageFrom = false;

    // 3. Automatic Radar Sleep / Wake Protection (1F 28 61 40 00/01)
    if (!gManualSleep) {
        if (gRadar.wantsSleep() && !gSnap.displaySleeping) {
            setDisplayPower(false);
        } else if (!gRadar.wantsSleep() && gSnap.displaySleeping) {
            setDisplayPower(true);
        }
    }

    // 3.5 V3.8.30 Non-Blocking All-Page Semantic Wake Ignition & Lightning HV Voltage-Sag Pulse
    // Refresh timestamp after HTTP/wheel callbacks so mid-loop triggers (e.g. WebUI lightning) never predate nowMs!
    nowMs = millis();
    if (!gSnap.displaySleeping && !gTubeFx.isWakeActive() && gLastSagPhase == 0) {
        gVfd.updateBrightness(nowMs);              // 60 FPS damped 0xA0 ramp (manual 100ms / auto 1800ms)
        gSnap.currentBrightness = gVfd.brightness();
    }
    if (!gSnap.displaySleeping) {
        if (!gCfg.tubeFxEnabled && gTubeFx.isWakeActive() && !gWakeDemoActive) {
            gTubeFx.cancelWake(gVfd);
            gLastRenderMs = 0;
        }
        // FW-12: tickWake composes each changed zone frame and calls present() to the VFD
        // framebuffer, so both the physical tube and the WebUI left mirror show the forced demo.
        gTubeFx.tickWake(gVfd, gCanvas, nowMs);
        if (gWakeDemoActive && !gTubeFx.isWakeActive()) gWakeDemoActive = false;

        const uint8_t sagPhase = (!gTubeFx.isWakeActive() && gActiveAppId == AppId::CLOCK && !gMenuOpen && !gSnap.offloadActive)
                               ? gAppClock.voltageSagPhase(nowMs, gCfg.tubeFxEnabled != 0)
                               : 0;
        if (sagPhase != gLastSagPhase) {
            if (sagPhase == 1) {
                if (gCfg.buzzerEnabled(BZM_THUNDER)) gBuzzer.playThunderPulse();
                gSagBaseBri = gVfd.brightness();
                const uint16_t surge = (gSagBaseBri + 55 > 500) ? 500 : static_cast<uint16_t>(gSagBaseBri + 55);
                gVfd.setBrightnessImmediate(surge);
            } else if (sagPhase == 2) {
                const uint16_t dip = (gSagBaseBri > 65) ? static_cast<uint16_t>(gSagBaseBri - 65) : 0;
                gVfd.setBrightnessImmediate(dip);
            }
            // sagPhase == 0: resume damped engine from current HW brightness back to target.
            gLastSagPhase = sagPhase;
        }
    } else {
        gLastSagPhase = 0;
    }

    // 4. Automatic GL5528 500-level (tau 1800 ms) / manual B-scheme 10-level (tau 100 ms) target control
    if (!gSnap.displaySleeping && !gTubeFx.isWakeActive() && gLastSagPhase == 0) {
        const uint16_t desiredB = currentRequestedBrightness();
        const uint16_t wantTau = gCfg.autoBrightness ? VfdGp1247::AUTO_TAU_MS : VfdGp1247::MANUAL_TAU_MS;
        if (gVfd.brightnessTau() != wantTau) gVfd.setBrightnessTau(wantTau);
        if (desiredB != gVfd.targetBrightness()) gVfd.setBrightness(desiredB);
        gSnap.currentBrightness = gVfd.brightness();
    }

    // #V12-B: deferred restart after launching valid ota_1 plugin
    if (gPendingPluginRestartMs != 0 && static_cast<int32_t>(nowMs - gPendingPluginRestartMs) >= 0) {
        gPendingPluginRestartMs = 0;
        gVfd.powerOff();
        ESP.restart();
    }

    // 5. Render active app + Astra-Lite overlay + Todo alert flash + dirty-band differential blit
    if (gThemeSaveDueMs != 0 && static_cast<int32_t>(nowMs - gThemeSaveDueMs) >= 0) {
        gThemeSaveDueMs = 0;
        saveSettings();
    }
    bool didRender = false;
    if (!gSnap.displaySleeping) {
        if (gTubeFx.isWakeActive()) {
            // V3.8.29: Wake ignition exclusively owns the VFD framebuffer until finish or wheel interrupt
            gLastRenderMs = nowMs;
            delay(2);
        } else {
            AppBase* app = gApps[static_cast<int>(gActiveAppId)];
            gSnap.netSyncing = gPortal.netSyncing();
            const bool extActive = extCanvas().isActive(nowMs);
            const bool transActive = gTransitions.isActive();
            const bool animActive = transActive || gMenuOpen || gPopInfo.isActive() ||
                                    inboxPopupVisible(nowMs) || gInvertFlashUntilMs != 0 ||
                                    gNotifSlideStartMs != 0 || gTubeFx.isEmpActive();
            const uint32_t frameInterval = extActive ? 16 : (transActive ? 16 : (animActive ? 16 : app->targetFrameMs()));
            if ((nowMs - gLastRenderMs) >= frameInterval) {
                didRender = true;
                const float dt = (nowMs - gLastRenderMs) * 0.001f;
                gLastRenderMs = nowMs;

                const uint32_t _tr0 = micros();
                if (extActive) {
                    extCanvas().blitTo(gCanvas);
                    if (gPopInfo.isActive()) {
                        gPopInfo.updateAndDraw(gCanvas, dt, nowMs, gCfg.uiTheme == 1);
                    }
                } else if (transActive) {
                    // FW-17B boot / theme switch / page switch motion engine owns the panel
                    gTransitions.render(gCanvas, nowMs, gCfg);
                } else {
                    if (gMenuOpen) {
                        renderAstraQuickMenu(dt);
                    } else if (gCfg.offloadEnabled && gOffload.isActiveFor(gActiveAppId, nowMs)) {
                        gOffload.blitToCanvas(gCanvas);
                    } else {
                        app->render(gCanvas, gSnap, gCfg, nowMs);
                    }

                    if (gNotifSlideStartMs != 0) applyNotifSlideOverlay(nowMs);
                    if (gPopInfo.isActive()) {
                        gPopInfo.updateAndDraw(gCanvas, dt, nowMs, gCfg.uiTheme == 1);
                    }
                    if (inboxPopupVisible(nowMs)) {
                        renderInboxPopup(gCanvas, nowMs, &gCfg, gCfg.uiTheme == 1);
                    }
                    // #FW-42: standalone EMP tearing/noise/AC-ripple overlay (zero NVS writes!)
                    if (gTubeFx.isEmpActive()) {
                        gTubeFx.applyEmpIfActive(gCanvas, nowMs);
                    }
                }
                _lrUs = micros() - _tr0;
                const uint32_t _tv0 = micros();
                gVfd.present(15);
                _lvUs = micros() - _tv0;
                gPortal.pushWsMirrorNow(nowMs); // FW-25: zero-latency event-driven WS push
                gPortal.pushUsbMirrorNow(nowMs); // #STUDIO-02: zero-jitter USB-CDC 60FPS push
                gSnap.vfdFps = gVfd.measuredFps();
                gSnap.vfdAvgBytesPerFrame = gVfd.avgBytesPerFrame();
                gSnap.vfdLastFrameUs = gVfd.lastFrameUs();
                gSnap.vfdIntHz = gVfd.intFps();
                gSnap.vfdBamHz = gVfd.bamHz();
                gSnap.vfdGrayActive = gVfd.isGrayActive();
            }
            // V3.8.18 thermal: yield 1 ms when idle between frames so Core 1 enters WAITI sleep
            // instead of 100% 240 MHz busy-spinning (keeps HTTP/UDP latency < 2 ms, much cooler SoC!).
            if (!didRender) {
                delay(1);
            }
        }
    } else {
        gSnap.vfdIntHz = 0.0f;
        delay(25);
    }

    // FW-26: rolling 2s loop latency monitor (excludes idle delay(1)/delay(25) wait)
    {
        const uint32_t totalUs = micros() - _lt0Us;
        // Subtract nominal idle yield so loopMaxMs reflects actual CPU/IO work stalls
        const uint32_t workMs = (totalUs / 1000UL);
        static uint32_t sWinStartMs = 0;
        static WebPortal::LoopTelemetry sWinMax{};
        static WebPortal::LoopTelemetry sPublished{};
        const uint32_t tEndMs = millis();
        if (sWinStartMs == 0) sWinStartMs = tEndMs;
        if (!gSnap.displaySleeping && workMs >= sWinMax.loopMaxMs) {
            sWinMax.loopMaxMs = workMs;
            sWinMax.sensUs = _lsUs;
            sWinMax.portalUs = _lpUs;
            sWinMax.vfdUs = _lvUs;
            sWinMax.renderUs = _lrUs;
        }
        if ((tEndMs - sWinStartMs) >= 2000UL) {
            sPublished = sWinMax;
            sWinMax = WebPortal::LoopTelemetry{};
            sWinStartMs = tEndMs;
            gPortal.setLoopTelemetry(sPublished);
        } else if (sPublished.loopMaxMs == 0 && sWinMax.loopMaxMs > 0) {
            gPortal.setLoopTelemetry(sWinMax);
        }
    }
}
