// ============================================================================
// VFD Desktop Interactive Terminal — Main Firmware Entry (ESP32-S3-N16R8)
// Hardware: Futaba GP1247AI (253x63 VFD, SPI2) + GP1247AI PCB1 V2.2 (FW-01)
// V3.0 Upgrade: Full CN/EN Bilingual UI (10x10 Fusion Pixel) + Pomodoro Timer
//               (4+1 Presets, 2-Step Custom, Pomodoro timers, BG Tick)
//               + Astra-Lite 11-Item Quick Menu (incl. Language & Wallpaper Clk)
// ============================================================================
#include <Arduino.h>
#include <Preferences.h>
#include <nvs.h>
#include <stdio.h>
#include <stddef.h>
#include <sys/time.h>
#include <time.h>

#include "board_pins.h"
#include "app_config.h"
#include "drivers/vfd_gp1247.h"
#include "drivers/gfx_canvas.h"
#include "drivers/sensors.h"
#include "drivers/radar_ld2410.h"
#include "drivers/input_wheel.h"
#include "drivers/buzzer.h"
#include "drivers/sw2_button.h"
#include "drivers/storage_sd.h"
#include "drivers/sd_datastore.h"
#include "ui/astra_lite.h"
#include "ui/lone_trail_pages.h"
#include "ui/lone_trail_kit.h"
#include "ui/ui_transition.h"
#include "ui/vfd_tube_fx.h"

#include "apps/app_clock.h"
#include "apps/app_pomodoro.h"
#include "apps/app_badapple.h"
#include "apps/app_pcmon.h"
#include "apps/app_dashboard.h"
#include "apps/app_audio.h"
#include "apps/app_briefing.h"
#include "apps/app_inbox.h"
#include "apps/app_lab.h"
#include "drivers/custom_card_store.h"
#include "net/web_portal.h"
#include "net/ext_canvas.h"
#include "net/plugin_slot.h"
#include "net/offload_link.h"

// ---- Global Hardware & App Instances ----
static DeviceSettings gCfg;
static SensorSnapshot gSnap;
static Preferences    gPrefs;

static VfdGp1247       gVfd;
static GfxCanvas       gCanvas(gVfd.framebuffer(), &gVfd.framebufferLsb());
static Buzzer          gBuzzer;
static Sw2Button       gSw2;
static SensorHub       gSensors;
static RadarLd2410     gRadar;
static InputController gInput;
static StorageSd       gSd;
static SdDataStore     gStore;

static AppClock     gAppClock;
static AppPomodoro  gAppPomodoro;
static AppBadApple  gAppBadApple(gSd);
static AppPcMon     gAppPcMon;
static AppDashboard gAppDashboard(gStore, gVfd);
static AppPixelWash gAppPixelWash;
static AppAudio     gAppAudio;
static AppBriefing  gAppBriefing(gStore, gAppPomodoro, [](uint8_t cmd) { return gAppAudio.sendMediaCmd(cmd); });
static AppInbox     gAppInbox;
static AppLab3d     gAppLab3d;
static AppMusicBox  gAppMusicBox(gBuzzer);
static AppLabGame   gAppLabGame(gBuzzer);

// FW-05 V4.0: 6 main ring apps (pageOrder[0..5]) + independent lab apps & Minus-One
static AppBase* gApps[static_cast<int>(AppId::COUNT)] = {
    &gAppClock,      // 0 CLOCK
    &gAppClock,      // 1 DEPRECATED_UNUSED -> safe CLOCK fallback
    &gAppAudio,      // 2 AUDIO
    &gAppPcMon,      // 3 PCMON
    &gAppBadApple,   // 4 lab BADAPPLE
    &gAppPomodoro,   // 5 POMODORO
    &gAppDashboard,  // 6 DASHBOARD
    &gAppPixelWash,  // 7 lab PIXEL_WASH
    &gAppBriefing,   // 8 BRIEFING
    &gAppInbox,      // 9 INBOX
    &gAppLab3d,      // 10 LAB3D
    &gAppMusicBox,   // 11 MUSICBOX
    &gAppLabGame     // 12 LABGAME
};

static WebPortal gPortal(gVfd, gSd, gStore, gAppBadApple, gAppPomodoro, gRadar, gBuzzer, gCfg, gSnap);
static OffloadLink gOffload;

// FW-17B Rhine motion engine hooks (micro acoustics respect volume / DND mute / alert=false)
static void rhineHookTypeTick(uint8_t step) { if (gCfg.buzzerEnabled(BZM_UI_TRANS)) gBuzzer.playRhineTypeTick(step); }
static void rhineHookConfirm() { if (gCfg.buzzerEnabled(BZM_UI_TRANS)) gBuzzer.playRhineConfirm(); }
static void rhineHookDecrypt() { if (gCfg.buzzerEnabled(BZM_UI_TRANS)) gBuzzer.playRhineDecrypt(); }
static void rhineHookMuelsyseDrop() { if (gCfg.buzzerEnabled(BZM_UI_TRANS)) gBuzzer.playMuelsyseDrop(); }
static const UiTransitionEngine::Hooks kRhineHooks = {
    rhineHookTypeTick, rhineHookConfirm, rhineHookDecrypt, rhineHookMuelsyseDrop
};
static UiTransitionEngine gTransitions;
static uint32_t gMenuOpenMs = 0;
static bool gSeamlessPageFrom = false;

static AppId    gActiveAppId = AppId::CLOCK;
static uint32_t gLastRenderMs = 0;
static bool     gForceRenderNow = false;
static bool     gManualSleep = false;
static uint32_t gMediaSkipToastUntilMs = 0;
static char     gMediaSkipPrevTitle[64]{};
static uint32_t gLastSleepSensorMs = 0;
static uint32_t gLastSleepDrainMs = 0;
static uint16_t gInboxPopupShownId = 0;
static uint32_t gInvertFlashStartMs = 0;
static uint32_t gInvertFlashUntilMs = 0;

// FW-03 SW2 (GPIO0 / KEY_BOOT) event queue (zero-heap, sampled at >=250 Hz in fastTick)
static constexpr uint8_t SW2_Q_SIZE = 4;
static Sw2Button::Event gSw2Q[SW2_Q_SIZE]{};
static uint8_t gSw2QHead = 0;
static uint8_t gSw2QTail = 0;

// FW-03 sit reminder + notification-center placeholder + radar max-distance sync state
static uint32_t gSitDurationSec = 0;
static uint32_t gSitLastTickMs = 0;
static bool     gSitReminded = false;
static bool     gNotifCenterOpen = false;   // FW-05 Inbox placeholder hook
static AppId    gNotifReturnApp = AppId::CLOCK; // FW-19 special page: return to the page we came from
static bool     gSkipPageAnim = false;          // FW-19: INBOX special page uses its own 200ms slide
static uint32_t gNotifSlideStartMs = 0;
static int8_t   gNotifSlideDir = 0;             // +1 slide-in from bottom, -1 slide-up exit
static uint8_t  gNotifSlideBuf[GfxCanvas::BANDS][GfxCanvas::W];
static uint8_t  gNotifSlideTmp[GfxCanvas::BANDS][GfxCanvas::W];
static uint8_t  gNotifSlideBufLsb[GfxCanvas::BANDS][GfxCanvas::W];
static uint8_t  gNotifSlideTmpLsb[GfxCanvas::BANDS][GfxCanvas::W];
static uint16_t gRadarAppliedMaxCm = 0xFFFF;

// V3.8.27: Zero-heap 8-slot WheelEvent ring queue sampled every >=4ms inside VFD UART waits (0 missed keys!)
static constexpr uint8_t WHEEL_Q_SIZE = 8;
static WheelEvent gWheelQ[WHEEL_Q_SIZE]{};
static uint8_t gWheelQHead = 0;
static uint8_t gWheelQTail = 0;

static inline void pushWheelEvent(WheelEvent ev) {
    if (ev == WheelEvent::NONE) return;
    const uint8_t next = static_cast<uint8_t>((gWheelQHead + 1u) % WHEEL_Q_SIZE);
    if (next == gWheelQTail) {
        gWheelQTail = static_cast<uint8_t>((gWheelQTail + 1u) % WHEEL_Q_SIZE);
    }
    gWheelQ[gWheelQHead] = ev;
    gWheelQHead = next;
}

static inline bool popWheelEvent(WheelEvent& out) {
    if (gWheelQHead == gWheelQTail) return false;
    out = gWheelQ[gWheelQTail];
    gWheelQTail = static_cast<uint8_t>((gWheelQTail + 1u) % WHEEL_Q_SIZE);
    return true;
}

// ---- Astra-Lite Easing UI Controllers (zero heap alloc) ----
// 8 app pages + 6 system rows; the toggle block is derived, never hard-coded.
// FW-04 V4.0 Astra menu: 8 items + submenu (FW-20 renamed to MODULES / 扩展模块)
static constexpr uint8_t MITEM_LANG   = 0;
static constexpr uint8_t MITEM_THEME  = 1;
static constexpr uint8_t MITEM_MANBR  = 2;
static constexpr uint8_t MITEM_AUTOB  = 3;
static constexpr uint8_t MITEM_BUZZER = 4;
static constexpr uint8_t MITEM_CLICK  = 5;
static constexpr uint8_t MITEM_RADAR  = 6;
static constexpr uint8_t MITEM_WASH   = 7;
static constexpr uint8_t MITEM_LAB    = 8;
static constexpr uint8_t MENU_ITEM_COUNT = 9;

