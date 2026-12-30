#include "net/web_portal.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <esp_app_format.h>
#include <time.h>
#include <sys/time.h>
#include <stdlib.h>
#include <esp_sntp.h>
#include <esp_wifi.h>
#include "rom/miniz.h"   // FW-11: ESP32-S3 ROM tinfl (zero extra Flash, fixes QWeather QW:HTTP-3 gzip)

// Exponential moving average of the last SNTP exchange count. A real exchange is the
// ONLY thing allowed to raise ntpOk -- "system time merely looks valid" is not proof
// that NTP was re-queried after a Wi-Fi reconnect (the clock keeps running locally).
static volatile uint32_t gSntpSyncEvents = 0;

// V3.8.31: gentle 2-hour SNTP resync to keep the onboard RX8025T TCXO locked within <0.5 s.
static constexpr uint32_t NTP_RESYNC_INTERVAL_MS = 2UL * 3600UL * 1000UL;
static void onSntpTimeSync(struct timeval* tv) {
    (void)tv;
    // Plain read-modify-write: C++20 deprecates ++ on volatile-qualified types.
    gSntpSyncEvents = gSntpSyncEvents + 1U;
}

// FW-06: Dark-night 505nm M3E WebUI assets (zero CDN, self-contained)
#include "net/web_ui.h"
#include "net/web_ui_gz.h"
#include "apps/app_inbox.h"
#include "apps/app_clock.h"
#include "net/ext_canvas.h"
#include "net/plugin_slot.h"
#include "drivers/custom_card_store.h"
#include <mbedtls/base64.h>

// FW-25: zero-allocation JSON string escaper directly into a fixed char buffer
static void appendJsonEscaped(char* dst, size_t cap, size_t& pos, const char* s) {
    if (!s || pos + 1 >= cap) return;
    static const char HEXC[] = "0123456789abcdef";
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(s); *p && pos + 1 < cap; ++p) {
        const uint8_t c = *p;
        if (c == '"' || c == '\\') {
            if (pos + 2 >= cap) break;
            dst[pos++] = '\\';
            dst[pos++] = static_cast<char>(c);
        } else if (c == '\n') {
            if (pos + 2 >= cap) break;
            dst[pos++] = '\\'; dst[pos++] = 'n';
        } else if (c == '\r') {
            if (pos + 2 >= cap) break;
            dst[pos++] = '\\'; dst[pos++] = 'r';
        } else if (c == '\t') {
            if (pos + 2 >= cap) break;
            dst[pos++] = '\\'; dst[pos++] = 't';
        } else if (c < 0x20) {
            if (pos + 6 >= cap) break;
            dst[pos++] = '\\'; dst[pos++] = 'u'; dst[pos++] = '0'; dst[pos++] = '0';
            dst[pos++] = HEXC[(c >> 4) & 0x0F];
            dst[pos++] = HEXC[c & 0x0F];
        } else {
            dst[pos++] = static_cast<char>(c);
        }
    }
    dst[pos] = '\0';
}

String WebPortal::jsonEscape(const char* s) {
    String out;
    if (!s) return out;
    static const char HEXC[] = "0123456789abcdef";
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(s); *p; ++p) {
        const uint8_t c = *p;
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c == '\t') {
            out += "\\t";
        } else if (c < 0x20) {
            out += "\\u00";
            out += HEXC[(c >> 4) & 0x0F];
            out += HEXC[c & 0x0F];
        } else {
            out += static_cast<char>(c);
        }
    }
    return out;
}

bool WebPortal::isValidClipPath(const char* path) {
    if (!path) return false;
    const size_t len = strlen(path);
    if (len < 13 || len >= 64) return false; // "/video/a.vfdv" == 13
    if (strncmp(path, "/video/", 7) != 0) return false;
    if (strcmp(path + len - 5, ".vfdv") != 0) return false;
    const char* base = path + 7;
    if (base[0] == '.' || base[0] == '\0') return false;
    for (size_t i = 7; i < len; ++i) {
        const char c = path[i];
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) return false;
        if (c == '.' && i + 1 < len && path[i + 1] == '.') return false;
    }
    return true;
}

bool WebPortal::sanitizeUploadFilename(const String& rawName, String& outClean) {
    String fname = rawName;
    int slash = fname.lastIndexOf('/');
    if (slash >= 0) fname = fname.substring(slash + 1);
    slash = fname.lastIndexOf('\\');
    if (slash >= 0) fname = fname.substring(slash + 1);
    fname.trim();
    if (fname.endsWith(".vfdv")) {
        fname = fname.substring(0, fname.length() - 5);
    }
    String stem;
    stem.reserve(40);
    for (size_t i = 0; i < fname.length() && stem.length() < 36; ++i) {
        const char c = fname[i];
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (ok) {
            stem += c;
        } else if (c == '.' && stem.length() > 0 && stem[stem.length() - 1] != '.') {
            stem += '.';
        }
    }
    while (stem.length() > 0 && stem[stem.length() - 1] == '.') {
        stem.remove(stem.length() - 1);
    }
    if (stem.length() == 0) return false;
    outClean = stem + ".vfdv";
    return true;
}

static inline float safeJsonFloat(float v) {
    return isfinite(v) ? v : 0.0f;
}

void WebPortal::begin(const PortalCallbacks& cbs) {
    cbs_ = cbs;
    refreshClipCache(); // F3 fix: cache SD /video listing once at startup
    if (cbs_.loadWeatherCache && cbs_.loadWeatherCache(wxCache_)) {
        wxCacheLoaded_ = true;
        applyOfflineWeatherCache(millis());
        Serial.printf("[WX] Loaded 24h offline cache (%u slots, startHr=%lu)\n",
                      static_cast<unsigned>(wxCache_.count),
                      static_cast<unsigned long>(wxCache_.startEpochHour));
    }
    if (cbs_.loadWeatherDaily && cbs_.loadWeatherDaily(wxDaily_)) {
        wxDailyLoaded_ = true;
        applyDailyWeatherToSnap();
        Serial.printf("[WX] Loaded 7-day offline forecast (%u days, ymd=%lu)\n",
                      static_cast<unsigned>(wxDaily_.count),
                      static_cast<unsigned long>(wxDaily_.startYmd));
    }
    startWifi();
    registerRoutes();
    // V3.8 perf: disable Nagle (sets TCP_NODELAY) so tiny "OK"/JSON replies leave at once
    // instead of waiting for a delayed ACK (40-200 ms per click).
    server_.enableDelay(false);
    server_.begin();
    // FW-25/FW-27: native RFC6455 WebSocket binary differential mirror + zero-latency text control on :81/ws/screen
    wsMirror_.setCommandCallback([](const char* cmd, void* ctx) {
        static_cast<WebPortal*>(ctx)->handleWsCommand(cmd);
    }, this);
    wsMirror_.begin();
    // #STUDIO-02: native USB-CDC 60FPS bridge (reuses handleWsCommand + formatStatusJson)
    usbBridge_.setCallbacks(
        [](const char* cmd, void* ctx) {
            static_cast<WebPortal*>(ctx)->handleWsCommand(cmd);
        },
        [](char* dst, size_t cap, void* ctx) -> size_t {
            return static_cast<WebPortal*>(ctx)->formatStatusJson(dst, cap);
        },
        [](const char* kv, char* ackOut, size_t ackCap, void* ctx) {
            static_cast<WebPortal*>(ctx)->handleUsbSetKv(kv, ackOut, ackCap);
        },
        this);
    usbBridge_.begin();
}

void WebPortal::handleWsCommand(const char* cmd) {
    if (!cmd || cmd[0] == '\0') return;
    if (strncmp(cmd, "WXDEMO:", 7) == 0) {
        noteHttpActivity();
        if (cbs_.setWxDemo) cbs_.setWxDemo(cmd + 7);
        return;
    }
    if (strcmp(cmd, "FX:COLDSTART") == 0) {
        noteHttpActivity();
        if (cbs_.playColdStart) cbs_.playColdStart();
        return;
    }
    if (strcmp(cmd, "FX:EMP") == 0) {
        noteHttpActivity();
        if (cbs_.triggerEmp) cbs_.triggerEmp();
        return;
    }
    if (cmd[1] != ':') return;
    noteHttpActivity();
    const char kind = cmd[0];
    const char* arg = cmd + 2;
    if (kind == 'K' && cbs_.injectWheel) {
        if (strcmp(arg, "left") == 0)           cbs_.injectWheel(WheelEvent::LEFT);
        else if (strcmp(arg, "right") == 0)     cbs_.injectWheel(WheelEvent::RIGHT);
        else if (strcmp(arg, "ok") == 0)        cbs_.injectWheel(WheelEvent::OK_SHORT);
        else if (strcmp(arg, "double") == 0)    cbs_.injectWheel(WheelEvent::OK_DOUBLE);
        else if (strcmp(arg, "longok") == 0)    cbs_.injectWheel(WheelEvent::OK_LONG);
        else if (strcmp(arg, "longleft") == 0)  cbs_.injectWheel(WheelEvent::LEFT_LONG);
        else if (strcmp(arg, "longright") == 0) cbs_.injectWheel(WheelEvent::RIGHT_LONG);
    } else if (kind == 'S' && cbs_.injectSw2) {
        if (strcmp(arg, "single") == 0)      cbs_.injectSw2(0);
        else if (strcmp(arg, "double") == 0) cbs_.injectSw2(1);
        else if (strcmp(arg, "long") == 0)   cbs_.injectSw2(2);
    } else if (kind == 'A' && cbs_.setApp) {
        int a = atoi(arg);
        if (a == static_cast<int>(AppId::DEPRECATED_UNUSED)) a = static_cast<int>(AppId::CLOCK);
        if (a >= 0 && a < static_cast<int>(AppId::COUNT)) {
            cbs_.setApp(static_cast<AppId>(a));
        }
    } else if (kind == 'B') {
        if (atoi(arg) != 0 && cbs_.playBootIntro) cbs_.playBootIntro();
    } else if (kind == 'W') {
        if (atoi(arg) != 0 && cbs_.playWakeFx) cbs_.playWakeFx();
    } else if (kind == 'T') {
        const uint8_t t = (atoi(arg) != 0) ? 1 : 0;
        if (cbs_.switchUiTheme) cbs_.switchUiTheme(t);
        else { cfg_.uiTheme = t; if (cbs_.saveSettings) cbs_.saveSettings(); }
    } else if (kind == 'L') {
        const uint8_t l = (atoi(arg) != 0) ? 1 : 0;
        if (cbs_.setLanguage) cbs_.setLanguage(l);
        else { cfg_.language = l; if (cbs_.saveSettings) cbs_.saveSettings(); }
    } else if (kind == 'G') {
        // FW-35: hot-toggle 1-BIT 60FPS (0) / 4-GRAY 75Hz BAM (1)
        cfg_.grayMode = (atoi(arg) != 0) ? 1 : 0;
        if (cbs_.saveSettings) cbs_.saveSettings();
    }
}

void WebPortal::refreshClipCache() {
    cachedClips_ = sd_.listVideoFiles();
}

void WebPortal::startWifi() {
    WiFi.persistent(false);
    WiFi.setSleep(false);
    WiFi.setHostname(cfg_.hostname[0] ? cfg_.hostname : "vfd");

    // V3.8.15: a manual save / boot re-entry always restarts the reconnect state machine,
    // so a stale retry from the previous SSID can never fight the new configuration.
    wifiRetryActive_ = false;
    wifiWasLost_ = false;
    wifiLostMs_ = 0;
    wifiLastRetryMs_ = 0;

    if (dnsStarted_) {
        dns_.stop();
        dnsStarted_ = false;
    }

    if (cfg_.wifiSsid[0] != '\0') {
        WiFi.mode(WIFI_STA);
        WiFi.begin(cfg_.wifiSsid, cfg_.wifiPass);
        // V3.8 perf: setSleep() BEFORE mode() gets undone by the interface re-init, which
        // leaves modem sleep on -> every packet waits for the next DTIM beacon (50-200 ms
        // ping, 250 ms+ HTTP). It must be applied AFTER the mode/begin sequence.
        WiFi.setSleep(false);
        WiFi.setTxPower(WIFI_POWER_15dBm); // V3.8.18 thermal: trims RF PA heat at desk range (still 30m+)
        wifiConnecting_ = true;
        wifiStartMs_ = millis();
        snap_.apMode = false;
        snap_.wifiConnected = false;
        strncpy(snap_.ipStr, "CONNECTING", sizeof(snap_.ipStr) - 1);
        Serial.printf("[WIFI] Connecting STA SSID='%s'...\n", cfg_.wifiSsid);
    } else {
        WiFi.setAutoReconnect(false);
        WiFi.disconnect(true, true);
        delay(50);
        WiFi.mode(WIFI_AP_STA);
        WiFi.disconnect(false, false);
        const IPAddress apIp(192, 168, 4, 1);
        const IPAddress apMask(255, 255, 255, 0);
        WiFi.softAPConfig(apIp, apIp, apMask);
        const bool apOk = WiFi.softAP("VFD-Terminal", "vfd12345", 6, 0, 4);
        delay(100);
        wifiConnecting_ = false;
        snap_.apMode = true;
        snap_.wifiConnected = false;
        strncpy(snap_.ipStr, WiFi.softAPIP().toString().c_str(), sizeof(snap_.ipStr) - 1);
        dns_.setErrorReplyCode(DNSReplyCode::NoError);
        dnsStarted_ = dns_.start(53, "*", WiFi.softAPIP());
        Serial.printf("[WIFI] SoftAP 'VFD-Terminal' (pass: vfd12345) %s IP=%s DNS=%d\n",
                      apOk ? "OK" : "FAIL", snap_.ipStr, dnsStarted_ ? 1 : 0);
        if (MDNS.begin(cfg_.hostname[0] ? cfg_.hostname : "vfd")) {
            MDNS.addService("http", "tcp", BoardPins::HTTP_PORT);
            mdnsStarted_ = true;
        }
    }
}

