#include "net/web_portal_internal.h"
#include "drivers/custom_card_store.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <time.h>

using namespace portal_internal;

static bool biliJsonInt(const String& body, const char* key, int32_t& out) {
    if (!key) return false;
    int p = body.indexOf(key);
    if (p < 0) return false;
    p += static_cast<int>(strlen(key));
    const int n = body.length();
    while (p < n && (body[p] == ':' || body[p] == ' ' || body[p] == '\t' || body[p] == '\r' || body[p] == '\n')) p++;
    bool neg = false;
    if (p < n && body[p] == '-') { neg = true; p++; }
    if (p >= n || body[p] < '0' || body[p] > '9') return false;
    int64_t v = 0;
    while (p < n && body[p] >= '0' && body[p] <= '9') {
        if (v < 214748364LL) v = v * 10 + (body[p] - '0');
        p++;
    }
    if (v > 2147483647LL) v = 2147483647LL;
    out = static_cast<int32_t>(neg ? -v : v);
    return true;
}

static void formatBiliCount(int32_t n, char* out, size_t cap) {
    if (!out || cap == 0) return;
    if (n >= 10000) {
        snprintf(out, cap, "%.2f万", static_cast<double>(n) / 10000.0);
        return;
    }
    char raw[16];
    snprintf(raw, sizeof(raw), "%ld", static_cast<long>((n < 0) ? -n : n));
    char tmp[24];
    size_t oi = 0;
    if (n < 0 && oi + 1 < sizeof(tmp)) tmp[oi++] = '-';
    const size_t L = strlen(raw);
    for (size_t i = 0; i < L; ++i) {
        if (i > 0 && ((L - i) % 3) == 0 && oi + 1 < sizeof(tmp)) tmp[oi++] = ',';
        if (oi + 1 < sizeof(tmp)) tmp[oi++] = raw[i];
    }
    tmp[oi] = '\0';
    snprintf(out, cap, "%s", tmp);
}