// FW-11: electronic ocean removed -> MODULES submenu now has 4 apps (+ optional plugin) + BACK row
static constexpr uint8_t LAB_RETRO  = 0;
static constexpr uint8_t LAB_BAM    = 1;
static constexpr uint8_t LAB_MUSIC  = 2;
static constexpr uint8_t LAB_GAME   = 3;
static constexpr uint8_t LAB_PLUGIN = 4;
static constexpr uint8_t LAB_BASE_COUNT = 4;
static uint32_t gPendingPluginRestartMs = 0;
static bool labHasPlugin() {
    return pluginSlot().inspect().installed;
}
static uint8_t labActiveCount() {
    // v1.2.2: always append explicit "<- BACK" row at the end of MODULES submenu
    return static_cast<uint8_t>(LAB_BASE_COUNT + (labHasPlugin() ? 1 : 0) + 1);
}
static AstraPopInfo gPopInfo;
static VfdTubeFx    gTubeFx;
static uint8_t      gLastSagPhase = 0;
static uint16_t     gSagBaseBri = 0;
static bool      gMenuOpen = false;
static bool      gMenuEditBri = false;   // manual brightness two-level editor
static bool      gMenuEditBuz = false;   // FW-04 buzzer volume two-level editor
static uint8_t   gMenuIdx = 0;
static uint8_t   gMenuScrollTop = 0;
static bool      gLabOpen = false;       // FW-04 MODULES / 扩展模块 submenu
static uint8_t   gMenuLabIdx = 0;
static uint8_t   gMenuLabScrollTop = 0;
static AstraEase gMenuSelY;
static AstraEase gMenuSelW;
static AstraEase gMenuBarY;
static AstraEase gToggleLang;
static AstraEase gToggleAutoB;
static AstraEase gToggleClick;
static AstraEase gToggleRadar;
static AstraEase gToggleBam;
static AstraEase gToggleTheme;
static uint32_t  gLastTimeSyncMs = 0;

static int findPageSlot(AppId id) {
    if (id == AppId::BRIEFING) return static_cast<int>(MAIN_APP_COUNT);
    const uint8_t target = static_cast<uint8_t>(id);
    for (int i = 0; i < static_cast<int>(MAIN_APP_COUNT); ++i) {
        if (gCfg.pageOrder[i] == target) return i;
    }
    return 0;
}

static const char* menuLabel(uint8_t idx) {
    static const char* const LABELS_EN[MENU_ITEM_COUNT] = {
        "LANGUAGE", "UI THEME", "MANUAL BRIGHT", "AUTO BRIGHT", "BUZZER VOLUME",
        "WHEEL CLICK", "RADAR SLEEP", "PIXEL WASH", "MODULES"
    };
    static const char* const LABELS_CN[MENU_ITEM_COUNT] = {
        "系统语言", "界面主题", "手动亮度", "自动亮度", "蜂鸣器音量",
        "拨轮按键音", "雷达自动息屏", "护屏洗屏", "扩展模块"
    };
    if (idx >= MENU_ITEM_COUNT) return "";
    return (gCfg.language == 1) ? LABELS_CN[idx] : LABELS_EN[idx];
}

static const char* labLabel(uint8_t idx) {
    static const char* const LABELS_EN[LAB_BASE_COUNT] = {
        "RETRO VIDEO", "3D WIREFRAME & BAM", "8-BIT MUSIC BOX", "WIDE MINI GAME"
    };
    static const char* const LABELS_CN[LAB_BASE_COUNT] = {
        "复古视频", "3D 线框 & BAM", "8-bit 音乐盒", "宽屏小游戏"
    };
    const uint8_t lc = labActiveCount();
    if (idx == static_cast<uint8_t>(lc - 1)) {
        return (gCfg.language == 1) ? "<- 返回" : "<- BACK";
    }
    if (labHasPlugin() && idx == LAB_PLUGIN) {
        static char pBuf[48];
        const PluginSlotManager::SlotInfo info = pluginSlot().inspect();
        if (gCfg.language == 1) snprintf(pBuf, sizeof(pBuf), "启动插件槽 (%.22s)", info.name[0] ? info.name : "PLUGIN");
        else                    snprintf(pBuf, sizeof(pBuf), "PLUGIN: %.22s", info.name[0] ? info.name : "APP");
        return pBuf;
    }
    if (idx >= LAB_BASE_COUNT) return "";
    return (gCfg.language == 1) ? LABELS_CN[idx] : LABELS_EN[idx];
}

// legacy v6/v7 page order migrations (pre-V4 layouts)
static uint8_t migrateAppIndexV6toV7(uint8_t old) {
    static const uint8_t MAP[7] = {1, 0, 5, 4, 3, 6, 7};
    if (old >= 7) return static_cast<uint8_t>(AppId::CLOCK);
    return MAP[old];
}

static void saveSettings();
static void saveClockStyleFast(uint8_t style);
static void syncMenuTargets(bool snapNow);