void WebPortal::registerRoutes() {
    static const char* hdrKeys[] = {"Accept-Encoding"};
    server_.collectHeaders(hdrKeys, 1);
    server_.on("/", HTTP_GET, [this]() { noteHttpActivity(); handleRoot(); });
    server_.on("/api/status", HTTP_GET, [this]() { noteHttpActivity(); handleStatus(); });
    server_.on("/api/screen", HTTP_GET, [this]() { noteHttpActivity(); handleScreen(); });
    server_.on("/api/control", HTTP_POST, [this]() { noteHttpActivity(); handleControl(); });
    server_.on("/api/input", HTTP_POST, [this]() { noteHttpActivity(); handleInput(); });
    server_.on("/api/service", HTTP_POST, [this]() { noteHttpActivity(); handleService(); });
    server_.on("/api/time", HTTP_POST, [this]() { noteHttpActivity(); handleTime(); });
    server_.on("/api/weather", HTTP_POST, [this]() { noteHttpActivity(); handleWeather(); });
    server_.on("/api/wxsearch", HTTP_POST, [this]() { noteHttpActivity(); handleWxSearch(); });
    server_.on("/api/wxdemo", HTTP_GET, [this]() { noteHttpActivity(); handleWxDemo(); });
    server_.on("/api/wxdemo", HTTP_POST, [this]() { noteHttpActivity(); handleWxDemo(); });
    server_.on("/api/fx", HTTP_GET, [this]() {
        noteHttpActivity();
        String c = server_.hasArg("cmd") ? server_.arg("cmd") : "";
        c.toLowerCase();
        if (c == "coldstart" && cbs_.playColdStart) { cbs_.playColdStart(); server_.send(200, "application/json", "{\"ok\":true,\"fx\":\"coldstart\"}"); return; }
        if (c == "emp" && cbs_.triggerEmp) { cbs_.triggerEmp(); server_.send(200, "application/json", "{\"ok\":true,\"fx\":\"emp\"}"); return; }
        server_.send(400, "application/json", "{\"ok\":false,\"err\":\"cmd must be coldstart or emp\"}");
    });
    server_.on("/api/fx", HTTP_POST, [this]() {
        noteHttpActivity();
        String c = server_.hasArg("cmd") ? server_.arg("cmd") : "";
        c.toLowerCase();
        if (c == "coldstart" && cbs_.playColdStart) { cbs_.playColdStart(); server_.send(200, "application/json", "{\"ok\":true,\"fx\":\"coldstart\"}"); return; }
        if (c == "emp" && cbs_.triggerEmp) { cbs_.triggerEmp(); server_.send(200, "application/json", "{\"ok\":true,\"fx\":\"emp\"}"); return; }
        server_.send(400, "application/json", "{\"ok\":false,\"err\":\"cmd must be coldstart or emp\"}");
    });
    // FW-10: Bilibili follower native direct config + manual refresh
    server_.on("/api/bili", HTTP_POST, [this]() { noteHttpActivity(); handleBili(); });
    server_.on("/api/bili/refresh", HTTP_POST, [this]() { noteHttpActivity(); handleBiliRefresh(); });
    // #FW-45: live geostationary satellite cloud map receiver (8,192 B PSRAM, zero Flash writes!)
    server_.on("/api/earth/clouds", HTTP_POST, [this]() {
        noteHttpActivity();
        const uint32_t nowMs = millis();
        constexpr size_t EXPECTED = 8192u;
        const String& raw = server_.arg("plain");
        const uint8_t* ptr = nullptr;
        size_t len = raw.length();
        static uint8_t* sDecBuf = nullptr;
        if (len == EXPECTED) {
            ptr = reinterpret_cast<const uint8_t*>(raw.c_str());
        } else {
            String b64 = server_.hasArg("data") ? server_.arg("data") : raw;
            b64.trim();
            if (b64.length() >= 10900 && b64.length() <= 11200) {
                if (!sDecBuf) {
                    sDecBuf = static_cast<uint8_t*>(heap_caps_malloc(EXPECTED + 16, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
                    if (!sDecBuf) sDecBuf = static_cast<uint8_t*>(malloc(EXPECTED + 16));
                }
                if (sDecBuf) {
                    size_t outLen = 0;
                    const int rc = mbedtls_base64_decode(
                        sDecBuf, EXPECTED + 16, &outLen,
                        reinterpret_cast<const unsigned char*>(b64.c_str()), b64.length());
                    if (rc == 0 && outLen == EXPECTED) {
                        ptr = sDecBuf;
                        len = outLen;
                    }
                }
            }
        }
        if (ptr && len == EXPECTED && AppClock::setLiveEarthClouds(ptr, EXPECTED, nowMs)) {
            server_.send(200, "application/json", "{\"ok\":true,\"bytes\":8192,\"liveCloudsOk\":true}");
            return;
        }
        server_.send(400, "application/json", "{\"ok\":false,\"err\":\"expect 8192B raw or base64 256x128 2-bit\"}");
    });
    // #V12-A: External 2-bit 4-level canvas push / release + hardware input event queue
    server_.on("/api/canvas/frame", HTTP_POST, [this]() {
        noteHttpActivity();
        const uint32_t nowMs = millis();
        const String& raw = server_.arg("plain");
        const size_t rawLen = raw.length();
        if (rawLen == ExtCanvasManager::GRAY2_BYTES) {
            if (extCanvas().pushFrameGray2(reinterpret_cast<const uint8_t*>(raw.c_str()), rawLen, nowMs)) {
                server_.send(200, "application/json", "{\"ok\":true,\"mode\":\"gray2\",\"bytes\":4048}");
                return;
            }
        } else if (rawLen == ExtCanvasManager::PLANE_BYTES) {
            if (extCanvas().pushFrameMono1(reinterpret_cast<const uint8_t*>(raw.c_str()), rawLen, nowMs)) {
                server_.send(200, "application/json", "{\"ok\":true,\"mode\":\"mono1\",\"bytes\":2024}");
                return;
            }
        } else if (rawLen > 16) {
            // Support JSON {"format":"gray2_b64","data":"..."} or raw base64 string
            String b64;
            int dpos = raw.indexOf("\"data\"");
            if (dpos >= 0) {
                int colon = raw.indexOf(':', dpos);
                int q1 = (colon >= 0) ? raw.indexOf('"', colon + 1) : -1;
                int q2 = (q1 >= 0) ? raw.indexOf('"', q1 + 1) : -1;
                if (q1 >= 0 && q2 > q1) b64 = raw.substring(q1 + 1, q2);
            } else {
                b64 = raw;
            }
            b64.trim();
            if (b64.length() >= 5390 && b64.length() <= 5500) {
                static uint8_t* sCvsDec = nullptr;
                if (!sCvsDec) {
                    sCvsDec = static_cast<uint8_t*>(heap_caps_malloc(ExtCanvasManager::GRAY2_BYTES + 16, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
                    if (!sCvsDec) sCvsDec = static_cast<uint8_t*>(malloc(ExtCanvasManager::GRAY2_BYTES + 16));
                }
                if (sCvsDec) {
                    size_t outLen = 0;
                    const int rc = mbedtls_base64_decode(
                        sCvsDec, ExtCanvasManager::GRAY2_BYTES + 16, &outLen,
                        reinterpret_cast<const unsigned char*>(b64.c_str()), b64.length());
                    if (rc == 0 && outLen == ExtCanvasManager::GRAY2_BYTES &&
                        extCanvas().pushFrameGray2(sCvsDec, outLen, nowMs)) {
                        server_.send(200, "application/json", "{\"ok\":true,\"mode\":\"gray2_b64\",\"bytes\":4048}");
                        return;
                    }
                }
            }
        }
        server_.send(400, "application/json", "{\"ok\":false,\"err\":\"expect 4048B gray2, 2024B mono1, or gray2_b64 JSON\"}");
    });
    server_.on("/api/canvas/release", HTTP_POST, [this]() {
        noteHttpActivity();
        extCanvas().release();
        server_.send(200, "application/json", "{\"ok\":true,\"canvasActive\":false}");
    });
    server_.on("/api/input/events", HTTP_GET, [this]() {
        noteHttpActivity();
        const uint32_t sinceSeq = server_.hasArg("since")
            ? static_cast<uint32_t>(strtoul(server_.arg("since").c_str(), nullptr, 10))
            : 0UL;
        static char evBuf[1024];
        extCanvas().formatEventsJson(sinceSeq, millis(), evBuf, sizeof(evBuf));
        server_.send(200, "application/json", evBuf);
    });
    // #V12-B: ota_1 (4MB) offline standalone plugin slot APIs
    server_.on("/api/plugin-slot", HTTP_GET, [this]() {
        noteHttpActivity();
        static char psBuf[256];
        pluginSlot().formatJson(psBuf, sizeof(psBuf));
        server_.send(200, "application/json", psBuf);
    });
    server_.on("/api/plugin-slot/launch", HTTP_POST, [this]() {
        noteHttpActivity();
        PluginSlotManager::SlotInfo info{};
        if (!pluginSlot().prepareLaunch(&info)) {
            server_.send(400, "application/json", "{\"ok\":false,\"err\":\"slot_empty_or_invalid\"}");
            return;
        }
        char resp[128];
        snprintf(resp, sizeof(resp), "{\"ok\":true,\"launching\":true,\"name\":\"%s\"}", info.name);
        server_.send(200, "application/json", resp);
        uint32_t atMs = millis() + 300UL;
        if (atMs == 0) atMs = 1UL;
        pendingRebootAtMs_ = atMs;
    });
    server_.on("/api/plugin-slot/erase", HTTP_POST, [this]() {
        noteHttpActivity();
        const bool ok = pluginSlot().eraseSlot();
        server_.send(ok ? 200 : 500, "application/json",
                     ok ? "{\"ok\":true,\"installed\":false}" : "{\"ok\":false,\"err\":\"erase_failed\"}");
    });
    server_.on(
        "/api/plugin-slot/upload",
        HTTP_POST,
        [this]() {
            noteHttpActivity();
            const bool touched = pluginSlot().uploadTouched();
            const bool ok = pluginSlot().uploadOk();
            const size_t bytes = pluginSlot().uploadBytes();
            const char* err = pluginSlot().uploadErr();
            if (!touched) {
                pluginSlot().resetUploadStatus();
                server_.send(400, "application/json", "{\"ok\":false,\"error\":\"no_file\"}");
                return;
            }
            if (ok) {
                static char psBuf[320];
                const PluginSlotManager::SlotInfo info = pluginSlot().inspect();
                snprintf(psBuf, sizeof(psBuf),
                         "{\"ok\":true,\"bytes\":%lu,\"installed\":%s,\"name\":\"%s\",\"version\":\"%s\"}",
                         static_cast<unsigned long>(bytes),
                         info.installed ? "true" : "false",
                         info.name, info.version);
                pluginSlot().resetUploadStatus();
                server_.send(200, "application/json", psBuf);
            } else {
                char errBuf[128];
                snprintf(errBuf, sizeof(errBuf), "{\"ok\":false,\"err\":\"%s\"}", (err && err[0]) ? err : "upload_failed");
                pluginSlot().resetUploadStatus();
                server_.send(400, "application/json", errBuf);
            }
        },
        [this]() {
            HTTPUpload& up = server_.upload();
            if (up.status == UPLOAD_FILE_START) {
                pluginSlot().beginUpload();
            } else if (up.status == UPLOAD_FILE_WRITE) {
                pluginSlot().writeChunk(up.buf, up.currentSize);
            } else if (up.status == UPLOAD_FILE_END) {
                pluginSlot().finishUpload();
            } else if (up.status == UPLOAD_FILE_ABORTED) {
                pluginSlot().abortUpload();
            }
        });
    server_.on("/api/pomo", HTTP_POST, [this]() { noteHttpActivity(); handlePomo(); });
    server_.on("/api/settings", HTTP_POST, [this]() { noteHttpActivity(); handleSettings(); });
    server_.on("/api/wifi", HTTP_POST, [this]() { noteHttpActivity(); handleWifi(); });
    server_.on("/api/wifiscan", HTTP_GET, [this]() { noteHttpActivity(); handleWifiScan(); });
    server_.on("/api/ota", HTTP_POST, [this]() { noteHttpActivity(); handleOta(); });
    // v1.2.2: pure HTTP streaming OTA endpoint on :80 (bypasses firewall blocking :3232, preserves NVS)
    server_.on(
        "/api/ota/upload",
        HTTP_POST,
        [this]() {
            noteHttpActivity();
            if (!otaUpTouched_) {
                server_.send(400, "application/json", "{\"ok\":false,\"err\":\"no_file\"}");
                return;
            }
            if (otaUpOk_) {
                const esp_partition_t* nextP = esp_ota_get_boot_partition();
                const char* nextLbl = (nextP && nextP->label[0]) ? nextP->label : "unknown";
                char resp[160];
                snprintf(resp, sizeof(resp),
                         "{\"ok\":true,\"bytes\":%lu,\"nextPart\":\"%s\",\"rebooting\":true}",
                         static_cast<unsigned long>(otaUpBytes_), nextLbl);
                otaUpTouched_ = false;
                otaUpStarted_ = false;
                otaUpOk_ = false;
                server_.send(200, "application/json", resp);
                uint32_t atMs = millis() + 600UL;
                if (atMs == 0) atMs = 1UL;
                pendingRebootAtMs_ = atMs;
            } else {
                char resp[160];
                snprintf(resp, sizeof(resp), "{\"ok\":false,\"err\":\"%s\"}",
                         (otaUpErr_ && otaUpErr_[0]) ? otaUpErr_ : "ota_failed");
                otaUpTouched_ = false;
                otaUpStarted_ = false;
                otaUpOk_ = false;
                server_.send(400, "application/json", resp);
            }
        },
        [this]() {
            HTTPUpload& up = server_.upload();
            if (up.status == UPLOAD_FILE_START) {
                if (otaUpStarted_) Update.abort();
                otaUpTouched_ = true;
                otaUpStarted_ = false;
                otaUpOk_ = true;
                otaUpBytes_ = 0;
                otaUpErr_ = "";
                Serial.printf("[OTA-HTTP] Start upload: %s\n", up.filename.c_str());
            } else if (up.status == UPLOAD_FILE_WRITE) {
                if (!otaUpOk_ || up.currentSize == 0) return;
                if (!otaUpStarted_) {
                    // Reject non-ESP32 images and accidental full.bin (bootloader lacks esp_app_desc_t magic at 0x20)
                    if (up.buf[0] != 0xE9u) {
                        otaUpOk_ = false;
                        otaUpErr_ = "invalid_esp32_magic";
                        return;
                    }
                    if (up.currentSize >= 36u) {
                        uint32_t appMagic = 0;
                        memcpy(&appMagic, up.buf + 32, sizeof(appMagic));
                        if (appMagic != ESP_APP_DESC_MAGIC_WORD) {
                            otaUpOk_ = false;
                            otaUpErr_ = "not_app_image_or_full_bin";
                            return;
                        }
                    }
                    if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
                        otaUpOk_ = false;
                        otaUpErr_ = "update_begin_failed";
                        Serial.printf("[OTA-HTTP] Update.begin failed: %s\n", Update.errorString());
                        return;
                    }
                    otaUpStarted_ = true;
                }
                if (Update.write(up.buf, up.currentSize) != up.currentSize) {
                    Update.abort();
                    otaUpStarted_ = false;
                    otaUpOk_ = false;
                    otaUpErr_ = "update_write_failed";
                    Serial.printf("[OTA-HTTP] Update.write failed: %s\n", Update.errorString());
                    return;
                }
                otaUpBytes_ += up.currentSize;
                yield();
            } else if (up.status == UPLOAD_FILE_END) {
                if (otaUpOk_ && otaUpStarted_) {
                    if (Update.end(true)) {
                        Serial.printf("[OTA-HTTP] Done: %lu bytes\n", static_cast<unsigned long>(otaUpBytes_));
                    } else {
                        Update.abort();
                        otaUpOk_ = false;
                        otaUpErr_ = "update_end_failed";
                        Serial.printf("[OTA-HTTP] Update.end failed: %s\n", Update.errorString());
                    }
                } else {
                    if (otaUpStarted_) Update.abort();
                    otaUpOk_ = false;
                    if (!otaUpErr_[0]) otaUpErr_ = "empty_upload";
                }
                otaUpStarted_ = false;
            } else if (up.status == UPLOAD_FILE_ABORTED) {
                if (otaUpStarted_) Update.abort();
                otaUpStarted_ = false;
                otaUpOk_ = false;
                otaUpErr_ = "upload_aborted";
                Serial.println("[OTA-HTTP] Upload aborted");
            }
        });
    server_.on("/api/todo", HTTP_POST, [this]() { noteHttpActivity(); handleTodo(); });
    server_.on("/api/media", HTTP_POST, [this]() { noteHttpActivity(); handleMedia(); });
    // FW-06 push / cards / remote input / buzzer / radar config APIs
    server_.on("/api/notify", HTTP_GET, [this]() { noteHttpActivity(); handleNotifyList(); });
    server_.on("/api/notify", HTTP_POST, [this]() { noteHttpActivity(); handleNotifyPost(); });
    server_.on("/api/notify/read", HTTP_POST, [this]() { noteHttpActivity(); handleNotifyRead(); });
    server_.on("/api/cards", HTTP_GET, [this]() { noteHttpActivity(); handleCards(); });
    server_.on("/api/card", HTTP_POST, [this]() { noteHttpActivity(); handleCardPost(255); });
    server_.on("/api/card/0", HTTP_POST, [this]() { noteHttpActivity(); handleCardPost(0); });
    server_.on("/api/card/1", HTTP_POST, [this]() { noteHttpActivity(); handleCardPost(1); });
    server_.on("/api/card/2", HTTP_POST, [this]() { noteHttpActivity(); handleCardPost(2); });
    server_.on("/api/card/3", HTTP_POST, [this]() { noteHttpActivity(); handleCardPost(3); });
    server_.on("/api/input/sw2", HTTP_POST, [this]() { noteHttpActivity(); handleInputSw2(); });
    server_.on("/api/buzzer/test", HTTP_POST, [this]() { noteHttpActivity(); handleBuzzerTest(); });
    server_.on("/api/radar/config", HTTP_GET, [this]() { noteHttpActivity(); handleRadarConfig(); });
    server_.on("/api/radar/config", HTTP_POST, [this]() { noteHttpActivity(); handleRadarConfig(); });
    server_.on("/api/font", HTTP_POST,
               [this]() { noteHttpActivity(); handleFontUploadDone(); },
               [this]() { noteHttpActivity(); handleFontUploadData(); });
    server_.on("/api/upload", HTTP_POST,
        [this]() { noteHttpActivity(); handleUploadDone(); },
        [this]() { noteHttpActivity(); handleUploadData(); });
    // FW-06B: favicon 204; Captive Portal probes + unknown URLs in SoftAP mode directly return
    // the compact dark 505nm AP_SETUP_HTML page (no redirect/meta-refresh loop, single RTT).
    server_.on("/favicon.ico", HTTP_GET, [this]() { server_.send(204, "text/plain", ""); });
    auto sendPortalProbe = [this]() {
        if (snap_.apMode) {
            handleRoot();   // serves AP_SETUP_HTML directly (unless ?full=1)
        } else {
            server_.send(204, "text/plain", "");
        }
    };
    server_.on("/generate_204", HTTP_GET, sendPortalProbe);
    server_.on("/hotspot-detect.html", HTTP_GET, sendPortalProbe);
    server_.on("/connecttest.txt", HTTP_GET, sendPortalProbe);
    server_.on("/ncsi.txt", HTTP_GET, sendPortalProbe);
    server_.on("/fwlink", HTTP_GET, sendPortalProbe);
    server_.on("/canonical.html", HTTP_GET, sendPortalProbe);
    server_.on("/success.txt", HTTP_GET, sendPortalProbe);
    server_.onNotFound([this]() {
        // FW-06B: unknown URL -> root handler (SoftAP: AP_SETUP_HTML; STA: full WebUI)
        handleRoot();
    });
}

void WebPortal::handleRoot() {
    server_.client().setNoDelay(true);
    const bool useApLite = snap_.apMode && !server_.hasArg("full");
    // FW-25: serve pre-gzipped INDEX_HTML_GZ (78KB -> ~24KB) when client accepts gzip
    const bool acceptGz = !useApLite && server_.hasHeader("Accept-Encoding") &&
                          (server_.header("Accept-Encoding").indexOf("gzip") >= 0);
    if (acceptGz) {
        Serial.printf("[HTTP] GET / [GZ] (%u B) from %s\n",
                      static_cast<unsigned>(INDEX_HTML_GZ_LEN),
                      server_.client().remoteIP().toString().c_str());
        server_.sendHeader("Cache-Control", "no-store, max-age=0");
        server_.sendHeader("Content-Encoding", "gzip");
        server_.sendHeader("Vary", "Accept-Encoding");
        server_.setContentLength(INDEX_HTML_GZ_LEN);
        server_.send(200, "text/html; charset=utf-8", "");
        constexpr size_t CHUNK = 4096;
        for (size_t off = 0; off < INDEX_HTML_GZ_LEN; off += CHUNK) {
            if (!server_.client().connected()) break;
            const size_t n = (INDEX_HTML_GZ_LEN - off > CHUNK) ? CHUNK : (INDEX_HTML_GZ_LEN - off);
            server_.sendContent_P(reinterpret_cast<const char*>(INDEX_HTML_GZ) + off, n);
            yield();
        }
        return;
    }
    const char* htmlPtr = useApLite ? AP_SETUP_HTML : INDEX_HTML;
    const size_t total = strlen_P(htmlPtr);
    Serial.printf("[HTTP] GET /%s (%u B) from %s\n",
                  useApLite ? " [AP-LITE]" : "",
                  static_cast<unsigned>(total),
                  server_.client().remoteIP().toString().c_str());
    server_.sendHeader("Cache-Control", "no-store, max-age=0");
    server_.setContentLength(total);
    server_.send(200, "text/html; charset=utf-8", "");
    constexpr size_t CHUNK = 4096;
    for (size_t off = 0; off < total; off += CHUNK) {
        // V3.8.16: a half-dead browser must not pin the render loop.
        if (!server_.client().connected()) break;
        const size_t n = (total - off > CHUNK) ? CHUNK : (total - off);
        server_.sendContent_P(htmlPtr + off, n);
        yield();
    }
}

void WebPortal::handleScreen() {
    server_.client().setNoDelay(true);
    static uint8_t* sPlanes = nullptr;
    if (!sPlanes) {
        sPlanes = static_cast<uint8_t*>(heap_caps_malloc(BoardPins::VFD_FB_BYTES * 2u, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!sPlanes) sPlanes = static_cast<uint8_t*>(malloc(BoardPins::VFD_FB_BYTES * 2u));
        if (!sPlanes) { server_.send(500, "text/plain", "OOM"); return; }
    }
    // V3.8 perf: "/api/screen?seq=N" -> 204 (0 bytes) when the panel has not changed.
    if (server_.hasArg("seq")) {
        const String seqArg = server_.arg("seq");
        if (seqArg.length() > 0) {
            const uint32_t want = static_cast<uint32_t>(strtoul(seqArg.c_str(), nullptr, 10));
            if (want == vfd_.frameSeq()) {
                server_.setContentLength(0);
                server_.send(204, "text/plain", "");
                return;
            }
        }
    }
    const bool forceMono = server_.hasArg("mono") && (server_.arg("mono").toInt() != 0);
    uint32_t seq = 0;
    bool grayOn = false;
    vfd_.copyCommittedPlanes(sPlanes, sPlanes + BoardPins::VFD_FB_BYTES, &seq, &grayOn);
    const bool sendGray = grayOn && !forceMono;
    const size_t sendLen = sendGray ? (BoardPins::VFD_FB_BYTES * 2u) : BoardPins::VFD_FB_BYTES;
    server_.sendHeader("X-Frame-Seq", String(seq), false);
    server_.sendHeader("X-Gray-Mode", sendGray ? "1" : "0", false);
    server_.setContentLength(sendLen);
    server_.send(200, "application/octet-stream", "");
    server_.sendContent_P(reinterpret_cast<const char*>(sPlanes), sendLen);
}

static int hexValChar(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void urlDecodeInPlace(const char* src, size_t srcLen, char* dst, size_t dstCap) {
    size_t o = 0;
    for (size_t i = 0; i < srcLen && o + 1 < dstCap; ++i) {
        if (src[i] == '+') {
            dst[o++] = ' ';
        } else if (src[i] == '%' && i + 2 < srcLen) {
            const int hi = hexValChar(src[i + 1]);
            const int lo = hexValChar(src[i + 2]);
            if (hi >= 0 && lo >= 0) {
                dst[o++] = static_cast<char>((hi << 4) | lo);
                i += 2;
                continue;
            }
            dst[o++] = src[i];
        } else {
            dst[o++] = src[i];
        }
    }
    dst[o] = '\0';
}

static bool sanitizeQweatherHost(const String& raw, char* out, size_t outCap);

void WebPortal::handleUsbSetKv(const char* kvStr, char* ackOut, size_t ackCap) {
    if (!kvStr || !*kvStr) {
        if (ackOut && ackCap) snprintf(ackOut, ackCap, "ERR_EMPTY");
        return;
    }
    char oldSsid[sizeof(cfg_.wifiSsid)]{};
    char oldPass[sizeof(cfg_.wifiPass)]{};
    memcpy(oldSsid, cfg_.wifiSsid, sizeof(oldSsid));
    memcpy(oldPass, cfg_.wifiPass, sizeof(oldPass));
    bool wifiChanged = false;
    bool wxChanged = false;
    bool wxCityChanged = false;
    bool wxGotCoords = false;
    bool wxGotLocId = false;
    bool pushManualB = false;
    uint16_t manualBVal = cfg_.vfd_brightness;
    const bool autoBWas = cfg_.autoBrightness;
    uint16_t applied = 0;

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
                    applied++;
                }
            } else if (strcmp(key, "uiTheme") == 0) {
                const uint8_t nt = (atoi(val) != 0) ? 1 : 0;
                if (nt != cfg_.uiTheme && cbs_.switchUiTheme) cbs_.switchUiTheme(nt);
                else cfg_.uiTheme = nt;
                applied++;
            } else if (strcmp(key, "lang") == 0) {
                const uint8_t l = (atoi(val) != 0) ? 1 : 0;
                if (cbs_.setLanguage) cbs_.setLanguage(l);
                else cfg_.language = l;
                applied++;
            } else if (strcmp(key, "clock24h") == 0) {
                cfg_.clock24h = (atoi(val) != 0);
                applied++;
            } else if (strcmp(key, "autoB") == 0) {
                cfg_.autoBrightness = (atoi(val) != 0);
                applied++;
            } else if (strcmp(key, "manualLevel") == 0) {
                cfg_.manualBrightLevel = static_cast<uint8_t>(constrain(atoi(val), 1, MANUAL_BRIGHT_LEVELS));
                cfg_.syncManualBrightness();
                cfg_.autoBrightness = false;
                manualBVal = cfg_.vfd_brightness;
                pushManualB = true;
                applied++;
            } else if (strcmp(key, "buzVol") == 0) {
                cfg_.buzzer_volume = static_cast<uint8_t>(constrain(atoi(val), 0, 8));
                buzzer_.setVolume(cfg_.buzzer_volume);
                applied++;
            } else if (strcmp(key, "buzClick") == 0) {
                cfg_.buzzer_click = (atoi(val) != 0);
                cfg_.setBuzzerMask(cfg_.buzzer_click ? (cfg_.buzzerMask() | BZM_WHEEL_CLICK) : (cfg_.buzzerMask() & ~BZM_WHEEL_CLICK));
                buzzer_.setClickEnabled(cfg_.buzzer_click && cfg_.buzzerEnabled(BZM_WHEEL_CLICK));
                applied++;
            } else if (strcmp(key, "buzzerMask") == 0) {
                cfg_.setBuzzerMask(static_cast<uint16_t>(atoi(val)));
                buzzer_.setClickEnabled(cfg_.buzzer_click && cfg_.buzzerEnabled(BZM_WHEEL_CLICK));
                applied++;
            } else if (strcmp(key, "dndMute") == 0) {
                cfg_.dnd_mute = (atoi(val) != 0);
                buzzer_.setMuted(cfg_.dnd_mute);
                applied++;
            } else if (strcmp(key, "wheelSwap") == 0) {
                cfg_.wheelSwapLR = (atoi(val) != 0) ? 1 : 0;
                applied++;
            } else if (strcmp(key, "rhineBootAnim") == 0) {
                cfg_.rhineBootAnim = (atoi(val) != 0);
                applied++;
            } else if (strcmp(key, "wifiSsid") == 0 || strcmp(key, "ssid") == 0) {
                memset(cfg_.wifiSsid, 0, sizeof(cfg_.wifiSsid));
                strncpy(cfg_.wifiSsid, val, sizeof(cfg_.wifiSsid) - 1);
                wifiChanged = true;
                applied++;
            } else if (strcmp(key, "wifiPass") == 0 || strcmp(key, "pass") == 0) {
                memset(cfg_.wifiPass, 0, sizeof(cfg_.wifiPass));
                strncpy(cfg_.wifiPass, val, sizeof(cfg_.wifiPass) - 1);
                wifiChanged = true;
                applied++;
            } else if (strcmp(key, "wxCity") == 0 || strcmp(key, "city") == 0) {
                if (strncmp(cfg_.weatherCity, val, sizeof(cfg_.weatherCity) - 1) != 0) {
                    wxCityChanged = true;
                }
                memset(cfg_.weatherCity, 0, sizeof(cfg_.weatherCity));
                strncpy(cfg_.weatherCity, val, sizeof(cfg_.weatherCity) - 1);
                wxChanged = true;
                applied++;
            } else if (strcmp(key, "lat") == 0) {
                const float v = strtof(val, nullptr);
                if (isfinite(v) && v >= -90.0f && v <= 90.0f) {
                    cfg_.weatherLat = v;
                    wxGotCoords = true;
                    wxChanged = true;
                    applied++;
                }
            } else if (strcmp(key, "lon") == 0) {
                const float v = strtof(val, nullptr);
                if (isfinite(v) && v >= -180.0f && v <= 180.0f) {
                    cfg_.weatherLon = v;
                    wxGotCoords = true;
                    wxChanged = true;
                    applied++;
                }
            } else if (strcmp(key, "wxSource") == 0 || strcmp(key, "wxSrc") == 0) {
                cfg_.weatherSource = (atoi(val) != 0) ? 1 : 0;
                wxChanged = true;
                applied++;
            } else if (strcmp(key, "qwHost") == 0) {
                char cleanHost[sizeof(cfg_.qweatherHost)]{};
                if (sanitizeQweatherHost(String(val), cleanHost, sizeof(cleanHost))) {
                    memset(cfg_.qweatherHost, 0, sizeof(cfg_.qweatherHost));
                    strncpy(cfg_.qweatherHost, cleanHost, sizeof(cfg_.qweatherHost) - 1);
                    wxChanged = true;
                    applied++;
                }
            } else if (strcmp(key, "qwKey") == 0) {
                if (val[0] != '\0') {
                    memset(cfg_.qweatherKey, 0, sizeof(cfg_.qweatherKey));
                    strncpy(cfg_.qweatherKey, val, sizeof(cfg_.qweatherKey) - 1);
                    wxChanged = true;
                    applied++;
                }
            } else if (strcmp(key, "qwLocId") == 0 || strcmp(key, "locId") == 0) {
                memset(cfg_.qweatherLocId, 0, sizeof(cfg_.qweatherLocId));
                strncpy(cfg_.qweatherLocId, val, sizeof(cfg_.qweatherLocId) - 1);
                wxGotLocId = true;
                wxChanged = true;
                applied++;
            } else if (strcmp(key, "wxRefresh") == 0) {
                wxChanged = true;
                applied++;
            } else if (strcmp(key, "summaryLayout") == 0) {
                cfg_.summaryLayout = static_cast<uint8_t>(constrain(atoi(val), 0, 2));
                applied++;
            } else if (strcmp(key, "grayMode") == 0) {
                cfg_.grayMode = (atoi(val) != 0) ? 1 : 0;
                applied++;
            } else if (strcmp(key, "bootSfxEn") == 0) {
                cfg_.bootSfxEn = (atoi(val) != 0);
                cfg_.setBuzzerMask(cfg_.bootSfxEn ? (cfg_.buzzerMask() | BZM_TUBE_ARC) : (cfg_.buzzerMask() & ~BZM_TUBE_ARC));
                applied++;
            } else if (strcmp(key, "ballastAgingEn") == 0) {
                cfg_.ballastAgingEn = (atoi(val) != 0);
                applied++;
            } else if (strcmp(key, "ballastAgingFreq") == 0) {
                cfg_.ballastAgingFreq = static_cast<uint8_t>(constrain(atoi(val), 0, 3));
                applied++;
            } else if (strcmp(key, "wakeAnimMode") == 0) {
                cfg_.wakeAnimMode = (atoi(val) != 0) ? 1 : 0;
                applied++;
            } else if (strcmp(key, "tzMin") == 0) {
                const int tzMin = constrain(atoi(val), -720, 840);
                const int32_t tzSec = static_cast<int32_t>(tzMin) * 60;
                if (tzSec != cfg_.tzOffsetSec) {
                    cfg_.tzOffsetSec = tzSec;
                    if (cbs_.applyTimezone) cbs_.applyTimezone();
                    applied++;
                }
            } else if (strcmp(key, "summaryOrder") == 0) {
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
                    applied++;
                }
            } else if (strncmp(key, "card", 4) == 0 && key[4] >= '0' && key[4] <= '3' && key[5] == '\0') {
                // #FW-31: USB SET_KV card0=title|value|sub edits summary card slot without Wi-Fi!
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
                applied++;
            }
        }
        if (!amp) break;
        p = amp + 1;
    }

    if (applied == 0) {
        if (ackOut && ackCap) snprintf(ackOut, ackCap, "ERR_NO_KEY");
        return;
    }
    if (wxCityChanged && !wxGotLocId) {
        cfg_.qweatherLocId[0] = '\0';
    }
    if (cbs_.setManualBrightness && (pushManualB || (autoBWas && !cfg_.autoBrightness))) {
        cbs_.setManualBrightness(pushManualB ? manualBVal : cfg_.vfd_brightness);
    } else if (cbs_.saveSettings) {
        cbs_.saveSettings();
    }
    if (wxChanged) {
        invalidateAndRefreshWeather(wxCityChanged && !wxGotCoords && cfg_.qweatherLocId[0] == '\0');
    }
    const bool credsChanged = wifiChanged &&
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
    appFmt("],\"rssi\":%d,\"notifyUnread\":%u,\"sdUsedKB\":%lu,\"sdTotalKB\":%lu,"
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
        badApple_.openClip(p.c_str());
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

static int extractJsonFloatArray(const String& body, const char* key, int startPos, float* outArr, int maxCount) {
    int p = body.indexOf(key, startPos);
    if (p < 0) return 0;
    p += strlen(key);
    const int len = static_cast<int>(body.length());
    while (p < len && body[p] != '[') p++;
    if (p >= len) return 0;
    p++; // skip '['
    int count = 0;
    while (p < len && count < maxCount) {
        while (p < len && (body[p] == ' ' || body[p] == ',' || body[p] == '\t' || body[p] == '\r' || body[p] == '\n')) p++;
        if (p >= len || body[p] == ']') break;
        const char* start = body.c_str() + p;
        char* endPtr = nullptr;
        const float v = strtof(start, &endPtr);
        if (endPtr == start) {
            // P1-7: Preserve array index alignment on null/non-numeric tokens using NAN sentinel
            outArr[count++] = NAN;
            while (p < len && body[p] != ',' && body[p] != ']') p++;
            continue;
        }
        outArr[count++] = isfinite(v) ? v : NAN;
        p = static_cast<int>(endPtr - body.c_str());
    }
    return count;
}

static bool extractJsonFloat(const String& body, const char* key, int startPos, float& outVal) {
    int p = body.indexOf(key, startPos);
    if (p < 0) return false;
    p += strlen(key);
    while (p < static_cast<int>(body.length()) && (body[p] == ' ' || body[p] == ':' || body[p] == '\t')) p++;
    if (p >= static_cast<int>(body.length())) return false;
    const char* start = body.c_str() + p;
    char* endPtr = nullptr;
    const float v = strtof(start, &endPtr);
    if (endPtr == start || !isfinite(v)) return false;
    outVal = v;
    return true;
}

static bool readHttpBounded(HTTPClient& http, String& out, size_t maxBytes) {
    out = "";
    WiFiClient* stream = http.getStreamPtr();
    if (!stream) return false;
    out.reserve(maxBytes < 2048 ? maxBytes : 2048);
    uint8_t buf[256];
    const uint32_t startMs = millis();
    int remaining = http.getSize(); // -1 for chunked/unknown
    while (out.length() < maxBytes && (millis() - startMs) < 4500) {
        const size_t avail = static_cast<size_t>(stream->available());
        if (avail > 0) {
            size_t want = avail;
            if (want > sizeof(buf)) want = sizeof(buf);
            if (out.length() + want > maxBytes) want = maxBytes - out.length();
            const int got = stream->readBytes(buf, want);
            if (got > 0) {
                out.concat(reinterpret_cast<const char*>(buf), static_cast<unsigned int>(got));
                if (remaining > 0) {
                    remaining -= got;
                    if (remaining <= 0) break;
                }
            }
        } else if (!stream->connected()) {
            break;
        } else {
            delay(10);
        }
    }
    return out.length() > 0;
}

static String urlEncodeUtf8(const char* s) {
    String out;
    if (!s) return out;
    static const char HEXC[] = "0123456789ABCDEF";
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(s); *p; ++p) {
        const uint8_t c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += HEXC[(c >> 4) & 0x0F];
            out += HEXC[c & 0x0F];
        }
    }
    return out;
}

