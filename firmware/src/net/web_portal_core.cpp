#include "net/web_portal_internal.h"
#include "net/web_ui.h"
#include "net/web_ui_gz.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <time.h>
#include <sys/time.h>
#include <stdlib.h>
#include <esp_sntp.h>
#include <esp_wifi.h>

using namespace portal_internal;

static volatile uint32_t gSntpSyncEvents = 0;

static void onSntpTimeSync(struct timeval* tv) {
    (void)tv;
    gSntpSyncEvents = gSntpSyncEvents + 1U;
}

namespace portal_internal {
void appendJsonEscaped(char* dst, size_t cap, size_t& pos, const char* s) {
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

void appendJsonEscapedStr(String& dst, const char* s) {
    if (!s || !*s) return;
    char buf[256];
    const size_t slen = strlen(s);
    if (slen < 120) {
        size_t pos = 0;
        buf[0] = '\0';
        appendJsonEscaped(buf, sizeof(buf), pos, s);
        dst += buf;
        return;
    }
    const char* p = s;
    while (*p) {
        char chunk[40];
        size_t n = 0;
        while (*p && n < 36) chunk[n++] = *p++;
        chunk[n] = '\0';
        size_t pos = 0;
        buf[0] = '\0';
        appendJsonEscaped(buf, sizeof(buf), pos, chunk);
        dst += buf;
    }
}

int hexValChar(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void urlDecodeInPlace(const char* src, size_t srcLen, char* dst, size_t dstCap) {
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

bool sanitizeQweatherHost(const String& raw, char* out, size_t outCap) {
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

bool portalReqField(WebServer& srv, const char* key, String& out) {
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

} // namespace portal_internal

String WebPortal::jsonEscape(const char* s) {
    String out;
    portal_internal::appendJsonEscapedStr(out, s);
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
    cachedClipMeta_.clear();
    if (sd_.isMounted()) {
        cachedLfsTotal_ = static_cast<uint32_t>(LittleFS.totalBytes());
        const uint32_t used = static_cast<uint32_t>(LittleFS.usedBytes());
        cachedLfsFree_ = (cachedLfsTotal_ > used) ? (cachedLfsTotal_ - used) : 0;
        for (const auto& p : cachedClips_) {
            ClipMeta m;
            m.path = p;
            File f = LittleFS.open(p.c_str(), FILE_READ);
            if (f) {
                m.size = static_cast<uint32_t>(f.size());
                VfdvHeader h{};
                if (f.read(reinterpret_cast<uint8_t*>(&h), sizeof(h)) == sizeof(h) &&
                    memcmp(h.magic, "VFDV", 4) == 0 && h.version == 2 &&
                    (h.flags & VFDV_FLAG_GRAY4) != 0) {
                    m.v2 = true;
                }
                f.close();
            }
            cachedClipMeta_.push_back(m);
        }
    } else {
        cachedLfsTotal_ = 0;
        cachedLfsFree_ = 0;
    }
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
    server_.on("/api/fx", HTTP_GET, [this]() { noteHttpActivity(); handleFx(); });
    server_.on("/api/fx", HTTP_POST, [this]() { noteHttpActivity(); handleFx(); });
    server_.on("/api/bili", HTTP_POST, [this]() { noteHttpActivity(); handleBili(); });
    server_.on("/api/bili/refresh", HTTP_POST, [this]() { noteHttpActivity(); handleBiliRefresh(); });
    server_.on("/api/earth/clouds", HTTP_POST, [this]() { noteHttpActivity(); handleEarthClouds(); });
    server_.on("/api/canvas/frame", HTTP_POST, [this]() { noteHttpActivity(); handleCanvasFrame(); });
    server_.on("/api/canvas/release", HTTP_POST, [this]() { noteHttpActivity(); handleCanvasRelease(); });
    server_.on("/api/input/events", HTTP_GET, [this]() { noteHttpActivity(); handleInputEvents(); });
    server_.on("/api/plugin-slot", HTTP_GET, [this]() { noteHttpActivity(); handlePluginSlotGet(); });
    server_.on("/api/plugin-slot/launch", HTTP_POST, [this]() { noteHttpActivity(); handlePluginSlotLaunch(); });
    server_.on("/api/plugin-slot/erase", HTTP_POST, [this]() { noteHttpActivity(); handlePluginSlotErase(); });
    server_.on("/api/plugin-slot/upload", HTTP_POST,
               [this]() { noteHttpActivity(); handlePluginSlotUploadDone(); },
               [this]() { handlePluginSlotUploadData(); });
    server_.on("/api/pomo", HTTP_POST, [this]() { noteHttpActivity(); handlePomo(); });
    server_.on("/api/settings", HTTP_POST, [this]() { noteHttpActivity(); handleSettings(); });
    server_.on("/api/wifi", HTTP_POST, [this]() { noteHttpActivity(); handleWifi(); });
    server_.on("/api/wifiscan", HTTP_GET, [this]() { noteHttpActivity(); handleWifiScan(); });
    server_.on("/api/ota", HTTP_POST, [this]() { noteHttpActivity(); handleOta(); });
    server_.on("/api/ota/upload", HTTP_POST,
               [this]() { noteHttpActivity(); handleOtaUploadDone(); },
               [this]() { handleOtaUploadData(); });
    server_.on("/api/todo", HTTP_POST, [this]() { noteHttpActivity(); handleTodo(); });
    server_.on("/api/media", HTTP_POST, [this]() { noteHttpActivity(); handleMedia(); });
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
    server_.on("/api/video/delete", HTTP_POST, [this]() { noteHttpActivity(); handleVideoDelete(); });
    server_.on("/api/upload", HTTP_POST,
               [this]() { noteHttpActivity(); handleUploadDone(); },
               [this]() { noteHttpActivity(); handleUploadData(); });
    server_.on("/favicon.ico", HTTP_GET, [this]() { server_.send(204, "text/plain", ""); });
    auto sendPortalProbe = [this]() {
        if (snap_.apMode) handleRoot();
        else server_.send(204, "text/plain", "");
    };
    server_.on("/generate_24", HTTP_GET, sendPortalProbe);
    server_.on("/hotspot-detect.html", HTTP_GET, sendPortalProbe);
    server_.on("/connecttest.txt", HTTP_GET, sendPortalProbe);
    server_.on("/ncsi.txt", HTTP_GET, sendPortalProbe);
    server_.on("/fwlink", HTTP_GET, sendPortalProbe);
    server_.on("/canonical.html", HTTP_GET, sendPortalProbe);
    server_.on("/success.txt", HTTP_GET, sendPortalProbe);
    server_.onNotFound([this]() { handleRoot(); });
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
