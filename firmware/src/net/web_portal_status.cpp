#include "net/web_portal_internal.h"
#include "apps/app_clock.h"
#include "apps/app_inbox.h"
#include "net/ext_canvas.h"
#include "net/plugin_slot.h"
#include "drivers/custom_card_store.h"
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

using namespace portal_internal;

bool WebPortal::applyCommonSettingKv(const char* key, const char* val, SettingApplyState& st) {
    if (!key || !val) return false;
    if (strcmp(key, "pageOrder") == 0) {
        uint8_t parsed[8]{};
        int cnt = 0;
        const char* q = val;
        while (cnt < 8 && *q) {
            parsed[cnt++] = static_cast<uint8_t>(atoi(q));
            const char* comma = strchr(q, ',');
            if (!comma) break;
            q = comma + 1;
        }
        if (cnt == MAIN_APP_COUNT && DeviceSettings::isValidPageOrder(parsed)) {
            memcpy(cfg_.pageOrder, parsed, 8);
            st.applied++;
        } else if (cnt == 6 || cnt == 8) {
            uint8_t migrated[8]{};
            DeviceSettings::migratePageOrderToV4(parsed, migrated);
            if (DeviceSettings::isValidPageOrder(migrated)) {
                memcpy(cfg_.pageOrder, migrated, 8);
                st.applied++;
            }
        }
        return true;
    }
    if (strcmp(key, "uiTheme") == 0) {
        const uint8_t nt = (atoi(val) != 0) ? 1 : 0;
        if (nt != cfg_.uiTheme && cbs_.switchUiTheme) cbs_.switchUiTheme(nt);
        else cfg_.uiTheme = nt;
        st.applied++;
        return true;
    }
    if (strcmp(key, "lang") == 0) {
        const uint8_t l = (atoi(val) != 0) ? 1 : 0;
        if (cbs_.setLanguage) cbs_.setLanguage(l);
        else cfg_.language = l;
        st.applied++;
        return true;
    }
    if (strcmp(key, "clock24h") == 0) { cfg_.clock24h = (atoi(val) != 0); st.applied++; return true; }
    if (strcmp(key, "autoB") == 0) { cfg_.autoBrightness = (atoi(val) != 0); st.applied++; return true; }
    if (strcmp(key, "manualLevel") == 0) {
        cfg_.manualBrightLevel = static_cast<uint8_t>(constrain(atoi(val), 1, MANUAL_BRIGHT_LEVELS));
        cfg_.syncManualBrightness();
        cfg_.autoBrightness = false;
        st.manualBVal = cfg_.vfd_brightness;
        st.pushManualB = true;
        st.applied++;
        return true;
    }
    if (strcmp(key, "buzVol") == 0) {
        cfg_.buzzer_volume = static_cast<uint8_t>(constrain(atoi(val), 0, 8));
        buzzer_.setVolume(cfg_.buzzer_volume);
        st.applied++;
        return true;
    }
    if (strcmp(key, "buzClick") == 0) {
        cfg_.buzzer_click = (atoi(val) != 0);
        cfg_.setBuzzerMask(cfg_.buzzer_click ? (cfg_.buzzerMask() | BZM_WHEEL_CLICK) : (cfg_.buzzerMask() & ~BZM_WHEEL_CLICK));
        buzzer_.setClickEnabled(cfg_.buzzer_click && cfg_.buzzerEnabled(BZM_WHEEL_CLICK));
        st.applied++;
        return true;
    }
    if (strcmp(key, "buzzerMask") == 0) {
        cfg_.setBuzzerMask(static_cast<uint16_t>(atoi(val)));
        buzzer_.setClickEnabled(cfg_.buzzer_click && cfg_.buzzerEnabled(BZM_WHEEL_CLICK));
        st.applied++;
        return true;
    }
    if (strcmp(key, "dndMute") == 0) {
        cfg_.dnd_mute = (atoi(val) != 0);
        buzzer_.setMuted(cfg_.dnd_mute);
        st.applied++;
        return true;
    }
    if (strcmp(key, "wheelSwap") == 0) { cfg_.wheelSwapLR = (atoi(val) != 0) ? 1 : 0; st.applied++; return true; }
    if (strcmp(key, "rhineBootAnim") == 0) { cfg_.rhineBootAnim = (atoi(val) != 0); st.applied++; return true; }
    if (strcmp(key, "wifiSsid") == 0 || strcmp(key, "ssid") == 0) {
        if (!st.allowEmptyCreds && val[0] == '\0') return true;
        memset(cfg_.wifiSsid, 0, sizeof(cfg_.wifiSsid));
        strncpy(cfg_.wifiSsid, val, sizeof(cfg_.wifiSsid) - 1);
        st.wifiChanged = true;
        st.applied++;
        return true;
    }
    if (strcmp(key, "wifiPass") == 0 || strcmp(key, "pass") == 0) {
        if (!st.allowEmptyCreds && val[0] == '\0') return true;
        memset(cfg_.wifiPass, 0, sizeof(cfg_.wifiPass));
        strncpy(cfg_.wifiPass, val, sizeof(cfg_.wifiPass) - 1);
        st.wifiChanged = true;
        st.applied++;
        return true;
    }
    if (strcmp(key, "wxCity") == 0 || strcmp(key, "city") == 0) {
        if (!st.allowEmptyCreds && val[0] == '\0') return true;
        if (strncmp(cfg_.weatherCity, val, sizeof(cfg_.weatherCity) - 1) != 0) st.wxCityChanged = true;
        memset(cfg_.weatherCity, 0, sizeof(cfg_.weatherCity));
        strncpy(cfg_.weatherCity, val, sizeof(cfg_.weatherCity) - 1);
        st.wxChanged = true;
        st.applied++;
        return true;
    }
    if (strcmp(key, "lat") == 0) {
        const float v = strtof(val, nullptr);
        if (isfinite(v) && v >= -90.0f && v <= 90.0f) {
            cfg_.weatherLat = v;
            st.wxGotCoords = true;
            st.wxChanged = true;
            st.applied++;
        }
        return true;
    }
    if (strcmp(key, "lon") == 0) {
        const float v = strtof(val, nullptr);
        if (isfinite(v) && v >= -180.0f && v <= 180.0f) {
            cfg_.weatherLon = v;
            st.wxGotCoords = true;
            st.wxChanged = true;
            st.applied++;
        }
        return true;
    }
    if (strcmp(key, "wxSource") == 0 || strcmp(key, "wxSrc") == 0) {
        cfg_.weatherSource = (atoi(val) != 0) ? 1 : 0;
        st.wxChanged = true;
        st.applied++;
        return true;
    }
    if (strcmp(key, "qwHost") == 0) {
        char cleanHost[sizeof(cfg_.qweatherHost)]{};
        if (sanitizeQweatherHost(String(val), cleanHost, sizeof(cleanHost))) {
            memset(cfg_.qweatherHost, 0, sizeof(cfg_.qweatherHost));
            strncpy(cfg_.qweatherHost, cleanHost, sizeof(cfg_.qweatherHost) - 1);
            st.wxChanged = true;
            st.applied++;
        }
        return true;
    }
    if (strcmp(key, "qwKey") == 0) {
        if (val[0] != '\0') {
            memset(cfg_.qweatherKey, 0, sizeof(cfg_.qweatherKey));
            strncpy(cfg_.qweatherKey, val, sizeof(cfg_.qweatherKey) - 1);
            st.wxChanged = true;
            st.applied++;
        }
        return true;
    }
    if (strcmp(key, "qwLocId") == 0 || strcmp(key, "locId") == 0) {
        memset(cfg_.qweatherLocId, 0, sizeof(cfg_.qweatherLocId));
        strncpy(cfg_.qweatherLocId, val, sizeof(cfg_.qweatherLocId) - 1);
        st.wxGotLocId = true;
        st.wxChanged = true;
        st.applied++;
        return true;
    }
    if (strcmp(key, "wxRefresh") == 0) {
        if (!st.requireNonZeroWxRefresh || atoi(val) != 0) {
            st.wxChanged = true;
            st.applied++;
        }
        return true;
    }
    if (strcmp(key, "summaryLayout") == 0) { cfg_.summaryLayout = static_cast<uint8_t>(constrain(atoi(val), 0, 2)); st.applied++; return true; }
    if (strcmp(key, "grayMode") == 0) { cfg_.grayMode = (atoi(val) != 0) ? 1 : 0; st.applied++; return true; }
    if (strcmp(key, "bootSfxEn") == 0) {
        cfg_.bootSfxEn = (atoi(val) != 0);
        cfg_.setBuzzerMask(cfg_.bootSfxEn ? (cfg_.buzzerMask() | BZM_TUBE_ARC) : (cfg_.buzzerMask() & ~BZM_TUBE_ARC));
        st.applied++;
        return true;
    }
    if (strcmp(key, "ballastAgingEn") == 0) { cfg_.ballastAgingEn = (atoi(val) != 0); st.applied++; return true; }
    if (strcmp(key, "ballastAgingFreq") == 0) { cfg_.ballastAgingFreq = static_cast<uint8_t>(constrain(atoi(val), 0, 3)); st.applied++; return true; }
    if (strcmp(key, "wakeAnimMode") == 0) { cfg_.wakeAnimMode = (atoi(val) != 0) ? 1 : 0; st.applied++; return true; }
    if (strcmp(key, "tzMin") == 0) {
        const int tzMin = constrain(atoi(val), -720, 840);
        const int32_t tzSec = static_cast<int32_t>(tzMin) * 60;
        if (tzSec != cfg_.tzOffsetSec) {
            cfg_.tzOffsetSec = tzSec;
            if (cbs_.applyTimezone) cbs_.applyTimezone();
            st.applied++;
        }
        return true;
    }
    if (strcmp(key, "summaryOrder") == 0) {
        uint8_t parsed[4]{};
        int cnt = 0;
        const char* q = val;
        while (cnt < 4 && *q) {
            parsed[cnt++] = static_cast<uint8_t>(atoi(q));
            const char* comma = strchr(q, ',');
            if (!comma) break;
            q = comma + 1;
        }
        if (cnt == 4 && DeviceSettings::isValidSummaryOrder(parsed)) {
            memcpy(cfg_.summaryOrder, parsed, 4);
            st.applied++;
        }
        return true;
    }
    return false;
}