static void loadSettings() {
    gCfg.setDefaults();
    bool migrated = false;
    bool didMigrate = false;
    bool hasClkKey = false;
    uint8_t clkKeyVal = 0;
    if (gPrefs.begin("vfdterm", true)) {
        const size_t len = gPrefs.getBytesLength("cfg");
        if (len > 0) {
            DeviceSettings tmp;
            tmp.setDefaults();
            // Initial bounded read only to inspect oldVer; each migration branch below re-reads
            // the exact prefix with offsetof() so old tail padding never overwrites new tail fields.
            const size_t copyLen = (len < sizeof(DeviceSettings)) ? len : sizeof(DeviceSettings);
            gPrefs.getBytes("cfg", &tmp, copyLen);
            const uint16_t oldVer = tmp.version;
            auto reloadPrefix = [&](size_t limit) {
                tmp.setDefaults();
                const size_t n = (len < limit) ? len : limit;
                // ESP-IDF nvs_get_blob() fails silently if maxLen < storedLen (e.g. struct tail padding!).
                // Always read full stored length first, then memcpy only the requested prefix bytes.
                if (len <= sizeof(DeviceSettings)) {
                    uint8_t raw[sizeof(DeviceSettings)];
                    if (gPrefs.getBytes("cfg", raw, len) == len) {
                        memcpy(&tmp, raw, n);
                    }
                } else {
                    // Older blob larger than current struct (rare); best-effort fallback
                    uint8_t* raw = static_cast<uint8_t*>(malloc(len));
                    if (raw) {
                        if (gPrefs.getBytes("cfg", raw, len) == len) {
                            memcpy(&tmp, raw, n);
                        }
                        free(raw);
                    }
                }
            };
            if (oldVer == SETTINGS_SCHEMA_VERSION && len == sizeof(DeviceSettings)) {
                migrated = true;
            } else if (oldVer == 26) {
                reloadPrefix(offsetof(DeviceSettings, buzzerMaskLo));
                uint16_t mask = BZM_ALL;
                if (!tmp.buzzer_click) mask &= static_cast<uint16_t>(~BZM_WHEEL_CLICK);
                if (!tmp.bootSfxEn)    mask &= static_cast<uint16_t>(~BZM_TUBE_ARC);
                tmp.setBuzzerMask(mask);
                tmp.version = SETTINGS_SCHEMA_VERSION;
                migrated = true;
                didMigrate = true;
            } else if (oldVer == 25) {
                reloadPrefix(offsetof(DeviceSettings, wakeAnimMode));
                tmp.wakeAnimMode = 0;
                uint16_t mask = BZM_ALL;
                if (!tmp.buzzer_click) mask &= static_cast<uint16_t>(~BZM_WHEEL_CLICK);
                if (!tmp.bootSfxEn)    mask &= static_cast<uint16_t>(~BZM_TUBE_ARC);
                tmp.setBuzzerMask(mask);
                tmp.version = SETTINGS_SCHEMA_VERSION;
                migrated = true;
                didMigrate = true;
            } else if (oldVer == 24) {
                reloadPrefix(offsetof(DeviceSettings, bootSfxEn));
                tmp.bootSfxEn = true;
                tmp.ballastAgingEn = true;
                tmp.ballastAgingFreq = 1;
                tmp.wakeAnimMode = 0;
                uint16_t mask = BZM_ALL;
                if (!tmp.buzzer_click) mask &= static_cast<uint16_t>(~BZM_WHEEL_CLICK);
                tmp.setBuzzerMask(mask);
                tmp.version = SETTINGS_SCHEMA_VERSION;
                migrated = true;
                didMigrate = true;
            } else if (oldVer == 23) {
                reloadPrefix(offsetof(DeviceSettings, grayMode));
                tmp.grayMode = 1;
                tmp.bootSfxEn = true;
                tmp.ballastAgingEn = true;
                tmp.ballastAgingFreq = 1;
                tmp.wakeAnimMode = 0;
                uint16_t mask = BZM_ALL;
                if (!tmp.buzzer_click) mask &= static_cast<uint16_t>(~BZM_WHEEL_CLICK);
                tmp.setBuzzerMask(mask);
                tmp.version = SETTINGS_SCHEMA_VERSION;
                migrated = true;
                didMigrate = true;
            } else if (oldVer == 22) {
                reloadPrefix(offsetof(DeviceSettings, summaryLayout));
                tmp.summaryLayout = 0;
                tmp.summaryOrder[0] = 0; tmp.summaryOrder[1] = 1; tmp.summaryOrder[2] = 2; tmp.summaryOrder[3] = 3;
                tmp.grayMode = 1;
                tmp.bootSfxEn = true;
                tmp.ballastAgingEn = true;
                tmp.ballastAgingFreq = 1;
                tmp.wakeAnimMode = 0;
                uint16_t mask = BZM_ALL;
                if (!tmp.buzzer_click) mask &= static_cast<uint16_t>(~BZM_WHEEL_CLICK);
                tmp.setBuzzerMask(mask);
                tmp.version = SETTINGS_SCHEMA_VERSION;
                migrated = true;
                didMigrate = true;
            } else if (oldVer == 21) {
                reloadPrefix(offsetof(DeviceSettings, summaryLayout));
                tmp.wheelSwapLR = 0;
                tmp.summaryLayout = 0;
                tmp.summaryOrder[0] = 0; tmp.summaryOrder[1] = 1; tmp.summaryOrder[2] = 2; tmp.summaryOrder[3] = 3;
                tmp.grayMode = 1;
                tmp.bootSfxEn = true;
                tmp.ballastAgingEn = true;
                tmp.ballastAgingFreq = 1;
                tmp.wakeAnimMode = 0;
                uint16_t mask = BZM_ALL;
                if (!tmp.buzzer_click) mask &= static_cast<uint16_t>(~BZM_WHEEL_CLICK);
                tmp.setBuzzerMask(mask);
                tmp.version = SETTINGS_SCHEMA_VERSION;
                migrated = true;
                didMigrate = true;
            } else if (oldVer == 20) {
                // v20 -> v22 (FW-17/FW-24): read exactly through offsetof(uiTheme); new v21 tail keeps defaults.
                reloadPrefix(offsetof(DeviceSettings, uiTheme));
                tmp.version = SETTINGS_SCHEMA_VERSION;
                tmp.uiTheme = 0;
                tmp.pageAnimMode = 2;
                tmp.rhineBootAnim = true;
                tmp.wheelSwapLR = 0;
                migrated = true;
                didMigrate = true;
            } else if (oldVer == 19) {
                // v19 -> v22 (FW-12/FW-24): read exactly through offsetof(clock24h); tail default true.
                reloadPrefix(offsetof(DeviceSettings, clock24h));
                tmp.version = SETTINGS_SCHEMA_VERSION;
                tmp.clock24h = true;
                tmp.wheelSwapLR = 0;
                migrated = true;
                didMigrate = true;
            } else if (oldVer == 18) {
                // v18 -> v22: prefix ends before biliUid; bili + clock24h tails stay defaults.
                reloadPrefix(offsetof(DeviceSettings, biliUid));
                tmp.version = SETTINGS_SCHEMA_VERSION;
                tmp.clock24h = true;
                tmp.wheelSwapLR = 0;
                migrated = true;
                didMigrate = true;
            } else if (oldVer == 17) {
                // v17 -> v22: read through offsetof(biliUid); migrate pageOrder to V4 5-slot ring.
                reloadPrefix(offsetof(DeviceSettings, biliUid));
                uint8_t oldOrd[8];
                memcpy(oldOrd, tmp.pageOrder, 8);
                DeviceSettings::migratePageOrderToV4(oldOrd, tmp.pageOrder);
                tmp.wheelSwapLR = 0;
                tmp.version = SETTINGS_SCHEMA_VERSION;
                migrated = true;
                didMigrate = true;
            } else if (oldVer == 16) {
                // v16 -> v22: read through offsetof(biliUid); buzzer 0..3 -> 0/1..8 + V4 pageOrder.
                reloadPrefix(offsetof(DeviceSettings, biliUid));
                static const uint8_t BUZ_MAP[4] = {0, 2, 5, 8};
                const uint8_t oldVol = tmp.buzzer_volume;
                tmp.buzzer_volume = (oldVol <= 3) ? BUZ_MAP[oldVol] : 5;
                uint8_t oldOrd[8];
                memcpy(oldOrd, tmp.pageOrder, 8);
                DeviceSettings::migratePageOrderToV4(oldOrd, tmp.pageOrder);
                tmp.wheelSwapLR = 0;
                tmp.version = SETTINGS_SCHEMA_VERSION;
                migrated = true;
                didMigrate = true;
            } else if (oldVer == 15) {
                // v15 -> v22: read only through offsetof(manualBrightLevel) (v16 tail starts there).
                reloadPrefix(offsetof(DeviceSettings, manualBrightLevel));
                const uint16_t oldTarget = tmp.vfd_brightness;
                tmp.manualBrightLevel = (oldTarget <= 500) ? brightnessValueToLevel(oldTarget) : 6;
                tmp.syncManualBrightness();
                const uint8_t oldMin = tmp.minBrightness;
                const uint8_t oldMax = tmp.maxBrightness;
                if (oldMin >= 1 && oldMin <= 8 && oldMax >= 1 && oldMax <= 8 && oldMax >= oldMin) {
                    tmp.autoMinBright = static_cast<uint16_t>((static_cast<uint32_t>(oldMin) * 500u + 4u) / 8u);
                    tmp.autoMaxBright = static_cast<uint16_t>((static_cast<uint32_t>(oldMax) * 500u + 4u) / 8u);
                } else {
                    tmp.autoMinBright = 20;
                    tmp.autoMaxBright = 480;
                }
                // v15->v17 buzzer volume 0..3 -> 0/1..8 acoustic steps
                static const uint8_t BUZ_MAP15[4] = {0, 2, 5, 8};
                const uint8_t oldVol15 = tmp.buzzer_volume;
                tmp.buzzer_volume = (oldVol15 <= 3) ? BUZ_MAP15[oldVol15] : 5;
                uint8_t oldOrd15[8];
                memcpy(oldOrd15, tmp.pageOrder, 8);
                DeviceSettings::migratePageOrderToV4(oldOrd15, tmp.pageOrder);
                tmp.wheelSwapLR = 0;
                tmp.version = SETTINGS_SCHEMA_VERSION;
                migrated = true;
                didMigrate = true;
            } else {
                // schema <= 14 (gyro fields, old brightness layout): preserve the layout-compatible
                // prefix up to tzOffsetSec and reset the remaining V4.0 fields to defaults.
                DeviceSettings fresh;
                fresh.setDefaults();
                memcpy(fresh.wifiSsid, tmp.wifiSsid, sizeof(fresh.wifiSsid));
                memcpy(fresh.wifiPass, tmp.wifiPass, sizeof(fresh.wifiPass));
                memcpy(fresh.hostname, tmp.hostname, sizeof(fresh.hostname));
                memcpy(fresh.ntpServer, tmp.ntpServer, sizeof(fresh.ntpServer));
                fresh.tzOffsetSec = tmp.tzOffsetSec;
                if (oldVer == 14) {
                    const uint8_t legacyManual = reinterpret_cast<const uint8_t*>(&tmp)[offsetof(DeviceSettings, vfd_brightness)];
                    if (legacyManual >= 1 && legacyManual <= 8) {
                        const uint16_t target = static_cast<uint16_t>((legacyManual * 500u + 4u) / 8u);
                        fresh.manualBrightLevel = brightnessValueToLevel(target);
                    }
                }
                fresh.syncManualBrightness();
                fresh.version = SETTINGS_SCHEMA_VERSION;
                tmp = fresh;
                migrated = true;
                didMigrate = true;
            }
            if (migrated) {
                gCfg = tmp;
            }
        }
        if (gPrefs.isKey("clk_s")) {
            hasClkKey = true;
            clkKeyVal = gPrefs.getUChar("clk_s", gCfg.clockStyle);
        }
        gPrefs.end();
    }
    if (hasClkKey) {
        gCfg.clockStyle = clkKeyVal;
    }
    if (!DeviceSettings::isValidPageOrder(gCfg.pageOrder)) {
        // FW-19: migrate legacy 6-slot v21 order (drop INBOX=9, preserve surviving relative order,
        // pin CLOCK at 0, pad missing 5th page) BEFORE falling back to defaults.
        uint8_t migratedOrd[8] = {0};
        DeviceSettings::migratePageOrderToV4(gCfg.pageOrder, migratedOrd);
        if (DeviceSettings::isValidPageOrder(migratedOrd)) {
            memcpy(gCfg.pageOrder, migratedOrd, 8);
            didMigrate = true; // persist 5-slot pageOrder once while keeping NVS schema v21
        } else {
            for (int i = 0; i < MAIN_APP_COUNT; ++i) gCfg.pageOrder[i] = V4_MAIN_RING[i];
            for (int i = MAIN_APP_COUNT; i < 8; ++i) gCfg.pageOrder[i] = 0;
            didMigrate = true;
        }
    }
    if (gCfg.weatherDemo > 21) gCfg.weatherDemo = 0;
    // V3.8.30 (NVS v14): AHT20 climate-compensation bounds (guards corrupt/old NVS blobs).
    if (gCfg.ahtTempOffDeci < -100) gCfg.ahtTempOffDeci = -100;
    else if (gCfg.ahtTempOffDeci > 100) gCfg.ahtTempOffDeci = 100;
    if (gCfg.ahtRhOffPct < -20) gCfg.ahtRhOffPct = -20;
    else if (gCfg.ahtRhOffPct > 20) gCfg.ahtRhOffPct = 20;
    if (gCfg.ahtAutoComp > 1) gCfg.ahtAutoComp = 1;
    if (gCfg.ahtSocKPermille > 300) gCfg.ahtSocKPermille = 300;
    if (gCfg.ahtBriKCent > 50) gCfg.ahtBriKCent = 50;
    if (gCfg.manualBrightLevel < 1) gCfg.manualBrightLevel = 1;
    if (gCfg.manualBrightLevel > MANUAL_BRIGHT_LEVELS) gCfg.manualBrightLevel = MANUAL_BRIGHT_LEVELS;
    gCfg.syncManualBrightness();
    // legacy deprecated slots kept bounded for old binaries
    gCfg.minBrightness = constrain(gCfg.minBrightness, static_cast<uint8_t>(1), static_cast<uint8_t>(8));
    gCfg.maxBrightness = constrain(gCfg.maxBrightness, gCfg.minBrightness, static_cast<uint8_t>(8));
    if (gCfg.autoMinBright > 500) gCfg.autoMinBright = 500;
    if (gCfg.autoMaxBright > 500) gCfg.autoMaxBright = 500;
    if (gCfg.autoMaxBright < gCfg.autoMinBright) {
        const uint16_t t = gCfg.autoMaxBright;
        gCfg.autoMaxBright = gCfg.autoMinBright;
        gCfg.autoMinBright = t;
    }
    if (gCfg.autoMaxBright < 15) gCfg.autoMaxBright = 15;
    if (gCfg.buzzer_volume > 8) gCfg.buzzer_volume = 5;
    if (gCfg.sit_remind_min != 0) gCfg.sit_remind_min = constrain(gCfg.sit_remind_min, static_cast<uint16_t>(5), static_cast<uint16_t>(180));
    if (gCfg.defaultApp == static_cast<uint8_t>(AppId::DEPRECATED_UNUSED)) {
        gCfg.defaultApp = static_cast<uint8_t>(AppId::CLOCK);
    }
    if (gCfg.defaultApp >= static_cast<uint8_t>(AppId::COUNT) || !isMainRingApp(gCfg.defaultApp)) {
        gCfg.defaultApp = static_cast<uint8_t>(AppId::CLOCK);
    }
    // Clamp uiTheme BEFORE computing maxClock so M3E 4/4 (clockStyle==3) is never mis-clamped!
    if (gCfg.uiTheme > 1) gCfg.uiTheme = 0;
    const uint8_t maxClock = (gCfg.uiTheme == 0) ? 3 : 2;
    if (gCfg.clockStyle > maxClock) gCfg.clockStyle = 0;
    gCfg.buzzerMaskHi &= 0x01u;
    if (gCfg.buzzerMask() == 0 && gCfg.buzzer_click) {
        gCfg.setBuzzerMask(BZM_WHEEL_CLICK);
    }
    // FW-17 v21 & FW-31 v23 tail clamps
    if (gCfg.pageAnimMode > 2) gCfg.pageAnimMode = 2;
    if (gCfg.summaryLayout > 2) gCfg.summaryLayout = 0;
    if (gCfg.grayMode > 1) gCfg.grayMode = 1;
    if (!DeviceSettings::isValidSummaryOrder(gCfg.summaryOrder)) {
        gCfg.summaryOrder[0] = 0; gCfg.summaryOrder[1] = 1;
        gCfg.summaryOrder[2] = 2; gCfg.summaryOrder[3] = 3;
        didMigrate = true;
    }
    if (gCfg.language > 1) gCfg.language = 1;
    if (gCfg.pomoPreset > 4) gCfg.pomoPreset = 0;
    if (gCfg.pomoStyle > 2) gCfg.pomoStyle = 0;
    gCfg.pomoFocusMin = constrain(gCfg.pomoFocusMin, static_cast<uint8_t>(5), static_cast<uint8_t>(95));
    gCfg.pomoShortMin = constrain(gCfg.pomoShortMin, static_cast<uint8_t>(1), static_cast<uint8_t>(30));
    gCfg.pomoLongMin  = constrain(gCfg.pomoLongMin, static_cast<uint8_t>(5), static_cast<uint8_t>(60));
    gCfg.pomoRounds   = constrain(gCfg.pomoRounds, static_cast<uint8_t>(2), static_cast<uint8_t>(6));
    gCfg.pomoWarmupRounds = constrain(gCfg.pomoWarmupRounds, static_cast<uint8_t>(1), static_cast<uint8_t>(3));
    gCfg.oceanTideOffsetMin = constrain(gCfg.oceanTideOffsetMin, static_cast<int16_t>(-360), static_cast<int16_t>(360));
    gCfg.tzOffsetSec = constrain(gCfg.tzOffsetSec, static_cast<int32_t>(-12 * 3600), static_cast<int32_t>(14 * 3600));
    gCfg.wifiSsid[sizeof(gCfg.wifiSsid) - 1] = '\0';
    gCfg.wifiPass[sizeof(gCfg.wifiPass) - 1] = '\0';
    gCfg.hostname[sizeof(gCfg.hostname) - 1] = '\0';
    if (gCfg.hostname[0] == '\0') strncpy(gCfg.hostname, "vfd", sizeof(gCfg.hostname) - 1);
    gCfg.ntpServer[sizeof(gCfg.ntpServer) - 1] = '\0';
    if (gCfg.ntpServer[0] == '\0') strncpy(gCfg.ntpServer, "ntp.aliyun.com", sizeof(gCfg.ntpServer) - 1);
    gCfg.videoFile[sizeof(gCfg.videoFile) - 1] = '\0';
    if (strncmp(gCfg.videoFile, "/video/", 7) != 0 || strstr(gCfg.videoFile, "..") != nullptr) {
        strncpy(gCfg.videoFile, "/video/badapple.vfdv", sizeof(gCfg.videoFile) - 1);
        gCfg.videoFile[sizeof(gCfg.videoFile) - 1] = '\0';
    }
    gCfg.offloadHost[sizeof(gCfg.offloadHost) - 1] = '\0';
    // FW-10: Bilibili native follower config guards (keep existing user NVS UID untouched; empty disables polling).
    gCfg.biliUid[sizeof(gCfg.biliUid) - 1] = '\0';
    if (!isValidBiliUidStr(gCfg.biliUid)) {
        memset(gCfg.biliUid, 0, sizeof(gCfg.biliUid));
        gCfg.biliEnabled = false;
    }
    if (gCfg.biliIntervalMin < 1 || gCfg.biliIntervalMin > 1440) gCfg.biliIntervalMin = 10;
    if (gCfg.biliCardSlot > 3) gCfg.biliCardSlot = 1;
    gCfg.weatherCity[sizeof(gCfg.weatherCity) - 1] = '\0';
    if (gCfg.weatherSource > 1) gCfg.weatherSource = 0;
    gCfg.qweatherHost[sizeof(gCfg.qweatherHost) - 1] = '\0';
    gCfg.qweatherKey[sizeof(gCfg.qweatherKey) - 1] = '\0';
    gCfg.qweatherLocId[sizeof(gCfg.qweatherLocId) - 1] = '\0';
    if (gCfg.tubeFxEnabled > 1)   gCfg.tubeFxEnabled = 1;
    if (gCfg.tubeIgniteStyle > 3) gCfg.tubeIgniteStyle = 2; // FW-12/13: 0=off 1=soft 2=standard 3=sharp (0 freely selectable)
    if (gCfg.tubeSleepStyle > 1)  gCfg.tubeSleepStyle = 1;
    if (gCfg.ballastAgingFreq > 3) gCfg.ballastAgingFreq = 1;
    if (gCfg.wakeAnimMode > 1) gCfg.wakeAnimMode = 0;
    if (gCfg.tubeAgedBallast > 2) gCfg.tubeAgedBallast = 1;
    if (gCfg.wheelSwapLR > 1)     gCfg.wheelSwapLR = 0;
    if (gCfg.radarMaxDistCm != 0) {
        gCfg.radarMaxDistCm = constrain(gCfg.radarMaxDistCm, static_cast<uint16_t>(70), static_cast<uint16_t>(1000));
    }
    gCfg.pomoDailyGoalMin = constrain(gCfg.pomoDailyGoalMin, static_cast<uint16_t>(15), static_cast<uint16_t>(600));
    if (gCfg.weatherCity[0] == '\0' || !isfinite(gCfg.weatherLat) || !isfinite(gCfg.weatherLon) ||
        gCfg.weatherLat < -90.0f || gCfg.weatherLat > 90.0f ||
        gCfg.weatherLon < -180.0f || gCfg.weatherLon > 180.0f) {
        // P2: reset ONLY weather coords/city without wiping pageOrder/weatherDemo
        memset(gCfg.weatherCity, 0, sizeof(gCfg.weatherCity));
        strncpy(gCfg.weatherCity, "上海", sizeof(gCfg.weatherCity) - 1);
        gCfg.weatherLat = 31.23f;
        gCfg.weatherLon = 121.47f;
    }
    if (didMigrate) saveSettings(); // FW-13/FW-24: persist migrated blob once (never on normal boot)
    nvs_stats_t nvsSt{};
    if (nvs_get_stats(nullptr, &nvsSt) == ESP_OK) {
        Serial.printf("[BOOT] Restored uiTheme=%u clockStyle=%u (clkKey=%d nvsUsed=%u nvsFree=%u nvsTotal=%u cfgSize=%u)\n",
                      static_cast<unsigned>(gCfg.uiTheme), static_cast<unsigned>(gCfg.clockStyle),
                      hasClkKey ? static_cast<int>(clkKeyVal) : -1,
                      static_cast<unsigned>(nvsSt.used_entries), static_cast<unsigned>(nvsSt.free_entries),
                      static_cast<unsigned>(nvsSt.total_entries), static_cast<unsigned>(sizeof(DeviceSettings)));
    } else {
        Serial.printf("[BOOT] Restored uiTheme=%u clockStyle=%u (clkKey=%d nvsStats=ERR cfgSize=%u)\n",
                      static_cast<unsigned>(gCfg.uiTheme), static_cast<unsigned>(gCfg.clockStyle),
                      hasClkKey ? static_cast<int>(clkKeyVal) : -1,
                      static_cast<unsigned>(sizeof(DeviceSettings)));
    }
}

