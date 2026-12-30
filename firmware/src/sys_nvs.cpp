#include "sys_state.h"
#include <nvs.h>
#include <stddef.h>

void loadSettings() {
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

void saveClockStyleFast(uint8_t style) {
    if (gPrefs.begin("vfdterm", false)) {
        const size_t w = gPrefs.putUChar("clk_s", style);
        gPrefs.end();
        Serial.printf("[NVS] clk_s=%u wrote=%u\n", static_cast<unsigned>(style), static_cast<unsigned>(w));
    }
}

void saveSettings() {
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

void saveWeatherCacheToNvs(const WeatherCacheBlob& blob) {
    if (blob.magic != WeatherCacheBlob::MAGIC || blob.count == 0) return;
    if (gPrefs.begin("vfdterm", false)) {
        gPrefs.putBytes("wx24", &blob, sizeof(WeatherCacheBlob));
        gPrefs.end();
    }
}

bool loadWeatherCacheFromNvs(WeatherCacheBlob& out) {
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

void saveWeatherDailyToNvs(const WeatherDailyBlob& blob) {
    if (blob.magic != WeatherDailyBlob::MAGIC || blob.count == 0) return;
    if (gPrefs.begin("vfdterm", false)) {
        gPrefs.putBytes("wx7d", &blob, sizeof(WeatherDailyBlob));
        gPrefs.end();
    }
}

bool loadWeatherDailyFromNvs(WeatherDailyBlob& out) {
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
