#pragma once
#include <Arduino.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <LittleFS.h>
#include <functional>
#include <vector>
#include "app_config.h"
#include "drivers/input_wheel.h"
#include "drivers/vfd_gp1247.h"
#include "drivers/storage_sd.h"
#include "drivers/sd_datastore.h"
#include "apps/app_badapple.h"
#include "apps/app_pomodoro.h"
#include "drivers/radar_ld2410.h"
#include "drivers/buzzer.h"
#include "net/ws_mirror.h"
#include "net/usb_bridge.h"

// V3.8.24: Evict truly silent speculative sockets after 450 ms (safe for Wi-Fi DTIM jitter,
// still 11x faster than 5000 ms default) and support bounded multi-request draining per loop!
class FastWebServer : public WebServer {
public:
    explicit FastWebServer(int port = 80) : WebServer(port) {}

    void handleClientFast() {
        if (inHandleClient_) return;
        struct ReentryGuard {
            bool& flag;
            explicit ReentryGuard(bool& f) : flag(f) { flag = true; }
            ~ReentryGuard() { flag = false; }
        } guard(inHandleClient_);

        if (_currentStatus == HC_WAIT_READ && _currentClient.connected() && !_currentClient.available()) {
            if ((millis() - _statusChange) > 450UL) {
                _currentClient.stop();
                // V4.0 FW-01: PlatformIO firmware-arduino 2.0.x WebServer has no closeClient();
                // the explicit reset below performs the same socket/upload teardown.
                _currentStatus = HC_NONE;
                _currentUpload.reset();
                _currentRaw.reset();
            }
        }
        if (_currentClient.connected()) _currentClient.setNoDelay(true);
        WebServer::handleClient();
    }

    void handleClientsFast(uint8_t maxReqs = 3, uint32_t budgetMs = 15) {
        const uint32_t t0 = millis();
        for (uint8_t i = 0; i < maxReqs; ++i) {
            handleClientFast();
            if (_currentStatus == HC_WAIT_READ || (millis() - t0) >= budgetMs) break;
        }
    }

private:
    bool inHandleClient_ = false;
};

struct PortalCallbacks {
    std::function<void(AppId)> setApp;
    std::function<AppId()> getApp;
    std::function<void(bool)> setPower;
    std::function<void(uint16_t)> setManualBrightness;
    std::function<void(uint8_t)> setLanguage;
    std::function<void(WheelEvent)> injectWheel;
    std::function<void()> rebootDevice;
    std::function<void()> resetOffloadCache;
    std::function<bool(uint8_t, bool)> controlService;
    std::function<void(uint32_t)> setUnixTime;
    std::function<void()> applyTimezone;
    std::function<void()> saveSettings;
    std::function<void(const struct tm&)> onNtpTime;
    std::function<void(const WeatherCacheBlob&)> saveWeatherCache;
    std::function<bool(WeatherCacheBlob&)> loadWeatherCache;
    std::function<void(const WeatherDailyBlob&)> saveWeatherDaily;
    std::function<bool(WeatherDailyBlob&)> loadWeatherDaily;
    std::function<void(const char*)> triggerAlert;
    std::function<void(int16_t)> triggerLightning;
    // FW-08: virtual "试播当前页亮屏动效" (wakeFx=1) triggers current page spatial wake ignition
    std::function<void()> playWakeFx;
    std::function<bool(uint8_t)> sendMediaCmd;
    std::function<void(const char*, const char*, bool, uint16_t, uint16_t)> injectDemoMedia;
    // FW-06: virtual SW2 injection, notification banner, radar max-distance applied sync
    std::function<void(uint8_t)> injectSw2;          // 0=single, 1=double, 2=long
    std::function<void(const char*)> showBanner;     // AstraPopInfo top banner (normal notify)
    std::function<void(uint16_t)> noteRadarAppliedMax;
    // FW-17C: dual-UI theme hot switch (animation + NVS persist) + 2.0s Rhine boot intro preview (no NVS write)
    std::function<void(uint8_t)> switchUiTheme;
    std::function<void()> playBootIntro;
    // #FW-39: runtime-only weather FX preview (zero NVS writes!)
    std::function<void(const char*)> setWxDemo;
    std::function<const char*()> getWxDemoKey;
    // #FW-42: runtime-only neon cold-start + EMP pulse triggers (zero NVS writes!)
    std::function<void()> playColdStart;
    std::function<void()> triggerEmp;
};