static void saveClockStyleFast(uint8_t style) {
    if (gPrefs.begin("vfdterm", false)) {
        const size_t w = gPrefs.putUChar("clk_s", style);
        gPrefs.end();
        Serial.printf("[NVS] clk_s=%u wrote=%u\n", static_cast<unsigned>(style), static_cast<unsigned>(w));
    }
}

static void saveSettings() {
    gCfg.version = SETTINGS_SCHEMA_VERSION;
    if (gPrefs.begin("vfdterm", false)) {
        gPrefs.putUChar("clk_s", gCfg.clockStyle);
        size_t wrote = gPrefs.putBytes("cfg", &gCfg, sizeof(DeviceSettings));
        if (wrote != sizeof(DeviceSettings)) {
            nvs_stats_t st{};
            nvs_get_stats(nullptr, &st);
            Serial.printf("[NVS] WARN putBytes(cfg) wrote=%u/%u used=%u free=%u total=%u -> evicting weather cache\n",
                          static_cast<unsigned>(wrote), static_cast<unsigned>(sizeof(DeviceSettings)),
                          static_cast<unsigned>(st.used_entries), static_cast<unsigned>(st.free_entries),
                          static_cast<unsigned>(st.total_entries));
            gPrefs.remove("wx24");
            gPrefs.remove("wx7d");
            gPrefs.remove("wx_cache");
            gPrefs.remove("wx_daily");
            wrote = gPrefs.putBytes("cfg", &gCfg, sizeof(DeviceSettings));
            nvs_get_stats(nullptr, &st);
            Serial.printf("[NVS] RETRY putBytes(cfg) wrote=%u/%u used=%u free=%u total=%u\n",
                          static_cast<unsigned>(wrote), static_cast<unsigned>(sizeof(DeviceSettings)),
                          static_cast<unsigned>(st.used_entries), static_cast<unsigned>(st.free_entries),
                          static_cast<unsigned>(st.total_entries));
        }
        gPrefs.end();
    }
}