void WebPortal::handleUsbSetKv(const char* kvStr, char* ackOut, size_t ackCap) {
    if (!kvStr || !*kvStr) {
        if (ackOut && ackCap) snprintf(ackOut, ackCap, "ERR_EMPTY");
        return;
    }
    char oldSsid[sizeof(cfg_.wifiSsid)]{};
    char oldPass[sizeof(cfg_.wifiPass)]{};
    memcpy(oldSsid, cfg_.wifiSsid, sizeof(oldSsid));
    memcpy(oldPass, cfg_.wifiPass, sizeof(oldPass));
    SettingApplyState st{};
    st.manualBVal = cfg_.vfd_brightness;
    st.autoBWas = cfg_.autoBrightness;
    st.allowEmptyCreds = true;
    st.requireNonZeroWxRefresh = false;

    const char* p = kvStr;
    while (*p) {
        const char* amp = strchr(p, '&');
        const size_t pairLen = amp ? static_cast<size_t>(amp - p) : strlen(p);
        const char* eq = static_cast<const char*>(memchr(p, '=', pairLen));
        if (eq) {
            const size_t kRawLen = static_cast<size_t>(eq - p);
            const size_t vRawLen = pairLen - kRawLen - 1;
            char key[32]{};
            char val[160]{};
            urlDecodeInPlace(p, kRawLen, key, sizeof(key));
            urlDecodeInPlace(eq + 1, vRawLen, val, sizeof(val));
            if (!applyCommonSettingKv(key, val, st) &&
                strncmp(key, "card", 4) == 0 && key[4] >= '0' && key[4] <= '3' && key[5] == '\0') {
                const uint8_t slot = static_cast<uint8_t>(key[4] - '0');
                char titleBuf[48]{}, valBuf[48]{}, subBuf[64]{};
                const char* s1 = strchr(val, '|');
                if (s1) {
                    const size_t tLen = min(static_cast<size_t>(s1 - val), sizeof(titleBuf) - 1);
                    memcpy(titleBuf, val, tLen);
                    const char* s2 = strchr(s1 + 1, '|');
                    if (s2) {
                        const size_t vLen = min(static_cast<size_t>(s2 - (s1 + 1)), sizeof(valBuf) - 1);
                        memcpy(valBuf, s1 + 1, vLen);
                        strncpy(subBuf, s2 + 1, sizeof(subBuf) - 1);
                    } else {
                        strncpy(valBuf, s1 + 1, sizeof(valBuf) - 1);
                    }
                } else {
                    strncpy(titleBuf, val, sizeof(titleBuf) - 1);
                }
                customCardStore().begin();
                customCardStore().setCardSlot(slot, titleBuf, valBuf, subBuf, "");
                st.applied++;
            }
        }
        if (!amp) break;
        p = amp + 1;
    }

    if (st.applied == 0) {
        if (ackOut && ackCap) snprintf(ackOut, ackCap, "ERR_NO_KEY");
        return;
    }
    if (st.wxCityChanged && !st.wxGotLocId) cfg_.qweatherLocId[0] = '\0';
    if (cbs_.setManualBrightness && (st.pushManualB || (st.autoBWas && !cfg_.autoBrightness))) {
        cbs_.setManualBrightness(st.pushManualB ? st.manualBVal : cfg_.vfd_brightness);
    } else if (cbs_.saveSettings) {
        cbs_.saveSettings();
    }
    if (st.wxChanged) {
        invalidateAndRefreshWeather(st.wxCityChanged && !st.wxGotCoords && cfg_.qweatherLocId[0] == '\0');
    }
    const bool credsChanged = st.wifiChanged &&
        (strcmp(cfg_.wifiSsid, oldSsid) != 0 || strcmp(cfg_.wifiPass, oldPass) != 0);
    if (credsChanged) {
        if (ackOut && ackCap) snprintf(ackOut, ackCap, "REBOOTING");
        uint32_t atMs = millis() + 900UL;
        if (atMs == 0) atMs = 1UL;
        pendingRebootAtMs_ = atMs;
    } else {
        if (ackOut && ackCap) snprintf(ackOut, ackCap, "OK");
    }
}