static uint8_t ymdToWeekday(int y, int m, int d) {
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) y -= 1;
    const int w = (y + y / 4 - y / 100 + y / 400 + t[(m - 1) % 12] + d) % 7;
    return static_cast<uint8_t>((w < 0) ? (w + 7) : w); // 0=Sun..6=Sat
}

static bool extractFirstIsoDate(const String& body, int startPos, uint32_t& outYmd, uint8_t& outWk) {
    int p = body.indexOf("\"time\":", startPos);
    if (p < 0) return false;
    p = body.indexOf('"', p + 7);
    if (p < 0 || p + 11 >= static_cast<int>(body.length())) return false;
    // Expect "YYYY-MM-DD"
    const char* s = body.c_str() + p + 1;
    if (s[4] != '-' || s[7] != '-') return false;
    const int y = atoi(s);
    const int m = atoi(s + 5);
    const int d = atoi(s + 8);
    if (y < 2020 || y > 2099 || m < 1 || m > 12 || d < 1 || d > 31) return false;
    outYmd = static_cast<uint32_t>(y * 10000 + m * 100 + d);
    outWk = ymdToWeekday(y, m, d);
    return true;
}

static bool readHttpBytesBounded(HTTPClient& http, uint8_t* dst, size_t maxBytes, size_t& outLen) {
    outLen = 0;
    if (!dst || maxBytes == 0) return false;
    WiFiClient* stream = http.getStreamPtr();
    if (!stream) return false;
    const uint32_t startMs = millis();
    int remaining = http.getSize(); // -1 for unknown/HTTP1.0 EOF
    while (outLen < maxBytes && (millis() - startMs) < 5000) {
        const size_t avail = static_cast<size_t>(stream->available());
        if (avail > 0) {
            size_t want = avail;
            if (want > 512) want = 512;
            if (outLen + want > maxBytes) want = maxBytes - outLen;
            const int got = stream->readBytes(dst + outLen, want);
            if (got > 0) {
                outLen += static_cast<size_t>(got);
                if (remaining > 0) {
                    remaining -= got;
                    if (remaining <= 0) break;
                }
            }
        } else if (!stream->connected()) {
            break;
        } else {
            delay(10);
        }
    }
    return outLen > 0;
}

// FW-11: QWeather sometimes sends RFC 1952 GZIP even with Accept-Encoding: identity.
// Decode with the ESP32-S3 ROM tinfl (no external library, 0 Flash bloat); plaintext passes through.
static bool decodeHttpBody(const uint8_t* raw, size_t rawLen, String& outJson, size_t maxOut = 28672) {
    outJson = "";
    if (!raw || rawLen == 0) return false;
    if (rawLen >= 2 && raw[0] == 0x1F && raw[1] == 0x8B) {
        // FW-13 P2: strict GZIP detection: magic alone commits to GZIP; short/bad CM rejected
        if (rawLen < 18 || raw[2] != 0x08) return false;
        size_t pos = 10; // fixed RFC 1952 header: ID1 ID2 CM FLG MTIME(4) XFL OS
        const uint8_t flg = raw[3];
        const size_t tail = 8; // CRC32 + ISIZE trailer
        if (rawLen < pos + tail + 1) return false;
        const size_t limit = rawLen - tail; // exclusive end of DEFLATE payload / header fields
        if (flg & 0x04u) { // FEXTRA
            if (pos + 2 > limit) return false;
            const uint16_t xlen = static_cast<uint16_t>(raw[pos] | (raw[pos + 1] << 8));
            pos += 2;
            if (pos + xlen > limit) return false;
            pos += xlen;
        }
        if (flg & 0x08u) { // FNAME (zero-terminated)
            while (pos < limit && raw[pos] != 0x00) pos++;
            if (pos >= limit) return false;
            pos++;
        }
        if (flg & 0x10u) { // FCOMMENT (zero-terminated)
            while (pos < limit && raw[pos] != 0x00) pos++;
            if (pos >= limit) return false;
            pos++;
        }
        if (flg & 0x02u) { // FHCRC (2 bytes)
            if (pos + 2 > limit) return false;
            pos += 2;
        }
        if (pos >= limit || maxOut == 0) return false;
        const size_t defLen = limit - pos;
        uint8_t* outBuf = static_cast<uint8_t*>(malloc(maxOut));
        if (!outBuf) return false;
        const size_t outLen = tinfl_decompress_mem_to_mem(
            outBuf, maxOut, raw + pos, defLen, 0);
        if (outLen == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED || outLen == 0 || outLen > maxOut) {
            free(outBuf);
            return false;
        }
        outJson.reserve(static_cast<unsigned int>(outLen) + 1);
        outJson.concat(reinterpret_cast<const char*>(outBuf), static_cast<unsigned int>(outLen));
        free(outBuf); // release immediately after copying
        if (outJson.length() != outLen) return false; // FW-13 P2: verify decompressed length exactly
        return true;
    }
    if (rawLen > maxOut) return false;
    outJson.reserve(rawLen + 1);
    outJson.concat(reinterpret_cast<const char*>(raw), static_cast<unsigned int>(rawLen));
    return true;
}