static void saveWeatherCacheToNvs(const WeatherCacheBlob& blob) {
    if (blob.magic != WeatherCacheBlob::MAGIC || blob.count == 0) return;
    if (gPrefs.begin("vfdterm", false)) {
        gPrefs.putBytes("wx24", &blob, sizeof(WeatherCacheBlob));
        gPrefs.end();
    }
}

static bool loadWeatherCacheFromNvs(WeatherCacheBlob& out) {
    memset(&out, 0, sizeof(out));
    if (!gPrefs.begin("vfdterm", true)) return false;
    const size_t len = gPrefs.getBytesLength("wx24");
    bool ok = false;
    if (len == sizeof(WeatherCacheBlob)) {
        gPrefs.getBytes("wx24", &out, sizeof(WeatherCacheBlob));
        ok = (out.magic == WeatherCacheBlob::MAGIC && out.count >= 1 && out.count <= 24);
    }
    gPrefs.end();
    return ok;
}

static void saveWeatherDailyToNvs(const WeatherDailyBlob& blob) {
    if (blob.magic != WeatherDailyBlob::MAGIC || blob.count == 0) return;
    if (gPrefs.begin("vfdterm", false)) {
        gPrefs.putBytes("wx7d", &blob, sizeof(WeatherDailyBlob));
        gPrefs.end();
    }
}

static bool loadWeatherDailyFromNvs(WeatherDailyBlob& out) {
    memset(&out, 0, sizeof(out));
    if (!gPrefs.begin("vfdterm", true)) return false;
    const size_t len = gPrefs.getBytesLength("wx7d");
    bool ok = false;
    if (len == sizeof(WeatherDailyBlob)) {
        gPrefs.getBytes("wx7d", &out, sizeof(WeatherDailyBlob));
        ok = (out.magic == WeatherDailyBlob::MAGIC && out.count >= 1 && out.count <= 7);
    }
    gPrefs.end();
    return ok;
}

static void trimUtf8TailStr(char* s) {
    if (!s) return;
    size_t n = strlen(s);
    if (n == 0) return;
    size_t cont = 0;
    while (n > 0 && (static_cast<uint8_t>(s[n - 1]) & 0xC0u) == 0x80u) { n--; cont++; }
    if (n == 0) { s[0] = '\0'; return; }
    const uint8_t lead = static_cast<uint8_t>(s[n - 1]);
    if (lead < 0x80u) { if (cont > 0) s[n] = '\0'; return; }
    const size_t exp = ((lead & 0xE0u) == 0xC0u) ? 2 : (((lead & 0xF0u) == 0xE0u) ? 3 : (((lead & 0xF8u) == 0xF0u) ? 4 : 0));
    if (exp == 0 || (cont + 1u) < exp) s[n - 1] = '\0';
    else if ((cont + 1u) > exp) s[n - 1 + exp] = '\0';
}

static void showToast(const char* msg, uint32_t durationMs = 1250) {
    gPopInfo.trigger(msg, millis(), durationMs);
}

static void setDisplayPower(bool on);
static void renderAstraQuickMenu(float dt);
static void renderAstraQuickMenuStage(float dt);
static void switchApp(AppId nextId, int8_t dir = 0);
static void triggerThemeSwitch(uint8_t newTheme, uint32_t nowMs);
static void renderAppPageTo(uint8_t* dst, AppId id, uint32_t nowMs, uint8_t* dstLsb = nullptr);
static void cancelMotionForInput();
static void closeNotificationCenterHook();