size_t WebPortal::formatStatusJson(char* b, size_t CAP) {
    if (!b || CAP < 64) return 0;
    b[0] = '\0';
    char timeStr[24];
    snprintf(timeStr, sizeof(timeStr), "%04u-%02u-%02u %02u:%02u:%02u",
             snap_.year, snap_.month, snap_.day, snap_.hour, snap_.minute, snap_.second);

    char pomoJson[320];
    pomo_.formatStatusJson(pomoJson, sizeof(pomoJson), cfg_);

    // FW-25 / #STUDIO-02: shared zero-heap static buffer formatter for HTTP /api/status & USB 0x04
    size_t pos = 0;
    auto appFmt = [&](const char* fmt, ...) {
        if (pos + 1 >= CAP) return;
        va_list ap;
        va_start(ap, fmt);
        const int n = vsnprintf(b + pos, CAP - pos, fmt, ap);
        va_end(ap);
        if (n > 0) {
            const size_t adv = static_cast<size_t>(n);
            pos = (pos + adv < CAP) ? (pos + adv) : (CAP - 1);
        }
    };
    auto appRaw = [&](const char* s) {
        if (!s || pos + 1 >= CAP) return;
        const size_t sl = strlen(s);
        const size_t cp = (sl < CAP - pos - 1) ? sl : (CAP - pos - 1);
        memcpy(b + pos, s, cp);
        pos += cp;
        b[pos] = '\0';
    };
    auto appStr = [&](const char* s) {
        if (pos + 2 >= CAP) return;
        b[pos++] = '"';
        appendJsonEscaped(b, CAP, pos, s);
        if (pos + 1 < CAP) b[pos++] = '"';
        b[pos] = '\0';
    };
    auto bStr = [](bool v) -> const char* { return v ? "true" : "false"; };

    char qwMask[16]{};
    const size_t qwKLen = strlen(cfg_.qweatherKey);
    if (qwKLen >= 8) {
        snprintf(qwMask, sizeof(qwMask), "%.4s****%.4s", cfg_.qweatherKey, cfg_.qweatherKey + qwKLen - 4);
    } else if (qwKLen > 0) {
        strcpy(qwMask, "****");
    }

    appFmt("{\"app\":%d,\"lang\":%u,\"wallpaper\":%s,\"ip\":",
           static_cast<int>(cbs_.getApp ? cbs_.getApp() : AppId::CLOCK),
           static_cast<unsigned>(cfg_.language), bStr(badApple_.wallpaperMode()));
    appStr(snap_.ipStr);
    appFmt(",\"ap\":%s,\"fps\":%.1f,\"vfdIntHz\":%.1f,\"avgBytes\":%lu,\"brightness\":%u,\"sleeping\":%s,"
           "\"autoB\":%s,\"minB\":%u,\"maxB\":%u,\"manualB\":%u,\"manualLevel\":%u,\"ldrLux\":%.1f,\"autoTarget\":%u,"
           "\"buzVol\":%u,\"buzClick\":%s,\"buzzerMask\":%u,\"dndMute\":%s,\"sitMin\":%u,\"bamLab\":%s,"
           "\"radarSleep\":%s,\"radarSec\":%u,\"shift\":%s,\"clock24h\":%s,"
           "\"uiTheme\":%u,\"clockStyle\":%u,\"pageAnimMode\":%u,\"rhineBootAnim\":%s,"
           "\"tubeFx\":%u,\"tubeIgn\":%u,\"tubeSlp\":%u,\"tubeAge\":%u,\"wheelSwap\":%u,"
           "\"oceanWave\":%s,\"oceanTide\":%s,\"tideOff\":%d,\"tidePct\":%u,\"tideRising\":%s,"
           "\"offloadEn\":%s,\"offloadHost\":",
           bStr(snap_.apMode), safeJsonFloat(snap_.vfdFps), safeJsonFloat(snap_.vfdIntHz),
           static_cast<unsigned long>(snap_.vfdAvgBytesPerFrame),
           static_cast<unsigned>(snap_.currentBrightness), bStr(snap_.displaySleeping),
           bStr(cfg_.autoBrightness), static_cast<unsigned>(cfg_.autoMinBright),
           static_cast<unsigned>(cfg_.autoMaxBright), static_cast<unsigned>(cfg_.vfd_brightness),
           static_cast<unsigned>(cfg_.manualBrightLevel), safeJsonFloat(snap_.ldrLux),
           static_cast<unsigned>(snap_.autoBrightTarget),
           static_cast<unsigned>(cfg_.buzzer_volume), bStr(cfg_.buzzer_click),
           static_cast<unsigned>(cfg_.buzzerMask()), bStr(cfg_.dnd_mute),
           static_cast<unsigned>(cfg_.sit_remind_min), bStr(cfg_.bam_lab_mode),
           bStr(cfg_.radarSleepEnabled), static_cast<unsigned>(cfg_.radarTimeoutSec),
           bStr(cfg_.burnInShiftEnabled), bStr(cfg_.clock24h),
           static_cast<unsigned>(cfg_.uiTheme), static_cast<unsigned>(cfg_.clockStyle), static_cast<unsigned>(cfg_.pageAnimMode),
           bStr(cfg_.rhineBootAnim),
           static_cast<unsigned>(cfg_.tubeFxEnabled), static_cast<unsigned>(cfg_.tubeIgniteStyle),
           static_cast<unsigned>(cfg_.tubeSleepStyle), static_cast<unsigned>(cfg_.tubeAgedBallast),
           static_cast<unsigned>(cfg_.wheelSwapLR),
           bStr(cfg_.oceanAutoWave), bStr(cfg_.oceanRealTide), static_cast<int>(cfg_.oceanTideOffsetMin),
           static_cast<unsigned>(snap_.oceanTidePct), bStr(snap_.oceanTideRising),
           bStr(cfg_.offloadEnabled));
    appStr(cfg_.offloadHost);
    appFmt(",\"offloadAct\":%s,\"offloadFps\":%.1f,\"offloadPeer\":",
           bStr(snap_.offloadActive), safeJsonFloat(snap_.offloadFps));
    appStr(snap_.offloadPeer);
    appFmt(",\"svcOffOn\":%s,\"svcOffRun\":%s,\"svcOffIp\":",
           bStr(snap_.svcOffloadOnline), bStr(snap_.svcOffloadRunning));
    appStr(snap_.svcOffloadIp);
    appFmt(",\"svcPcOn\":%s,\"svcPcRun\":%s,\"svcPcIp\":",
           bStr(snap_.svcPcmonOnline), bStr(snap_.svcPcmonRunning));
    appStr(snap_.svcPcmonIp);
    appFmt(",\"svcAudOn\":%s,\"svcAudRun\":%s,\"svcAudIp\":",
           bStr(snap_.svcAudioOnline), bStr(snap_.svcAudioRunning));
    appStr(snap_.svcAudioIp);
    appFmt(",\"svcNtfOn\":%s,\"svcNtfRun\":%s,\"svcNtfIp\":",
           bStr(snap_.svcNotifyOnline), bStr(snap_.svcNotifyRunning));
    appStr(snap_.svcNotifyIp);
    appRaw(",\"wxCity\":"); appStr(cfg_.weatherCity);
    appFmt(",\"wxLat\":%.4f,\"wxLon\":%.4f,\"wxSrc\":%u,\"wxActiveSrc\":%u,\"wxErr\":",
           safeJsonFloat(cfg_.weatherLat), safeJsonFloat(cfg_.weatherLon),
           static_cast<unsigned>(cfg_.weatherSource), static_cast<unsigned>(snap_.weatherActiveSrc));
    appStr(snap_.weatherLastErr);
    appRaw(",\"qwHost\":"); appStr(cfg_.qweatherHost);
    appRaw(",\"qwLocId\":"); appStr(cfg_.qweatherLocId);
    appFmt(",\"qwKeySet\":%s,\"qwKeyMask\":", bStr(qwKLen > 0));
    appStr(qwMask);
    appFmt(",\"wxOk\":%s,\"wxTemp\":%.1f,\"wxHum\":%u,\"wxCode\":%u,\"wxDay\":%s,\"wxWind\":%.1f,"
           "\"wxCache\":%s,\"wxDemo\":%u,\"wxDemoKey\":",
           bStr(snap_.weatherOk), safeJsonFloat(snap_.weatherTempC), static_cast<unsigned>(snap_.weatherHum),
           static_cast<unsigned>(snap_.weatherCode), bStr(snap_.weatherIsDay),
           safeJsonFloat(snap_.weatherWindKmh), bStr(snap_.weatherFromCache),
           static_cast<unsigned>(cfg_.weatherDemo));
    appStr(cbs_.getWxDemoKey ? cbs_.getWxDemoKey() : "off");
    appFmt(",\"hasWxMm\":%s,\"wxMin\":%.1f,\"wxMax\":%.1f,\"dailyWx\":[",
           bStr(snap_.hasWeatherMinMax),
           safeJsonFloat(snap_.weatherTempMinC), safeJsonFloat(snap_.weatherTempMaxC));
    for (uint8_t i = 0; i < snap_.dailyWxCount && i < 7; ++i) {
        appFmt("%s[%u,%d,%d,%u]", i ? "," : "",
               static_cast<unsigned>(snap_.dailyWx[i].wmoCode),
               static_cast<int>(snap_.dailyWx[i].tMax),
               static_cast<int>(snap_.dailyWx[i].tMin),
               static_cast<unsigned>(snap_.dailyWx[i].weekday));
    }
    appFmt("],\"media\":{\"valid\":%s,\"playing\":%s,\"pos\":%u,\"dur\":%u,\"title\":",
           bStr(snap_.mediaValid), bStr(snap_.mediaPlaying),
           static_cast<unsigned>(snap_.mediaPosSec), static_cast<unsigned>(snap_.mediaDurSec));
    appStr(snap_.mediaTitle);
    appRaw(",\"artist\":"); appStr(snap_.mediaArtist);
    appFmt("},\"sdFont\":%s,\"sdFontGlyphs\":%u,\"todayPomoMin\":%u,\"todayPomoR\":%u,\"pomoGoal\":%u,\"todos\":",
           bStr(store_.fontReady()), static_cast<unsigned>(store_.fontGlyphCount()),
           static_cast<unsigned>(store_.todayPomoMin()), static_cast<unsigned>(store_.todayPomoRounds()),
           static_cast<unsigned>(cfg_.pomoDailyGoalMin));
    static String sTodosBuf;
    sTodosBuf = "";
    sTodosBuf.reserve(512);
    store_.formatTodosJson(sTodosBuf);
    appRaw(sTodosBuf.c_str());
    appRaw(",\"pageOrder\":[");
    for (int i = 0; i < MAIN_APP_COUNT; ++i) {
        appFmt("%s%u", i ? "," : "", static_cast<unsigned>(cfg_.pageOrder[i]));
    }
    appFmt("],\"summaryLayout\":%u,\"summaryOrder\":[%u,%u,%u,%u],\"grayMode\":%u,\"bamHz\":%.1f,"
           "\"bootSfxEn\":%s,\"ballastAgingEn\":%s,\"ballastAgingFreq\":%u,\"wakeAnimMode\":%u,\"cards\":[",
           static_cast<unsigned>(cfg_.summaryLayout),
           static_cast<unsigned>(cfg_.summaryOrder[0]),
           static_cast<unsigned>(cfg_.summaryOrder[1]),
           static_cast<unsigned>(cfg_.summaryOrder[2]),
           static_cast<unsigned>(cfg_.summaryOrder[3]),
           static_cast<unsigned>(cfg_.grayMode),
           static_cast<double>(snap_.vfdBamHz),
           bStr(cfg_.bootSfxEn),
           bStr(cfg_.ballastAgingEn),
           static_cast<unsigned>(cfg_.ballastAgingFreq),
           static_cast<unsigned>(cfg_.wakeAnimMode));
    {
        CustomCardStore& cs = customCardStore();
        cs.begin();
        for (uint8_t i = 0; i < CustomCardStore::SLOTS; ++i) {
            const CustomCardSlot& c = cs.slot(i);
            appFmt("%s{\"slot\":%u,\"title\":", i ? "," : "", static_cast<unsigned>(i));
            appStr(c.title);
            appRaw(",\"value\":"); appStr(c.value);
            appRaw(",\"sub\":"); appStr(c.sub);
            appRaw("}");
        }
    }
    appFmt("],\"ahtOk\":%s,\"temp\":%.2f,\"rh\":%.1f,\"rawTemp\":%.1f,\"rawRh\":%.1f,"
           "\"ahtCompDelta\":%.2f,\"ahtAutoComp\":%d,\"ahtTempOff\":%.1f,\"ahtRhOff\":%d,"
           "\"ahtSocK\":%.3f,\"ahtBriK\":%.2f,\"rtcOk\":%s,\"ntpOk\":%s,\"time\":\"%s\","
           "\"ldrMv\":%u,\"present\":%s,\"awaySec\":%lu,\"sitSec\":%lu,\"detectCm\":%u,"
           "\"radarMaxCm\":%u,\"radarRawCm\":%u,\"radarInRange\":%s,\"radarUart\":%s,\"radarPin\":%s,"
           "\"radarState\":%u,\"moveCm\":%u,\"statCm\":%u,\"radarRxPin\":%u,\"radarBaud\":%lu,"
           "\"radarSwap\":%s,\"radarProto\":%u,\"radarIo4\":%u,\"radarIo5\":%u,"
           "\"radarRxB\":%lu,\"radarIo4B\":%lu,\"radarIo5B\":%lu,\"radarRaw\":\"",
           bStr(snap_.ahtOk), safeJsonFloat(snap_.tempC), safeJsonFloat(snap_.humidityPct),
           safeJsonFloat(snap_.rawTempC), safeJsonFloat(snap_.rawHumidityPct),
           safeJsonFloat(snap_.ahtCompDeltaC), static_cast<int>(cfg_.ahtAutoComp),
           safeJsonFloat(cfg_.ahtTempOffDeci * 0.1f), static_cast<int>(cfg_.ahtRhOffPct),
           safeJsonFloat(cfg_.ahtSocKPermille * 0.001f), safeJsonFloat(cfg_.ahtBriKCent * 0.01f),
           bStr(snap_.rtcOk), bStr(snap_.ntpSynced), timeStr,
           static_cast<unsigned>(snap_.ldrMilliVolts), bStr(snap_.userPresent),
           static_cast<unsigned long>(snap_.absenceSec),
           static_cast<unsigned long>(snap_.sitDurationSec),
           static_cast<unsigned>(snap_.detectDistCm),
           static_cast<unsigned>(cfg_.radarMaxDistCm),
           static_cast<unsigned>(snap_.radarRawDistCm),
           bStr(snap_.radarInRange), bStr(snap_.radarUartAlive), bStr(snap_.radarPinPresent),
           static_cast<unsigned>(snap_.radarState),
           static_cast<unsigned>(snap_.moveDistCm), static_cast<unsigned>(snap_.statDistCm),
           static_cast<unsigned>(snap_.radarRxPin), static_cast<unsigned long>(snap_.radarBaud),
           bStr(snap_.radarSwapped), static_cast<unsigned>(snap_.radarProto),
           static_cast<unsigned>(snap_.radarIo4Level), static_cast<unsigned>(snap_.radarIo5Level),
           static_cast<unsigned long>(snap_.radarRxBytes),
           static_cast<unsigned long>(snap_.radarIo4Bytes),
           static_cast<unsigned long>(snap_.radarIo5Bytes));
    {
        static const char HEX_U[] = "0123456789ABCDEF";
        const uint8_t rawN = (snap_.radarRawSampleLen <= 32) ? snap_.radarRawSampleLen : 32;
        for (uint8_t i = 0; i < rawN && pos + 2 < CAP; ++i) {
            b[pos++] = HEX_U[(snap_.radarRawSample[i] >> 4) & 0x0F];
            b[pos++] = HEX_U[snap_.radarRawSample[i] & 0x0F];
        }
        b[pos] = '\0';
    }
    appFmt("\",\"sdOk\":%s,\"sdUsed\":%lu,\"sdTotal\":%lu,\"ssid\":",
           bStr(snap_.sdMounted), static_cast<unsigned long>(snap_.sdUsedMB),
           static_cast<unsigned long>(snap_.sdTotalMB));
    appStr(cfg_.wifiSsid);
    appRaw(",\"ntp\":"); appStr(cfg_.ntpServer);
    const PluginSlotManager::SlotInfo pInfo = pluginSlot().inspect();
    appFmt(",\"tzSec\":%ld,\"liveCloudsOk\":%s,\"liveCloudsAgeSec\":%lu,\"extCanvas\":%s,\"pluginInstalled\":%s,\"pluginName\":",
           static_cast<long>(cfg_.tzOffsetSec),
           bStr(AppClock::liveEarthCloudsOk(millis())),
           static_cast<unsigned long>(AppClock::liveEarthCloudsAgeSec(millis())),
           bStr(extCanvas().isActiveConst(millis())),
           bStr(pInfo.installed));
    appStr(pInfo.installed ? pInfo.name : "");
    const esp_partition_t* runPart = esp_ota_get_running_partition();
    const char* runLabel = (runPart && runPart->label[0]) ? runPart->label : "unknown";
    appFmt(",\"otaArmed\":%s,\"runningPart\":\"%s\",\"bili\":{\"enabled\":%s,\"uid\":",
           bStr(otaArmed_), runLabel, bStr(cfg_.biliEnabled));
    appStr(cfg_.biliUid);
    appFmt(",\"intervalMin\":%u,\"slot\":%u,\"ok\":%s,\"follower\":%ld,\"delta\":%ld,\"lastSync\":",
           static_cast<unsigned>(cfg_.biliIntervalMin), static_cast<unsigned>(cfg_.biliCardSlot),
           bStr(snap_.biliOk), static_cast<long>(snap_.biliFollower), static_cast<long>(snap_.biliDeltaToday));
    appStr(snap_.biliLastSyncStr);
    appRaw(",\"err\":"); appStr(snap_.biliLastErr);
    appFmt(",\"fetching\":%s},\"pomo\":%s,\"clips\":[", bStr(biliFetching_), pomoJson);
    for (size_t i = 0; i < cachedClips_.size(); ++i) {
        if (i > 0) appRaw(",");
        appStr(cachedClips_[i].c_str());
    }
    appRaw("],\"clipMeta\":[");
    for (size_t i = 0; i < cachedClipMeta_.size(); ++i) {
        if (i > 0) appRaw(",");
        appRaw("{\"path\":");
        appStr(cachedClipMeta_[i].path.c_str());
        appFmt(",\"size\":%lu,\"v2\":%s}",
               static_cast<unsigned long>(cachedClipMeta_[i].size),
               bStr(cachedClipMeta_[i].v2));
    }
    appFmt("],\"lfsFreeBytes\":%lu,\"lfsTotalBytes\":%lu",
           static_cast<unsigned long>(cachedLfsFree_),
           static_cast<unsigned long>(cachedLfsTotal_));
    appFmt(",\"rssi\":%d,\"notifyUnread\":%u,\"sdUsedKB\":%lu,\"sdTotalKB\":%lu,"
           "\"radarMoveEnergy\":%u,\"radarStatEnergy\":%u,\"radarMoveDb\":[",
           static_cast<int>(snap_.rssi), static_cast<unsigned>(notificationInbox().unreadCount()),
           static_cast<unsigned long>(LittleFS.usedBytes() / 1024ULL),
           static_cast<unsigned long>(LittleFS.totalBytes() / 1024ULL),
           static_cast<unsigned>(snap_.moveEnergy), static_cast<unsigned>(snap_.statEnergy));
    for (int i = 0; i < 16; ++i) {
        appFmt("%s%.1f", i ? "," : "", safeJsonFloat(snap_.radarMoveGateDb[i]));
    }
    appRaw("],\"radarStatDb\":[");
    for (int i = 0; i < 16; ++i) {
        appFmt("%s%.1f", i ? "," : "", safeJsonFloat(snap_.radarStatGateDb[i]));
    }
    appFmt("],\"radarCfg\":{\"busy\":%s,\"ok\":%s,\"autoPct\":%u,\"lastAck\":%u},"
           "\"heap\":%lu,\"uptime\":%lu,\"socTemp\":%.1f,\"wifiSleep\":%s,"
           "\"lastFrameUs\":%lu,\"buildUs\":%lu,\"intNoise\":%s,\"intRejected\":%lu,"
           "\"wsClients\":%u,\"wsFrames\":%lu,\"wsDiffFrames\":%lu,\"wsBytes\":%lu,"
           "\"loopMaxMs\":%lu,\"loopSensUs\":%lu,\"loopPortalUs\":%lu,\"loopVfdUs\":%lu,\"loopRenderUs\":%lu}",
           bStr(radar_.configBusy()), bStr(radar_.lastConfigOk()),
           static_cast<unsigned>(radar_.autoThresholdPct()),
           static_cast<unsigned>(radar_.lastAckStatus()),
           static_cast<unsigned long>(ESP.getFreeHeap()),
           static_cast<unsigned long>(millis() / 1000UL),
           socTempC_, bStr(wifiModemSleep_),
           static_cast<unsigned long>(vfd_.lastFrameUs()),
           static_cast<unsigned long>(vfd_.lastBuildUs()),
           bStr(vfd_.intNoiseDetected()),
           static_cast<unsigned long>(vfd_.intRejectedCount()),
           static_cast<unsigned>(wsMirror_.activeClientCount()),
           static_cast<unsigned long>(wsMirror_.framesSent()),
           static_cast<unsigned long>(wsMirror_.diffFramesSent()),
           static_cast<unsigned long>(wsMirror_.bytesSent()),
           static_cast<unsigned long>(loopTel_.loopMaxMs),
           static_cast<unsigned long>(loopTel_.sensUs),
           static_cast<unsigned long>(loopTel_.portalUs),
           static_cast<unsigned long>(loopTel_.vfdUs),
           static_cast<unsigned long>(loopTel_.renderUs));

    return pos;
}