// V3.8.31 #2: strict QWeather host sanitizer.
//   - only [A-Za-z0-9.-] is accepted (a port ':' is rejected, so the WebUI cannot
//     turn the weather fetch into an arbitrary intranet port scanner);
//   - a non-empty host must end with an official QWeather domain suffix
//     (case-insensitive), so the locally stored API key can never be shipped to
//     a third-party host.
static bool endsWithIgnoreCase(const char* s, const char* suffix) {
    if (!s || !suffix) return false;
    const size_t ls = strlen(s);
    const size_t lf = strlen(suffix);
    if (lf == 0 || ls < lf) return false;
    for (size_t i = 0; i < lf; ++i) {
        char a = s[ls - lf + i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

static bool sanitizeQweatherHost(const String& raw, char* out, size_t outCap) {
    if (!out || outCap < 4) return false;
    out[0] = '\0';
    String s = raw;
    s.trim();
    if (s.startsWith("https://")) s = s.substring(8);
    else if (s.startsWith("http://")) s = s.substring(7);
    const int slash = s.indexOf('/');
    if (slash >= 0) s = s.substring(0, slash);
    s.trim();
    if (s.length() == 0) return true; // Clearing host is valid
    if (s.length() >= outCap) return false;

    size_t n = 0;
    for (size_t i = 0; i < s.length(); ++i) {
        const char c = s[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '.' || c == '-';
        if (!ok) return false;           // ':' and everything else rejected
        out[n++] = c;
    }
    out[n] = '\0';

    if (n < 4 || strchr(out, '.') == nullptr) return false;
    if (out[0] == '.' || out[0] == '-') return false;
    if (strstr(out, "..") != nullptr) return false;

    // Official QWeather API domains only: either the bare domain, or any sub-domain
    // with a real '.' label boundary -- so "evilqweather.com" / "xqweather.com" are rejected.
    auto matchDomain = [](const char* h, const char* dom) -> bool {
        const size_t lh = strlen(h);
        const size_t ld = strlen(dom);
        return (lh >= ld) && endsWithIgnoreCase(h, dom) && (lh == ld || h[lh - ld - 1] == '.');
    };
    return matchDomain(out, "qweatherapi.com") || matchDomain(out, "qweather.com");
}

static uint8_t qweatherIconToWmo(int icon) {
    switch (icon) {
        case 100: case 150: return 0; // 晴
        case 102: case 152: return 1; // 少云
        case 101: case 103: case 151: case 153: return 2; // 多云
        case 104: return 3; // 阴
        case 309: return 51; // 毛毛雨/细雨
        case 313: return 66; // 冻雨
        case 305: case 314: return 61; // 小雨
        case 306: case 315: case 399: return 63; // 中雨
        case 307: case 316: return 65; // 大雨
        case 300: case 350: return 80; // 阵雨
        case 301: case 351: return 81; // 强阵雨
        case 310: case 311: case 312: case 317: case 318: return 82; // 暴雨/大暴雨/特大暴雨 -> 4雨点强暴雨图标
        case 302: case 303: return 95; // 雷阵雨
        case 304: return 96; // 雷阵雨伴冰雹
        case 400: case 408: return 71; // 小雪
        case 401: case 409: case 499: return 73; // 中雪
        case 402: case 403: case 410: return 75; // 大雪/暴雪
        case 404: case 405: case 406: return 68; // 雨夹雪 / 雨雪天气 / 阵雨夹雪
        case 407: case 456: case 457: return 85; // 阵雪
        default:
            if (icon >= 500 && icon <= 515) return 45; // 雾/霾/沙尘
            return 2;
    }
}

static bool qweatherIconIsNight(int icon, int fallbackHour) {
    if ((icon >= 150 && icon <= 153) || icon == 350 || icon == 351 || icon == 456 || icon == 457) return true;
    if (icon >= 100 && icon <= 103) return false;
    if (fallbackHour >= 0 && fallbackHour <= 23) return (fallbackHour < 6 || fallbackHour >= 19);
    return false;
}

static bool extractJsonStringRange(const String& body, const char* key, int startPos, int endPos, char* outBuf, size_t outCap) {
    if (!outBuf || outCap == 0) return false;
    outBuf[0] = '\0';
    int p = body.indexOf(key, startPos);
    if (p < 0 || p >= endPos) return false;
    p += strlen(key);
    while (p < endPos && (body[p] == ' ' || body[p] == ':' || body[p] == '\t')) p++;
    if (p >= endPos || body[p] != '"') return false;
    p++;
    size_t n = 0;
    while (p < endPos && body[p] != '"') {
        if (body[p] == '\\' && (p + 1) < endPos) {
            p++;
        }
        if (n + 1 < outCap) outBuf[n++] = body[p];
        p++;
    }
    outBuf[n] = '\0';
    return true;
}

static bool extractJsonNumFlexRange(const String& body, const char* key, int startPos, int endPos, float& outVal) {
    int p = body.indexOf(key, startPos);
    if (p < 0 || p >= endPos) return false;
    p += strlen(key);
    while (p < endPos && (body[p] == ' ' || body[p] == ':' || body[p] == '\t' || body[p] == '"')) p++;
    if (p >= endPos) return false;
    const char* start = body.c_str() + p;
    char* endPtr = nullptr;
    const float v = strtof(start, &endPtr);
    if (endPtr == start || !isfinite(v)) return false;
    outVal = v;
    return true;
}

static bool hasNonAsciiUtf8(const char* s) {
    if (!s) return false;
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(s); *p; ++p) {
        if (*p >= 0x80u) return true;
    }
    return false;
}

static bool endsWithUtf8(const char* s, const char* suffix) {
    if (!s || !suffix) return false;
    const size_t sl = strlen(s), xl = strlen(suffix);
    return (sl >= xl) && (memcmp(s + sl - xl, suffix, xl) == 0);
}

// V3.8.28: Split Chinese "XX市YY区/县" (e.g. "临沂市河东区" / "枣庄市市中区") into adm="XX市" + loc="YY区"
static bool splitCnCityDistrict(const char* input, char* outAdm, size_t admCap, char* outLoc, size_t locCap) {
    if (!input || !outAdm || !outLoc || admCap < 4 || locCap < 4) return false;
    outAdm[0] = '\0';
    outLoc[0] = '\0';
    static const char* const SHI = "市";
    static const char* const SHENG = "省";
    const size_t shiLen = strlen(SHI);
    const char* shi = strstr(input, SHI);
    if (!shi) return false;
    const char* admStart = input;
    const char* sheng = strstr(input, SHENG);
    if (sheng && sheng < shi) {
        admStart = sheng + strlen(SHENG);
    }
    const char* afterShi = shi + shiLen;
    while (*afterShi == ' ' || *afterShi == '\t') afterShi++;
    if (*afterShi == '\0') return false;
    const size_t admLen = static_cast<size_t>((shi + shiLen) - admStart);
    if (admLen <= shiLen || admLen >= admCap) return false;
    memcpy(outAdm, admStart, admLen);
    outAdm[admLen] = '\0';
    strncpy(outLoc, afterShi, locCap - 1);
    outLoc[locCap - 1] = '\0';
    return (outAdm[0] != '\0' && outLoc[0] != '\0');
}

static int32_t civilToDays(int y, int m, int d);

// V3.8.31: Parse RFC 7231 / RFC 1123 HTTP "Date" header (e.g. "Sat, 12 Dec 2026 09:46:18 GMT")
// into UTC Unix epoch seconds without strptime/locale dependencies.
static bool parseHttpDateToUtc(const char* s, uint32_t& outEpoch) {
    if (!s || !s[0]) return false;
    const char* p = strchr(s, ',');
    p = p ? (p + 1) : s;
    while (*p == ' ' || *p == '\t') p++;
    int day = 0, year = 0, hh = 0, mm = 0, ss = 0;
    char monStr[4]{};
    if (sscanf(p, "%d %3s %d %d:%d:%d", &day, monStr, &year, &hh, &mm, &ss) != 6) return false;
    if (year < 2024 || year > 2099 || day < 1 || day > 31 ||
        hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 59) return false;
    static const char* const MONS[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    int mon = 0;
    for (int i = 0; i < 12; ++i) {
        if (strncasecmp(monStr, MONS[i], 3) == 0) { mon = i + 1; break; }
    }
    if (mon == 0) return false;
    const int64_t days = static_cast<int64_t>(civilToDays(year, mon, day));
    const int64_t ep = days * 86400LL + static_cast<int64_t>(hh) * 3600LL +
                       static_cast<int64_t>(mm) * 60LL + static_cast<int64_t>(ss);
    if (ep < 1704067200LL || ep > 4102444800LL) return false;
    outEpoch = static_cast<uint32_t>(ep);
    return true;
}

static int fetchQweatherJson(WiFiClientSecure& tls, const char* host, const char* key,
                             const String& path, String& outJson, char* qwCodeOut, size_t qwCodeCap,
                             uint32_t* outDateEpoch = nullptr, uint32_t* outDateRxMs = nullptr) {
    outJson = "";
    if (qwCodeOut && qwCodeCap > 0) qwCodeOut[0] = '\0';
    if (!host || !host[0] || !key || !key[0]) return -1;
    HTTPClient http;
    http.useHTTP10(true);
    http.setTimeout(5000);
    http.setReuse(false);
    const String url = String("https://") + host + path;
    if (!http.begin(tls, url)) return -2;
    if (outDateEpoch && outDateRxMs) {
        const char* hdrs[] = {"Date"};
        http.collectHeaders(hdrs, 1);
    }
    http.addHeader("X-QW-Api-Key", key);
    http.addHeader("Accept-Encoding", "identity");
    const int status = http.GET();
    if (status > 0 && outDateEpoch && outDateRxMs) {
        const uint32_t rxMs = millis();
        const String dHdr = http.header("Date");
        uint32_t ep = 0;
        if (dHdr.length() >= 20 && parseHttpDateToUtc(dHdr.c_str(), ep)) {
            *outDateEpoch = ep;
            *outDateRxMs = rxMs;
        }
    }
    if (status == 200) {
        static constexpr size_t RAW_CAP = 12288;
        uint8_t* raw = static_cast<uint8_t*>(malloc(RAW_CAP));
        size_t rawLen = 0;
        const bool okRead = raw && readHttpBytesBounded(http, raw, RAW_CAP, rawLen);
        http.end();
        tls.stop();
        const bool okInf = okRead && decodeHttpBody(raw, rawLen, outJson, 28672);
        if (raw) free(raw);
        if (!okInf) return -3;
        if (qwCodeOut && qwCodeCap > 0) {
            extractJsonStringRange(outJson, "\"code\"", 0, min<int>(outJson.length(), 120), qwCodeOut, qwCodeCap);
        }
        return 200;
    }
    http.end();
    tls.stop();
    return status;
}

static bool parseIsoYmdStr(const char* s, uint32_t& outYmd, uint8_t& outWk, int* outHour = nullptr) {
    if (!s || strlen(s) < 10 || s[4] != '-' || s[7] != '-') return false;
    const int y = atoi(s);
    const int m = atoi(s + 5);
    const int d = atoi(s + 8);
    if (y < 2020 || y > 2099 || m < 1 || m > 12 || d < 1 || d > 31) return false;
    outYmd = static_cast<uint32_t>(y * 10000 + m * 100 + d);
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    int yy = y;
    if (m < 3) yy -= 1;
    const int w = (yy + yy / 4 - yy / 100 + yy / 400 + t[(m - 1) % 12] + d) % 7;
    outWk = static_cast<uint8_t>((w < 0) ? (w + 7) : w);
    if (outHour) {
        *outHour = (strlen(s) >= 13 && (s[10] == 'T' || s[10] == ' ')) ? atoi(s + 11) : -1;
    }
    return true;
}

static bool openMeteoGeocodeQuery(WiFiClient& client, const char* queryName, bool preferCn,
                                  float& outLat, float& outLon, float& outBestPop) {
    HTTPClient http;
    http.useHTTP10(true);
    http.setTimeout(5000);
    http.setReuse(false);
    const String geoUrl = String("http://geocoding-api.open-meteo.com/v1/search?count=6&language=zh&name=") + urlEncodeUtf8(queryName);
    if (!http.begin(client, geoUrl)) return false;
    const int code = http.GET();
    String body;
    const bool ok = (code == 200) && readHttpBounded(http, body, 8192);
    http.end();
    client.stop();
    if (!ok) return false;

    const int resIdx = body.indexOf("\"results\":[");
    if (resIdx < 0) return false;
    int pos = resIdx + 11;
    const int len = static_cast<int>(body.length());
    bool found = false;
    double bestScore = -1.0;
    outBestPop = 0.0f;

    while (pos < len) {
        const int objS = body.indexOf('{', pos);
        if (objS < 0) break;
        const int objE = body.indexOf('}', objS + 1);
        if (objE < 0) break;
        float gLat = 0.0f, gLon = 0.0f, pop = 0.0f;
        char cc[8]{};
        if (extractJsonNumFlexRange(body, "\"latitude\"", objS, objE, gLat) &&
            extractJsonNumFlexRange(body, "\"longitude\"", objS, objE, gLon) &&
            gLat >= -90.0f && gLat <= 90.0f && gLon >= -180.0f && gLon <= 180.0f) {
            extractJsonNumFlexRange(body, "\"population\"", objS, objE, pop);
            if (!isfinite(pop) || pop < 0.0f) pop = 0.0f;
            extractJsonStringRange(body, "\"country_code\"", objS, objE, cc, sizeof(cc));
            double sc = static_cast<double>(pop);
            if (preferCn && strcmp(cc, "CN") == 0) sc += 50000.0;
            if (!found || sc > bestScore) {
                bestScore = sc;
                outLat = gLat;
                outLon = gLon;
                outBestPop = pop;
                found = true;
            }
        }
        pos = objE + 1;
    }
    return found;
}

static bool openMeteoGeocodeBest(WiFiClient& client, const char* cityName, float& outLat, float& outLon) {
    const bool isCn = hasNonAsciiUtf8(cityName);
    float lat1 = 0.0f, lon1 = 0.0f, pop1 = 0.0f;
    const bool ok1 = openMeteoGeocodeQuery(client, cityName, isCn, lat1, lon1, pop1);
    // Fix Chinese city matching (e.g. "枣庄" hits village "枣庄村" pop=0, whereas "枣庄市" hits pop=3.85M!)
    if (isCn && (!ok1 || pop1 < 1000.0f) &&
        !endsWithUtf8(cityName, "市") && !endsWithUtf8(cityName, "区") && !endsWithUtf8(cityName, "县")) {
        char withShi[40]{};
        snprintf(withShi, sizeof(withShi), "%s市", cityName);
        float lat2 = 0.0f, lon2 = 0.0f, pop2 = 0.0f;
        if (openMeteoGeocodeQuery(client, withShi, true, lat2, lon2, pop2) && (!ok1 || pop2 > pop1)) {
            outLat = lat2;
            outLon = lon2;
            return true;
        }
    }
    if (ok1) {
        outLat = lat1;
        outLon = lon1;
        return true;
    }
    char admBuf[32]{}, locBuf[32]{};
    if (splitCnCityDistrict(cityName, admBuf, sizeof(admBuf), locBuf, sizeof(locBuf))) {
        float gLat = 0.0f, gLon = 0.0f, gPop = 0.0f;
        if (openMeteoGeocodeQuery(client, locBuf, true, gLat, gLon, gPop) ||
            openMeteoGeocodeQuery(client, admBuf, true, gLat, gLon, gPop)) {
            outLat = gLat;
            outLon = gLon;
            return true;
        }
    }
    return false;
}

void WebPortal::weatherTaskEntry(void* arg) {
    auto* self = static_cast<WebPortal*>(arg);
    char cityCopy[32]{};
    float lat = 31.23f;
    float lon = 121.47f;
    uint8_t srcMode = 0;
    char qwHost[64]{};
    char qwKey[48]{};
    char qwLocId[16]{};
    uint32_t myGen = 0;
    bool needGeo = false;

    taskENTER_CRITICAL(&self->weatherMux_);
    strncpy(cityCopy, self->weatherTaskCity_, sizeof(cityCopy) - 1);
    cityCopy[sizeof(cityCopy) - 1] = '\0';
    lat = self->weatherTaskLat_;
    lon = self->weatherTaskLon_;
    srcMode = self->weatherTaskSource_;
    strncpy(qwHost, self->weatherTaskQwHost_, sizeof(qwHost) - 1);
    strncpy(qwKey, self->weatherTaskQwKey_, sizeof(qwKey) - 1);
    strncpy(qwLocId, self->weatherTaskQwLocId_, sizeof(qwLocId) - 1);
    myGen = self->weatherTaskGen_;
    needGeo = self->weatherTaskNeedGeo_;
    taskEXIT_CRITICAL(&self->weatherMux_);

    bool gotCoords = false;
    bool gotLocId = false;
    bool gotWx = false;
    float resTemp = 0.0f;
    uint8_t resHum = 0;
    uint8_t resCode = 0;
    bool resIsDay = true;
    float resWind = 0.0f;
    uint8_t resActiveSrc = 0;
    char resErr[48]{};
    bool gotCache = false;
    WeatherCacheBlob resCache{};
    memset(&resCache, 0, sizeof(resCache));
    bool gotDaily = false;
    WeatherDailyBlob resDaily{};
    memset(&resDaily, 0, sizeof(resDaily));
    uint32_t resHttpEpoch = 0;
    uint32_t resHttpRxMs = 0;

    // ========================================================================
    // ENGINE A: QWeather (和风天气 Primary: CMA Ground Stations + District Precision)
    // ========================================================================
    const bool tryQw = (srcMode == 0) && (qwHost[0] != '\0') && (qwKey[0] != '\0');
    if (tryQw) {
        WiFiClientSecure tls;
        tls.setInsecure();
        tls.setHandshakeTimeout(6);

        String body;
        char qwCode[12]{};

        // 1) Optional district geocode via QWeather GeoAPI v2 when city changed without explicit coords/id
        //    V3.8.28: auto-split "XX市YY区" -> location=YY区&adm=XX市 if direct query returns no match!
        if (needGeo && qwLocId[0] == '\0' && cityCopy[0] != '\0') {
            auto tryQwGeo = [&](const String& geoPath) -> bool {
                const int st = fetchQweatherJson(tls, qwHost, qwKey, geoPath, body, qwCode, sizeof(qwCode),
                                                 &resHttpEpoch, &resHttpRxMs);
                if (st == 200 && strcmp(qwCode, "200") == 0) {
                    const int arrS = body.indexOf("\"location\":[");
                    const int objS = (arrS >= 0) ? body.indexOf('{', arrS) : -1;
                    const int objE = (objS >= 0) ? body.indexOf('}', objS) : -1;
                    if (objS >= 0 && objE > objS) {
                        float gLat = 0.0f, gLon = 0.0f;
                        char idBuf[16]{};
                        if (extractJsonNumFlexRange(body, "\"lat\"", objS, objE, gLat) &&
                            extractJsonNumFlexRange(body, "\"lon\"", objS, objE, gLon) &&
                            gLat >= -90.0f && gLat <= 90.0f && gLon >= -180.0f && gLon <= 180.0f) {
                            lat = gLat;
                            lon = gLon;
                            gotCoords = true;
                        }
                        if (extractJsonStringRange(body, "\"id\"", objS, objE, idBuf, sizeof(idBuf)) && idBuf[0]) {
                            strncpy(qwLocId, idBuf, sizeof(qwLocId) - 1);
                            qwLocId[sizeof(qwLocId) - 1] = '\0';
                            gotLocId = true;
                        }
                        return gotCoords || gotLocId;
                    }
                }
                return false;
            };
            const String geoPath = String("/geo/v2/city/lookup?location=") + urlEncodeUtf8(cityCopy) + "&number=1&lang=zh";
            if (!tryQwGeo(geoPath)) {
                char admBuf[32]{}, locBuf[32]{};
                if (splitCnCityDistrict(cityCopy, admBuf, sizeof(admBuf), locBuf, sizeof(locBuf))) {
                    const String splitPath = String("/geo/v2/city/lookup?location=") + urlEncodeUtf8(locBuf) +
                                             "&adm=" + urlEncodeUtf8(admBuf) + "&number=1&lang=zh";
                    Serial.printf("[WX-QW] Geo split retry: loc=%s adm=%s\n", locBuf, admBuf);
                    tryQwGeo(splitPath);
                }
            }
        }

        // Build location query: prefer exact QWeather LocationID, else "lon,lat" (QWeather takes lon first!)
        char locParam[32]{};
        if (qwLocId[0] != '\0') {
            strncpy(locParam, qwLocId, sizeof(locParam) - 1);
        } else {
            snprintf(locParam, sizeof(locParam), "%.2f,%.2f", lon, lat);
        }

        // 2) Current live weather (/v7/weather/now)
        {
            const String nowPath = String("/v7/weather/now?location=") + locParam + "&lang=zh";
            const int st = fetchQweatherJson(tls, qwHost, qwKey, nowPath, body, qwCode, sizeof(qwCode),
                                             &resHttpEpoch, &resHttpRxMs);
            if (st == 200 && strcmp(qwCode, "200") == 0) {
                const int nS = body.indexOf("\"now\":{");
                const int nE = (nS >= 0) ? body.indexOf('}', nS) : -1;
                if (nS >= 0 && nE > nS) {
                    float tC = 0.0f, rh = 0.0f, iconF = 100.0f, windF = 0.0f;
                    char obsTime[32]{};
                    if (extractJsonNumFlexRange(body, "\"temp\"", nS, nE, tC) && tC >= -100.0f && tC <= 100.0f) {
                        extractJsonNumFlexRange(body, "\"humidity\"", nS, nE, rh);
                        extractJsonNumFlexRange(body, "\"icon\"", nS, nE, iconF);
                        extractJsonNumFlexRange(body, "\"windSpeed\"", nS, nE, windF);
                        extractJsonStringRange(body, "\"obsTime\"", nS, nE, obsTime, sizeof(obsTime));
                        uint32_t dummyYmd = 0; uint8_t dummyWk = 0; int obsHr = -1;
                        parseIsoYmdStr(obsTime, dummyYmd, dummyWk, &obsHr);
                        const int iconInt = static_cast<int>(lroundf(iconF));
                        resTemp = tC;
                        resHum = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(rh)), 0, 100));
                        resCode = qweatherIconToWmo(iconInt);
                        resIsDay = !qweatherIconIsNight(iconInt, obsHr);
                        resWind = constrain(windF, 0.0f, 200.0f);
                        gotWx = true;
                        resActiveSrc = 2; // QWeather!
                        strncpy(resErr, "QW:OK", sizeof(resErr) - 1);
                        Serial.printf("[WX-QW] %s (%s) -> %.1fC %u%% icon=%d->WMO=%u day=%d wind=%.1fkm/h\n",
                                      cityCopy, locParam, resTemp, static_cast<unsigned>(resHum),
                                      iconInt, static_cast<unsigned>(resCode), resIsDay ? 1 : 0, resWind);
                    }
                }
            } else {
                if (st != 200) snprintf(resErr, sizeof(resErr), "QW:HTTP%d->OM", st);
                else snprintf(resErr, sizeof(resErr), "QW:%s->OM", qwCode[0] ? qwCode : "ERR");
                Serial.printf("[WX-QW] Now failed (%s), falling back to Open-Meteo\n", resErr);
            }
        }

        // 3) 7-Day Daily Forecast (/v7/weather/7d) — V3.8.28: auto-retry once after 150 ms if read fails or <2 days
        if (gotWx) {
            const String dPath = String("/v7/weather/7d?location=") + locParam + "&lang=zh";
            for (int attempt = 0; attempt < 2 && !gotDaily; ++attempt) {
                if (attempt > 0) delay(150);
                const int st = fetchQweatherJson(tls, qwHost, qwKey, dPath, body, qwCode, sizeof(qwCode),
                                                 &resHttpEpoch, &resHttpRxMs);
                if (st == 200 && strcmp(qwCode, "200") == 0) {
                    const int arrS = body.indexOf("\"daily\":[");
                    if (arrS >= 0) {
                        int pos = arrS + 9;
                        const int len = static_cast<int>(body.length());
                        uint32_t ymd0 = 0;
                        uint8_t validD = 0;
                        while (pos < len && validD < 7) {
                            const int oS = body.indexOf('{', pos);
                            if (oS < 0) break;
                            const int oE = body.indexOf('}', oS + 1);
                            if (oE < 0) break;
                            char fxDate[20]{};
                            float tMax = 0.0f, tMin = 0.0f, iconDay = 100.0f;
                            uint32_t ymd = 0; uint8_t wk = 0;
                            if (extractJsonStringRange(body, "\"fxDate\"", oS, oE, fxDate, sizeof(fxDate)) &&
                                parseIsoYmdStr(fxDate, ymd, wk) &&
                                extractJsonNumFlexRange(body, "\"tempMax\"", oS, oE, tMax) &&
                                extractJsonNumFlexRange(body, "\"tempMin\"", oS, oE, tMin)) {
                                extractJsonNumFlexRange(body, "\"iconDay\"", oS, oE, iconDay);
                                if (validD == 0) ymd0 = ymd;
                                resDaily.days[validD].wmoCode = qweatherIconToWmo(static_cast<int>(lroundf(iconDay)));
                                resDaily.days[validD].tMax = static_cast<int8_t>(constrain(static_cast<int>(lroundf(tMax)), -80, 80));
                                resDaily.days[validD].tMin = static_cast<int8_t>(constrain(static_cast<int>(lroundf(tMin)), -80, 80));
                                if (resDaily.days[validD].tMax < resDaily.days[validD].tMin) {
                                    resDaily.days[validD].tMax = resDaily.days[validD].tMin;
                                }
                                resDaily.days[validD].weekday = wk;
                                validD++;
                            }
                            pos = oE + 1;
                        }
                        if (validD >= 2) {
                            resDaily.magic = WeatherDailyBlob::MAGIC;
                            resDaily.startYmd = ymd0;
                            resDaily.lat = lat;
                            resDaily.lon = lon;
                            resDaily.count = validD;
                            gotDaily = true;
                            Serial.printf("[WX-QW] Parsed %u-day daily (ymd=%lu, D0=%d..%dC, try=%d)\n",
                                          static_cast<unsigned>(validD), static_cast<unsigned long>(ymd0),
                                          static_cast<int>(resDaily.days[0].tMin), static_cast<int>(resDaily.days[0].tMax),
                                          attempt + 1);
                        }
                    }
                }
            }
        }

        // 4) 24-Hour Offline Cache (/v7/weather/24h)
        if (gotWx) {
            const String hPath = String("/v7/weather/24h?location=") + locParam + "&lang=zh";
            const int st = fetchQweatherJson(tls, qwHost, qwKey, hPath, body, qwCode, sizeof(qwCode),
                                             &resHttpEpoch, &resHttpRxMs);
            if (st == 200 && strcmp(qwCode, "200") == 0) {
                const int arrS = body.indexOf("\"hourly\":[");
                if (arrS >= 0) {
                    int pos = arrS + 10;
                    const int len = static_cast<int>(body.length());
                    uint8_t validH = 0;
                    while (pos < len && validH < 24) {
                        const int oS = body.indexOf('{', pos);
                        if (oS < 0) break;
                        const int oE = body.indexOf('}', oS + 1);
                        if (oE < 0) break;
                        char fxTime[28]{};
                        float ht = resTemp, hh = static_cast<float>(resHum), iconF = 100.0f, hw = resWind;
                        if (extractJsonNumFlexRange(body, "\"temp\"", oS, oE, ht)) {
                            extractJsonNumFlexRange(body, "\"humidity\"", oS, oE, hh);
                            extractJsonNumFlexRange(body, "\"icon\"", oS, oE, iconF);
                            extractJsonNumFlexRange(body, "\"windSpeed\"", oS, oE, hw);
                            extractJsonStringRange(body, "\"fxTime\"", oS, oE, fxTime, sizeof(fxTime));
                            uint32_t dYmd = 0; uint8_t dWk = 0; int fHr = -1;
                            parseIsoYmdStr(fxTime, dYmd, dWk, &fHr);
                            const int ic = static_cast<int>(lroundf(iconF));
                            resCache.slots[validH].tempC = static_cast<int8_t>(constrain(static_cast<int>(lroundf(ht)), -80, 80));
                            resCache.slots[validH].hum = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(hh)), 0, 100));
                            resCache.slots[validH].wmoCode = qweatherIconToWmo(ic);
                            resCache.slots[validH].windKmh = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(hw)), 0, 200));
                            resCache.slots[validH].isDay = qweatherIconIsNight(ic, fHr) ? 0 : 1;
                            resCache.slots[validH].reserved = 0;
                            validH++;
                        }
                        pos = oE + 1;
                    }
                    if (validH >= 1) {
                        resCache.magic = WeatherCacheBlob::MAGIC;
                        const time_t nowSec = time(nullptr);
                        resCache.startEpochHour = (nowSec >= 1704067200) ? static_cast<uint32_t>(nowSec / 3600) : 0;
                        resCache.lat = lat;
                        resCache.lon = lon;
                        resCache.count = validH;
                        gotCache = true;
                    }
                }
            }
        }
        tls.stop();
    } // WiFiClientSecure destroyed & TLS RAM released BEFORE Open-Meteo fallback!

    // ========================================================================
    // ENGINE B: Precision Open-Meteo (Auto-Fallback or Keyless Primary)
    // ========================================================================
    if (!gotWx || !gotDaily) {
        WiFiClient client;
        HTTPClient http;
        http.useHTTP10(true);
        http.setTimeout(5000);
        http.setReuse(false);

        if (needGeo && !gotCoords && cityCopy[0] != '\0') {
            float gLat = 0.0f, gLon = 0.0f;
            if (openMeteoGeocodeBest(client, cityCopy, gLat, gLon)) {
                lat = gLat;
                lon = gLon;
                gotCoords = true;
            }
        }

        char wxUrl[384];
        if (gotWx && !gotDaily) {
            // V3.8.28: Lightweight 7-day-only Open-Meteo backfill when QWeather live weather succeeded
            // but /v7/weather/7d failed (e.g. transient TLS drop) -> never leave 7D forecast empty!
            snprintf(wxUrl, sizeof(wxUrl),
                     "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
                     "&daily=weather_code,temperature_2m_max,temperature_2m_min&forecast_days=7&timezone=auto",
                     lat, lon);
        } else {
            snprintf(wxUrl, sizeof(wxUrl),
                     "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
                     "&current=temperature_2m,relative_humidity_2m,weather_code,is_day,wind_speed_10m"
                     "&hourly=temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m,is_day&forecast_hours=24"
                     "&daily=weather_code,temperature_2m_max,temperature_2m_min&forecast_days=7&timezone=auto",
                     lat, lon);
        }
        if (http.begin(client, wxUrl)) {
            const char* hdrs[] = {"Date"};
            http.collectHeaders(hdrs, 1);
            const int omSt = http.GET();
            if (omSt > 0) {
                const uint32_t rxMs = millis();
                const String dHdr = http.header("Date");
                uint32_t ep = 0;
                if (dHdr.length() >= 20 && parseHttpDateToUtc(dHdr.c_str(), ep)) {
                    resHttpEpoch = ep;
                    resHttpRxMs = rxMs;
                }
            }
            if (omSt == 200) {
                String body;
                if (readHttpBounded(http, body, 12288)) {
                    if (!gotWx) {
                        const int curIdx = body.indexOf("\"current\":{");
                        if (curIdx >= 0) {
                            float tC = 0.0f, rh = 0.0f, wmo = 0.0f, isDayF = 1.0f, windF = 0.0f;
                            if (extractJsonFloat(body, "\"temperature_2m\":", curIdx, tC) && tC >= -100.0f && tC <= 100.0f) {
                                if (!extractJsonFloat(body, "\"relative_humidity_2m\":", curIdx, rh)) rh = 0.0f;
                                if (!extractJsonFloat(body, "\"weather_code\":", curIdx, wmo)) wmo = 0.0f;
                                if (!extractJsonFloat(body, "\"is_day\":", curIdx, isDayF)) isDayF = 1.0f;
                                if (!extractJsonFloat(body, "\"wind_speed_10m\":", curIdx, windF)) windF = 0.0f;
                                resTemp = tC;
                                resHum = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(rh)), 0, 100));
                                resCode = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(wmo)), 0, 99));
                                resIsDay = (isDayF >= 0.5f);
                                resWind = constrain(windF, 0.0f, 200.0f);
                                gotWx = true;
                                resActiveSrc = 1; // Open-Meteo
                                if (resErr[0] == '\0') strncpy(resErr, "OM:OK", sizeof(resErr) - 1);
                                Serial.printf("[WX-OM] %s (%.4f,%.4f) -> %.1fC %u%% WMO=%u day=%d wind=%.1fkm/h\n",
                                              cityCopy, lat, lon, resTemp,
                                              static_cast<unsigned>(resHum),
                                              static_cast<unsigned>(resCode),
                                              resIsDay ? 1 : 0, resWind);
                            }
                        }
                    }
                    if (!gotCache) {
                        const int hrIdx = body.indexOf("\"hourly\":{");
                        if (hrIdx >= 0) {
                            float hTemp[24], hHum[24], hWmo[24], hWind[24], hDay[24];
                            const int nT = extractJsonFloatArray(body, "\"temperature_2m\":", hrIdx, hTemp, 24);
                            const int nH = extractJsonFloatArray(body, "\"relative_humidity_2m\":", hrIdx, hHum, 24);
                            const int nC = extractJsonFloatArray(body, "\"weather_code\":", hrIdx, hWmo, 24);
                            const int nW = extractJsonFloatArray(body, "\"wind_speed_10m\":", hrIdx, hWind, 24);
                            const int nD = extractJsonFloatArray(body, "\"is_day\":", hrIdx, hDay, 24);
                            const int n = (nT < nC) ? nT : nC;
                            if (n >= 1) {
                                resCache.magic = WeatherCacheBlob::MAGIC;
                                const time_t nowSec = time(nullptr);
                                resCache.startEpochHour = (nowSec >= 1704067200) ? static_cast<uint32_t>(nowSec / 3600) : 0;
                                resCache.lat = lat;
                                resCache.lon = lon;
                                resCache.count = static_cast<uint8_t>(n > 24 ? 24 : n);
                                for (int i = 0; i < resCache.count; ++i) {
                                    const float ht = isfinite(hTemp[i]) ? hTemp[i] : resTemp;
                                    const float hh = (i < nH && isfinite(hHum[i])) ? hHum[i] : static_cast<float>(resHum);
                                    const float hc = isfinite(hWmo[i]) ? hWmo[i] : static_cast<float>(resCode);
                                    const float hw = (i < nW && isfinite(hWind[i])) ? hWind[i] : resWind;
                                    resCache.slots[i].tempC = static_cast<int8_t>(constrain(static_cast<int>(lroundf(ht)), -80, 80));
                                    resCache.slots[i].hum = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(hh)), 0, 100));
                                    resCache.slots[i].wmoCode = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(hc)), 0, 99));
                                    resCache.slots[i].windKmh = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(hw)), 0, 200));
                                    resCache.slots[i].isDay = (i < nD && isfinite(hDay[i])) ? static_cast<uint8_t>(hDay[i] >= 0.5f ? 1 : 0) : static_cast<uint8_t>(resIsDay ? 1 : 0);
                                    resCache.slots[i].reserved = 0;
                                }
                                gotCache = true;
                            }
                        }
                    }
                    if (!gotDaily) {
                        const int dailyIdx = body.indexOf("\"daily\":{");
                        if (dailyIdx >= 0) {
                            float dWmo[7], dMax[7], dMin[7];
                            const int nC = extractJsonFloatArray(body, "\"weather_code\":", dailyIdx, dWmo, 7);
                            const int nHi = extractJsonFloatArray(body, "\"temperature_2m_max\":", dailyIdx, dMax, 7);
                            const int nLo = extractJsonFloatArray(body, "\"temperature_2m_min\":", dailyIdx, dMin, 7);
                            int nD = nHi;
                            if (nLo < nD) nD = nLo;
                            if (nC < nD) nD = nC;
                            if (nD >= 1) {
                                uint32_t ymd0 = 0;
                                uint8_t wk0 = 0;
                                if (!extractFirstIsoDate(body, dailyIdx, ymd0, wk0)) {
                                    const time_t nowSec = time(nullptr);
                                    struct tm lt{};
                                    localtime_r(&nowSec, &lt);
                                    if ((lt.tm_year + 1900) >= 2024) {
                                        ymd0 = static_cast<uint32_t>((lt.tm_year + 1900) * 10000 + (lt.tm_mon + 1) * 100 + lt.tm_mday);
                                        wk0 = static_cast<uint8_t>(lt.tm_wday % 7);
                                    }
                                }
                                resDaily.magic = WeatherDailyBlob::MAGIC;
                                resDaily.startYmd = ymd0;
                                resDaily.lat = lat;
                                resDaily.lon = lon;
                                uint8_t validD = 0;
                                for (int i = 0; i < nD && i < 7; ++i) {
                                    if (!isfinite(dMax[i]) || !isfinite(dMin[i]) || !isfinite(dWmo[i])) break;
                                    resDaily.days[validD].wmoCode = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(dWmo[i])), 0, 99));
                                    resDaily.days[validD].tMax = static_cast<int8_t>(constrain(static_cast<int>(lroundf(dMax[i])), -80, 80));
                                    resDaily.days[validD].tMin = static_cast<int8_t>(constrain(static_cast<int>(lroundf(dMin[i])), -80, 80));
                                    if (resDaily.days[validD].tMax < resDaily.days[validD].tMin) {
                                        resDaily.days[validD].tMax = resDaily.days[validD].tMin;
                                    }
                                    resDaily.days[validD].weekday = static_cast<uint8_t>((wk0 + i) % 7);
                                    validD++;
                                }
                                resDaily.count = validD;
                                gotDaily = (validD >= 2);
                                if (gotDaily) {
                                    Serial.printf("[WX-OM] Parsed %u-day daily backfill (ymd=%lu)\n",
                                                  static_cast<unsigned>(validD), static_cast<unsigned long>(ymd0));
                                }
                            }
                        }
                    }
                }
            }
            http.end();
            client.stop();
        }
    }

    const bool gotHttpDate = (resHttpEpoch >= 1704067200UL);
    taskENTER_CRITICAL(&self->weatherMux_);
    if (gotCoords || gotLocId || gotWx || gotDaily || resErr[0] != '\0' || gotHttpDate) {
        self->stagedWx_.ready = true;
        self->stagedWx_.gen = myGen;
        self->stagedWx_.hasCoords = gotCoords;
        self->stagedWx_.lat = lat;
        self->stagedWx_.lon = lon;
        self->stagedWx_.hasLocId = gotLocId;
        strncpy(self->stagedWx_.locId, qwLocId, sizeof(self->stagedWx_.locId) - 1);
        self->stagedWx_.locId[sizeof(self->stagedWx_.locId) - 1] = '\0';
        self->stagedWx_.hasWx = gotWx;
        self->stagedWx_.tempC = resTemp;
        self->stagedWx_.hum = resHum;
        self->stagedWx_.code = resCode;
        self->stagedWx_.isDay = resIsDay;
        self->stagedWx_.windKmh = resWind;
        self->stagedWx_.activeSrc = resActiveSrc;
        strncpy(self->stagedWx_.lastErr, resErr, sizeof(self->stagedWx_.lastErr) - 1);
        self->stagedWx_.lastErr[sizeof(self->stagedWx_.lastErr) - 1] = '\0';
        self->stagedWx_.hasCache = gotCache;
        if (gotCache) self->stagedWx_.cache = resCache;
        self->stagedWx_.hasDaily = gotDaily;
        if (gotDaily) self->stagedWx_.daily = resDaily;
        self->stagedWx_.hasHttpDate = gotHttpDate;
        self->stagedWx_.httpDateEpoch = resHttpEpoch;
        self->stagedWx_.httpDateRxMs = resHttpRxMs;
    }
    self->weatherFetching_ = false;
    taskEXIT_CRITICAL(&self->weatherMux_);
    vTaskDelete(nullptr);
}

void WebPortal::invalidateAndRefreshWeather(bool needGeo) {
    snap_.dailyWxCount = 0;
    snap_.hasWeatherMinMax = false;
    wxDailyLoaded_ = false;
    wxCacheLoaded_ = false;
    snap_.weatherLastErr[0] = '\0';
    taskENTER_CRITICAL(&weatherMux_);
    weatherGen_++;
    stagedWx_.ready = false;
    taskEXIT_CRITICAL(&weatherMux_);
    if (snap_.wifiConnected || WiFi.status() == WL_CONNECTED) {
        triggerWeatherFetch(needGeo);
    }
}

void WebPortal::triggerWeatherFetch(bool geocodeCity) {
    if (!snap_.wifiConnected) return;
    if (weatherFetching_) {
        // Queue a follow-up fetch so city/key changes during an in-flight request are never dropped!
        weatherPendingFetch_ = true;
        if (geocodeCity) weatherPendingGeo_ = true;
        return;
    }
    taskENTER_CRITICAL(&weatherMux_);
    strncpy(weatherTaskCity_, cfg_.weatherCity, sizeof(weatherTaskCity_) - 1);
    weatherTaskCity_[sizeof(weatherTaskCity_) - 1] = '\0';
    weatherTaskLat_ = isfinite(cfg_.weatherLat) ? cfg_.weatherLat : 31.23f;
    weatherTaskLon_ = isfinite(cfg_.weatherLon) ? cfg_.weatherLon : 121.47f;
    weatherTaskSource_ = cfg_.weatherSource;
    strncpy(weatherTaskQwHost_, cfg_.qweatherHost, sizeof(weatherTaskQwHost_) - 1);
    weatherTaskQwHost_[sizeof(weatherTaskQwHost_) - 1] = '\0';
    strncpy(weatherTaskQwKey_, cfg_.qweatherKey, sizeof(weatherTaskQwKey_) - 1);
    weatherTaskQwKey_[sizeof(weatherTaskQwKey_) - 1] = '\0';
    strncpy(weatherTaskQwLocId_, cfg_.qweatherLocId, sizeof(weatherTaskQwLocId_) - 1);
    weatherTaskQwLocId_[sizeof(weatherTaskQwLocId_) - 1] = '\0';
    weatherTaskGen_ = weatherGen_;
    weatherTaskNeedGeo_ = geocodeCity;
    weatherFetching_ = true;
    taskEXIT_CRITICAL(&weatherMux_);

    weatherPendingFetch_ = false;
    weatherPendingGeo_ = false;
    lastWeatherMs_ = millis();
    // 14 KB stack accommodates mbedTLS handshake for QWeather HTTPS safely on Core 0
    if (xTaskCreatePinnedToCore(weatherTaskEntry, "wx_http", 14336, this, 1, nullptr, 0) != pdPASS) {
        weatherFetching_ = false;
    }
}

