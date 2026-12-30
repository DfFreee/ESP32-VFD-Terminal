#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <stdint.h>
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
#include "utils/text_utils.h"

// ---- Shared Constants ----
static constexpr uint8_t SW2_Q_SIZE   = 4;
static constexpr uint8_t WHEEL_Q_SIZE = 8;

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

static constexpr uint8_t LAB_RETRO      = 0;
static constexpr uint8_t LAB_BAM        = 1;
static constexpr uint8_t LAB_MUSIC      = 2;
static constexpr uint8_t LAB_GAME       = 3;
static constexpr uint8_t LAB_PLUGIN     = 4;
static constexpr uint8_t LAB_BASE_COUNT = 4;

// ---- Shared Global Instances (defined in main.cpp) ----
extern DeviceSettings gCfg;
extern SensorSnapshot gSnap;
extern Preferences    gPrefs;

extern VfdGp1247       gVfd;
extern GfxCanvas       gCanvas;
extern Buzzer          gBuzzer;
extern Sw2Button       gSw2;
extern SensorHub       gSensors;
extern RadarLd2410     gRadar;
extern InputController gInput;
extern StorageSd       gSd;
extern SdDataStore     gStore;

extern AppClock     gAppClock;
extern AppPomodoro  gAppPomodoro;
extern AppBadApple  gAppBadApple;
extern AppPcMon     gAppPcMon;
extern AppDashboard gAppDashboard;
extern AppPixelWash gAppPixelWash;
extern AppAudio     gAppAudio;
extern AppBriefing  gAppBriefing;
extern AppInbox     gAppInbox;
extern AppLab3d     gAppLab3d;
extern AppMusicBox  gAppMusicBox;
extern AppLabGame   gAppLabGame;
extern AppBase*     gApps[static_cast<int>(AppId::COUNT)];

extern WebPortal          gPortal;
extern OffloadLink        gOffload;
extern const UiTransitionEngine::Hooks kRhineHooks;
extern UiTransitionEngine gTransitions;
extern AstraPopInfo       gPopInfo;
extern VfdTubeFx          gTubeFx;

// ---- Shared Runtime State (defined in main.cpp) ----
extern uint32_t gMenuOpenMs;
extern bool     gSeamlessPageFrom;
extern AppId    gActiveAppId;
extern uint32_t gLastRenderMs;
extern bool     gManualSleep;
extern uint32_t gMediaSkipToastUntilMs;
extern char     gMediaSkipPrevTitle[64];
extern uint32_t gLastSleepSensorMs;
extern uint32_t gLastSleepDrainMs;
extern uint16_t gInboxPopupShownId;
extern uint32_t gInvertFlashStartMs;
extern uint32_t gInvertFlashUntilMs;

extern Sw2Button::Event gSw2Q[SW2_Q_SIZE];
extern uint8_t          gSw2QHead;
extern uint8_t          gSw2QTail;

extern uint32_t gSitDurationSec;
extern uint32_t gSitLastTickMs;
extern bool     gSitReminded;

extern bool     gNotifCenterOpen;
extern AppId    gNotifReturnApp;
extern bool     gSkipPageAnim;
extern uint32_t gNotifSlideStartMs;
extern int8_t   gNotifSlideDir;
extern uint8_t  gNotifSlideBuf[GfxCanvas::BANDS][GfxCanvas::W];
extern uint8_t  gNotifSlideTmp[GfxCanvas::BANDS][GfxCanvas::W];
extern uint8_t  gNotifSlideBufLsb[GfxCanvas::BANDS][GfxCanvas::W];
extern uint8_t  gNotifSlideTmpLsb[GfxCanvas::BANDS][GfxCanvas::W];
extern uint16_t gRadarAppliedMaxCm;

extern WheelEvent gWheelQ[WHEEL_Q_SIZE];
extern uint8_t    gWheelQHead;
extern uint8_t    gWheelQTail;

extern uint32_t gPendingPluginRestartMs;
extern uint8_t  gLastSagPhase;
extern uint16_t gSagBaseBri;