void WebPortal::handleStatus() {
    server_.client().setNoDelay(true);
    static char b[5120];
    formatStatusJson(b, sizeof(b));
    server_.send(200, "application/json", b);
}

void WebPortal::handleControl() {
    if (server_.hasArg("cmd")) {
        String cmd = server_.arg("cmd");
        cmd.trim();
        if (cmd.length() > 0) {
            if (cmd == "R") {
                server_.send(200, "text/plain", "REBOOTING");
                if (cbs_.rebootDevice) cbs_.rebootDevice();
                return;
            }
            handleWsCommand(cmd.c_str());
            server_.send(200, "text/plain", "OK");
            return;
        }
    }
    if (server_.hasArg("app") && cbs_.setApp) {
        int a = server_.arg("app").toInt();
        // FW-11: deprecated app id 1 falls back to CLOCK (0)
        if (a == static_cast<int>(AppId::DEPRECATED_UNUSED)) a = static_cast<int>(AppId::CLOCK);
        if (a >= 0 && a < static_cast<int>(AppId::COUNT)) {
            cbs_.setApp(static_cast<AppId>(a));
        }
    }
    if (server_.hasArg("lang")) {
        const uint8_t l = (server_.arg("lang").toInt() != 0) ? 1 : 0;
        if (cbs_.setLanguage) cbs_.setLanguage(l);
        else { cfg_.language = l; if (cbs_.saveSettings) cbs_.saveSettings(); }
    }
    // FW-17C: real dual-UI theme hot switch (callback triggers animation + persists NVS)
    if (server_.hasArg("uiTheme")) {
        const uint8_t t = (server_.arg("uiTheme").toInt() != 0) ? 1 : 0;
        if (cbs_.switchUiTheme) {
            cbs_.switchUiTheme(t);
        } else {
            cfg_.uiTheme = t;
            if (cbs_.saveSettings) cbs_.saveSettings();
        }
    }
    if (server_.hasArg("bootIntro")) {
        const int v = server_.arg("bootIntro").toInt();
        if (v != 0 && cbs_.playBootIntro) cbs_.playBootIntro();
    }
    if (server_.hasArg("brightness") && cbs_.setManualBrightness) {
        // FW-13 P1: accept 0..500 GP1247AI brightness scale directly
        const int b = constrain(server_.arg("brightness").toInt(), 0, 500);
        cfg_.autoBrightness = false;
        cbs_.setManualBrightness(static_cast<uint16_t>(b));
    } else if (server_.hasArg("manualLevel") && cbs_.setManualBrightness) {
        // Compatibility path: 1..10 B-scheme level maps onto 0..500
        const int lv = constrain(server_.arg("manualLevel").toInt(), 1, 10);
        cfg_.autoBrightness = false;
        cbs_.setManualBrightness(brightnessLevelToValue(lv));
    }
    if (server_.hasArg("power") && cbs_.setPower) {
        cbs_.setPower(server_.arg("power").toInt() != 0);
    }
    if (server_.hasArg("clip")) {
        String p = server_.arg("clip");
        p.trim();
        if (!isValidClipPath(p.c_str())) {
            server_.send(400, "text/plain", "BAD_CLIP");
            return;
        }
        strncpy(cfg_.videoFile, p.c_str(), sizeof(cfg_.videoFile) - 1);
        cfg_.videoFile[sizeof(cfg_.videoFile) - 1] = '\0';
        if (badApple_.openClip(p.c_str())) {
            badApple_.enterPlayingMode();
        }
        if (cbs_.saveSettings) cbs_.saveSettings();
    }
    if (server_.hasArg("videoToggle")) {
        badApple_.togglePause();
    }
    if (server_.hasArg("wallpaper")) {
        badApple_.setWallpaperMode(server_.arg("wallpaper").toInt() != 0);
    }
    if (server_.hasArg("refreshClips")) {
        refreshClipCache();
    }
    if (server_.hasArg("wakeFx") && cbs_.playWakeFx) {
        cbs_.playWakeFx();
    }
    if (server_.hasArg("lightning") && cbs_.triggerLightning) {
        const int fx = server_.arg("lightning").toInt();
        cbs_.triggerLightning((fx >= 12 && fx <= 248) ? static_cast<int16_t>(fx) : -1);
    }
    server_.send(200, "text/plain", "OK");
}