void WebPortal::biliTaskEntry(void* arg) {
    WebPortal* self = static_cast<WebPortal*>(arg);
    char uid[16]{};
    uint32_t gen = 0;
    taskENTER_CRITICAL(&self->biliMux_);
    strncpy(uid, self->biliTaskUid_, sizeof(uid) - 1);
    uid[sizeof(uid) - 1] = '\0';
    gen = self->biliTaskGen_;
    taskEXIT_CRITICAL(&self->biliMux_);

    bool ok = false;
    int32_t follower = 0;
    bool backoff = false;
    uint32_t httpStatus = 0;
    char err[32]{};
    char syncStr[12]{};
    uint32_t syncEpoch = 0;

    if (!isValidBiliUidStr(uid)) {
        snprintf(err, sizeof(err), "UID_INVALID");
        backoff = true;
    } else {
        WiFiClientSecure tls;
        tls.setInsecure();
        tls.setHandshakeTimeout(6);
        HTTPClient http;
        http.useHTTP10(true);
        http.setTimeout(6000);
        http.setReuse(false);
        const String url = String("https://api.bilibili.com/x/relation/stat?vmid=") + uid;
        if (!http.begin(tls, url)) {
            snprintf(err, sizeof(err), "NET ERR 退避");
            backoff = true;
        } else {
            http.addHeader("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36");
            http.addHeader("Referer", "https://www.bilibili.com/");
            http.addHeader("Accept", "application/json");
            http.addHeader("Accept-Encoding", "identity");
            const int status = http.GET();
            httpStatus = (status > 0) ? static_cast<uint32_t>(status) : 0U;
            if (status == 200) {
                // FW-14: ROM GZIP transparent decode for Bilibili CDN (same pattern as FW-11 QWeather)
                constexpr size_t BILI_RAW_CAP = 4096;
                uint8_t* raw = static_cast<uint8_t*>(malloc(BILI_RAW_CAP));
                if (!raw) {
                    http.end();
                    tls.stop();
                    snprintf(err, sizeof(err), "OOM ERR 退避");
                    backoff = true;
                } else {
                    size_t rawLen = 0;
                    const bool gotRaw = readHttpBytesBounded(http, raw, BILI_RAW_CAP, rawLen);
                    http.end();
                    tls.stop();
                    String body;
                    const bool got = gotRaw && rawLen > 0 && decodeHttpBody(raw, rawLen, body, 8192);
                    free(raw);
                    if (!got || body.length() == 0) {
                        snprintf(err, sizeof(err), "BODY ERR 退避");
                        backoff = true;
                    } else {
                        int32_t code = -999;
                        const bool haveCode = biliJsonInt(body, "\"code\"", code);
                        if (!haveCode) {
                            snprintf(err, sizeof(err), "JSON ERR 退避");
                            backoff = true;
                        } else if (code != 0) {
                            snprintf(err, sizeof(err), "API %ld 退避", static_cast<long>(code));
                            backoff = true;
                        } else {
                            int32_t f = -1;
                            if (biliJsonInt(body, "\"follower\"", f) && f >= 0) {
                                follower = f;
                                ok = true;
                            } else {
                                snprintf(err, sizeof(err), "NO FOLLOWER 退避");
                                backoff = true;
                            }
                        }
                    }
                }
            } else {
                http.end();
                tls.stop();
                if (status == 412) snprintf(err, sizeof(err), "HTTP 412 退避");
                else if (status > 0) snprintf(err, sizeof(err), "HTTP %d 退避", status);
                else snprintf(err, sizeof(err), "NET ERR 退避");
                backoff = true;
            }
        }
    }

    if (ok) {
        const time_t tnow = time(nullptr);
        if (tnow >= 1704067200) {
            syncEpoch = static_cast<uint32_t>(tnow);
            struct tm lt{};
            localtime_r(&tnow, &lt);
            snprintf(syncStr, sizeof(syncStr), "%02u:%02u",
                     static_cast<unsigned>(lt.tm_hour), static_cast<unsigned>(lt.tm_min));
        }
    }

    taskENTER_CRITICAL(&self->biliMux_);
    self->stagedBili_.ready = true;
    self->stagedBili_.gen = gen;
    self->stagedBili_.ok = ok;
    self->stagedBili_.follower = follower;
    self->stagedBili_.backoff = backoff;
    self->stagedBili_.httpStatus = httpStatus;
    self->stagedBili_.syncEpoch = syncEpoch;
    strncpy(self->stagedBili_.syncStr, syncStr, sizeof(self->stagedBili_.syncStr) - 1);
    self->stagedBili_.syncStr[sizeof(self->stagedBili_.syncStr) - 1] = '\0';
    strncpy(self->stagedBili_.err, err, sizeof(self->stagedBili_.err) - 1);
    self->stagedBili_.err[sizeof(self->stagedBili_.err) - 1] = '\0';
    taskEXIT_CRITICAL(&self->biliMux_);
    self->biliFetching_ = false;
    vTaskDelete(nullptr);
}

bool WebPortal::triggerBiliFetch() {
    if (!snap_.wifiConnected || snap_.apMode) return false;
    if (!isValidBiliUidStr(cfg_.biliUid)) {
        snap_.biliOk = false;
        strncpy(snap_.biliLastErr, "UID_INVALID", sizeof(snap_.biliLastErr) - 1);
        snap_.biliLastErr[sizeof(snap_.biliLastErr) - 1] = '\0';
        return false;
    }
    if (biliFetching_) {
        biliPendingFetch_ = true;
        return true;
    }
    taskENTER_CRITICAL(&biliMux_);
    strncpy(biliTaskUid_, cfg_.biliUid, sizeof(biliTaskUid_) - 1);
    biliTaskUid_[sizeof(biliTaskUid_) - 1] = '\0';
    biliTaskGen_ = biliGen_;
    biliFetching_ = true;
    taskEXIT_CRITICAL(&biliMux_);
    biliPendingFetch_ = false;
    biliLastAttemptMs_ = millis();
    if (xTaskCreatePinnedToCore(biliTaskEntry, "bili_http", 12288, this, 1, nullptr, 0) != pdPASS) {
        biliFetching_ = false;
        snap_.biliOk = false;
        strncpy(snap_.biliLastErr, "TASK ERR", sizeof(snap_.biliLastErr) - 1);
        snap_.biliLastErr[sizeof(snap_.biliLastErr) - 1] = '\0';
        return false;
    }
    return true;
}