extern bool      gMenuOpen;
extern bool      gMenuEditBri;
extern bool      gMenuEditBuz;
extern uint8_t   gMenuIdx;
extern uint8_t   gMenuScrollTop;
extern bool      gLabOpen;
extern uint8_t   gMenuLabIdx;
extern uint8_t   gMenuLabScrollTop;
extern AstraEase gMenuSelY;
extern AstraEase gMenuSelW;
extern AstraEase gMenuBarY;
extern AstraEase gToggleLang;
extern AstraEase gToggleAutoB;
extern AstraEase gToggleClick;
extern AstraEase gToggleRadar;
extern AstraEase gToggleTheme;
extern uint32_t  gLastTimeSyncMs;
extern uint32_t  gThemeSaveDueMs;
extern bool      gWakeDemoActive;

// ---- Shared Inline Ring Helpers ----
inline void pushWheelEvent(WheelEvent ev) {
    if (ev == WheelEvent::NONE) return;
    const uint8_t next = static_cast<uint8_t>((gWheelQHead + 1u) % WHEEL_Q_SIZE);
    if (next == gWheelQTail) return;
    gWheelQ[gWheelQHead] = ev;
    gWheelQHead = next;
}

inline bool popWheelEvent(WheelEvent& out) {
    if (gWheelQTail == gWheelQHead) return false;
    out = gWheelQ[gWheelQTail];
    gWheelQTail = static_cast<uint8_t>((gWheelQTail + 1u) % WHEEL_Q_SIZE);
    return true;
}

inline void pushSw2Event(Sw2Button::Event ev) {
    if (ev == Sw2Button::Event::NONE) return;
    const uint8_t next = static_cast<uint8_t>((gSw2QHead + 1u) % SW2_Q_SIZE);
    if (next == gSw2QTail) return;
    gSw2Q[gSw2QHead] = ev;
    gSw2QHead = next;
}

inline bool popSw2Event(Sw2Button::Event& out) {
    if (gSw2QTail == gSw2QHead) return false;
    out = gSw2Q[gSw2QTail];
    gSw2QTail = static_cast<uint8_t>((gSw2QTail + 1u) % SW2_Q_SIZE);
    return true;
}

// ---- Cross-Module Functions ----
// sys_nvs.cpp
void loadSettings();
void saveClockStyleFast(uint8_t style);
void saveSettings();
void saveWeatherCacheToNvs(const WeatherCacheBlob& blob);
bool loadWeatherCacheFromNvs(WeatherCacheBlob& out);
void saveWeatherDailyToNvs(const WeatherDailyBlob& blob);
bool loadWeatherDailyFromNvs(WeatherDailyBlob& out);

// sys_menu.cpp
bool labHasPlugin();
uint8_t labActiveCount();
const char* menuLabel(uint8_t idx);
const char* labLabel(uint8_t idx);
void syncMenuTargets(bool snapNow);
void renderAstraQuickMenuStage(float dt);
void renderAstraQuickMenu(float dt);
uint8_t getAstraMenuWakeZones(WakeZone* out, uint8_t maxZones);
void handleMenuWheel(WheelEvent ev);

// sys_input.cpp
int findPageSlot(AppId id);
void showToast(const char* msg, uint32_t durationMs = 1250);
void fireTodoAlert(const char* banner, uint32_t nowMs);
void captureNotifSlideBuf();
void applyNotifSlideOverlay(uint32_t nowMs);
void openNotificationCenterHook(uint32_t nowMs);
void closeNotificationCenterHook();
void closeNotificationCenterToReturn(uint32_t nowMs);
void handleSw2Event(Sw2Button::Event ev, uint32_t nowMs);
uint8_t bright500ToStep8(uint16_t b);
uint16_t currentRequestedBrightness();
void applyManualBrightnessNow();
void renderAppPageTo(uint8_t* dst, AppId id, uint32_t nowMs, uint8_t* dstLsb = nullptr);
void cancelMotionForInput();
void switchApp(AppId nextId, int8_t dir = 0);
void triggerThemeSwitch(uint8_t newTheme, uint32_t nowMs);
void setDisplayPower(bool on);
void dispatchWheelEvent(WheelEvent ev, uint32_t nowMs);
void pollWheelFast();
void applyTzFromConfig();
void applySystemEpoch(uint32_t epochSec, const char* source, bool markNtpSynced = true);