void WebPortal::handleInput() {
    if (server_.hasArg("key")) {
        const String k = server_.arg("key");
        if (k == "REBOOT") {
            server_.send(200, "text/plain", "REBOOTING");
            if (cbs_.rebootDevice) cbs_.rebootDevice();
            return;
        }
        if (cbs_.injectWheel) {
            if (k == "L")           cbs_.injectWheel(WheelEvent::LEFT);
            else if (k == "R")      cbs_.injectWheel(WheelEvent::RIGHT);
            else if (k == "LLONG")  cbs_.injectWheel(WheelEvent::LEFT_LONG);
            else if (k == "RLONG")  cbs_.injectWheel(WheelEvent::RIGHT_LONG);
            else if (k == "OK")     cbs_.injectWheel(WheelEvent::OK_SHORT);
            else if (k == "LONG")   cbs_.injectWheel(WheelEvent::OK_LONG);
            else if (k == "DOUBLE") cbs_.injectWheel(WheelEvent::OK_DOUBLE);
        }
    }
    server_.send(200, "text/plain", "OK");
}

void WebPortal::handleService() {
    const String svc = server_.arg("svc");
    String act = server_.arg("act");
    if (act.length() == 0 && server_.hasArg("action")) act = server_.arg("action");
    uint8_t svcId = 0xFF;
    if (svc == "offload" || svc == "0") svcId = 0;
    else if (svc == "pcmon" || svc == "1") svcId = 1;
    else if (svc == "audio" || svc == "2") svcId = 2;
    else if (svc == "notify" || svc == "3") svcId = 3;
    const bool wantStart = (act == "start" || act == "1");
    bool ok = false;
    if (svcId < 4 && cbs_.controlService) {   // 0=offload 1=pcmon 2=audio 3=notify
        ok = cbs_.controlService(svcId, wantStart);
    }
    server_.send(200, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false,\"err\":\"offline\"}");
}