void WebPortal::applyStagedBili(uint32_t nowMs) {
    StagedBili local{};
    taskENTER_CRITICAL(&biliMux_);
    if (stagedBili_.ready) {
        local = stagedBili_;
        stagedBili_.ready = false;
    }
    const uint32_t curGen = biliGen_;
    taskEXIT_CRITICAL(&biliMux_);
    if (!local.ready || local.gen != curGen) return;

    if (!local.ok) {
        snap_.biliOk = false;
        strncpy(snap_.biliLastErr, local.err[0] ? local.err : "ERR 退避", sizeof(snap_.biliLastErr) - 1);
        snap_.biliLastErr[sizeof(snap_.biliLastErr) - 1] = '\0';
        const uint32_t mins = (cfg_.biliIntervalMin > 15) ? static_cast<uint32_t>(cfg_.biliIntervalMin) : 15U;
        biliBackoffUntilMs_ = nowMs + mins * 60000UL;
        Serial.printf("[BILI] fetch failed (%s) -> backoff %lu min\n",
                      snap_.biliLastErr, static_cast<unsigned long>(mins));
        return;
    }

    // Day baseline: first successful fetch of each new day becomes that day's delta baseline.
    const int32_t ymd = static_cast<int32_t>(snap_.year) * 10000 + static_cast<int32_t>(snap_.month) * 100 + static_cast<int32_t>(snap_.day);
    if (biliDayYmd_ != ymd) {
        biliDayYmd_ = ymd;
        biliDayBase_ = local.follower;
    }
    const int32_t delta = local.follower - biliDayBase_;
    snap_.biliOk = true;
    snap_.biliFollower = local.follower;
    snap_.biliDeltaToday = delta;
    snap_.biliLastErr[0] = '\0';
    uint32_t epoch = local.syncEpoch;
    if (epoch == 0) {
        const time_t tnow = time(nullptr);
        if (tnow >= 1704067200) epoch = static_cast<uint32_t>(tnow);
    }
    snap_.biliLastSyncEpoch = epoch;
    if (local.syncStr[0] != '\0') {
        strncpy(snap_.biliLastSyncStr, local.syncStr, sizeof(snap_.biliLastSyncStr) - 1);
    } else {
        snprintf(snap_.biliLastSyncStr, sizeof(snap_.biliLastSyncStr), "%02u:%02u",
                 static_cast<unsigned>(snap_.hour), static_cast<unsigned>(snap_.minute));
    }
    snap_.biliLastSyncStr[sizeof(snap_.biliLastSyncStr) - 1] = '\0';

    char val[32]{};
    formatBiliCount(local.follower, val, sizeof(val));
    char sub[28]{};
    if (delta > 0) snprintf(sub, sizeof(sub), "今日 +%ld", static_cast<long>(delta));
    else if (delta < 0) snprintf(sub, sizeof(sub), "今日 %ld", static_cast<long>(delta));
    else snprintf(sub, sizeof(sub), "今日 +0 · %um", static_cast<unsigned>(cfg_.biliIntervalMin));
    const char* title = (cfg_.language == 1) ? "B站粉丝" : "BILI FANS";
    const uint8_t slot = (cfg_.biliCardSlot <= 3) ? cfg_.biliCardSlot : 1;
    customCardStore().setCardSlot(slot, title, val, sub, "UP");
    biliBackoffUntilMs_ = 0;
    Serial.printf("[BILI] UID=%s follower=%ld delta=%ld slot=%u card='%s'/'%s'\n",
                  cfg_.biliUid, static_cast<long>(local.follower), static_cast<long>(delta),
                  static_cast<unsigned>(slot), val, sub);
}