static void fireTodoAlert(const char* banner, uint32_t nowMs) {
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
static inline void pushSw2Event(Sw2Button::Event ev) {
    if (ev == Sw2Button::Event::NONE) return;
    const uint8_t next = static_cast<uint8_t>((gSw2QHead + 1u) % SW2_Q_SIZE);
    if (next == gSw2QTail) {
        gSw2QTail = static_cast<uint8_t>((gSw2QTail + 1u) % SW2_Q_SIZE);
    }
    gSw2Q[gSw2QHead] = ev;
    gSw2QHead = next;
}

static inline bool popSw2Event(Sw2Button::Event& out) {
    if (gSw2QHead == gSw2QTail) return false;
    out = gSw2Q[gSw2QTail];
    gSw2QTail = static_cast<uint8_t>((gSw2QTail + 1u) % SW2_Q_SIZE);
    return true;
}

// FW-05 real Inbox page hook (SW2 double -> INBOX; SW2 single inside INBOX -> CLOCK)
static bool isNotificationCenterActive() {
    return gActiveAppId == AppId::INBOX || gNotifCenterOpen;
}
static void captureNotifSlideBuf() {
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
static void applyNotifSlideOverlay(uint32_t nowMs) {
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
static void openNotificationCenterHook(uint32_t nowMs) {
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
static void closeNotificationCenterHook() { gNotifCenterOpen = false; }
static void closeNotificationCenterToReturn(uint32_t nowMs) {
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

static void handleSw2Event(Sw2Button::Event ev, uint32_t nowMs) {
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
static inline uint8_t bright500ToStep8(uint16_t b) {
    if (b == 0) return 0;
    uint32_t s = (static_cast<uint32_t>(b) * 8u + 250u) / 500u;
    if (s < 1) s = 1;
    if (s > 8) s = 8;
    return static_cast<uint8_t>(s);
}

// V4.0 FW-02: requested brightness target from auto (GL5528 500-level) or manual B LUT.
static inline uint16_t currentRequestedBrightness() {
    if (gCfg.autoBrightness) {
        return static_cast<uint16_t>(constrain(static_cast<int>(gSnap.autoBrightTarget), 0, 500));
    }
    return brightnessLevelToValue(gCfg.manualBrightLevel);
}

// FW-02: B-scheme manual level change -> damped 0..500 target (tau 100 ms, no NVS write per click).
static void applyManualBrightnessNow() {
    gTubeFx.cancelWake(gVfd);
    gLastRenderMs = 0;
    gLastSagPhase = 0;
    gCfg.syncManualBrightness();
    gVfd.setBrightnessTau(VfdGp1247::MANUAL_TAU_MS);
    gVfd.setBrightness(gCfg.vfd_brightness);
    gSnap.currentBrightness = gVfd.brightness();
}

static void syncMenuTargets(bool snapNow) {
    const uint8_t count = gLabOpen ? labActiveCount() : MENU_ITEM_COUNT;
    if (gLabOpen && gMenuLabIdx >= count) {
        gMenuLabIdx = count > 0 ? static_cast<uint8_t>(count - 1) : 0;
        gMenuLabScrollTop = 0;
    }
    const uint8_t idx = gLabOpen ? gMenuLabIdx : gMenuIdx;
    uint8_t& scrollTop = gLabOpen ? gMenuLabScrollTop : gMenuScrollTop;
    if (idx < scrollTop) scrollTop = idx;
    if (idx >= scrollTop + 4) scrollTop = static_cast<uint8_t>(idx - 3);

    const int relRow = static_cast<int>(idx) - static_cast<int>(scrollTop);
    const float tgtY = (gCfg.uiTheme == 1)
        ? static_cast<float>(2 + relRow * 15)
        : static_cast<float>(7 + relRow * 13);
    const char* lbl = gLabOpen ? labLabel(idx) : menuLabel(idx);
    const int labelW = gCanvas.measureTextMix(lbl);
    const int maxM3eW = gLabOpen ? 175 : 138;
    const float tgtW = (gCfg.uiTheme == 1)
        ? 169.0f
        : static_cast<float>((labelW + 10 > maxM3eW) ? maxM3eW : (labelW + 10));
    const float tgtBar = (gCfg.uiTheme == 1)
        ? static_cast<float>(4 + (count > 1 ? (50 * static_cast<int>(idx)) / (count - 1) : 0))
        : 8.0f + (static_cast<float>(idx) / static_cast<float>(count - 1)) * 37.0f;

    if (snapNow) {
        gMenuSelY.snap(tgtY);
        gMenuSelW.snap(tgtW);
        gMenuBarY.snap(tgtBar);
        gToggleLang.snap(gCfg.language == 1 ? 1.0f : 0.0f);
        gToggleAutoB.snap(gCfg.autoBrightness ? 1.0f : 0.0f);
        gToggleClick.snap(gCfg.buzzer_click ? 1.0f : 0.0f);
        gToggleRadar.snap(gCfg.radarSleepEnabled ? 1.0f : 0.0f);
        gToggleBam.snap(gCfg.bam_lab_mode ? 1.0f : 0.0f);
        gToggleTheme.snap(gCfg.uiTheme == 1 ? 1.0f : 0.0f);
    } else {
        gMenuSelY.setTarget(tgtY);
        gMenuSelW.setTarget(tgtW);
        gMenuBarY.setTarget(tgtBar);
        gToggleLang.setTarget(gCfg.language == 1 ? 1.0f : 0.0f);
        gToggleAutoB.setTarget(gCfg.autoBrightness ? 1.0f : 0.0f);
        gToggleClick.setTarget(gCfg.buzzer_click ? 1.0f : 0.0f);
        gToggleRadar.setTarget(gCfg.radarSleepEnabled ? 1.0f : 0.0f);
        gToggleBam.setTarget(gCfg.bam_lab_mode ? 1.0f : 0.0f);
        gToggleTheme.setTarget(gCfg.uiTheme == 1 ? 1.0f : 0.0f);
    }
}

static uint32_t gThemeSaveDueMs = 0; // #FW-37: defer NVS write until 420ms 60FPS curtain finishes

static void renderAppPageTo(uint8_t* dst, AppId id, uint32_t nowMs, uint8_t* dstLsb) {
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

static void cancelMotionForInput() {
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

static void switchApp(AppId nextId, int8_t dir) {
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
static void triggerThemeSwitch(uint8_t newTheme, uint32_t nowMs) {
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
static void renderAstraQuickMenu(float dt);
static uint8_t getAstraMenuWakeZones(WakeZone* out, uint8_t maxZones);
// FW-12: forced WebUI wake-FX demo flag so tubeFxEnabled=false does not cancel the test playback
static bool gWakeDemoActive = false;

static void setDisplayPower(bool on) {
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
static void renderAstraQuickMenuStage(float dt) {
    gMenuSelY.step(dt);
    gMenuSelW.step(dt);
    gMenuBarY.step(dt);
    gToggleLang.step(dt);
    gToggleAutoB.step(dt);
    gToggleClick.step(dt);
    gToggleRadar.step(dt);
    gToggleBam.step(dt);
    gToggleTheme.step(dt);

    if (gCfg.uiTheme == 1) {
        const uint8_t lc = gLabOpen ? labActiveCount() : MENU_ITEM_COUNT;
        if (gLabOpen && gMenuLabIdx >= lc) {
            gMenuLabIdx = lc > 0 ? static_cast<uint8_t>(lc - 1) : 0;
            gMenuLabScrollTop = 0;
        }
        const uint8_t li = gLabOpen ? gMenuLabIdx : gMenuIdx;
        const uint8_t ls = gLabOpen ? gMenuLabScrollTop : gMenuScrollTop;
        const char* pluginLbl = (gLabOpen && labHasPlugin()) ? labLabel(LAB_PLUGIN) : nullptr;
        LoneTrailPages::renderAstraMenu(gCanvas, gSnap, gCfg, li % lc, ls, gLabOpen,
            gMenuSelY.val, gMenuSelW.val, gMenuBarY.val, millis(), gMenuEditBri, gMenuEditBuz,
            lc, pluginLbl);
        return;
    }

    gCanvas.clear(false);

    const uint8_t count = gLabOpen ? labActiveCount() : MENU_ITEM_COUNT;
    if (gLabOpen && gMenuLabIdx >= count) {
        gMenuLabIdx = count > 0 ? static_cast<uint8_t>(count - 1) : 0;
        gMenuLabScrollTop = 0;
    }
    const uint8_t curIdx = gLabOpen ? gMenuLabIdx : gMenuIdx;
    const uint8_t scrollTop = gLabOpen ? gMenuLabScrollTop : gMenuScrollTop;
    const bool zh = (gCfg.language == 1);

    // 1) Left fixed info rail: 16x16 icon + page meta + clock
    gCanvas.drawIcon16x16(18, 20, AstraIcons::V4_MENU_ICONS_16[gLabOpen ? MITEM_LAB : curIdx], true);
    char meta[16];
    snprintf(meta, sizeof(meta), "%u/%u", static_cast<unsigned>(curIdx + 1), static_cast<unsigned>(count));
    gCanvas.drawText(12, 44, meta, 1, true);
    snprintf(meta, sizeof(meta), "%02u:%02u", gSnap.hour, gSnap.minute);
    gCanvas.drawText(12, 54, meta, 1, true);
    gCanvas.drawVLine(52, 6, 52, true);

    auto drawToggle = [&](int ty, float prog) {
        const int sx = 204;
        const int sy = ty + 1;
        gCanvas.drawRoundRect(sx, sy, 22, 9, 4, true);
        const int knobX = sx + 2 + static_cast<int>(roundf(prog * 12.0f));
        gCanvas.fillRoundRect(knobX, sy + 2, 6, 5, 2, true);
    };

    // 2) Right 4-row scrolling list
    for (int row = 0; row < 4; ++row) {
        const uint8_t idx = static_cast<uint8_t>(scrollTop + row);
        if (idx >= count) break;
        const int ty = 7 + row * 13;
        const char* lbl = gLabOpen ? labLabel(idx) : menuLabel(idx);
        gCanvas.drawTextMixEllipsis(62, ty + 1, 166, lbl, true);

        if (gLabOpen) {
            gCanvas.drawText(236, ty + 2, (idx == static_cast<uint8_t>(count - 1)) ? "<" : ">", 1, true);
        } else if (idx == MITEM_THEME) {
            const char* tt = zh ? (gCfg.uiTheme == 1 ? "莱茵" : "M3E") : (gCfg.uiTheme == 1 ? "RHINE" : "M3E");
            const int tw = gCanvas.measureTextMix(tt);
            gCanvas.drawTextMix(196 - tw, ty + 1, tt, true);
            drawToggle(ty, gToggleTheme.val);
        } else if (idx == MITEM_MANBR) {
            const int lvl = gCfg.autoBrightness
                ? static_cast<int>(constrain((static_cast<int>(gSnap.currentBrightness) * 10 + 250) / 500, 1, 10))
                : static_cast<int>(gCfg.manualBrightLevel);
            for (int c = 0; c < 10; ++c) {
                const int cx = 148 + c * 5;
                if (c < lvl) gCanvas.fillRect(cx, ty + 2, 3, 8, true);
                else         gCanvas.drawRect(cx, ty + 2, 3, 8, true);
            }
            char bbuf[16];
            if (gMenuEditBri) {
                snprintf(bbuf, sizeof(bbuf), "<%u/%u>", static_cast<unsigned>(gCfg.manualBrightLevel), MANUAL_BRIGHT_LEVELS);
            } else if (gCfg.autoBrightness) {
                snprintf(bbuf, sizeof(bbuf), "AUTO");
            } else {
                snprintf(bbuf, sizeof(bbuf), "%u/%u", static_cast<unsigned>(gCfg.manualBrightLevel), MANUAL_BRIGHT_LEVELS);
            }
            const int bw = gCanvas.measureTextWidth(bbuf, 1);
            gCanvas.drawText(240 - bw, ty + 2, bbuf, 1, true);
            if (gMenuEditBri) gCanvas.invertRoundRect(146, ty, 94, 11, 2);
        } else if (idx == MITEM_BUZZER) {
            const uint8_t vol = (gCfg.buzzer_volume > 8) ? 8 : gCfg.buzzer_volume;
            for (int c = 0; c < 8; ++c) {
                const int cx = 156 + c * 5;
                if (c < vol) gCanvas.fillRect(cx, ty + 2, 3, 8, true);
                else         gCanvas.drawRect(cx, ty + 2, 3, 8, true);
            }
            char bbuf[16];
            if (gMenuEditBuz) {
                snprintf(bbuf, sizeof(bbuf), "<%u/8>", static_cast<unsigned>(vol));
            } else if (vol == 0) {
                snprintf(bbuf, sizeof(bbuf), zh ? "静音" : "MUTE");
            } else {
                snprintf(bbuf, sizeof(bbuf), "%u/8", static_cast<unsigned>(vol));
            }
            const int bw = gCanvas.measureTextMix(bbuf);
            if (zh && vol == 0 && !gMenuEditBuz) gCanvas.drawTextMix(240 - bw, ty + 1, bbuf, true);
            else gCanvas.drawText(240 - bw, ty + 2, bbuf, 1, true);
            if (gMenuEditBuz) gCanvas.invertRoundRect(146, ty, 94, 11, 2);
        } else if (idx == MITEM_WASH || idx == MITEM_LAB) {
            gCanvas.drawText(236, ty + 2, ">", 1, true);
        } else {
            float prog = 0.0f;
            if (idx == MITEM_LANG)       prog = gToggleLang.val;
            else if (idx == MITEM_AUTOB) prog = gToggleAutoB.val;
            else if (idx == MITEM_CLICK) prog = gToggleClick.val;
            else                         prog = gToggleRadar.val;
            if (idx == MITEM_LANG) {
                const char* lt = gCfg.language == 1 ? "中文" : "EN";
                const int lw = gCanvas.measureTextMix(lt);
                gCanvas.drawTextMix(196 - lw, ty + 1, lt, true);
            }
            drawToggle(ty, prog);
        }
    }

    // 3) Spring easing XOR rounded selection capsule
    gCanvas.invertRoundRect(57, gMenuSelY.rounded(), gMenuSelW.rounded(), 11, 2);

    // 4) Right-edge scrollbar
    gCanvas.drawVLine(246, 8, 48, true);
    gCanvas.fillRoundRect(244, gMenuBarY.rounded(), 5, 11, 1, true);
}

static void renderAstraQuickMenu(float dt) {
    renderAstraQuickMenuStage(dt);
    // FW-17B Astra menu 220ms crisp micro-displacement entry (gMenuOpenMs)
    if (!gMenuOpen) return;
    const uint32_t el = millis() - gMenuOpenMs;
    if (el >= 220UL) return;
    const float p = static_cast<float>(el) / 220.0f;
    const float e = UiTransitionEngine::easeOutCubic(p);
    const int ox = static_cast<int>(lroundf(8.0f * (1.0f - e)));
    if (ox <= 0) return;
    static uint8_t tmp[GfxCanvas::BANDS][GfxCanvas::W];
    static uint8_t tmpLsb[GfxCanvas::BANDS][GfxCanvas::W];
    memcpy(tmp, &gCanvas.raw()[0][0], GfxCanvas::BUF_SIZE);
    const bool g4 = gCanvas.grayEnabled() && (gCanvas.rawLsb() != nullptr);
    if (g4) memcpy(tmpLsb, &(*gCanvas.rawLsb())[0][0], GfxCanvas::BUF_SIZE);
    gCanvas.clear(false);
    for (int y = 0; y < GfxCanvas::H; ++y) {
        for (int x = 0; x < GfxCanvas::W; ++x) {
            const int sx = x - ox;
            if (sx < 0 || sx >= GfxCanvas::W) continue;
            const uint8_t mask = static_cast<uint8_t>(0x80u >> (y & 7));
            const uint8_t msb = (tmp[y >> 3][sx] & mask) ? 2u : 0u;
            const uint8_t lsb = (g4 && (tmpLsb[y >> 3][sx] & mask)) ? 1u : 0u;
            const uint8_t lv = static_cast<uint8_t>(msb | lsb);
            if (lv) gCanvas.setPixelGray(x, y, lv);
        }
    }
}

// V3.8.30-R2: semantic spatial ignition zones for the Astra quick menu.
// Left rail charges first, the 4 rows sputter downward, the XOR capsule locks,
// and the right-edge scrollbar is the stubborn tail element.
static uint8_t getAstraMenuWakeZones(WakeZone* out, uint8_t maxZones) {
    if (!out || maxZones == 0) return 0;
    uint8_t n = 0;
    if (gCfg.uiTheme == 1) {
        auto putL = [&](uint16_t x, uint8_t y, uint16_t w, uint8_t h, uint8_t s, uint8_t l, uint8_t f) {
            if (n >= maxZones) return;
            WakeZone z{}; z.x = x; z.y = y; z.w = w; z.h = h; z.startPct = s; z.lockPct = l; z.flags = f;
            out[n++] = z;
        };
        const uint8_t cntL = gLabOpen ? labActiveCount() : MENU_ITEM_COUNT;
        const uint8_t idxL = gLabOpen ? gMenuLabIdx : gMenuIdx;
        const uint8_t topL = gLabOpen ? gMenuLabScrollTop : gMenuScrollTop;
        putL(2, 0, 245, 9, 4, 22, WZ_FAST | WZ_NO_JITTER);          // header
        putL(2, 12, 48, 50, 8, 40, WZ_NO_JITTER);                    // star-map emblem
        for (uint8_t row = 0; row < 4; ++row) {
            if (static_cast<uint8_t>(topL + row) >= cntL) break;
            putL(54, static_cast<uint8_t>(12 + row * 13), 188, 11,
                 static_cast<uint8_t>(18 + row * 9), static_cast<uint8_t>(44 + row * 12), 0);
        }
        const uint8_t thumb = static_cast<uint8_t>(13 + (cntL > 4 ? (47 * static_cast<int>(idxL)) / (cntL - 1) : 0));
        putL(245, thumb, 6, 9, 82, 100, WZ_STUBBORN | WZ_NO_JITTER); // scrollbar tail
        return n;
    }

    auto put = [&](uint16_t x, uint8_t y, uint16_t w, uint8_t h,
                   uint8_t s, uint8_t l, uint8_t f) {
        if (n >= maxZones) return;
        WakeZone z;
        z.x = x;
        z.y = y;
        z.w = w;
        z.h = h;
        z.startPct = s;
        z.lockPct = l;
        z.flags = f;
        z.group = 0;
        out[n++] = z;
    };

    // 1) Left info rail: icon / page counter / clock
    put(14, 20, 24, 22, 5, 28, 0);
    put(8, 42, 34, 10, 8, 34, WZ_NO_JITTER);
    put(8, 52, 34, 11, 11, 38, WZ_NO_JITTER);

    // 2) Fast vertical divider
    put(52, 6, 2, 52, 4, 20, WZ_FAST | WZ_NO_JITTER);

    // 3) Four menu rows (label + toggle knob), staggered top -> bottom
    for (uint8_t row = 0; row < 4; ++row) {
        const uint8_t ty = static_cast<uint8_t>(7 + row * 13);
        const uint8_t s = static_cast<uint8_t>(14 + row * 7);
        put(62, ty, 132, 11, s, static_cast<uint8_t>(s + 22), 0);
        put(202, static_cast<uint8_t>(ty + 1), 26, 10, static_cast<uint8_t>(s + 5),
            static_cast<uint8_t>(s + 27), 0);
    }

    // 4) XOR selection capsule
    put(57, static_cast<uint8_t>(gMenuSelY.rounded()), static_cast<uint16_t>(gMenuSelW.rounded()),
        11, 62, 88, WZ_NO_JITTER);

    // 5) Right-edge scrollbar = stubborn tail
    put(244, 8, 5, 48, 74, 100, WZ_STUBBORN | WZ_NO_JITTER);

    return n;
}

static void handleMenuWheel(WheelEvent ev) {
    // ---- two-level edit: manual brightness 1..10 ----
    if (gMenuEditBri) {
        if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
            const int nb = constrain(static_cast<int>(gCfg.manualBrightLevel) - 1, 1, MANUAL_BRIGHT_LEVELS);
            if (nb != static_cast<int>(gCfg.manualBrightLevel)) {
                gCfg.manualBrightLevel = static_cast<uint8_t>(nb);
                applyManualBrightnessNow();
            }
        } else if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
            const int nb = constrain(static_cast<int>(gCfg.manualBrightLevel) + 1, 1, MANUAL_BRIGHT_LEVELS);
            if (nb != static_cast<int>(gCfg.manualBrightLevel)) {
                gCfg.manualBrightLevel = static_cast<uint8_t>(nb);
                applyManualBrightnessNow();
            }
        } else if (ev == WheelEvent::OK_SHORT || ev == WheelEvent::OK_LONG) {
            gMenuEditBri = false;
            saveSettings();
            char msg[28];
            snprintf(msg, sizeof(msg), gCfg.language == 1 ? "手动亮度 %u/%u" : "MANUAL BRI %u/%u",
                     static_cast<unsigned>(gCfg.manualBrightLevel), MANUAL_BRIGHT_LEVELS);
            showToast(msg, 900);
            syncMenuTargets(false);
            gVfd.invalidate();
        }
        return;
    }

    // ---- two-level edit: buzzer volume 0/1..8 with live audition tick ----
    if (gMenuEditBuz) {
        if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
            const int nb = constrain(static_cast<int>(gCfg.buzzer_volume) - 1, 0, 8);
            if (nb != static_cast<int>(gCfg.buzzer_volume)) {
                gCfg.buzzer_volume = static_cast<uint8_t>(nb);
                gBuzzer.setVolume(gCfg.buzzer_volume);
                gBuzzer.playLevelPreview();
            }
        } else if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
            const int nb = constrain(static_cast<int>(gCfg.buzzer_volume) + 1, 0, 8);
            if (nb != static_cast<int>(gCfg.buzzer_volume)) {
                gCfg.buzzer_volume = static_cast<uint8_t>(nb);
                gBuzzer.setVolume(gCfg.buzzer_volume);
                gBuzzer.playLevelPreview();
            }
        } else if (ev == WheelEvent::OK_SHORT || ev == WheelEvent::OK_LONG) {
            gMenuEditBuz = false;
            gBuzzer.setVolume(gCfg.buzzer_volume);
            gBuzzer.playLevelPreview();
            saveSettings();
            char msg[28];
            snprintf(msg, sizeof(msg), gCfg.language == 1 ? "蜂鸣器音量 %u/8" : "BUZZER VOL %u/8",
                     static_cast<unsigned>(gCfg.buzzer_volume));
            showToast(msg, 900);
            syncMenuTargets(false);
            gVfd.invalidate();
        }
        return;
    }

    // ---- MODULES / 扩展模块 submenu ----
    if (gLabOpen) {
        const uint8_t lc = labActiveCount();
        if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
            gMenuLabIdx = static_cast<uint8_t>((gMenuLabIdx + lc - 1) % lc);
            syncMenuTargets(false);
        } else if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
            gMenuLabIdx = static_cast<uint8_t>((gMenuLabIdx + 1) % lc);
            syncMenuTargets(false);
        } else if (ev == WheelEvent::OK_LONG || ev == WheelEvent::OK_DOUBLE) {
            gLabOpen = false;
            gMenuIdx = MITEM_LAB;
            syncMenuTargets(false);
            gVfd.invalidate();
        } else if (ev == WheelEvent::OK_SHORT) {
            const bool zh = (gCfg.language == 1);
            const char* backHint = zh ? "双击或侧键返回" : "2xOK / SW2 BACK";
            if (gMenuLabIdx == static_cast<uint8_t>(lc - 1)) {
                gLabOpen = false;
                gMenuIdx = MITEM_LAB;
                syncMenuTargets(false);
                gVfd.invalidate();
            } else if (gMenuLabIdx == LAB_RETRO) {
                gLabOpen = false;
                gMenuOpen = false;
                switchApp(AppId::BADAPPLE);
                showToast(backHint, 1600);
            } else if (gMenuLabIdx == LAB_BAM) {
                gLabOpen = false;
                gMenuOpen = false;
                switchApp(AppId::LAB3D);
                showToast(backHint, 1600);
            } else if (gMenuLabIdx == LAB_MUSIC) {
                gLabOpen = false;
                gMenuOpen = false;
                switchApp(AppId::MUSICBOX);
                showToast(backHint, 1600);
            } else if (labHasPlugin() && gMenuLabIdx == LAB_PLUGIN) {
                gLabOpen = false;
                gMenuOpen = false;
                PluginSlotManager::SlotInfo info{};
                if (pluginSlot().prepareLaunch(&info)) {
                    showToast(zh ? "正在启动插件槽..." : "LAUNCHING PLUGIN...", 1200);
                    gPendingPluginRestartMs = millis() + 350UL;
                } else {
                    showToast(zh ? "插件槽为空或无效" : "PLUGIN SLOT INVALID", 1000);
                }
            } else {
                gLabOpen = false;
                gMenuOpen = false;
                switchApp(AppId::LABGAME);
                showToast(backHint, 1600);
            }
        }
        return;
    }

    // ---- main Astra menu ----
    if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
        gMenuIdx = static_cast<uint8_t>((gMenuIdx + MENU_ITEM_COUNT - 1) % MENU_ITEM_COUNT);
        syncMenuTargets(false);
    } else if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
        gMenuIdx = static_cast<uint8_t>((gMenuIdx + 1) % MENU_ITEM_COUNT);
        syncMenuTargets(false);
    } else if (ev == WheelEvent::OK_LONG || ev == WheelEvent::OK_DOUBLE) {
        gMenuOpen = false;
        gMenuEditBri = false;
        gMenuEditBuz = false;
        gLabOpen = false;
        gVfd.invalidate();
    } else if (ev == WheelEvent::OK_SHORT) {
        const bool zh = (gCfg.language == 1);
        if (gMenuIdx == MITEM_LANG) {
            gCfg.language = (gCfg.language == 1) ? 0 : 1;
            saveSettings();
            syncMenuTargets(false);
            gVfd.invalidate();
            showToast(gCfg.language == 1 ? "语言: 简体中文" : "LANG: ENGLISH", 1000);
        } else if (gMenuIdx == MITEM_THEME) {
            triggerThemeSwitch(gCfg.uiTheme == 1 ? 0 : 1, millis());
            syncMenuTargets(false);
            showToast(gCfg.uiTheme == 1 ? "主题: 莱茵 RHINE" : "主题: M3E 现代圆润", 1100);
        } else if (gMenuIdx == MITEM_MANBR) {
            gMenuEditBri = true;
            if (gCfg.autoBrightness) {
                gCfg.autoBrightness = false;
                gCfg.manualBrightLevel = brightnessValueToLevel(gSnap.currentBrightness);
                applyManualBrightnessNow();
                syncMenuTargets(false);
            }
        } else if (gMenuIdx == MITEM_AUTOB) {
            gCfg.autoBrightness = !gCfg.autoBrightness;
            if (!gCfg.autoBrightness) applyManualBrightnessNow();
            saveSettings();
            syncMenuTargets(false);
            showToast(zh ? (gCfg.autoBrightness ? "自动亮度: 开" : "自动亮度: 关")
                         : (gCfg.autoBrightness ? "AUTO BRIGHT: ON" : "AUTO BRIGHT: OFF"), 1000);
        } else if (gMenuIdx == MITEM_BUZZER) {
            gMenuEditBuz = true;
            gBuzzer.setVolume(gCfg.buzzer_volume);
            gBuzzer.playLevelPreview();
            syncMenuTargets(false);
        } else if (gMenuIdx == MITEM_CLICK) {
            gCfg.buzzer_click = !gCfg.buzzer_click;
            gCfg.setBuzzerMask(gCfg.buzzer_click ? (gCfg.buzzerMask() | BZM_WHEEL_CLICK) : (gCfg.buzzerMask() & ~BZM_WHEEL_CLICK));
            gBuzzer.setClickEnabled(gCfg.buzzer_click && gCfg.buzzerEnabled(BZM_WHEEL_CLICK));
            saveSettings();
            syncMenuTargets(false);
            showToast(zh ? (gCfg.buzzer_click ? "按键音: 开" : "按键音: 关")
                         : (gCfg.buzzer_click ? "CLICK SOUND: ON" : "CLICK SOUND: OFF"), 1000);
        } else if (gMenuIdx == MITEM_RADAR) {
            gCfg.radarSleepEnabled = !gCfg.radarSleepEnabled;
            saveSettings();
            syncMenuTargets(false);
            showToast(zh ? (gCfg.radarSleepEnabled ? "雷达息屏: 开" : "雷达息屏: 关")
                         : (gCfg.radarSleepEnabled ? "RADAR SLEEP: ON" : "RADAR SLEEP: OFF"), 1000);
        } else if (gMenuIdx == MITEM_WASH) {
            gMenuOpen = false;
            gMenuEditBri = false;
            gMenuEditBuz = false;
            gLabOpen = false;
            switchApp(AppId::PIXEL_WASH);
        } else if (gMenuIdx == MITEM_LAB) {
            gLabOpen = true;
            gMenuLabIdx = 0;
            gMenuLabScrollTop = 0;
            syncMenuTargets(false);
        }
    }
}

static void dispatchWheelEvent(WheelEvent ev, uint32_t nowMs) {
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
    } else if (ev == WheelEvent::OK_DOUBLE &&
               (gActiveAppId == AppId::BADAPPLE || gActiveAppId == AppId::PIXEL_WASH ||
                gActiveAppId == AppId::LAB3D || gActiveAppId == AppId::MUSICBOX || gActiveAppId == AppId::LABGAME)) {
        // FW-13/16 + v1.2.2: double-OK inside any lab/video/wash app returns to CLOCK instead of sleeping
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

static inline void pollWheelFast() {
    const uint32_t now = millis();
    const WheelEvent ev = gInput.pollWheel(now, gCfg.wheelSwapLR != 0);
    if (ev != WheelEvent::NONE) pushWheelEvent(ev);
    // FW-03 SW2 state machine: 25ms debounce, 320ms double window, 1500ms long hold
    const bool sw2Raw = (digitalRead(BoardPins::KEY_BOOT) == LOW);
    const Sw2Button::Event se = gSw2.update(sw2Raw, now);
    if (se != Sw2Button::Event::NONE) pushSw2Event(se);
}

static void applyTzFromConfig() {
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

static void applySystemEpoch(uint32_t epochSec, const char* source, bool markNtpSynced = true) {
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
    gToggleBam.alpha = 0.30f;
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
    AppClock::setPcAutoDashCallback(nullptr);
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
                trimUtf8TailStr(trackToast);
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