// FW-10: native Bilibili follower fetch helpers (zero Cookie / zero WBI signature)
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

static int32_t civilToDays(int y, int m, int d) {
    y -= (m <= 2) ? 1 : 0;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153u * static_cast<unsigned>(m + (m > 2 ? -3 : 9)) + 2u) / 5u + static_cast<unsigned>(d) - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + static_cast<int32_t>(doe) - 719468;
}

static void trimUtf8Tail(char* s) {
    if (!s) return;
    size_t n = strlen(s);
    if (n == 0) return;
    size_t cont = 0;
    while (n > 0 && (static_cast<uint8_t>(s[n - 1]) & 0xC0u) == 0x80u) { n--; cont++; }
    if (n == 0) { s[0] = '\0'; return; }
    const uint8_t lead = static_cast<uint8_t>(s[n - 1]);
    if (lead < 0x80u) { if (cont > 0) s[n] = '\0'; return; }
    size_t exp = ((lead & 0xE0u) == 0xC0u) ? 2 : (((lead & 0xF0u) == 0xE0u) ? 3 : (((lead & 0xF8u) == 0xF0u) ? 4 : 0));
    if (exp == 0 || (cont + 1u) < exp) s[n - 1] = '\0';
    else if ((cont + 1u) > exp) s[n - 1 + exp] = '\0';
}

void WebPortal::applyOfflineWeatherCache(uint32_t nowMs) {
    if (!wxCacheLoaded_ || wxCache_.magic != WeatherCacheBlob::MAGIC || wxCache_.count == 0) return;
    // P1-2: Never serve stale NVS cache from a different city!
    if (fabsf(wxCache_.lat - cfg_.weatherLat) > 0.15f || fabsf(wxCache_.lon - cfg_.weatherLon) > 0.15f) return;
    // Use 24h NVS forecast whenever offline (PC shut down at night!) OR before first live fetch succeeds
    if (snap_.wifiConnected && wxLiveEver_) return;
    if (lastWxCacheTickMs_ != 0 && (nowMs - lastWxCacheTickMs_) < 60000UL && snap_.weatherOk) return;
    lastWxCacheTickMs_ = nowMs;

    int idx = 0;
    const time_t nowSec = time(nullptr);
    if (nowSec >= 1704067200 && wxCache_.startEpochHour > 0) {
        const uint32_t curHr = static_cast<uint32_t>(nowSec / 3600);
        if (curHr >= wxCache_.startEpochHour) {
            const uint32_t diff = curHr - wxCache_.startEpochHour;
            idx = (diff < wxCache_.count) ? static_cast<int>(diff) : static_cast<int>(wxCache_.count - 1);
        }
    }
    const WeatherForecastSlot& sl = wxCache_.slots[idx];
    snap_.weatherTempC = static_cast<float>(sl.tempC);
    snap_.weatherHum = sl.hum;
    snap_.weatherCode = sl.wmoCode;
    snap_.weatherWindKmh = static_cast<float>(sl.windKmh);
    snap_.weatherIsDay = (sl.isDay != 0);
    snap_.weatherOk = true;
    snap_.weatherFromCache = true;
    snap_.weatherActiveSrc = 3; // Offline NVS 24h cache
    int8_t lo = sl.tempC, hi = sl.tempC;
    for (uint8_t i = 0; i < wxCache_.count; ++i) {
        if (wxCache_.slots[i].tempC < lo) lo = wxCache_.slots[i].tempC;
        if (wxCache_.slots[i].tempC > hi) hi = wxCache_.slots[i].tempC;
    }
    snap_.weatherTempMinC = static_cast<float>(lo);
    snap_.weatherTempMaxC = static_cast<float>(hi);
    snap_.hasWeatherMinMax = true;
}

void WebPortal::applyDailyWeatherToSnap() {
    if (!wxDailyLoaded_ || wxDaily_.magic != WeatherDailyBlob::MAGIC || wxDaily_.count == 0) return;
    // P1-2: Reject cached 7-day forecast if city coordinates changed!
    if (fabsf(wxDaily_.lat - cfg_.weatherLat) > 0.15f || fabsf(wxDaily_.lon - cfg_.weatherLon) > 0.15f) {
        snap_.dailyWxCount = 0;
        return;
    }
    // P1-3: Shift offline 7-day slice across midnight so days[0] is always truly Today!
    int dayOff = 0;
    if (snap_.year >= 2024 && wxDaily_.startYmd >= 20240101UL) {
        const int sy = static_cast<int>(wxDaily_.startYmd / 10000UL);
        const int sm = static_cast<int>((wxDaily_.startYmd / 100UL) % 100UL);
        const int sd = static_cast<int>(wxDaily_.startYmd % 100UL);
        dayOff = static_cast<int>(civilToDays(snap_.year, snap_.month, snap_.day) - civilToDays(sy, sm, sd));
    }
    if (dayOff < 0 || dayOff >= static_cast<int>(wxDaily_.count)) {
        snap_.dailyWxCount = 0;
        return;
    }
    const uint8_t avail = static_cast<uint8_t>(wxDaily_.count - static_cast<uint8_t>(dayOff));
    const uint8_t n = (avail > 7) ? 7 : avail;
    snap_.dailyWxCount = n;
    for (uint8_t i = 0; i < n; ++i) {
        snap_.dailyWx[i] = wxDaily_.days[dayOff + i];
    }
    lastDailyDay_ = snap_.day;
    snap_.weatherTempMinC = static_cast<float>(wxDaily_.days[dayOff].tMin);
    snap_.weatherTempMaxC = static_cast<float>(wxDaily_.days[dayOff].tMax);
    snap_.hasWeatherMinMax = true;
}

void WebPortal::applyStagedWeather(uint32_t nowMs) {
    StagedWeather local{};
    taskENTER_CRITICAL(&weatherMux_);
    if (stagedWx_.ready) {
        local = stagedWx_;
        stagedWx_.ready = false;
    }
    const uint32_t curGen = weatherGen_;
    taskEXIT_CRITICAL(&weatherMux_);

    if (local.ready && local.gen == curGen) {
        // V3.8.31: HTTPS/HTTP "Date" header fallback time sync (TCP 443/80).
        // Native UDP 123 SNTP always takes precedence whenever it succeeds; if hotspot/firewall
        // blocks UDP 123, this keeps RX8025T disciplined automatically at boot and every 2 hours.
        if (local.hasHttpDate && local.httpDateEpoch >= 1704067200UL) {
            const uint32_t ageMs = nowMs - local.httpDateRxMs;
            const bool sntpFresh = (lastSntpRealMs_ != 0U) && ((nowMs - lastSntpRealMs_) < NTP_RESYNC_INTERVAL_MS);
            const bool httpDue = (lastHttpTimeMs_ == 0U) || ((nowMs - lastHttpTimeMs_) >= NTP_RESYNC_INTERVAL_MS);
            if (!sntpFresh && httpDue && ageMs < 30000UL) {
                // Server Date header is floor(t_srv); mean true time at rxMs is Date + ~0.55s.
                // Round to nearest integer second when resetting RX8025T prescaler.
                const uint32_t ep = local.httpDateEpoch + (ageMs + 1050UL) / 1000UL;
                struct timeval tv{};
                tv.tv_sec = static_cast<time_t>(ep);
                tv.tv_usec = 0;
                settimeofday(&tv, nullptr);
                struct tm lt{};
                const time_t nowT = static_cast<time_t>(ep);
                localtime_r(&nowT, &lt);
                if ((lt.tm_year + 1900) >= 2024) {
                    snap_.year    = static_cast<uint16_t>(lt.tm_year + 1900);
                    snap_.month   = static_cast<uint8_t>(lt.tm_mon + 1);
                    snap_.day     = static_cast<uint8_t>(lt.tm_mday);
                    snap_.weekday = static_cast<uint8_t>(lt.tm_wday);
                    snap_.hour    = static_cast<uint8_t>(lt.tm_hour);
                    snap_.minute  = static_cast<uint8_t>(lt.tm_min);
                    snap_.second  = static_cast<uint8_t>(lt.tm_sec);
                    snap_.ntpSynced = true;
                    lastHttpTimeMs_ = nowMs;
                    lastNtpSuccessMs_ = nowMs;
                    if (cbs_.onNtpTime) cbs_.onNtpTime(lt);
                    Serial.printf("[NTP-HTTP] Synced via Date header (age=%lums) -> %04d-%02d-%02d %02d:%02d:%02d\n",
                                  static_cast<unsigned long>(ageMs),
                                  lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday,
                                  lt.tm_hour, lt.tm_min, lt.tm_sec);
                }
            }
        }
        bool cfgDirty = false;
        if (local.hasCoords) {
            cfg_.weatherLat = local.lat;
            cfg_.weatherLon = local.lon;
            cfgDirty = true;
        }
        if (local.hasLocId && local.locId[0] != '\0' &&
            strncmp(cfg_.qweatherLocId, local.locId, sizeof(cfg_.qweatherLocId)) != 0) {
            strncpy(cfg_.qweatherLocId, local.locId, sizeof(cfg_.qweatherLocId) - 1);
            cfg_.qweatherLocId[sizeof(cfg_.qweatherLocId) - 1] = '\0';
            cfgDirty = true;
        }
        if (cfgDirty && cbs_.saveSettings) cbs_.saveSettings();
        if (local.lastErr[0] != '\0') {
            strncpy(snap_.weatherLastErr, local.lastErr, sizeof(snap_.weatherLastErr) - 1);
            snap_.weatherLastErr[sizeof(snap_.weatherLastErr) - 1] = '\0';
        }
        if (local.hasWx) {
            snap_.weatherTempC = local.tempC;
            snap_.weatherHum = local.hum;
            snap_.weatherCode = local.code;
            snap_.weatherIsDay = local.isDay;
            snap_.weatherWindKmh = local.windKmh;
            snap_.weatherOk = true;
            snap_.weatherFromCache = false;
            snap_.weatherActiveSrc = local.activeSrc;
            wxLiveEver_ = true;
            lastWeatherMs_ = nowMs;
        }
        if (local.hasCache && local.cache.count > 0) {
            if (local.cache.startEpochHour == 0) {
                const time_t nowSec = time(nullptr);
                if (nowSec >= 1704067200) local.cache.startEpochHour = static_cast<uint32_t>(nowSec / 3600);
            }
            const bool changed = (!wxCacheLoaded_) || (memcmp(&wxCache_, &local.cache, sizeof(WeatherCacheBlob)) != 0);
            wxCache_ = local.cache;
            wxCacheLoaded_ = true;
            // Compute 24h Hi/Lo for Minus-One Screen Weather Detail Card
            int8_t lo = wxCache_.slots[0].tempC, hi = wxCache_.slots[0].tempC;
            for (uint8_t i = 1; i < wxCache_.count; ++i) {
                if (wxCache_.slots[i].tempC < lo) lo = wxCache_.slots[i].tempC;
                if (wxCache_.slots[i].tempC > hi) hi = wxCache_.slots[i].tempC;
            }
            snap_.weatherTempMinC = static_cast<float>(lo);
            snap_.weatherTempMaxC = static_cast<float>(hi);
            snap_.hasWeatherMinMax = true;
            if (changed && cbs_.saveWeatherCache) {
                cbs_.saveWeatherCache(wxCache_);
                Serial.printf("[WX] Saved 24h offline forecast to NVS (%u hrs)\n",
                              static_cast<unsigned>(wxCache_.count));
            }
        }
        if (local.hasDaily && local.daily.count > 0) {
            const bool dChanged = (!wxDailyLoaded_) || (memcmp(&wxDaily_, &local.daily, sizeof(WeatherDailyBlob)) != 0);
            wxDaily_ = local.daily;
            wxDailyLoaded_ = true;
            applyDailyWeatherToSnap();
            if (dChanged && cbs_.saveWeatherDaily) {
                cbs_.saveWeatherDaily(wxDaily_);
                Serial.printf("[WX] Saved 7-day forecast to NVS (%u days)\n",
                              static_cast<unsigned>(wxDaily_.count));
            }
        }
    }
    if (!weatherFetching_ && weatherPendingFetch_ && snap_.wifiConnected) {
        const bool geo = weatherPendingGeo_;
        weatherPendingFetch_ = false;
        weatherPendingGeo_ = false;
        triggerWeatherFetch(geo);
    }
}

void WebPortal::handleWeather() {
    bool cityChanged = false;
    bool engineChanged = false;
    const float oldLat = cfg_.weatherLat;
    const float oldLon = cfg_.weatherLon;

    if (server_.hasArg("wxSrc")) {
        const uint8_t ns = (server_.arg("wxSrc").toInt() == 1) ? 1 : 0;
        if (ns != cfg_.weatherSource) {
            cfg_.weatherSource = ns;
            engineChanged = true;
        }
    }
    if (server_.hasArg("qwHost")) {
        char cleanHost[sizeof(cfg_.qweatherHost)]{};
        if (sanitizeQweatherHost(server_.arg("qwHost"), cleanHost, sizeof(cleanHost))) {
            if (strncmp(cfg_.qweatherHost, cleanHost, sizeof(cfg_.qweatherHost)) != 0) {
                memcpy(cfg_.qweatherHost, cleanHost, sizeof(cfg_.qweatherHost));
                engineChanged = true;
            }
        }
    }
    if (server_.hasArg("qwKeyClear") && server_.arg("qwKeyClear").toInt() != 0) {
        if (cfg_.qweatherKey[0] != '\0') {
            memset(cfg_.qweatherKey, 0, sizeof(cfg_.qweatherKey));
            engineChanged = true;
        }
    } else if (server_.hasArg("qwKey")) {
        String k = server_.arg("qwKey");
        k.trim();
        if (k.length() > 0) {
            char cleanKey[sizeof(cfg_.qweatherKey)]{};
            size_t kn = 0;
            for (size_t i = 0; i < k.length() && kn + 1 < sizeof(cleanKey); ++i) {
                const char c = k[i];
                if (c > 0x20 && c < 0x7F) cleanKey[kn++] = c;
            }
            cleanKey[kn] = '\0';
            if (kn > 0 && strncmp(cfg_.qweatherKey, cleanKey, sizeof(cfg_.qweatherKey)) != 0) {
                memcpy(cfg_.qweatherKey, cleanKey, sizeof(cfg_.qweatherKey));
                engineChanged = true;
            }
        }
    }
    if (server_.hasArg("city")) {
        String c = server_.arg("city");
        c.trim();
        if (c.length() > 0) {
            char cleanCity[sizeof(cfg_.weatherCity)]{};
            strncpy(cleanCity, c.c_str(), sizeof(cleanCity) - 1);
            cleanCity[sizeof(cleanCity) - 1] = '\0';
            trimUtf8Tail(cleanCity); // P1-8: never cut UTF-8 city name mid-codepoint!
            if (cleanCity[0] != '\0' && strncmp(cfg_.weatherCity, cleanCity, sizeof(cfg_.weatherCity)) != 0) {
                memcpy(cfg_.weatherCity, cleanCity, sizeof(cfg_.weatherCity));
                cityChanged = true;
            }
        }
    }
    bool gotCoords = false;
    bool coordsMoved = false;
    if (server_.hasArg("lat") && server_.hasArg("lon")) {
        const float lat = server_.arg("lat").toFloat();
        const float lon = server_.arg("lon").toFloat();
        if (isfinite(lat) && isfinite(lon) && lat >= -90.0f && lat <= 90.0f && lon >= -180.0f && lon <= 180.0f) {
            if (fabsf(lat - oldLat) > 0.01f || fabsf(lon - oldLon) > 0.01f) coordsMoved = true;
            cfg_.weatherLat = lat;
            cfg_.weatherLon = lon;
            gotCoords = true;
        }
    }
    if (server_.hasArg("locId")) {
        String lid = server_.arg("locId");
        lid.trim();
        char cleanId[sizeof(cfg_.qweatherLocId)]{};
        size_t ln = 0;
        for (size_t i = 0; i < lid.length() && ln + 1 < sizeof(cleanId); ++i) {
            const char c = lid[i];
            if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) cleanId[ln++] = c;
        }
        cleanId[ln] = '\0';
        if (strncmp(cfg_.qweatherLocId, cleanId, sizeof(cfg_.qweatherLocId)) != 0) {
            memcpy(cfg_.qweatherLocId, cleanId, sizeof(cfg_.qweatherLocId));
            coordsMoved = true;
        }
    } else if (cityChanged || coordsMoved) {
        // Explicit new city or manual lat/lon without a QWeather LocationID -> clear stale LocationID
        cfg_.qweatherLocId[0] = '\0';
    }
    // P1-2: Invalidate stale 24h & 7-day forecast caches immediately when switching cities/engines!
    if (cityChanged || coordsMoved || engineChanged) {
        snap_.dailyWxCount = 0;
        snap_.hasWeatherMinMax = false;
        wxDailyLoaded_ = false;
        wxCacheLoaded_ = false;
        snap_.weatherLastErr[0] = '\0';
    }
    bool gotDirectWx = false;
    const bool qwReady = (cfg_.weatherSource == 0) && cfg_.qweatherHost[0] && cfg_.qweatherKey[0];
    if (!qwReady && server_.hasArg("temp")) {
        const float t = server_.arg("temp").toFloat();
        if (isfinite(t) && t >= -100.0f && t <= 100.0f) {
            snap_.weatherTempC = t;
            if (server_.hasArg("hum")) {
                snap_.weatherHum = static_cast<uint8_t>(constrain(server_.arg("hum").toInt(), 0, 100));
            }
            if (server_.hasArg("code")) {
                snap_.weatherCode = static_cast<uint8_t>(constrain(server_.arg("code").toInt(), 0, 99));
            }
            if (server_.hasArg("isDay")) {
                snap_.weatherIsDay = (server_.arg("isDay").toInt() != 0);
            }
            if (server_.hasArg("wind")) {
                const float w = server_.arg("wind").toFloat();
                if (isfinite(w) && w >= 0.0f && w <= 200.0f) snap_.weatherWindKmh = w;
            }
            snap_.weatherOk = true;
            snap_.weatherFromCache = false;
            snap_.weatherActiveSrc = 1;
            strncpy(snap_.weatherLastErr, "OM:OK", sizeof(snap_.weatherLastErr) - 1);
            wxLiveEver_ = true;
            lastWeatherMs_ = millis();
            gotDirectWx = true;
        }
    }
    if (cityChanged || gotCoords || gotDirectWx || engineChanged) {
        taskENTER_CRITICAL(&weatherMux_);
        weatherGen_++;
        stagedWx_.ready = false; // Discard any stale in-flight result from previous city/engine
        taskEXIT_CRITICAL(&weatherMux_);
    }
    if (cbs_.saveSettings) cbs_.saveSettings();
    triggerWeatherFetch(cityChanged && !gotCoords && cfg_.qweatherLocId[0] == '\0');
    server_.send(200, "text/plain", "OK");
}

namespace {
struct WxSearchCtx {
    SemaphoreHandle_t done = nullptr;
    portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    bool abandoned = false;
    char q[48]{};
    char qwHost[64]{};
    char qwKey[48]{};
    uint8_t srcMode = 0;
    // V3.8.31 #3: fixed-size buffer -- never touch the heap inside the critical section
    char jsonBuf[2048]{};
    bool workerDone = false;
};

static void appendEscJson(String& dst, const char* s) {
    if (!s) return;
    for (const char* p = s; *p; ++p) {
        const char c = *p;
        if (c == '"' || c == '\\') { dst += '\\'; dst += c; }
        else if (static_cast<uint8_t>(c) >= 0x20u) dst += c;
    }
}

static void wxSearchTaskEntry(void* arg) {
    auto* ctx = static_cast<WxSearchCtx*>(arg);
    // V3.8.31 #3: every Arduino String lives inside this scope, so its destructor
    // runs before vTaskDelete(nullptr) -- no more ~1 KB heap leak per city search.
    {
        String out;
        out.reserve(1024);
        bool gotAny = false;
        char srcTag[8] = "om";
        char errTag[32] = "";

        // 1) Try QWeather GeoAPI v2 first when configured (district-level precision + V3.8.28 auto-split retry!)
        if (ctx->srcMode == 0 && ctx->qwHost[0] && ctx->qwKey[0]) {
            WiFiClientSecure tls;
            tls.setInsecure();
            tls.setHandshakeTimeout(5);
            String body;
            char qwCode[12]{};
            auto tryQwSearch = [&](const String& path) -> bool {
                const int st = fetchQweatherJson(tls, ctx->qwHost, ctx->qwKey, path, body, qwCode, sizeof(qwCode));
                if (st == 200 && strcmp(qwCode, "200") == 0) {
                    const int arrS = body.indexOf("\"location\":[");
                    if (arrS >= 0) {
                        String tmp;
                        tmp.reserve(1024);
                        tmp = "{\"src\":\"qw\",\"err\":\"\",\"items\":[";
                        int pos = arrS + 12;
                        const int len = static_cast<int>(body.length());
                        int cnt = 0;
                        while (pos < len && cnt < 8) {
                            const int oS = body.indexOf('{', pos);
                            if (oS < 0) break;
                            const int oE = body.indexOf('}', oS + 1);
                            if (oE < 0) break;
                            char nm[32]{}, id[16]{}, adm2[32]{}, adm1[32]{};
                            float lat = 0.0f, lon = 0.0f;
                            if (extractJsonStringRange(body, "\"name\"", oS, oE, nm, sizeof(nm)) &&
                                extractJsonNumFlexRange(body, "\"lat\"", oS, oE, lat) &&
                                extractJsonNumFlexRange(body, "\"lon\"", oS, oE, lon)) {
                                extractJsonStringRange(body, "\"id\"", oS, oE, id, sizeof(id));
                                extractJsonStringRange(body, "\"adm2\"", oS, oE, adm2, sizeof(adm2));
                                extractJsonStringRange(body, "\"adm1\"", oS, oE, adm1, sizeof(adm1));
                                if (cnt > 0) tmp += ',';
                                tmp += "{\"name\":\""; appendEscJson(tmp, nm);
                                tmp += "\",\"adm2\":\""; appendEscJson(tmp, adm2);
                                tmp += "\",\"adm1\":\""; appendEscJson(tmp, adm1);
                                tmp += "\",\"id\":\""; appendEscJson(tmp, id);
                                tmp += "\",\"lat\":" + String(lat, 4) + ",\"lon\":" + String(lon, 4) + "}";
                                cnt++;
                            }
                            pos = oE + 1;
                        }
                        tmp += "]}";
                        if (cnt > 0) {
                            out = tmp;
                            gotAny = true;
                            strncpy(srcTag, "qw", sizeof(srcTag) - 1);
                            return true;
                        }
                    }
                } else {
                    if (st != 200) snprintf(errTag, sizeof(errTag), "QW:HTTP%d", st);
                    else snprintf(errTag, sizeof(errTag), "QW:%s", qwCode[0] ? qwCode : "ERR");
                }
                return false;
            };
            const String path = String("/geo/v2/city/lookup?location=") + urlEncodeUtf8(ctx->q) + "&number=8&lang=zh";
            if (!tryQwSearch(path)) {
                char admBuf[32]{}, locBuf[32]{};
                if (splitCnCityDistrict(ctx->q, admBuf, sizeof(admBuf), locBuf, sizeof(locBuf))) {
                    const String splitPath = String("/geo/v2/city/lookup?location=") + urlEncodeUtf8(locBuf) +
                                             "&adm=" + urlEncodeUtf8(admBuf) + "&number=8&lang=zh";
                    tryQwSearch(splitPath);
                }
            }
            tls.stop();
        }

        // 2) Fallback to Open-Meteo geocoding (with CN +"市" smart retry!)
        if (!gotAny) {
            WiFiClient client;
            auto runOm = [&](const char* qStr, String& itemsJson, int& outCnt, float& maxPop) {
                HTTPClient http;
                http.useHTTP10(true);
                http.setTimeout(4500);
                http.setReuse(false);
                const String url = String("http://geocoding-api.open-meteo.com/v1/search?count=8&language=zh&name=") + urlEncodeUtf8(qStr);
                if (!http.begin(client, url)) return;
                const int st = http.GET();
                String body;
                const bool ok = (st == 200) && readHttpBounded(http, body, 8192);
                http.end();
                client.stop();
                if (!ok) return;
                const int arrS = body.indexOf("\"results\":[");
                if (arrS < 0) return;
                int pos = arrS + 11;
                const int len = static_cast<int>(body.length());
                while (pos < len && outCnt < 8) {
                    const int oS = body.indexOf('{', pos);
                    if (oS < 0) break;
                    const int oE = body.indexOf('}', oS + 1);
                    if (oE < 0) break;
                    char nm[32]{}, adm1[32]{}, adm2[32]{};
                    float lat = 0.0f, lon = 0.0f, pop = 0.0f;
                    if (extractJsonStringRange(body, "\"name\"", oS, oE, nm, sizeof(nm)) &&
                        extractJsonNumFlexRange(body, "\"latitude\"", oS, oE, lat) &&
                        extractJsonNumFlexRange(body, "\"longitude\"", oS, oE, lon)) {
                        extractJsonStringRange(body, "\"admin1\"", oS, oE, adm1, sizeof(adm1));
                        extractJsonStringRange(body, "\"admin2\"", oS, oE, adm2, sizeof(adm2));
                        extractJsonNumFlexRange(body, "\"population\"", oS, oE, pop);
                        if (isfinite(pop) && pop > maxPop) maxPop = pop;
                        if (outCnt > 0) itemsJson += ',';
                        itemsJson += "{\"name\":\""; appendEscJson(itemsJson, nm);
                        itemsJson += "\",\"adm2\":\""; appendEscJson(itemsJson, adm2);
                        itemsJson += "\",\"adm1\":\""; appendEscJson(itemsJson, adm1);
                        itemsJson += "\",\"id\":\"\",\"lat\":" + String(lat, 4) + ",\"lon\":" + String(lon, 4) + "}";
                        outCnt++;
                    }
                    pos = oE + 1;
                }
            };

            String items;
            int cnt = 0;
            float maxPop = 0.0f;
            const bool isCn = hasNonAsciiUtf8(ctx->q);
            // If bare Chinese city name (e.g. "枣庄"), query "枣庄市" first so the real city appears at top!
            if (isCn && !endsWithUtf8(ctx->q, "市") && !endsWithUtf8(ctx->q, "区") && !endsWithUtf8(ctx->q, "县")) {
                char withShi[56]{};
                snprintf(withShi, sizeof(withShi), "%s市", ctx->q);
                runOm(withShi, items, cnt, maxPop);
            }
            if (cnt < 6) {
                runOm(ctx->q, items, cnt, maxPop);
            }
            if (cnt == 0) {
                char admBuf[32]{}, locBuf[32]{};
                if (splitCnCityDistrict(ctx->q, admBuf, sizeof(admBuf), locBuf, sizeof(locBuf))) {
                    runOm(locBuf, items, cnt, maxPop);
                    if (cnt < 6) runOm(admBuf, items, cnt, maxPop);
                }
            }
            out = "{\"src\":\"om\",\"err\":\"";
            appendEscJson(out, errTag);
            out += "\",\"items\":[";
            out += items;
            out += "]}";
        }

        // Copy the finished JSON into the fixed caller buffer (zero heap).
        strncpy(ctx->jsonBuf, out.c_str(), sizeof(ctx->jsonBuf) - 1);
        ctx->jsonBuf[sizeof(ctx->jsonBuf) - 1] = '\0';
    }

    // V3.8.31 #3: atomic hand-off. Only one side (worker or the 504 timeout path)
    // is ever allowed to delete ctx / ctx->done, which kills the double-free race.
    bool needCleanup = false;
    taskENTER_CRITICAL(&ctx->mux);
    if (ctx->abandoned) {
        needCleanup = true;
    } else {
        ctx->workerDone = true;
    }
    taskEXIT_CRITICAL(&ctx->mux);
    if (needCleanup) {
        vSemaphoreDelete(ctx->done);
        delete ctx;
    } else {
        xSemaphoreGive(ctx->done);
    }
    vTaskDelete(nullptr);
}
} // namespace