void WebPortal::serviceBili(uint32_t nowMs) {
    if (!snap_.wifiConnected || snap_.apMode) {
        biliWasConnected_ = false;
        return;
    }
    if (!biliWasConnected_) {
        // FW-10: first fetch 4 s after Wi-Fi comes up; subsequent fetches honour biliIntervalMin.
        biliWasConnected_ = true;
        biliFirstDueMs_ = nowMs + 4000UL;
        biliLastAttemptMs_ = 0;
        biliBackoffUntilMs_ = 0;
    }
    if (biliPendingFetch_ && !biliFetching_) {
        biliPendingFetch_ = false;
        if (isValidBiliUidStr(cfg_.biliUid)) triggerBiliFetch();
    }
    if (!cfg_.biliEnabled) return;
    if (!isValidBiliUidStr(cfg_.biliUid)) {
        if (snap_.biliOk || snap_.biliLastErr[0] == '\0') {
            snap_.biliOk = false;
            strncpy(snap_.biliLastErr, "UID_INVALID", sizeof(snap_.biliLastErr) - 1);
            snap_.biliLastErr[sizeof(snap_.biliLastErr) - 1] = '\0';
        }
        return;
    }
    if (biliFetching_) return;
    if (biliBackoffUntilMs_ != 0 && static_cast<int32_t>(nowMs - biliBackoffUntilMs_) < 0) return;
    const uint32_t intervalMs = static_cast<uint32_t>(cfg_.biliIntervalMin) * 60000UL;
    bool due = false;
    if (biliLastAttemptMs_ == 0) due = static_cast<int32_t>(nowMs - biliFirstDueMs_) >= 0;
    else due = (nowMs - biliLastAttemptMs_) >= intervalMs;
    if (due) triggerBiliFetch();
}

void WebPortal::handleBili() {
    bool changed = false;
    if (server_.hasArg("enabled")) {
        const bool en = (server_.arg("enabled").toInt() != 0);
        if (cfg_.biliEnabled != en) { cfg_.biliEnabled = en; changed = true; }
    }
    if (server_.hasArg("uid")) {
        String us = server_.arg("uid");
        us.trim();
        if (!isValidBiliUidStr(us.c_str())) {
            server_.send(400, "text/plain", "UID_INVALID");
            return;
        }
        if (strncmp(cfg_.biliUid, us.c_str(), sizeof(cfg_.biliUid)) != 0) {
            memset(cfg_.biliUid, 0, sizeof(cfg_.biliUid));
            strncpy(cfg_.biliUid, us.c_str(), sizeof(cfg_.biliUid) - 1);
            changed = true;
        }
    }
    if (server_.hasArg("intervalMin")) {
        const int v = static_cast<int>(constrain(server_.arg("intervalMin").toInt(), 1, 1440));
        if (cfg_.biliIntervalMin != static_cast<uint16_t>(v)) { cfg_.biliIntervalMin = static_cast<uint16_t>(v); changed = true; }
    }
    if (server_.hasArg("slot")) {
        const int v = static_cast<int>(constrain(server_.arg("slot").toInt(), 0, 3));
        if (cfg_.biliCardSlot != static_cast<uint8_t>(v)) { cfg_.biliCardSlot = static_cast<uint8_t>(v); changed = true; }
    }
    if (changed) {
        taskENTER_CRITICAL(&biliMux_);
        biliGen_++;
        taskEXIT_CRITICAL(&biliMux_);
        snap_.biliLastErr[0] = '\0';
        if (cbs_.saveSettings) cbs_.saveSettings();
    }
    if (cfg_.biliEnabled && changed && snap_.wifiConnected && !snap_.apMode) {
        // Parameter change while enabled -> trigger one background pull immediately.
        triggerBiliFetch();
    }
    server_.send(200, "text/plain", "OK");
}

void WebPortal::handleBiliRefresh() {
    if (!snap_.wifiConnected || snap_.apMode) {
        server_.send(503, "text/plain", "OFFLINE");
        return;
    }
    if (!isValidBiliUidStr(cfg_.biliUid)) {
        server_.send(400, "text/plain", "UID_INVALID");
        return;
    }
    const bool queued = triggerBiliFetch();
    server_.send(queued ? 200 : 500, "text/plain", queued ? "OK" : "ERR");
}