void WebPortal::handleTime() {
    if (server_.hasArg("tzSec")) {
        const int32_t tz = server_.arg("tzSec").toInt();
        if (tz >= -12 * 3600 && tz <= 14 * 3600 && tz != cfg_.tzOffsetSec) {
            cfg_.tzOffsetSec = tz;
            if (cbs_.saveSettings) cbs_.saveSettings();
        }
    }
    if (server_.hasArg("epoch")) {
        const uint32_t ep = static_cast<uint32_t>(strtoul(server_.arg("epoch").c_str(), nullptr, 10));
        if (ep >= 1704067200UL && cbs_.setUnixTime) {
            cbs_.setUnixTime(ep);
            server_.send(200, "text/plain", "OK");
            return;
        }
    }
    server_.send(400, "text/plain", "BAD_EPOCH");
}

void WebPortal::handlePomo() {
    const uint32_t nowMs = millis();
    bool resetTimer = server_.hasArg("resetTimer") && (server_.arg("resetTimer").toInt() != 0);

    if (server_.hasArg("preset")) {
        const uint8_t pid = static_cast<uint8_t>(constrain(server_.arg("preset").toInt(), 0, 4));
        pomo_.applyPresetDefaults(pid, cfg_);
    }
    if (server_.hasArg("style")) {
        cfg_.pomoStyle = static_cast<uint8_t>(constrain(server_.arg("style").toInt(), 0, 2));
    }
    if (server_.hasArg("focus")) {
        cfg_.pomoFocusMin = static_cast<uint8_t>(constrain(server_.arg("focus").toInt(), 5, 95));
    }
    if (server_.hasArg("short")) {
        cfg_.pomoShortMin = static_cast<uint8_t>(constrain(server_.arg("short").toInt(), 1, 30));
    }
    if (server_.hasArg("long")) {
        cfg_.pomoLongMin = static_cast<uint8_t>(constrain(server_.arg("long").toInt(), 5, 60));
    }
    if (server_.hasArg("rounds")) {
        cfg_.pomoRounds = static_cast<uint8_t>(constrain(server_.arg("rounds").toInt(), 2, 6));
    }
    if (server_.hasArg("warmupAuto")) {
        cfg_.pomoWarmupAutoStep = (server_.arg("warmupAuto").toInt() != 0);
    }
    if (server_.hasArg("warmupRounds")) {
        cfg_.pomoWarmupRounds = static_cast<uint8_t>(constrain(server_.arg("warmupRounds").toInt(), 1, 3));
    }
    if (server_.hasArg("autoNext")) {
        cfg_.pomoAutoNext = (server_.arg("autoNext").toInt() != 0);
    }
    if (server_.hasArg("goalMin")) {
        cfg_.pomoDailyGoalMin = static_cast<uint16_t>(constrain(server_.arg("goalMin").toInt(), 15, 600));
    }

    if (server_.hasArg("action")) {
        String act = server_.arg("action");
        pomo_.remoteAction(act.c_str(), cfg_, nowMs);
    } else {
        pomo_.applyFromWeb(cfg_, resetTimer, nowMs);
    }

    if (server_.hasArg("switchApp") && server_.arg("switchApp").toInt() != 0 && cbs_.setApp) {
        if (!cbs_.getApp || cbs_.getApp() != AppId::POMODORO) {
            cbs_.setApp(AppId::POMODORO);
        }
    }
    if (cbs_.saveSettings) cbs_.saveSettings();
    server_.send(200, "text/plain", "OK");
}