class WebPortal {
public:
    WebPortal(VfdGp1247& vfd, StorageSd& sd, SdDataStore& store, AppBadApple& badApple, AppPomodoro& pomo,
              RadarLd2410& radar, Buzzer& buzzer, DeviceSettings& cfg, SensorSnapshot& snap)
        : vfd_(vfd), sd_(sd), store_(store), badApple_(badApple), pomo_(pomo),
          radar_(radar), buzzer_(buzzer), cfg_(cfg), snap_(snap) {}

    void begin(const PortalCallbacks& cbs);
    void loop(uint32_t nowMs, bool highRateNet = false, bool displaySleeping = false);

// V3.8/V3.8.20: drain ONE pending HTTP request between VFD bands with fast idle-socket eviction.
void pumpHttp() { server_.handleClientFast(); }
    // FW-17B: single net-syncing pass-through flag for Lone Trail mini dual-orbit indicator
    bool netSyncing() const { return weatherFetching_ || biliFetching_; }
    // FW-25: native RFC6455 WebSocket mirror helpers
    bool hasWsClients() const { return wsMirror_.hasActiveClients(); }
    uint8_t wsClientCount() const { return wsMirror_.activeClientCount(); }
    void pushWsMirrorNow(uint32_t nowMs) { wsMirror_.pushIfChanged(vfd_, nowMs); }
    void broadcastWsText(const char* text, uint32_t nowMs) { wsMirror_.broadcastText(text, nowMs); }
    // #STUDIO-02: native USB-CDC 60FPS bridge helpers
    bool hasUsbMirror() const { return usbBridge_.isMirrorEnabled(); }
    void pushUsbMirrorNow(uint32_t nowMs) { usbBridge_.pushIfChanged(vfd_, nowMs); }
    size_t formatStatusJson(char* dst, size_t cap);
    void handleUsbSetKv(const char* kvStr, char* ackOut, size_t ackCap);
    void refreshClipCache();
    // FW-26: lightweight rolling 2s loop latency breakdown exposed on /api/status
    struct LoopTelemetry {
        uint32_t loopMaxMs = 0;
        uint32_t sensUs = 0;
        uint32_t portalUs = 0;
        uint32_t vfdUs = 0;
        uint32_t renderUs = 0;
    };
    void setLoopTelemetry(const LoopTelemetry& t) { loopTel_ = t; }
    // FW-27: zero-latency WS bidirectional control command dispatcher
    void handleWsCommand(const char* cmd);

private:
    void startWifi();
    void registerRoutes();
    void handleRoot();
    void handleStatus();
    void handleScreen();
    void handleControl();
    void handleInput();
    void handleService();
    void handleTime();
    void handleWeather();
    void handleWxSearch();
    void handleWxDemo();
    // FW-10: native Bilibili follower HTTPS low-frequency task
    void handleBili();
    void handleBiliRefresh();
    bool triggerBiliFetch();
    static void biliTaskEntry(void* arg);
    void applyStagedBili(uint32_t nowMs);
    void serviceBili(uint32_t nowMs);
    void handlePomo();
    void triggerWeatherFetch(bool geocodeCity);
    void invalidateAndRefreshWeather(bool needGeo);
    static void weatherTaskEntry(void* arg);
    struct SettingApplyState {
        bool wifiChanged = false;
        bool wxChanged = false;
        bool wxCityChanged = false;
        bool wxGotCoords = false;
        bool wxGotLocId = false;
        bool pushManualB = false;
        uint16_t manualBVal = 0;
        bool autoBWas = false;
        bool allowEmptyCreds = true;
        bool requireNonZeroWxRefresh = false;
        uint16_t applied = 0;
    };
    bool applyCommonSettingKv(const char* key, const char* val, SettingApplyState& st);
    void handleFx();
    void handleEarthClouds();
    void handleCanvasFrame();
    void handleCanvasRelease();
    void handleInputEvents();
    void handlePluginSlotGet();
    void handlePluginSlotLaunch();
    void handlePluginSlotErase();
    void handlePluginSlotUploadDone();
    void handlePluginSlotUploadData();
    void handleOtaUploadDone();
    void handleOtaUploadData();
    void handleSettings();
    void handleWifi();
    void handleWifiScan();
    void handleOta();
    void handleTodo();
    void handleMedia();
    // FW-06 push / cards / remote / radar / buzzer APIs
    void handleNotifyList();
    void handleNotifyPost();
    void handleNotifyRead();
    void handleCards();
    void handleCardPost(uint8_t forcedSlot);
    void handleInputSw2();
    void handleBuzzerTest();
    void handleRadarConfig();
    void handleFontUploadData();
    void handleFontUploadDone();
    void handleUploadData();
    void handleUploadDone();
    void handleVideoDelete();
    void pollWifiAndNtp(uint32_t nowMs);
    void applyStagedWeather(uint32_t nowMs);
    void applyOfflineWeatherCache(uint32_t nowMs);
    void applyDailyWeatherToSnap();
    void noteHttpActivity();
    void updatePowerSave(bool highRateNet, bool displaySleeping, uint32_t nowMs);