void WebPortal::handleWxSearch() {
    buzzer_.stop(); // FW-13 P0: silence buzzer before xSemaphoreTake blocking wait
    String q = server_.arg("q");
    q.trim();
    if (q.length() == 0 || !snap_.wifiConnected) {
        server_.send(200, "application/json", "{\"src\":\"none\",\"err\":\"offline_or_empty\",\"items\":[]}");
        return;
    }
    auto* ctx = new (std::nothrow) WxSearchCtx();
    if (!ctx) {
        server_.send(500, "application/json", "{\"src\":\"none\",\"err\":\"oom\",\"items\":[]}");
        return;
    }
    ctx->done = xSemaphoreCreateBinary();
    if (!ctx->done) {
        delete ctx;
        server_.send(500, "application/json", "{\"src\":\"none\",\"err\":\"oom\",\"items\":[]}");
        return;
    }
    strncpy(ctx->q, q.c_str(), sizeof(ctx->q) - 1);
    ctx->q[sizeof(ctx->q) - 1] = '\0';
    ctx->srcMode = server_.hasArg("wxSrc") ? static_cast<uint8_t>(server_.arg("wxSrc").toInt() == 1 ? 1 : 0) : cfg_.weatherSource;

    // V3.8.31 #2: an explicitly supplied host must pass the whitelist -- never fall
    // back to the stored host on failure (that silently masks a typo / probe attempt).
    bool hostExplicit = false;
    if (server_.hasArg("qwHost")) {
        const String reqHost = server_.arg("qwHost");
        if (reqHost.length() > 0) {
            if (!sanitizeQweatherHost(reqHost, ctx->qwHost, sizeof(ctx->qwHost))) {
                vSemaphoreDelete(ctx->done);
                delete ctx;
                server_.send(200, "application/json",
                             "{\"src\":\"none\",\"err\":\"bad_host\",\"items\":[]}");
                return;
            }
            hostExplicit = true;
        }
    }
    if (!hostExplicit) {
        strncpy(ctx->qwHost, cfg_.qweatherHost, sizeof(ctx->qwHost) - 1);
        ctx->qwHost[sizeof(ctx->qwHost) - 1] = '\0';
    }

    const bool keyExplicit = server_.hasArg("qwKey") && server_.arg("qwKey").length() > 0;
    if (keyExplicit) {
        String k = server_.arg("qwKey");
        k.trim();
        strncpy(ctx->qwKey, k.c_str(), sizeof(ctx->qwKey) - 1);
        ctx->qwKey[sizeof(ctx->qwKey) - 1] = '\0';
    } else if (!hostExplicit || strcmp(ctx->qwHost, cfg_.qweatherHost) == 0) {
        // Same host as configured -> it is safe to reuse the locally stored key.
        strncpy(ctx->qwKey, cfg_.qweatherKey, sizeof(ctx->qwKey) - 1);
        ctx->qwKey[sizeof(ctx->qwKey) - 1] = '\0';
    } else {
        // Host changed but no fresh key supplied: NEVER forward the stored secret.
        ctx->qwKey[0] = '\0';
    }

    if (xTaskCreatePinnedToCore(wxSearchTaskEntry, "wx_geo", 14336, ctx, 1, nullptr, 0) != pdPASS) {
        vSemaphoreDelete(ctx->done);
        delete ctx;
        server_.send(500, "application/json", "{\"src\":\"none\",\"err\":\"task_fail\",\"items\":[]}");
        return;
    }

    if (xSemaphoreTake(ctx->done, pdMS_TO_TICKS(6000)) == pdTRUE) {
        // V3.8.31 #3: stream straight out of the fixed buffer (ctx stays alive until
        // send() has copied it into the TCP pbuf) -> no heap String, no 2 KB stack copy.
        server_.send(200, "application/json", ctx->jsonBuf);
        vSemaphoreDelete(ctx->done);
        delete ctx;
    } else {
        bool workerFinished = false;
        taskENTER_CRITICAL(&ctx->mux);
        if (ctx->workerDone) {
            workerFinished = true;
        } else {
            ctx->abandoned = true;   // worker will free ctx + done on its way out
        }
        taskEXIT_CRITICAL(&ctx->mux);
        if (workerFinished) {
            // Worker already published workerDone and is about to xSemaphoreGive():
            // drain that token first, then we own the teardown. If the token never
            // arrives the worker is wedged inside give(); deleting the semaphore then
            // would be a use-after-free, so we intentionally leak instead.
            if (xSemaphoreTake(ctx->done, pdMS_TO_TICKS(200)) == pdTRUE) {
                vSemaphoreDelete(ctx->done);
                delete ctx;
            }
        }
        server_.send(504, "application/json", "{\"src\":\"none\",\"err\":\"timeout\",\"items\":[]}");
    }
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
    const bool autoBWas = cfg_.autoBrightness;
    if (server_.hasArg("autoB")) cfg_.autoBrightness = server_.arg("autoB").toInt() != 0;
    // V3.8.31: manual brightness may arrive from the new slider / quick buttons.
    bool pushManualB = false;
    uint16_t manualBVal = cfg_.vfd_brightness;
    if (server_.hasArg("manualLevel")) {
        // FW-02: B-scheme 1..10 manual level
        cfg_.manualBrightLevel = static_cast<uint8_t>(constrain(server_.arg("manualLevel").toInt(), 1, MANUAL_BRIGHT_LEVELS));
        cfg_.syncManualBrightness();
        cfg_.autoBrightness = false;
        manualBVal = cfg_.vfd_brightness;
        pushManualB = true;
    } else if (server_.hasArg("manualB") || server_.hasArg("manualBrightness")) {
        // Legacy 0..500 value -> nearest B-scheme level (1..10)
        const String mb = server_.hasArg("manualB") ? server_.arg("manualB") : server_.arg("manualBrightness");
        const uint16_t target = static_cast<uint16_t>(constrain(mb.toInt(), 0, 500));
        cfg_.manualBrightLevel = brightnessValueToLevel(target);
        cfg_.syncManualBrightness();
        cfg_.autoBrightness = false;
        manualBVal = cfg_.vfd_brightness;
        pushManualB = true;
    }
    // FW-02 GL5528 500-level auto bounds (minB/autoMin, maxB/autoMax both 0..500)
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
    // V4.0 (NVS v15): buzzer volume / click / DND / sit reminder / BAM lab switch
    if (server_.hasArg("buzVol")) cfg_.buzzer_volume = static_cast<uint8_t>(constrain(server_.arg("buzVol").toInt(), 0, 8));
    if (server_.hasArg("buzClick")) {
        cfg_.buzzer_click = server_.arg("buzClick").toInt() != 0;
        cfg_.setBuzzerMask(cfg_.buzzer_click ? (cfg_.buzzerMask() | BZM_WHEEL_CLICK) : (cfg_.buzzerMask() & ~BZM_WHEEL_CLICK));
        buzzer_.setClickEnabled(cfg_.buzzer_click && cfg_.buzzerEnabled(BZM_WHEEL_CLICK));
    }
    if (server_.hasArg("buzzerMask")) {
        cfg_.setBuzzerMask(static_cast<uint16_t>(server_.arg("buzzerMask").toInt()));
        buzzer_.setClickEnabled(cfg_.buzzer_click && cfg_.buzzerEnabled(BZM_WHEEL_CLICK));
    }
    if (server_.hasArg("dndMute")) cfg_.dnd_mute = server_.arg("dndMute").toInt() != 0;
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
    if (server_.hasArg("wxDemo")) {
        cfg_.weatherDemo = static_cast<uint8_t>(constrain(server_.arg("wxDemo").toInt(), 0, 21));
    }
    if (server_.hasArg("goalMin")) {
        cfg_.pomoDailyGoalMin = static_cast<uint16_t>(constrain(server_.arg("goalMin").toInt(), 15, 600));
    }
    if (server_.hasArg("tubeFx")) {
        cfg_.tubeFxEnabled = (server_.arg("tubeFx").toInt() != 0) ? 1 : 0;
    }
    if (server_.hasArg("tubeIgn")) {
        cfg_.tubeIgniteStyle = static_cast<uint8_t>(constrain(server_.arg("tubeIgn").toInt(), 0, 3));
    }
    if (server_.hasArg("tubeSlp")) {
        cfg_.tubeSleepStyle = static_cast<uint8_t>(constrain(server_.arg("tubeSlp").toInt(), 0, 1));
    }
    if (server_.hasArg("tubeAge")) {
        cfg_.tubeAgedBallast = static_cast<uint8_t>(constrain(server_.arg("tubeAge").toInt(), 0, 2));
    }
    // FW-13 P1: tubeFxEnabled=1 no longer forces tubeIgn=0 -> 1; user may keep 0 (instant wake) freely.
    if (server_.hasArg("clock24h")) {
        cfg_.clock24h = (server_.arg("clock24h").toInt() != 0);
    }
    // FW-17C: dual-UI theme & Rhine motion settings
    if (server_.hasArg("uiTheme")) {
        const uint8_t nt = (server_.arg("uiTheme").toInt() != 0) ? 1 : 0;
        if (nt != cfg_.uiTheme && cbs_.switchUiTheme) {
            cbs_.switchUiTheme(nt); // callback persists NVS + triggers real theme transition
        } else {
            cfg_.uiTheme = nt;
        }
    }
    if (server_.hasArg("pageAnimMode")) {
        cfg_.pageAnimMode = static_cast<uint8_t>(constrain(server_.arg("pageAnimMode").toInt(), 0, 2));
    }
    if (server_.hasArg("rhineBootAnim")) {
        cfg_.rhineBootAnim = (server_.arg("rhineBootAnim").toInt() != 0);
    }
    if (server_.hasArg("wheelSwap")) {
        cfg_.wheelSwapLR = (server_.arg("wheelSwap").toInt() != 0) ? 1 : 0;
    }
    if (server_.hasArg("summaryLayout")) {
        cfg_.summaryLayout = static_cast<uint8_t>(constrain(server_.arg("summaryLayout").toInt(), 0, 2));
    }
    if (server_.hasArg("grayMode")) {
        cfg_.grayMode = (server_.arg("grayMode").toInt() != 0) ? 1 : 0;
    }
    if (server_.hasArg("bootSfxEn")) {
        cfg_.bootSfxEn = (server_.arg("bootSfxEn").toInt() != 0);
        cfg_.setBuzzerMask(cfg_.bootSfxEn ? (cfg_.buzzerMask() | BZM_TUBE_ARC) : (cfg_.buzzerMask() & ~BZM_TUBE_ARC));
    }
    if (server_.hasArg("ballastAgingEn")) {
        cfg_.ballastAgingEn = (server_.arg("ballastAgingEn").toInt() != 0);
    }
    if (server_.hasArg("ballastAgingFreq")) {
        cfg_.ballastAgingFreq = static_cast<uint8_t>(constrain(server_.arg("ballastAgingFreq").toInt(), 0, 3));
    }
    if (server_.hasArg("wakeAnimMode")) {
        cfg_.wakeAnimMode = (server_.arg("wakeAnimMode").toInt() != 0) ? 1 : 0;
    }
    if (server_.hasArg("tzMin")) {
        const int tzMin = constrain(server_.arg("tzMin").toInt(), -720, 840);
        const int32_t tzSec = static_cast<int32_t>(tzMin) * 60;
        if (tzSec != cfg_.tzOffsetSec) {
            cfg_.tzOffsetSec = tzSec;
            if (cbs_.applyTimezone) cbs_.applyTimezone();
        }
    }
    if (server_.hasArg("summaryOrder")) {
        String s = server_.arg("summaryOrder");
        uint8_t parsed[4]{};
        int cnt = 0, pos = 0;
        while (cnt < 4 && pos < static_cast<int>(s.length())) {
            int comma = s.indexOf(',', pos);
            String tok = (comma < 0) ? s.substring(pos) : s.substring(pos, comma);
            tok.trim();
            if (tok.length() == 0) break;
            parsed[cnt++] = static_cast<uint8_t>(tok.toInt());
            if (comma < 0) break;
            pos = comma + 1;
        }
        if (cnt == 4 && DeviceSettings::isValidSummaryOrder(parsed)) {
            memcpy(cfg_.summaryOrder, parsed, 4);
        }
    }
    if (server_.hasArg("pageOrder")) {
        String s = server_.arg("pageOrder");
        uint8_t parsed[8]{};
        int cnt = 0;
        int pos = 0;
        while (cnt < 8 && pos < static_cast<int>(s.length())) {
            int comma = s.indexOf(',', pos);
            String tok = (comma < 0) ? s.substring(pos) : s.substring(pos, comma);
            tok.trim();
            if (tok.length() == 0) break;
            parsed[cnt++] = static_cast<uint8_t>(tok.toInt());
            if (comma < 0) break;
            pos = comma + 1;
        }
        // FW-19: accept 5-slot order;兼容 legacy 6-slot (drop INBOX=9) and old 8-slot permutations.
        if (cnt == MAIN_APP_COUNT && DeviceSettings::isValidPageOrder(parsed)) {
            memcpy(cfg_.pageOrder, parsed, 8);
        } else if (cnt == 6 || cnt == 8) {
            uint8_t migrated[8]{};
            DeviceSettings::migratePageOrderToV4(parsed, migrated);
            if (DeviceSettings::isValidPageOrder(migrated)) memcpy(cfg_.pageOrder, migrated, 8);
        }
    }
    // V3.8.30 (NVS v14): AHT20 trim - integer native args + float aliases
    if (server_.hasArg("ahtAutoComp")) {
        cfg_.ahtAutoComp = (server_.arg("ahtAutoComp").toInt() != 0) ? 1 : 0;
    }
    if (server_.hasArg("ahtTempOffDeci")) {
        cfg_.ahtTempOffDeci = static_cast<int16_t>(
            constrain(server_.arg("ahtTempOffDeci").toInt(), -100, 100));
    } else if (server_.hasArg("ahtTempOff")) {
        const int deci = static_cast<int>(lroundf(server_.arg("ahtTempOff").toFloat() * 10.0f));
        cfg_.ahtTempOffDeci = static_cast<int16_t>(constrain(deci, -100, 100));
    }
    if (server_.hasArg("ahtRhOff")) {
        cfg_.ahtRhOffPct = static_cast<int8_t>(
            constrain(server_.arg("ahtRhOff").toInt(), -20, 20));
    }
    if (server_.hasArg("ahtSocKPermille")) {
        cfg_.ahtSocKPermille = static_cast<uint16_t>(
            constrain(server_.arg("ahtSocKPermille").toInt(), 0, 300));
    } else if (server_.hasArg("ahtSocK")) {
        const int pm = static_cast<int>(lroundf(server_.arg("ahtSocK").toFloat() * 1000.0f));
        cfg_.ahtSocKPermille = static_cast<uint16_t>(constrain(pm, 0, 300));
    }
    if (server_.hasArg("ahtBriKCent")) {
        cfg_.ahtBriKCent = static_cast<uint8_t>(
            constrain(server_.arg("ahtBriKCent").toInt(), 0, 50));
    } else if (server_.hasArg("ahtBriK")) {
        const int cent = static_cast<int>(lroundf(server_.arg("ahtBriK").toFloat() * 100.0f));
        cfg_.ahtBriKCent = static_cast<uint8_t>(constrain(cent, 0, 50));
    }
    // #FW-46: full Wi-Fi + weather field parity with handleUsbSetKv() + instant cache invalidation & refetch!
    bool wxChangedHttp = false;
    bool wxCityChangedHttp = false;
    bool wxGotCoordsHttp = false;
    bool wxGotLocIdHttp = false;
    if (server_.hasArg("wxCity") || server_.hasArg("city")) {
        String c = server_.hasArg("wxCity") ? server_.arg("wxCity") : server_.arg("city");
        c.trim();
        if (c.length() > 0) {
            if (strncmp(cfg_.weatherCity, c.c_str(), sizeof(cfg_.weatherCity) - 1) != 0) wxCityChangedHttp = true;
            memset(cfg_.weatherCity, 0, sizeof(cfg_.weatherCity));
            strncpy(cfg_.weatherCity, c.c_str(), sizeof(cfg_.weatherCity) - 1);
            wxChangedHttp = true;
        }
    }
    if (server_.hasArg("lat")) {
        const float v = server_.arg("lat").toFloat();
        if (isfinite(v) && v >= -90.0f && v <= 90.0f) {
            cfg_.weatherLat = v;
            wxGotCoordsHttp = true;
            wxChangedHttp = true;
        }
    }
    if (server_.hasArg("lon")) {
        const float v = server_.arg("lon").toFloat();
        if (isfinite(v) && v >= -180.0f && v <= 180.0f) {
            cfg_.weatherLon = v;
            wxGotCoordsHttp = true;
            wxChangedHttp = true;
        }
    }
    if (server_.hasArg("wxSource") || server_.hasArg("wxSrc")) {
        const String s = server_.hasArg("wxSource") ? server_.arg("wxSource") : server_.arg("wxSrc");
        cfg_.weatherSource = (s.toInt() != 0) ? 1 : 0;
        wxChangedHttp = true;
    }
    if (server_.hasArg("qwHost")) {
        char cleanHost[sizeof(cfg_.qweatherHost)]{};
        if (sanitizeQweatherHost(server_.arg("qwHost"), cleanHost, sizeof(cleanHost))) {
            memset(cfg_.qweatherHost, 0, sizeof(cfg_.qweatherHost));
            strncpy(cfg_.qweatherHost, cleanHost, sizeof(cfg_.qweatherHost) - 1);
            wxChangedHttp = true;
        }
    }
    if (server_.hasArg("qwKey")) {
        String k = server_.arg("qwKey");
        k.trim();
        if (k.length() > 0) {
            memset(cfg_.qweatherKey, 0, sizeof(cfg_.qweatherKey));
            strncpy(cfg_.qweatherKey, k.c_str(), sizeof(cfg_.qweatherKey) - 1);
            wxChangedHttp = true;
        }
    }
    if (server_.hasArg("qwLocId") || server_.hasArg("locId")) {
        String lid = server_.hasArg("qwLocId") ? server_.arg("qwLocId") : server_.arg("locId");
        lid.trim();
        memset(cfg_.qweatherLocId, 0, sizeof(cfg_.qweatherLocId));
        strncpy(cfg_.qweatherLocId, lid.c_str(), sizeof(cfg_.qweatherLocId) - 1);
        wxGotLocIdHttp = true;
        wxChangedHttp = true;
    }
    if (server_.hasArg("wxRefresh") && server_.arg("wxRefresh").toInt() != 0) {
        wxChangedHttp = true;
    }
    if (wxCityChangedHttp && !wxGotLocIdHttp) {
        cfg_.qweatherLocId[0] = '\0';
    }
    char oldHttpSsid[sizeof(cfg_.wifiSsid)]{};
    char oldHttpPass[sizeof(cfg_.wifiPass)]{};
    strncpy(oldHttpSsid, cfg_.wifiSsid, sizeof(oldHttpSsid) - 1);
    strncpy(oldHttpPass, cfg_.wifiPass, sizeof(oldHttpPass) - 1);
    bool wifiHttpChanged = false;
    if (server_.hasArg("wifiSsid") || server_.hasArg("ssid")) {
        String s = server_.hasArg("wifiSsid") ? server_.arg("wifiSsid") : server_.arg("ssid");
        s.trim();
        if (s.length() > 0) {
            memset(cfg_.wifiSsid, 0, sizeof(cfg_.wifiSsid));
            strncpy(cfg_.wifiSsid, s.c_str(), sizeof(cfg_.wifiSsid) - 1);
            wifiHttpChanged = true;
        }
    }
    if (server_.hasArg("wifiPass") || server_.hasArg("pass")) {
        String p = server_.hasArg("wifiPass") ? server_.arg("wifiPass") : server_.arg("pass");
        if (p.length() > 0) {
            memset(cfg_.wifiPass, 0, sizeof(cfg_.wifiPass));
            strncpy(cfg_.wifiPass, p.c_str(), sizeof(cfg_.wifiPass) - 1);
            wifiHttpChanged = true;
        }
    }
    if (cbs_.setManualBrightness && (pushManualB || (autoBWas && !cfg_.autoBrightness))) {
        cbs_.setManualBrightness(pushManualB ? manualBVal : cfg_.vfd_brightness);
    } else if (cbs_.saveSettings) {
        cbs_.saveSettings();
    }
    if (wxChangedHttp) {
        invalidateAndRefreshWeather(wxCityChangedHttp && !wxGotCoordsHttp && cfg_.qweatherLocId[0] == '\0');
    }
    if (wifiHttpChanged && (strcmp(cfg_.wifiSsid, oldHttpSsid) != 0 || strcmp(cfg_.wifiPass, oldHttpPass) != 0)) {
        server_.send(200, "text/plain", "REBOOTING");
        uint32_t atMs = millis() + 900UL;
        if (atMs == 0) atMs = 1UL;
        pendingRebootAtMs_ = atMs;
        return;
    }
    server_.send(200, "text/plain", "SAVED");
}