void WebPortal::handleSettings() {
    char oldSsid[sizeof(cfg_.wifiSsid)]{};
    char oldPass[sizeof(cfg_.wifiPass)]{};
    strncpy(oldSsid, cfg_.wifiSsid, sizeof(oldSsid) - 1);
    strncpy(oldPass, cfg_.wifiPass, sizeof(oldPass) - 1);

    SettingApplyState st{};
    st.manualBVal = cfg_.vfd_brightness;
    st.autoBWas = cfg_.autoBrightness;
    st.allowEmptyCreds = false;
    st.requireNonZeroWxRefresh = true;

    auto applyArg = [&](const char* key, bool trimVal = false) {
        if (!server_.hasArg(key)) return;
        String v = server_.arg(key);
        if (trimVal) v.trim();
        applyCommonSettingKv(key, v.c_str(), st);
    };

    applyArg("autoB");
    if (server_.hasArg("manualLevel")) {
        applyArg("manualLevel");
    } else if (server_.hasArg("manualB") || server_.hasArg("manualBrightness")) {
        const String mb = server_.hasArg("manualB") ? server_.arg("manualB") : server_.arg("manualBrightness");
        const uint16_t target = static_cast<uint16_t>(constrain(mb.toInt(), 0, 500));
        cfg_.manualBrightLevel = brightnessValueToLevel(target);
        cfg_.syncManualBrightness();
        cfg_.autoBrightness = false;
        st.manualBVal = cfg_.vfd_brightness;
        st.pushManualB = true;
    }
    if (server_.hasArg("autoMin") || server_.hasArg("minB")) {
        const String s = server_.hasArg("autoMin") ? server_.arg("autoMin") : server_.arg("minB");
        cfg_.autoMinBright = static_cast<uint16_t>(constrain(s.toInt(), 0, 500));
    }
    if (server_.hasArg("autoMax") || server_.hasArg("maxB")) {
        const String s = server_.hasArg("autoMax") ? server_.arg("autoMax") : server_.arg("maxB");
        cfg_.autoMaxBright = static_cast<uint16_t>(constrain(s.toInt(), 0, 500));
    }
    if (cfg_.autoMaxBright < cfg_.autoMinBright) {
        const uint16_t t = cfg_.autoMaxBright;
        cfg_.autoMaxBright = cfg_.autoMinBright;
        cfg_.autoMinBright = t;
    }
    applyArg("buzVol");
    applyArg("buzClick");
    applyArg("buzzerMask");
    applyArg("dndMute");
    if (server_.hasArg("sitMin")) {
        const int v = server_.arg("sitMin").toInt();
        cfg_.sit_remind_min = (v <= 0) ? 0 : static_cast<uint16_t>(constrain(v, 5, 180));
    }
    if (server_.hasArg("bamLab")) cfg_.bam_lab_mode = server_.arg("bamLab").toInt() != 0;
    if (server_.hasArg("radar")) cfg_.radarSleepEnabled = server_.arg("radar").toInt() != 0;
    if (server_.hasArg("radarSec")) cfg_.radarTimeoutSec = static_cast<uint16_t>(constrain(server_.arg("radarSec").toInt(), 15, 3600));
    if (server_.hasArg("radarMaxCm")) {
        const int v = server_.arg("radarMaxCm").toInt();
        cfg_.radarMaxDistCm = (v <= 0) ? 0 : static_cast<uint16_t>(constrain(v, 70, 1000));
    }
    if (server_.hasArg("shift")) cfg_.burnInShiftEnabled = server_.arg("shift").toInt() != 0;
    if (server_.hasArg("oceanWave")) cfg_.oceanAutoWave = server_.arg("oceanWave").toInt() != 0;
    if (server_.hasArg("oceanTide")) cfg_.oceanRealTide = server_.arg("oceanTide").toInt() != 0;
    if (server_.hasArg("tideOff")) cfg_.oceanTideOffsetMin = static_cast<int16_t>(constrain(server_.arg("tideOff").toInt(), -360, 360));
    if (server_.hasArg("offloadEn")) cfg_.offloadEnabled = server_.arg("offloadEn").toInt() != 0;
    if (server_.hasArg("offloadHost")) {
        String h = server_.arg("offloadHost");
        h.trim();
        if (h.length() > 0 && strncmp(cfg_.offloadHost, h.c_str(), sizeof(cfg_.offloadHost) - 1) != 0) {
            strncpy(cfg_.offloadHost, h.c_str(), sizeof(cfg_.offloadHost) - 1);
            cfg_.offloadHost[sizeof(cfg_.offloadHost) - 1] = '\0';
            if (cbs_.resetOffloadCache) cbs_.resetOffloadCache();
        }
    }
    if (server_.hasArg("wxDemo")) cfg_.weatherDemo = static_cast<uint8_t>(constrain(server_.arg("wxDemo").toInt(), 0, 21));
    if (server_.hasArg("goalMin")) cfg_.pomoDailyGoalMin = static_cast<uint16_t>(constrain(server_.arg("goalMin").toInt(), 15, 600));
    if (server_.hasArg("tubeFx")) cfg_.tubeFxEnabled = (server_.arg("tubeFx").toInt() != 0) ? 1 : 0;
    if (server_.hasArg("tubeIgn")) cfg_.tubeIgniteStyle = static_cast<uint8_t>(constrain(server_.arg("tubeIgn").toInt(), 0, 3));
    if (server_.hasArg("tubeSlp")) cfg_.tubeSleepStyle = static_cast<uint8_t>(constrain(server_.arg("tubeSlp").toInt(), 0, 1));
    if (server_.hasArg("tubeAge")) cfg_.tubeAgedBallast = static_cast<uint8_t>(constrain(server_.arg("tubeAge").toInt(), 0, 2));
    applyArg("clock24h");
    applyArg("uiTheme");
    if (server_.hasArg("pageAnimMode")) cfg_.pageAnimMode = static_cast<uint8_t>(constrain(server_.arg("pageAnimMode").toInt(), 0, 2));
    applyArg("rhineBootAnim");
    applyArg("wheelSwap");
    applyArg("summaryLayout");
    applyArg("grayMode");
    applyArg("bootSfxEn");
    applyArg("ballastAgingEn");
    applyArg("ballastAgingFreq");
    applyArg("wakeAnimMode");
    applyArg("tzMin");
    applyArg("summaryOrder");
    applyArg("pageOrder");
    if (server_.hasArg("ahtAutoComp")) cfg_.ahtAutoComp = (server_.arg("ahtAutoComp").toInt() != 0) ? 1 : 0;
    if (server_.hasArg("ahtTempOffDeci")) {
        cfg_.ahtTempOffDeci = static_cast<int16_t>(constrain(server_.arg("ahtTempOffDeci").toInt(), -100, 100));
    } else if (server_.hasArg("ahtTempOff")) {
        const int deci = static_cast<int>(lroundf(server_.arg("ahtTempOff").toFloat() * 10.0f));
        cfg_.ahtTempOffDeci = static_cast<int16_t>(constrain(deci, -100, 100));
    }
    if (server_.hasArg("ahtRhOff")) cfg_.ahtRhOffPct = static_cast<int8_t>(constrain(server_.arg("ahtRhOff").toInt(), -20, 20));
    if (server_.hasArg("ahtSocKPermille")) {
        cfg_.ahtSocKPermille = static_cast<uint16_t>(constrain(server_.arg("ahtSocKPermille").toInt(), 0, 300));
    } else if (server_.hasArg("ahtSocK")) {
        const int pm = static_cast<int>(lroundf(server_.arg("ahtSocK").toFloat() * 1000.0f));
        cfg_.ahtSocKPermille = static_cast<uint16_t>(constrain(pm, 0, 300));
    }
    if (server_.hasArg("ahtBriKCent")) {
        cfg_.ahtBriKCent = static_cast<uint8_t>(constrain(server_.arg("ahtBriKCent").toInt(), 0, 50));
    } else if (server_.hasArg("ahtBriK")) {
        const int cent = static_cast<int>(lroundf(server_.arg("ahtBriK").toFloat() * 100.0f));
        cfg_.ahtBriKCent = static_cast<uint8_t>(constrain(cent, 0, 50));
    }
    applyArg("wxCity", true);
    applyArg("city", true);
    applyArg("lat");
    applyArg("lon");
    applyArg("wxSource");
    applyArg("wxSrc");
    applyArg("qwHost");
    applyArg("qwKey", true);
    applyArg("qwLocId", true);
    applyArg("locId", true);
    applyArg("wxRefresh");
    if (st.wxCityChanged && !st.wxGotLocId) cfg_.qweatherLocId[0] = '\0';
    applyArg("wifiSsid", true);
    applyArg("ssid", true);
    applyArg("wifiPass", true);
    applyArg("pass", true);

    if (cbs_.setManualBrightness && (st.pushManualB || (st.autoBWas && !cfg_.autoBrightness))) {
        cbs_.setManualBrightness(st.pushManualB ? st.manualBVal : cfg_.vfd_brightness);
    } else if (cbs_.saveSettings) {
        cbs_.saveSettings();
    }
    if (st.wxChanged) {
        invalidateAndRefreshWeather(st.wxCityChanged && !st.wxGotCoords && cfg_.qweatherLocId[0] == '\0');
    }
    if (st.wifiChanged && (strcmp(cfg_.wifiSsid, oldSsid) != 0 || strcmp(cfg_.wifiPass, oldPass) != 0)) {
        server_.send(200, "text/plain", "REBOOTING");
        uint32_t atMs = millis() + 900UL;
        if (atMs == 0) atMs = 1UL;
        pendingRebootAtMs_ = atMs;
        return;
    }
    server_.send(200, "text/plain", "SAVED");
}