    static bool isValidClipPath(const char* path);
    static bool sanitizeUploadFilename(const String& rawName, String& outClean);

    // V3.8.15: non-blocking Wi-Fi reconnect state machine. The board and a Windows
    // hotspot usually power on together, so the first STA attempt fails while the AP
    // does not exist yet; these keep retrying in the background without stalling loop().
    void serviceWifiRetry(uint32_t nowMs);
    void enterApStaFallback(uint32_t nowMs);
    void onStaConnected(uint32_t nowMs);

    static String jsonEscape(const char* s);

    VfdGp1247& vfd_;
    StorageSd& sd_;
    SdDataStore& store_;
    AppBadApple& badApple_;
    AppPomodoro& pomo_;
    RadarLd2410& radar_;
    Buzzer& buzzer_;
    DeviceSettings& cfg_;
    SensorSnapshot& snap_;
    PortalCallbacks cbs_;

    FastWebServer server_{BoardPins::HTTP_PORT};
    WsMirror wsMirror_;
    UsbBridge usbBridge_;
    DNSServer dns_;
    bool dnsStarted_ = false;
    File uploadFile_;
    String uploadPath_;
    bool uploadOk_ = false;
    size_t uploadBytes_ = 0;
    bool reopenClipAfterUpload_ = false;
    String reopenClipPath_;
    File fontUpFile_;
    bool fontUpOk_ = false;
    size_t fontUpBytes_ = 0;
    struct ClipMeta {
        String path;
        uint32_t size = 0;
        bool v2 = false;
    };
    std::vector<String> cachedClips_;
    std::vector<ClipMeta> cachedClipMeta_;
    uint32_t cachedLfsFree_ = 0;
    uint32_t cachedLfsTotal_ = 0;

    // Core 0 <-> Core 1 thread-safe weather staging (eliminates NVS/float races & stale writes)
    struct StagedWeather {
        bool ready = false;
        uint32_t gen = 0;
        bool hasCoords = false;
        float lat = 31.23f;
        float lon = 121.47f;
        bool hasLocId = false;
        char locId[16]{};
        bool hasWx = false;
        float tempC = 0.0f;
        uint8_t hum = 0;
        uint8_t code = 0;
        bool isDay = true;
        float windKmh = 0.0f;
        uint8_t activeSrc = 0;   // 1=Open-Meteo, 2=QWeather
        char lastErr[48]{};
        bool hasCache = false;
        WeatherCacheBlob cache{};
        bool hasDaily = false;
        WeatherDailyBlob daily{};
        // V3.8.31: HTTPS Date header time-sync fallback (works even when hotspot/firewall blocks UDP 123)
        bool hasHttpDate = false;
        uint32_t httpDateEpoch = 0;
        uint32_t httpDateRxMs = 0;
    };
    portMUX_TYPE weatherMux_ = portMUX_INITIALIZER_UNLOCKED;
    uint32_t weatherGen_ = 1;
    bool weatherPendingFetch_ = false;
    bool weatherPendingGeo_ = false;
    char weatherTaskCity_[32]{};
    float weatherTaskLat_ = 31.23f;
    float weatherTaskLon_ = 121.47f;
    uint8_t weatherTaskSource_ = 0;
    char weatherTaskQwHost_[64]{};
    char weatherTaskQwKey_[48]{};
    char weatherTaskQwLocId_[16]{};
    uint32_t weatherTaskGen_ = 0;
    bool weatherTaskNeedGeo_ = false;
    StagedWeather stagedWx_{};