void WebPortal::handleWifiScan() {
    buzzer_.stop(); // FW-13 P0: silence buzzer before blocking WiFi.scanNetworks()
    if (wifiConnecting_) {
        WiFi.disconnect(false, false);
        wifiConnecting_ = false;
    }
    if (WiFi.getMode() == WIFI_AP) {
        WiFi.setAutoReconnect(false);
        WiFi.mode(WIFI_AP_STA);
        delay(30);
    }
    const int n = WiFi.scanNetworks(false, false, false, 180);
    struct ApItem {
        String ssid;
        int32_t rssi;
        uint8_t enc;
    };
    std::vector<ApItem> items;
    if (n > 0) {
        items.reserve(static_cast<size_t>(n > 24 ? 24 : n));
        for (int i = 0; i < n; ++i) {
            String s = WiFi.SSID(i);
            if (s.length() == 0) continue;
            const int32_t rssi = WiFi.RSSI(i);
            const uint8_t enc = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN) ? 0 : 1;
            bool dup = false;
            for (auto& it : items) {
                if (it.ssid == s) {
                    if (rssi > it.rssi) {
                        it.rssi = rssi;
                        it.enc = enc;
                    }
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                items.push_back({s, rssi, enc});
            }
        }
    }
    WiFi.scanDelete();

    for (size_t i = 1; i < items.size(); ++i) {
        ApItem cur = items[i];
        size_t j = i;
        while (j > 0 && items[j - 1].rssi < cur.rssi) {
            items[j] = items[j - 1];
            --j;
        }
        items[j] = cur;
    }
    const size_t lim = (items.size() > 12) ? 12 : items.size();
    String out;
    out.reserve(lim * 56 + 8);
    out += "[";
    for (size_t i = 0; i < lim; ++i) {
        if (i > 0) out += ",";
        out += "{\"ssid\":\"" + jsonEscape(items[i].ssid.c_str()) + "\""
               + ",\"rssi\":" + String(items[i].rssi)
               + ",\"enc\":" + String(items[i].enc) + "}";
    }
    out += "]";
    server_.sendHeader("Cache-Control", "no-store");
    server_.send(200, "application/json; charset=utf-8", out);
}

void WebPortal::handleWifi() {
    char oldSsid[sizeof(cfg_.wifiSsid)]{};
    char oldPass[sizeof(cfg_.wifiPass)]{};
    memcpy(oldSsid, cfg_.wifiSsid, sizeof(oldSsid));
    memcpy(oldPass, cfg_.wifiPass, sizeof(oldPass));
    const bool wasAp = snap_.apMode;

    if (server_.hasArg("ssid")) {
        String s = server_.arg("ssid");
        s.trim();
        memset(cfg_.wifiSsid, 0, sizeof(cfg_.wifiSsid));
        strncpy(cfg_.wifiSsid, s.c_str(), sizeof(cfg_.wifiSsid) - 1);
        cfg_.wifiSsid[sizeof(cfg_.wifiSsid) - 1] = '\0';
    }
    if (server_.hasArg("pass")) {
        const String p = server_.arg("pass");
        if (p.length() > 0 || (wasAp && strcmp(cfg_.wifiSsid, oldSsid) != 0)) {
            memset(cfg_.wifiPass, 0, sizeof(cfg_.wifiPass));
            strncpy(cfg_.wifiPass, p.c_str(), sizeof(cfg_.wifiPass) - 1);
            cfg_.wifiPass[sizeof(cfg_.wifiPass) - 1] = '\0';
        }
    }
    if (server_.hasArg("ntp")) {
        String n = server_.arg("ntp");
        n.trim();
        if (n.length() > 0) {
            memset(cfg_.ntpServer, 0, sizeof(cfg_.ntpServer));
            strncpy(cfg_.ntpServer, n.c_str(), sizeof(cfg_.ntpServer) - 1);
            cfg_.ntpServer[sizeof(cfg_.ntpServer) - 1] = '\0';
        }
    }
    if (server_.hasArg("tzH")) {
        // FW-13 P1: float hours support half-hour timezones (e.g. +5.5, +9.5)
        const float tzH = constrain(server_.arg("tzH").toFloat(), -12.0f, 14.0f);
        cfg_.tzOffsetSec = static_cast<int32_t>(lroundf(tzH * 3600.0f));
        if (cbs_.applyTimezone) cbs_.applyTimezone();
    }
    if (cbs_.saveSettings) cbs_.saveSettings();

    const bool ssidChanged = (strcmp(cfg_.wifiSsid, oldSsid) != 0);
    const bool passChanged = (strcmp(cfg_.wifiPass, oldPass) != 0);
    const bool needReboot  = wasAp || ssidChanged || passChanged;

    server_.sendHeader("Cache-Control", "no-store");
    if (needReboot) {
        server_.send(200, "text/plain; charset=utf-8", "REBOOTING");
        server_.client().flush();
        uint32_t atMs = millis() + 900UL;   // ~1 s after REBOOTING -> clean reboot to connect STA
        if (atMs == 0) atMs = 1UL;
        pendingRebootAtMs_ = atMs;
    } else {
        server_.send(200, "text/plain; charset=utf-8", "SAVED");
    }
}

void WebPortal::handleOta() {
    const bool enable = server_.hasArg("enable") && (server_.arg("enable").toInt() != 0);
    if (enable && snap_.wifiConnected) {
        if (!otaStarted_) {
            ArduinoOTA.setHostname(cfg_.hostname[0] ? cfg_.hostname : "vfd");
            ArduinoOTA.setPassword("vfd12345");
            ArduinoOTA.begin();
            otaStarted_ = true;
        }
        otaArmed_ = true;
        otaArmUntilMs_ = millis() + OTA_ARM_WINDOW_MS;
        Serial.println("[OTA] Armed for 10 minutes (password protected)");
        server_.send(200, "text/plain", "ARMED");
    } else {
        if (otaStarted_) {
            ArduinoOTA.end();
            otaStarted_ = false;
        }
        otaArmed_ = false;
        Serial.println("[OTA] Disarmed");
        server_.send(200, "text/plain", "DISARMED");
    }
}

void WebPortal::handleTodo() {
    const String act = server_.arg("act");
    if (act == "add") {
        String txt = server_.arg("text");
        txt.trim();
        uint8_t hh = 255, mm = 0;
        String tm = server_.arg("time");
        tm.trim();
        int col = tm.indexOf(':');
        if (col > 0) {
            int h = tm.substring(0, col).toInt();
            int m = tm.substring(col + 1).toInt();
            if (h >= 0 && h <= 23 && m >= 0 && m <= 59) {
                hh = static_cast<uint8_t>(h);
                mm = static_cast<uint8_t>(m);
            }
        }
        const bool rep = server_.hasArg("rep") && (server_.arg("rep").toInt() != 0);
        const bool ok = store_.addTodo(txt.c_str(), hh, mm, rep, snap_);
        server_.send(ok ? 200 : 400, "text/plain", ok ? "ADDED" : "ERR");
        return;
    }
    if (act == "toggle") {
        const uint16_t id = static_cast<uint16_t>(server_.arg("id").toInt());
        const bool ok = store_.toggleTodo(id, snap_);
        server_.send(ok ? 200 : 404, "text/plain", ok ? "TOGGLED" : "NOT_FOUND");
        return;
    }
    if (act == "del") {
        const uint16_t id = static_cast<uint16_t>(server_.arg("id").toInt());
        const bool ok = store_.deleteTodo(id, snap_);
        server_.send(ok ? 200 : 404, "text/plain", ok ? "DELETED" : "NOT_FOUND");
        return;
    }
    if (act == "test" && cbs_.triggerAlert) {
        String txt = server_.arg("text");
        txt.trim();
        if (txt.length() == 0) txt = (cfg_.language == 1) ? "定时提醒测试" : "TODO ALERT TEST";
        char banner[96];
        snprintf(banner, sizeof(banner), "%s %02u:%02u %s",
                 (cfg_.language == 1) ? "提醒" : "TODO",
                 static_cast<unsigned>(snap_.hour),
                 static_cast<unsigned>(snap_.minute),
                 txt.c_str());
        cbs_.triggerAlert(banner);
        server_.send(200, "text/plain", "ALERTED");
        return;
    }
    server_.send(400, "text/plain", "BAD_ACT");
}

void WebPortal::handleMedia() {
    const String act = server_.arg("act");
    if (act == "play" || act == "prev" || act == "next") {
        uint8_t cmd = 1;
        if (act == "prev") cmd = 2;
        else if (act == "next") cmd = 3;
        const bool ok = cbs_.sendMediaCmd ? cbs_.sendMediaCmd(cmd) : false;
        server_.send(200, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false,\"err\":\"no_peer\"}");
        return;
    }
    if (act == "demo" && cbs_.injectDemoMedia) {
        String t = server_.hasArg("title") ? server_.arg("title") : String("贵方观测日和");
        String a = server_.hasArg("artist") ? server_.arg("artist") : String("7co");
        const bool playing = server_.hasArg("playing") ? (server_.arg("playing").toInt() != 0) : true;
        const uint16_t pos = static_cast<uint16_t>(constrain(server_.hasArg("pos") ? server_.arg("pos").toInt() : 82, 0, 3599));
        const uint16_t dur = static_cast<uint16_t>(constrain(server_.hasArg("dur") ? server_.arg("dur").toInt() : 234, 1, 3599));
        cbs_.injectDemoMedia(t.c_str(), a.c_str(), playing, pos, dur);
        server_.send(200, "text/plain", "OK");
        return;
    }
    server_.send(400, "text/plain", "BAD_ACT");
}

// ============================================================================
// FW-06 new HTTP APIs: notification inbox, custom cards, virtual SW2,
// buzzer audition, LD2410D radar configuration.
// ============================================================================
static bool portalReqField(WebServer& srv, const char* key, String& out) {
    if (srv.hasArg(key)) { out = srv.arg(key); return true; }
    if (!srv.hasArg("plain")) return false;
    const String body = srv.arg("plain");
    const String pat = String("\"") + key + "\"";
    int p = body.indexOf(pat);
    if (p < 0) return false;
    p += pat.length();
    const int len = static_cast<int>(body.length());
    while (p < len && (body[p] == ' ' || body[p] == '\t' || body[p] == '\r' || body[p] == '\n')) p++;
    if (p >= len || body[p] != ':') return false;
    p++;
    while (p < len && (body[p] == ' ' || body[p] == '\t' || body[p] == '\r' || body[p] == '\n')) p++;
    if (p >= len) return false;
    if (body[p] == '"') {
        p++;
        String v;
        while (p < len) {
            char c = body[p++];
            if (c == '\\' && p < len) {
                const char n = body[p++];
                if (n == 'n') v += '\n';
                else if (n == 'r') v += '\r';
                else if (n == 't') v += '\t';
                else v += n;
            } else if (c == '"') break;
            else v += c;
        }
        out = v;
        return true;
    }
    int e = p;
    while (e < len && body[e] != ',' && body[e] != '}' && body[e] != ']' && body[e] != ' ' && body[e] != '\r' && body[e] != '\n') e++;
    out = body.substring(p, e);
    return true;
}

void WebPortal::handleNotifyList() {
    NotificationInbox& ib = notificationInbox();
    String j;
    j.reserve(1800);
    j += "{\"unread\":" + String(static_cast<unsigned>(ib.unreadCount()));
    j += ",\"count\":" + String(static_cast<unsigned>(ib.count()));
    j += ",\"items\":[";
    bool first = true;
    for (uint8_t i = 0; i < ib.count(); ++i) {
        const NotificationItem* it = ib.itemNewest(i);
        if (!it) continue;
        if (!first) j += ',';
        first = false;
        j += "{\"id\":" + String(it->id);
        j += ",\"source\":\"" + jsonEscape(it->source) + "\"";
        j += ",\"title\":\"" + jsonEscape(it->title) + "\"";
        j += ",\"body\":\"" + jsonEscape(it->body) + "\"";
        j += ",\"time\":\"" + jsonEscape(it->timeStr) + "\"";
        j += ",\"priority\":" + String(static_cast<unsigned>(it->priority));
        j += ",\"unread\":" + String(it->unread ? "true" : "false");
        j += ",\"melody\":" + String(static_cast<unsigned>(it->melodyId)) + "}";
    }
    j += "]}";
    server_.sendHeader("Cache-Control", "no-store");
    server_.send(200, "application/json; charset=utf-8", j);
}

void WebPortal::handleNotifyPost() {
    String source, title, body, timeStr, prioStr, melodyStr;
    portalReqField(server_, "source", source);
    portalReqField(server_, "title", title);
    portalReqField(server_, "body", body);
    portalReqField(server_, "time", timeStr);
    portalReqField(server_, "priority", prioStr);
    portalReqField(server_, "melody", melodyStr);
    // FW-13 P1: sanitize < 0x20 / 0x7F control characters in multiline notifications -> spaces
    auto sanitizeNotify = [](String& s) {
        String out;
        out.reserve(s.length());
        for (size_t i = 0; i < s.length(); ++i) {
            const uint8_t c = static_cast<uint8_t>(s[i]);
            if (c < 0x20u || c == 0x7Fu) {
                if (out.length() > 0 && out[out.length() - 1] != ' ') out += ' ';
            } else {
                out += static_cast<char>(c);
            }
        }
        s = out;
        s.trim();
    };
    sanitizeNotify(source);
    sanitizeNotify(title);
    sanitizeNotify(body);
    timeStr.trim();
    if (title.length() == 0 && body.length() == 0) {
        server_.send(400, "application/json", "{\"ok\":false,\"err\":\"empty_title_or_body\"}");
        return;
    }
    if (source.length() == 0) source = "WEBUI";
    // UTF-8-safe tail trimming (never cut a Chinese codepoint in half)
    if (title.length() > 47) { char b47[48]; memcpy(b47, title.c_str(), 47); b47[47] = '\0'; trimUtf8Tail(b47); title = b47; }
    if (body.length() > 95) { char b95[96]; memcpy(b95, body.c_str(), 95); b95[95] = '\0'; trimUtf8Tail(b95); body = b95; }
    if (source.length() > 15) { char b15[16]; memcpy(b15, source.c_str(), 15); b15[15] = '\0'; trimUtf8Tail(b15); source = b15; }
    if (timeStr.length() == 0) {
        char tb[12];
        snprintf(tb, sizeof(tb), "%02u:%02u", static_cast<unsigned>(snap_.hour % 24u), static_cast<unsigned>(snap_.minute % 60u));
        timeStr = tb;
    }
    const uint8_t prio = (prioStr.length() > 0) ? static_cast<uint8_t>(constrain(prioStr.toInt(), 0, 1)) : 0;
    const uint8_t melody = (melodyStr.length() > 0) ? static_cast<uint8_t>(constrain(melodyStr.toInt(), 0, 3)) : 0;
    const uint16_t id = notificationInbox().pushNotification(source.c_str(), title.c_str(), body.c_str(),
                                                             timeStr.c_str(), prio, melody);
    if (prio >= 1) {
        // Main loop detects the new high-priority popup next pass: wakes panel, hardware
        // invert flash (0x80 via gVfd.setInvert), plays melody and draws full-screen inverse popup.
    } else {
        if (cbs_.showBanner) {
            const String msg = (title.length() > 0) ? title : body;
            cbs_.showBanner(msg.c_str());
        }
        if (!cfg_.dnd_mute) {
            // FW-13 P1: priority-0 notifications honor melody id exactly like main high-priority path
            switch (melody) {
                case 1: if (cfg_.buzzerEnabled(BZM_NOTIFY))   buzzer_.playAiDone(); break;
                case 2: if (cfg_.buzzerEnabled(BZM_POMODORO)) buzzer_.playPomodoroWin(); break;
                case 3: if (cfg_.buzzerEnabled(BZM_REMINDER)) buzzer_.playSitReminder(); break;
                default: if (cfg_.buzzerEnabled(BZM_NOTIFY))  buzzer_.playMessage(); break;
            }
        }
    }
    String out = String("{\"ok\":true,\"id\":") + String(id) +
                 ",\"unread\":" + String(static_cast<unsigned>(notificationInbox().unreadCount())) +
                 ",\"priority\":" + String(static_cast<unsigned>(prio)) + "}";
    server_.send(200, "application/json", out);
}

void WebPortal::handleNotifyRead() {
    NotificationInbox& ib = notificationInbox();
    String allStr, idStr, idxStr;
    bool ok = true;
    if (portalReqField(server_, "all", allStr) && allStr.length() > 0 && allStr.toInt() != 0) {
        ib.markAllRead();
    } else if (portalReqField(server_, "id", idStr) && idStr.length() > 0) {
        const uint16_t id = static_cast<uint16_t>(idStr.toInt());
        bool found = false;
        for (uint8_t i = 0; i < ib.count(); ++i) {
            const NotificationItem* it = ib.itemNewest(i);
            if (it && it->id == id) { ib.markRead(i); found = true; break; }
        }
        ok = found;
    } else if (portalReqField(server_, "index", idxStr) && idxStr.length() > 0) {
        ok = ib.markRead(static_cast<uint8_t>(constrain(idxStr.toInt(), 0, 15)));
    } else {
        ib.markAllRead();
    }
    String out = String("{\"ok\":") + (ok ? "true" : "false") +
                 ",\"unread\":" + String(static_cast<unsigned>(ib.unreadCount())) + "}";
    server_.send(ok ? 200 : 404, "application/json", out);
}

void WebPortal::handleCards() {
    CustomCardStore& cs = customCardStore();
    cs.begin();
    String j = "[";
    for (uint8_t i = 0; i < CustomCardStore::SLOTS; ++i) {
        const CustomCardSlot& c = cs.slot(i);
        if (i) j += ',';
        j += "{\"slot\":" + String(static_cast<unsigned>(i));
        j += ",\"title\":\"" + jsonEscape(c.title) + "\"";
        j += ",\"value\":\"" + jsonEscape(c.value) + "\"";
        j += ",\"sub\":\"" + jsonEscape(c.sub) + "\"";
        j += ",\"badge\":\"" + jsonEscape(c.badge) + "\"";
        j += ",\"used\":" + String(c.used ? "true" : "false") + "}";
    }
    j += "]";
    server_.sendHeader("Cache-Control", "no-store");
    server_.send(200, "application/json; charset=utf-8", j);
}

void WebPortal::handleCardPost(uint8_t forcedSlot) {
    String slotStr, title, value, sub, badge;
    int slot = (forcedSlot < CustomCardStore::SLOTS) ? static_cast<int>(forcedSlot) : -1;
    if (slot < 0 && portalReqField(server_, "slot", slotStr) && slotStr.length() > 0) {
        slot = slotStr.toInt();
    }
    if (slot < 0 || slot >= static_cast<int>(CustomCardStore::SLOTS)) {
        server_.send(400, "application/json", "{\"ok\":false,\"err\":\"bad_slot\"}");
        return;
    }
    portalReqField(server_, "title", title);
    portalReqField(server_, "value", value);
    portalReqField(server_, "sub", sub);
    portalReqField(server_, "badge", badge);
    const bool ok = customCardStore().setCardSlot(static_cast<uint8_t>(slot), title.c_str(), value.c_str(), sub.c_str(), badge.c_str());
    const String out = String("{\"ok\":") + (ok ? "true" : "false") + ",\"slot\":" + String(slot) + "}";
    server_.send(ok ? 200 : 500, "application/json", out);
}

void WebPortal::handleInputSw2() {
    String ev;
    portalReqField(server_, "event", ev);
    ev.toLowerCase();
    uint8_t code = 0;
    if (ev == "double" || ev == "dbl" || ev == "1") code = 1;
    else if (ev == "long" || ev == "hold" || ev == "2") code = 2;
    if (cbs_.injectSw2) cbs_.injectSw2(code);
    const char* name = (code == 1) ? "double" : ((code == 2) ? "long" : "single");
    server_.send(200, "application/json", String("{\"ok\":true,\"event\":\"") + name + "\"}");
}

void WebPortal::handleWxDemo() {
    String mode = server_.hasArg("mode") ? server_.arg("mode")
                : (server_.hasArg("cmd") ? server_.arg("cmd") : "");
    mode.trim();
    if (mode.length() == 0) {
        String out = "{\"ok\":true,\"wxDemoKey\":\"";
        out += (cbs_.getWxDemoKey ? cbs_.getWxDemoKey() : "off");
        out += "\"}";
        server_.send(200, "application/json", out);
        return;
    }
    if (cbs_.setWxDemo) cbs_.setWxDemo(mode.c_str());
    String out = "{\"ok\":true,\"wxDemoKey\":\"";
    out += (cbs_.getWxDemoKey ? cbs_.getWxDemoKey() : mode.c_str());
    out += "\"}";
    server_.send(200, "application/json", out);
}

void WebPortal::handleBuzzerTest() {
    String kind;
    portalReqField(server_, "kind", kind);
    kind.toLowerCase();
    if (kind.length() == 0) kind = "level";
    if (kind == "chord" || kind == "0") buzzer_.playBootChord();
    else if (kind == "pomo" || kind == "1") buzzer_.playPomodoroWin();
    else if (kind == "msg" || kind == "2") buzzer_.playMessage();
    else if (kind == "ai" || kind == "3") buzzer_.playAiDone();
    else if (kind == "sit" || kind == "4") buzzer_.playSitReminder();
    else if (kind == "level" || kind == "5") buzzer_.playLevelPreview();
    else {
        const int idx = kind.toInt();
        if (idx <= 0) buzzer_.playLevelPreview();
        else buzzer_.playBoxTune(static_cast<uint8_t>((idx - 1) % Buzzer::BOX_TUNE_COUNT));
    }
    server_.send(200, "application/json", String("{\"ok\":true,\"kind\":\"") + kind + "\"}");
}

void WebPortal::handleRadarConfig() {
    const bool isGet = (server_.method() == HTTP_GET);
    int err = 0;
    bool queued = false;
    bool didMax = false;
    String vM, vCm, vDm, vd;
    const bool hasM = portalReqField(server_, "maxDistM", vM);
    const bool hasCm = portalReqField(server_, "maxDistCm", vCm);
    const bool hasDm = portalReqField(server_, "maxDistDm", vDm);
    if (hasM || hasCm || hasDm) {
        int dm = 40;
        if (hasM) {
            const float m = vM.toFloat();
            if (!isfinite(m) || m < 0.7f || m > 10.0f) err = 1;
            else dm = static_cast<int>(lroundf(m * 10.0f));
        } else if (hasCm) {
            dm = (vCm.toInt() + 5) / 10;
        } else {
            dm = vDm.toInt();
        }
        if (err == 0) {
            dm = constrain(dm, 7, 100);
            uint16_t dis = 0;
            if (portalReqField(server_, "disappearSec", vd) && vd.length() > 0) {
                dis = static_cast<uint16_t>(constrain(vd.toInt(), 0, 65535));
            }
            if (!radar_.setMaxDistanceDm(static_cast<uint8_t>(dm), dis, false)) {
                err = 2;
            } else {
                queued = true;
                didMax = true;
                cfg_.radarMaxDistCm = static_cast<uint16_t>(dm * 10);
                if (cbs_.noteRadarAppliedMax) cbs_.noteRadarAppliedMax(cfg_.radarMaxDistCm);
                if (cbs_.saveSettings) cbs_.saveSettings();
            }
        }
    }
    if (!didMax && portalReqField(server_, "disappearSec", vd) && vd.length() > 0) {
        const uint16_t dis = static_cast<uint16_t>(constrain(vd.toInt(), 0, 65535));
        int dm = (cfg_.radarMaxDistCm > 0) ? ((cfg_.radarMaxDistCm + 5) / 10) : 40;
        dm = constrain(dm, 7, 100);
        if (!radar_.setMaxDistanceDm(static_cast<uint8_t>(dm), dis, false)) err = 2;
        else queued = true;
    }
    String ve;
    if (portalReqField(server_, "engineering", ve) && ve.length() > 0) {
        const bool on = (ve == "on" || ve == "true" || ve.toInt() != 0);
        if (!radar_.setEngineeringMode(on)) err = 2;
        else queued = true;
    }
    if (portalReqField(server_, "autoGain", ve) && ve.toInt() != 0) {
        if (!radar_.runAutoGain()) err = 2;
        else queued = true;
    }
    if (portalReqField(server_, "autoThresh", ve) && ve.toInt() != 0) {
        if (!radar_.startAutoThreshold()) err = 2;
        else queued = true;
    }
    if (portalReqField(server_, "query", ve) && ve.toInt() != 0) {
        if (!radar_.queryAutoThresholdProgress()) err = 2;
        else queued = true;
    }
    if (portalReqField(server_, "save", ve) && ve.toInt() != 0) {
        if (!radar_.saveParams()) err = 2;
        else queued = true;
    }
    if (!isGet && err == 0 && !queued) err = 3;
    String j = String("{\"ok\":") + (err == 0 ? "true" : "false");
    j += ",\"queued\":" + String(queued ? "true" : "false");
    j += ",\"busy\":" + String(radar_.configBusy() ? "true" : "false");
    j += ",\"lastOk\":" + String(radar_.lastConfigOk() ? "true" : "false");
    j += ",\"autoPct\":" + String(static_cast<unsigned>(radar_.autoThresholdPct()));
    j += ",\"proto\":" + String(static_cast<unsigned>(radar_.currentProto()));
    j += ",\"maxCm\":" + String(cfg_.radarMaxDistCm);
    j += ",\"err\":" + String(err) + "}";
    server_.send((isGet || err == 0) ? 200 : 400, "application/json", j);
}

void WebPortal::handleFontUploadData() {
    static constexpr size_t MAX_FONT_BYTES = 700UL * 1024UL; // P1-10: cap at 700 KB (max valid F10B <= 660 KB)
    HTTPUpload& up = server_.upload();
    if (up.status == UPLOAD_FILE_START) {
        if (fontUpFile_) fontUpFile_.close();
        fontUpOk_ = false;
        fontUpBytes_ = 0;
        if (!sd_.isMounted()) return;
        if (!LittleFS.exists("/fonts")) LittleFS.mkdir("/fonts");
        if (LittleFS.exists("/fonts/cn10_gb2312.tmp")) LittleFS.remove("/fonts/cn10_gb2312.tmp");
        fontUpFile_ = LittleFS.open("/fonts/cn10_gb2312.tmp", FILE_WRITE);
        fontUpOk_ = static_cast<bool>(fontUpFile_);
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (fontUpOk_ && fontUpFile_) {
            if (fontUpBytes_ + up.currentSize > MAX_FONT_BYTES ||
                fontUpFile_.write(up.buf, up.currentSize) != up.currentSize) {
                fontUpOk_ = false;
            } else {
                fontUpBytes_ += up.currentSize;
            }
        }
    } else if (up.status == UPLOAD_FILE_END) {
        if (fontUpFile_) fontUpFile_.close();
    } else if (up.status == UPLOAD_FILE_ABORTED) {
        if (fontUpFile_) fontUpFile_.close();
        if (LittleFS.exists("/fonts/cn10_gb2312.tmp")) LittleFS.remove("/fonts/cn10_gb2312.tmp");
        fontUpOk_ = false;
    }
}

void WebPortal::handleFontUploadDone() {
    const bool okWrite = fontUpOk_;
    fontUpOk_ = false;
    if (!sd_.isMounted()) {
        server_.send(500, "text/plain", "LittleFS not mounted");
        return;
    }
    // P1-10: Validate F10B header & size in .tmp BEFORE touching the working /fonts/cn10_gb2312.bin!
    bool validHdr = false;
    if (okWrite && LittleFS.exists("/fonts/cn10_gb2312.tmp")) {
        File chk = LittleFS.open("/fonts/cn10_gb2312.tmp", FILE_READ);
        if (chk) {
            uint8_t hdr[8]{};
            if (chk.read(hdr, 8) == 8 && hdr[0] == 'F' && hdr[1] == '1' && hdr[2] == '0' && hdr[3] == 'B') {
                const uint32_t cnt = static_cast<uint32_t>(hdr[4]) | (static_cast<uint32_t>(hdr[5]) << 8) |
                                     (static_cast<uint32_t>(hdr[6]) << 16) | (static_cast<uint32_t>(hdr[7]) << 24);
                validHdr = (cnt >= 1 && cnt <= 30000 && chk.size() >= (8UL + cnt * 22UL));
            }
            chk.close();
        }
    }
    if (validHdr) {
        store_.closeFontForUpload();
        if (LittleFS.exists("/fonts/cn10_gb2312.bin")) LittleFS.remove("/fonts/cn10_gb2312.bin");
        const bool moved = LittleFS.rename("/fonts/cn10_gb2312.tmp", "/fonts/cn10_gb2312.bin");
        if (moved && store_.reloadFont(snap_)) {
            server_.send(200, "text/plain", String("LittleFS Font Ready: ") + String(store_.fontGlyphCount()) + " glyphs!");
            return;
        }
    }
    if (LittleFS.exists("/fonts/cn10_gb2312.tmp")) LittleFS.remove("/fonts/cn10_gb2312.tmp");
    server_.send(500, "text/plain", "Font upload failed or invalid F10B header (existing font preserved)");
}

void WebPortal::handleUploadData() {
    static constexpr const char* VIDEO_TMP_PATH = "/video/_upload.tmp";
    static constexpr size_t MAX_VIDEO_BYTES = 32UL * 1024UL * 1024UL; // Cap at 32 MB to protect 128MB SD NAND
    HTTPUpload& up = server_.upload();
    if (up.status == UPLOAD_FILE_START) {
        if (uploadFile_) uploadFile_.close();
        uploadOk_ = false;
        uploadBytes_ = 0;
        reopenClipAfterUpload_ = false;
        if (!sd_.isMounted()) return;
        String cleanName;
        if (!sanitizeUploadFilename(up.filename, cleanName)) return;
        uploadPath_ = String("/video/") + cleanName;
        if (!isValidClipPath(uploadPath_.c_str())) return;

        // Release open SD file handle in AppBadApple while writing SD; existing clip stays intact until verified!
        if (badApple_.isPlayingFile()) {
            reopenClipAfterUpload_ = true;
            reopenClipPath_ = badApple_.activeClipPath();
            badApple_.onExit();
        }
        if (!LittleFS.exists("/video")) LittleFS.mkdir("/video");
        if (LittleFS.exists(VIDEO_TMP_PATH)) LittleFS.remove(VIDEO_TMP_PATH);
        uploadFile_ = LittleFS.open(VIDEO_TMP_PATH, FILE_WRITE);
        uploadOk_ = static_cast<bool>(uploadFile_);
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (uploadOk_ && uploadFile_) {
            if (uploadBytes_ + up.currentSize > MAX_VIDEO_BYTES ||
                uploadFile_.write(up.buf, up.currentSize) != up.currentSize) {
                uploadOk_ = false;
            } else {
                uploadBytes_ += up.currentSize;
            }
        }
    } else if (up.status == UPLOAD_FILE_END) {
        if (uploadFile_) uploadFile_.close();
    } else if (up.status == UPLOAD_FILE_ABORTED) {
        if (uploadFile_) uploadFile_.close();
        if (LittleFS.exists(VIDEO_TMP_PATH)) {
            LittleFS.remove(VIDEO_TMP_PATH);
        }
        uploadOk_ = false;
        if (reopenClipAfterUpload_ && cbs_.getApp && cbs_.getApp() == AppId::BADAPPLE) {
            if (reopenClipPath_.length() > 0) badApple_.openClip(reopenClipPath_.c_str());
        }
        reopenClipAfterUpload_ = false;
    }
}

void WebPortal::handleUploadDone() {
    static constexpr const char* VIDEO_TMP_PATH = "/video/_upload.tmp";
    const bool okWrite = uploadOk_;
    uploadOk_ = false;
    if (!sd_.isMounted()) {
        reopenClipAfterUpload_ = false;
        server_.send(500, "text/plain", "LittleFS not mounted");
        return;
    }
    // Validate 32-byte VfdvHeader in .tmp BEFORE touching any existing target clip!
    bool validVfdv = false;
    if (okWrite && uploadPath_.length() > 0 && LittleFS.exists(VIDEO_TMP_PATH)) {
        File chk = LittleFS.open(VIDEO_TMP_PATH, FILE_READ);
        if (chk) {
            VfdvHeader hdr{};
            if (chk.read(reinterpret_cast<uint8_t*>(&hdr), sizeof(hdr)) == sizeof(hdr) &&
                memcmp(hdr.magic, "VFDV", 4) == 0 &&
                (hdr.version == 1 || (hdr.version == 2 && (hdr.flags & VFDV_FLAG_GRAY4) != 0)) &&
                hdr.width == BoardPins::VFD_WIDTH &&
                hdr.height == BoardPins::VFD_HEIGHT &&
                hdr.fpsNum != 0 && hdr.fpsDen != 0 && hdr.frameCount != 0) {
                validVfdv = true;
            }
            chk.close();
        }
    }
    bool committed = false;
    if (validVfdv) {
        if (LittleFS.exists(uploadPath_)) LittleFS.remove(uploadPath_);
        committed = LittleFS.rename(VIDEO_TMP_PATH, uploadPath_);
    }
    if (!committed && LittleFS.exists(VIDEO_TMP_PATH)) {
        LittleFS.remove(VIDEO_TMP_PATH);
    }
    refreshClipCache(); // F3 fix: refresh cached list after upload
    if (reopenClipAfterUpload_ && cbs_.getApp && cbs_.getApp() == AppId::BADAPPLE) {
        const String& target = committed ? uploadPath_ : reopenClipPath_;
        if (target.length() > 0) badApple_.openClip(target.c_str());
    }
    reopenClipAfterUpload_ = false;
    if (committed) {
        server_.send(200, "text/plain", String("Uploaded: ") + uploadPath_);
    } else {
        server_.send(500, "text/plain", "Upload failed or invalid VFDV header (existing clip preserved)");
    }
}

// V3.8.15: after a failed first STA attempt, keep VFD-Terminal + Captive Portal alive
// but move to AP+STA so a background retry can still join the hotspot once it appears.
void WebPortal::enterApStaFallback(uint32_t nowMs) {
    if (dnsStarted_) {
        dns_.stop();
        dnsStarted_ = false;
    }
    WiFi.setAutoReconnect(false);
    WiFi.mode(WIFI_AP_STA);
    const IPAddress apIp(192, 168, 4, 1);
    const IPAddress apMask(255, 255, 255, 0);
    WiFi.softAPConfig(apIp, apIp, apMask);
    const bool apOk = WiFi.softAP("VFD-Terminal", "vfd12345", 6, 0, 4);
    snap_.apMode = true;
    snap_.wifiConnected = false;
    strncpy(snap_.ipStr, WiFi.softAPIP().toString().c_str(), sizeof(snap_.ipStr) - 1);
    dns_.setErrorReplyCode(DNSReplyCode::NoError);
    dnsStarted_ = dns_.start(53, "*", WiFi.softAPIP());
    wifiRetryActive_ = true;
    wifiLastRetryMs_ = nowMs;          // first retry fires 30 s from now
    Serial.printf("[WIFI] STA timeout -> AP+STA '%s' (pass: vfd12345) %s IP=%s DNS=%d, retry armed\n",
                  "VFD-Terminal", apOk ? "OK" : "FAIL", snap_.ipStr, dnsStarted_ ? 1 : 0);
}

// V3.8.15: one place that runs every "we are online again" epoch. All of it is guarded so
// a fallback -> connect -> drop -> connect cycle never double-initialises mDNS/OTA/SNTP.
void WebPortal::onStaConnected(uint32_t nowMs) {
    wifiConnecting_ = false;
    wifiRetryActive_ = false;
    wifiLastRetryMs_ = 0;
    wifiLostMs_ = 0;
    wifiWasLost_ = false;

    const bool leftAp = snap_.apMode || dnsStarted_;
    snap_.wifiConnected = true;
    snap_.apMode = false;
    strncpy(snap_.ipStr, WiFi.localIP().toString().c_str(), sizeof(snap_.ipStr) - 1);
    snap_.rssi = static_cast<int8_t>(WiFi.RSSI());
    lastRssiMs_ = nowMs;
    wifiModemSleep_ = false;
    wifiPsMode_ = 0;
    lastHttpActivityMs_ = nowMs; // keep first 15 s post-connect snappy, then auto MIN_MODEM when idle

    if (leftAp) {
        // Close the captive portal first, then drop the AP and go STA-only.
        if (dnsStarted_) {
            dns_.stop();
            dnsStarted_ = false;
        }
        WiFi.softAPdisconnect(true);
        WiFi.mode(WIFI_STA);
        WiFi.setSleep(false);      // must be re-applied after the interface re-init
        WiFi.setTxPower(WIFI_POWER_15dBm);
        Serial.println("[WIFI] AP fallback closed -> STA only");
    }

    // mDNS must be rebound to the new interface: end() then begin(), one shot per epoch.
    if (mdnsStarted_) {
        MDNS.end();
        mdnsStarted_ = false;
    }
    if (MDNS.begin(cfg_.hostname[0] ? cfg_.hostname : "vfd")) {
        MDNS.addService("http", "tcp", BoardPins::HTTP_PORT);
        mdnsStarted_ = true;
    }

    // P0-2: ArduinoOTA stays disarmed by default; user arms a 10-min password-protected window via /api/ota.
    if (otaArmed_ && !otaStarted_) {
        ArduinoOTA.setHostname(cfg_.hostname[0] ? cfg_.hostname : "vfd");
        ArduinoOTA.setPassword("vfd12345");
        ArduinoOTA.begin();
        otaStarted_ = true;
    }

    // Install the SNTP notification hook BEFORE the first init so the very first
    // exchange is observable (otherwise ntpOk would need a 60 s retry).
    if (!ntpCbInstalled_) {
        sntp_set_time_sync_notification_cb(onSntpTimeSync);
        ntpCbInstalled_ = true;
    }
    const bool reconnect = wifiStaWasUp_;
    wifiStaWasUp_ = true;
    if (reconnect) {
        // A reconnect keeps the local clock ticking, so force one REAL exchange before
        // ntpOk may be raised again, and refresh the weather from the new route.
        snap_.ntpSynced = false;
        lastNtpRetryMs_ = 0;
        lastSntpRealMs_ = 0;
        lastHttpTimeMs_ = 0;
    }
    ntpEventMark_ = gSntpSyncEvents;
    lastNtpRetryMs_ = nowMs;
    sntp_set_sync_interval(NTP_RESYNC_INTERVAL_MS);
    configTime(cfg_.tzOffsetSec, 0,
               cfg_.ntpServer[0] ? cfg_.ntpServer : "ntp.aliyun.com",
               "ntp.tencent.com",
               "cn.pool.ntp.org");
    sntp_set_sync_interval(NTP_RESYNC_INTERVAL_MS);
    triggerWeatherFetch(false);
    // FW-10: re-arm the 4 s first-fetch window for Bilibili after every fresh/reconnected STA.
    biliWasConnected_ = false;
    biliFirstDueMs_ = nowMs + 4000UL;
    biliLastAttemptMs_ = 0;
    biliBackoffUntilMs_ = 0;
    Serial.printf("[WIFI] STA connected IP=%s RSSI=%d (mDNS=%d OTA=%d)\n",
                  snap_.ipStr, snap_.rssi, mdnsStarted_ ? 1 : 0, otaStarted_ ? 1 : 0);
}

// V3.8.15: called from loop(). Pure millis() bookkeeping - never blocks, never delays.
void WebPortal::serviceWifiRetry(uint32_t nowMs) {
    if (!wifiRetryActive_ || wifiConnecting_) return;
    if (WiFi.status() == WL_CONNECTED) {
        // V3.8.15 fix: the STA can come up on its own while a retry is armed (the first
        // WiFi.begin() sometimes succeeds after the 12 s UI timeout). Without this call
        // the machine stayed in AP+STA with snap_.wifiConnected == false forever.
        onStaConnected(nowMs);
        return;
    }
    // Protect provisioning: never scan/rebind channels while a phone is on the portal.
    if (snap_.apMode && WiFi.softAPgetStationNum() > 0) {
        wifiLastRetryMs_ = nowMs;      // push the next tick out while someone is browsing
        return;
    }
    if (wifiLastRetryMs_ != 0 && (nowMs - wifiLastRetryMs_) < WIFI_RETRY_INTERVAL_MS) return;
    wifiLastRetryMs_ = nowMs;
    Serial.printf("[WIFI] background retry STA SSID='%s' (30 s tick)\n", cfg_.wifiSsid);
    WiFi.disconnect(false, false);    // drop a half-open STA attempt, keep the AP if any
    WiFi.begin(cfg_.wifiSsid, cfg_.wifiPass);
    WiFi.setSleep(false);
    wifiConnecting_ = true;
    wifiStartMs_ = nowMs;
}

void WebPortal::pollWifiAndNtp(uint32_t nowMs) {
    serviceWifiRetry(nowMs);           // V3.8.15: background reconnect ticker

    if (wifiConnecting_) {
        if (WiFi.status() == WL_CONNECTED) {
            onStaConnected(nowMs);
        } else if ((nowMs - wifiStartMs_) > 12000) {
            wifiConnecting_ = false;
            // V3.8.15 fix: stop the STA from scanning forever. A background scan every
            // few seconds hops channels and drops the phone that is configuring the AP.
            WiFi.disconnect(false, false);
            // Already in AP+STA: leave the portal alone and keep the retry armed.
            if (!snap_.apMode) enterApStaFallback(nowMs);
        }
    } else if (snap_.wifiConnected) {
        // Detect Wi-Fi disconnect -> reconnect so we re-sync time ONCE after network recovery!
        if (WiFi.status() != WL_CONNECTED) {
            if (!wifiWasLost_) {
                wifiWasLost_ = true;
                wifiLostMs_ = nowMs;
            } else if ((nowMs - wifiLostMs_) >= WIFI_LOST_GRACE_MS) {
                // V3.8.15: down for >10 s (hotspot rebooted / PC slept) -> hand over to the
                // same non-blocking 30 s retry ticker used at boot. Short blips are ignored.
                wifiWasLost_ = false;
                wifiLostMs_ = 0;
                snap_.wifiConnected = false;
                wifiRetryActive_ = true;
                wifiLastRetryMs_ = nowMs;
                Serial.println("[WIFI] link lost >10 s -> background retry armed");
            }
            return;
        }
        if (wifiWasLost_) {
            wifiWasLost_ = false;
            snap_.ntpSynced = false; // Trigger one clean sync on reconnect
            lastNtpRetryMs_ = 0;
            lastSntpRealMs_ = 0;
            lastHttpTimeMs_ = 0;
            ntpEventMark_ = gSntpSyncEvents; // Only a NEW exchange may re-raise ntpOk
            Serial.println("[WIFI] Reconnected -> scheduling single time & weather sync");
            triggerWeatherFetch(false);
        }

        // V3.8.16: RSSI costs an ioctl; once per 2 s is plenty for the UI.
        if ((nowMs - lastRssiMs_) >= 2000) {
            lastRssiMs_ = nowMs;
            snap_.rssi = static_cast<int8_t>(WiFi.RSSI());
        }
        if (otaArmed_) {
            if (static_cast<int32_t>(nowMs - otaArmUntilMs_) >= 0) {
                if (otaStarted_) {
                    ArduinoOTA.end();
                    otaStarted_ = false;
                }
                otaArmed_ = false;
                Serial.println("[OTA] 10-minute window expired -> disarmed");
            } else if (otaStarted_) {
                ArduinoOTA.handle();
            }
        }

        // Confirm the NTP lock from a REAL SNTP exchange, never from "system time looks
        // valid": after a reconnect the local clock keeps ticking, so the old check
        // re-raised ntpOk within 1 s without ever talking to an NTP server again.
        // V3.8.31: also observe every subsequent 2-hour SNTP exchange so RX8025T is
        // continuously disciplined (with half-second rounding to eliminate truncation bias).
        if ((nowMs - lastNtpCheckMs_) >= 1000) {
            lastNtpCheckMs_ = nowMs;
            if (gSntpSyncEvents != ntpEventMark_) {
                ntpEventMark_ = gSntpSyncEvents;
                struct timeval tv{};
                gettimeofday(&tv, nullptr);
                const time_t nowSec = tv.tv_sec + ((tv.tv_usec >= 500000L) ? 1 : 0);
                struct tm lt{};
                localtime_r(&nowSec, &lt);
                if ((lt.tm_year + 1900) >= 2024) {
                    snap_.ntpSynced = true;
                    lastNtpSuccessMs_ = nowMs;
                    lastSntpRealMs_ = nowMs;
                    if (cbs_.onNtpTime) cbs_.onNtpTime(lt);
                    Serial.printf("[NTP] Synced! %04d-%02d-%02d %02d:%02d:%02d\n",
                                  lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday,
                                  lt.tm_hour, lt.tm_min, lt.tm_sec);
                }
            } else if (!snap_.ntpSynced && (lastNtpRetryMs_ == 0 || (nowMs - lastNtpRetryMs_) >= 60000)) {
                lastNtpRetryMs_ = nowMs;
                ntpEventMark_ = gSntpSyncEvents;
                sntp_set_sync_interval(NTP_RESYNC_INTERVAL_MS);
                configTime(cfg_.tzOffsetSec, 0,
                           cfg_.ntpServer[0] ? cfg_.ntpServer : "ntp.aliyun.com",
                           "ntp.tencent.com",
                           "cn.pool.ntp.org");
                sntp_set_sync_interval(NTP_RESYNC_INTERVAL_MS);
            }
        }

        // Refresh outdoor weather every 30 minutes (or 2 min retry if live fetch hasn't succeeded yet — P1-7!)
        const uint32_t wxInterval = (snap_.weatherOk && !snap_.weatherFromCache) ? (30UL * 60UL * 1000UL) : (120UL * 1000UL);
        if (!weatherFetching_ && (nowMs - lastWeatherMs_) >= wxInterval) {
            triggerWeatherFetch(false);
        }
    }
}

void WebPortal::noteHttpActivity() {
  lastHttpActivityMs_ = millis();
    if (wifiPsMode_ != 0) {
        wifiPsMode_ = 0;
        wifiModemSleep_ = false;
        esp_wifi_set_ps(WIFI_PS_NONE);
        Serial.println("[PWR] Wi-Fi -> ACTIVE (HTTP)");
    }
}

void WebPortal::updatePowerSave(bool highRateNet, bool displaySleeping, uint32_t nowMs) {
    if (snap_.apMode || !snap_.wifiConnected || wifiConnecting_) {
        wifiPsMode_ = 0;
        wifiModemSleep_ = false;
        return;
    }
    uint8_t wantMode = 0;
    const bool wsActive = wsMirror_.hasActiveClients();
    if (displaySleeping) {
        const bool httpRecentSleep = (lastHttpActivityMs_ != 0) && ((nowMs - lastHttpActivityMs_) < 5000UL);
        if (!(wsActive || otaArmed_ || httpRecentSleep || weatherFetching_ || biliFetching_)) {
            wantMode = 2; // WIFI_PS_MAX_MODEM during VFD sleep
        }
    } else {
        const bool httpRecent = (lastHttpActivityMs_ != 0) && ((nowMs - lastHttpActivityMs_) < 15000UL);
        if (!(wsActive || highRateNet || otaArmed_ || httpRecent || weatherFetching_ || biliFetching_)) {
            wantMode = 1; // WIFI_PS_MIN_MODEM when awake & idle
        }
    }
    if (wantMode != wifiPsMode_) {
        wifiPsMode_ = wantMode;
        wifiModemSleep_ = (wantMode != 0);
        if (wantMode == 2) {
            esp_wifi_set_ps(WIFI_PS_MAX_MODEM);
            Serial.println("[PWR] Wi-Fi -> MAX_MODEM (sleep)");
        } else if (wantMode == 1) {
            esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
            Serial.println("[PWR] Wi-Fi -> MIN_MODEM (cool)");
        } else {
            esp_wifi_set_ps(WIFI_PS_NONE);
            Serial.println("[PWR] Wi-Fi -> ACTIVE (low-latency)");
        }
    }
}

void WebPortal::loop(uint32_t nowMs, bool highRateNet, bool displaySleeping) {
    if (pendingRebootAtMs_ != 0 && static_cast<int32_t>(nowMs - pendingRebootAtMs_) >= 0) {
        pendingRebootAtMs_ = 0;
        Serial.println("[SYS] Clean reboot requested -> powering off VFD safely before restart!");
        vfd_.powerOff();
        if (dnsStarted_) { dns_.stop(); dnsStarted_ = false; }
        WiFi.softAPdisconnect(true);
        delay(80);
        ESP.restart();
    }
    applyStagedWeather(nowMs);
    applyStagedBili(nowMs);
    applyOfflineWeatherCache(nowMs);
    // P1-3: Re-slice 7-day offline forecast automatically on midnight date rollover!
    if (wxDailyLoaded_ && snap_.day != lastDailyDay_) {
        applyDailyWeatherToSnap();
    }
    pollWifiAndNtp(nowMs);
    serviceBili(nowMs);
    updatePowerSave(highRateNet, displaySleeping, nowMs);
    snap_.wifiModemSleep = wifiModemSleep_;
    if (lastSocTempMs_ == 0 || (nowMs - lastSocTempMs_) >= 5000) {
        lastSocTempMs_ = nowMs;
        const float t = temperatureRead();
        if (isfinite(t) && t > -30.0f && t < 125.0f) {
            socTempC_ = t;
            snap_.socTempC = t;
            if (t < snap_.socTempMinC) snap_.socTempMinC = t;
            if (t > snap_.socTempMaxC) snap_.socTempMaxC = t;
            // Record sparkline quickly at boot (first 5 pts every 2s), then every 10s (~10 min window!)
            const uint32_t histStep = (snap_.socTempHistCount < 5) ? 2000UL : 10000UL;
            if (lastSocHistMs_ == 0 || (nowMs - lastSocHistMs_) >= histStep) {
                lastSocHistMs_ = nowMs;
                snap_.socTempHistDeci[snap_.socTempHistHead] = static_cast<int16_t>(lroundf(t * 10.0f));
                snap_.socTempHistHead = static_cast<uint8_t>((snap_.socTempHistHead + 1) % SensorSnapshot::SOC_HIST_LEN);
                if (snap_.socTempHistCount < SensorSnapshot::SOC_HIST_LEN) snap_.socTempHistCount++;
            }
        }
    }
    if (dnsStarted_) dns_.processNextRequest();
    // FW-27: keep full :80 HTTP budget even while WS mirror is active (zero starved POST/status!)
    server_.handleClientsFast(3, 15);
    wsMirror_.loop(vfd_, nowMs);
    usbBridge_.loop(vfd_, nowMs);
}