    // FW-10: Core 0 <-> Core 1 Bilibili follower staging + 412 anti-risk backoff scheduler
    struct StagedBili {
        bool ready = false;
        uint32_t gen = 0;
        bool ok = false;
        int32_t follower = 0;
        bool backoff = false;
        uint32_t httpStatus = 0;
        char syncStr[12]{};
        uint32_t syncEpoch = 0;
        char err[32]{};
    };
    portMUX_TYPE biliMux_ = portMUX_INITIALIZER_UNLOCKED;
    uint32_t biliGen_ = 1;
    volatile bool biliFetching_ = false;
    bool biliPendingFetch_ = false;
    char biliTaskUid_[16]{};
    uint32_t biliTaskGen_ = 0;
    StagedBili stagedBili_{};
    bool biliWasConnected_ = false;
    uint32_t biliFirstDueMs_ = 0;
    uint32_t biliLastAttemptMs_ = 0;
    uint32_t biliBackoffUntilMs_ = 0;
    int32_t biliDayYmd_ = 0;
    int32_t biliDayBase_ = 0;

    bool wifiConnecting_ = false;
    bool wifiWasLost_ = false;
    uint32_t wifiStartMs_ = 0;
    // V3.8.15: background reconnect bookkeeping
    bool wifiRetryActive_ = false;   // retry timer armed
    bool wifiStaWasUp_ = false;      // STA has been up at least once since boot
    uint32_t wifiLostMs_ = 0;        // first moment the link was seen down
    uint32_t wifiLastRetryMs_ = 0;   // last WiFi.begin() from the retry ticker
    static constexpr uint32_t WIFI_RETRY_INTERVAL_MS = 30000;  // 30 s between attempts
    static constexpr uint32_t WIFI_LOST_GRACE_MS = 10000;      // ignore blips < 10 s
    bool mdnsStarted_ = false;
    bool otaStarted_ = false;
    bool otaArmed_ = false;
    uint32_t otaArmUntilMs_ = 0;
    static constexpr uint32_t OTA_ARM_WINDOW_MS = 10UL * 60UL * 1000UL;
    uint32_t lastRssiMs_ = 0;   // V3.8.16: WiFi.RSSI() is polled at most every 2 s
    uint32_t lastNtpCheckMs_ = 0;
    uint32_t lastNtpRetryMs_ = 0;
    uint32_t lastNtpSuccessMs_ = 0;
    uint32_t lastSntpRealMs_ = 0;   // V3.8.31: last real UDP 123 SNTP sync (takes precedence over HTTPS Date)
    uint32_t lastHttpTimeMs_ = 0;   // V3.8.31: last HTTPS Date header fallback sync
    bool ntpCbInstalled_ = false;
    uint32_t ntpEventMark_ = 0; // gSntpSyncEvents value of the last accepted exchange
    uint32_t lastWeatherMs_ = 0;
    volatile bool weatherFetching_ = false;
    // V3.8.18/V3.8.22 thermal: adaptive Wi-Fi modem sleep (MIN_MODEM awake idle, MAX_MODEM while VFD sleeping)
    uint32_t lastHttpActivityMs_ = 0;
    bool wifiModemSleep_ = false;
    uint8_t wifiPsMode_ = 0; // 0=NONE, 1=MIN_MODEM, 2=MAX_MODEM
    uint32_t lastSocTempMs_ = 0;
    uint32_t lastSocHistMs_ = 0;
    float socTempC_ = 0.0f;
    LoopTelemetry loopTel_{};
    // V3.8.19/21 24-hour & 7-day offline weather forecast caches (survive PC shutdown & reboot!)
    WeatherCacheBlob wxCache_{};
    bool wxCacheLoaded_ = false;
    WeatherDailyBlob wxDaily_{};
    bool wxDailyLoaded_ = false;
    uint8_t lastDailyDay_ = 0;
    bool wxLiveEver_ = false;
    uint32_t lastWxCacheTickMs_ = 0;
    uint32_t pendingRebootAtMs_ = 0;
    // v1.2.2: streaming HTTP /api/ota/upload state
    bool otaUpTouched_ = false;
    bool otaUpStarted_ = false;
    bool otaUpOk_ = false;
    size_t otaUpBytes_ = 0;
    const char* otaUpErr_ = "";
};
