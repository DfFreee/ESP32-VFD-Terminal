#include "net/web_portal_internal.h"
#include "apps/app_inbox.h"
#include "apps/app_clock.h"
#include "net/ext_canvas.h"
#include "net/plugin_slot.h"
#include "drivers/custom_card_store.h"
#include <WiFi.h>
#include <ArduinoOTA.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <esp_app_format.h>
#include <mbedtls/base64.h>
#include <stdlib.h>
#include <string.h>

using namespace portal_internal;


void WebPortal::handleFx() {
    String c = server_.hasArg("cmd") ? server_.arg("cmd") : "";
    c.toLowerCase();
    if (c == "coldstart" && cbs_.playColdStart) {
        cbs_.playColdStart();
        server_.send(200, "application/json", "{\"ok\":true,\"fx\":\"coldstart\"}");
        return;
    }
    if (c == "emp" && cbs_.triggerEmp) {
        cbs_.triggerEmp();
        server_.send(200, "application/json", "{\"ok\":true,\"fx\":\"emp\"}");
        return;
    }
    server_.send(400, "application/json", "{\"ok\":false,\"err\":\"cmd must be coldstart or emp\"}");
}

void WebPortal::handleEarthClouds() {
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
            if (!sDecBuf) sDecBuf = static_cast<uint8_t*>(allocPsramOrDram(EXPECTED + 16));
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
}

void WebPortal::handleCanvasFrame() {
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
            if (!sCvsDec) sCvsDec = static_cast<uint8_t*>(allocPsramOrDram(ExtCanvasManager::GRAY2_BYTES + 16));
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
}

void WebPortal::handleCanvasRelease() {
    extCanvas().release();
    server_.send(200, "application/json", "{\"ok\":true,\"canvasActive\":false}");
}

void WebPortal::handleInputEvents() {
    const uint32_t sinceSeq = server_.hasArg("since")
        ? static_cast<uint32_t>(strtoul(server_.arg("since").c_str(), nullptr, 10))
        : 0UL;
    static char evBuf[1024];
    extCanvas().formatEventsJson(sinceSeq, millis(), evBuf, sizeof(evBuf));
    server_.send(200, "application/json", evBuf);
}

void WebPortal::handlePluginSlotGet() {
    static char psBuf[256];
    pluginSlot().formatJson(psBuf, sizeof(psBuf));
    server_.send(200, "application/json", psBuf);
}

void WebPortal::handlePluginSlotLaunch() {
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
}

void WebPortal::handlePluginSlotErase() {
    const bool ok = pluginSlot().eraseSlot();
    server_.send(ok ? 200 : 500, "application/json",
                 ok ? "{\"ok\":true,\"installed\":false}" : "{\"ok\":false,\"err\":\"erase_failed\"}");
}

void WebPortal::handlePluginSlotUploadDone() {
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
}

void WebPortal::handlePluginSlotUploadData() {
    HTTPUpload& up = server_.upload();
    if (up.status == UPLOAD_FILE_START) pluginSlot().beginUpload();
    else if (up.status == UPLOAD_FILE_WRITE) pluginSlot().writeChunk(up.buf, up.currentSize);
    else if (up.status == UPLOAD_FILE_END) pluginSlot().finishUpload();
    else if (up.status == UPLOAD_FILE_ABORTED) pluginSlot().abortUpload();
}

void WebPortal::handleOtaUploadDone() {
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
}

void WebPortal::handleOtaUploadData() {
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

void WebPortal::handleVideoDelete() {
    String p = server_.arg("clip");
    p.trim();
    if (p.length() == 0 && server_.hasArg("plain")) {
        const String body = server_.arg("plain");
        const int idx = body.indexOf("\"clip\"");
        if (idx >= 0) {
            const int q1 = body.indexOf('"', body.indexOf(':', idx) + 1);
            const int q2 = (q1 >= 0) ? body.indexOf('"', q1 + 1) : -1;
            if (q1 >= 0 && q2 > q1) p = body.substring(q1 + 1, q2);
        }
    }
    if (!isValidClipPath(p.c_str())) {
        server_.send(400, "application/json", "{\"ok\":false,\"err\":\"bad_clip_path\"}");
        return;
    }
    if (!sd_.isMounted()) {
        server_.send(500, "application/json", "{\"ok\":false,\"err\":\"fs_not_mounted\"}");
        return;
    }
    badApple_.closeIfActive(p.c_str());
    const bool existed = LittleFS.exists(p.c_str());
    const bool removed = existed && LittleFS.remove(p.c_str());
    if (removed && cfg_.videoFile[0] && p.equals(cfg_.videoFile)) {
        cfg_.videoFile[0] = '\0';
        if (cbs_.saveSettings) cbs_.saveSettings();
    }
    refreshClipCache();
    badApple_.refreshLibrary();
    if (!removed) {
        server_.send(existed ? 500 : 404, "application/json",
                     existed ? "{\"ok\":false,\"err\":\"remove_failed\"}" : "{\"ok\":false,\"err\":\"not_found\"}");
        return;
    }
    String json = "{\"ok\":true,\"deleted\":\"";
    json += jsonEscape(p.c_str());
    json += "\",\"clips\":[";
    for (size_t i = 0; i < cachedClips_.size(); ++i) {
        if (i > 0) json += ",";
        json += "\"";
        json += jsonEscape(cachedClips_[i].c_str());
        json += "\"";
    }
    json += "],\"lfsFreeBytes\":";
    json += String(cachedLfsFree_);
    json += ",\"lfsTotalBytes\":";
    json += String(cachedLfsTotal_);
    json += "}";
    server_.send(200, "application/json", json);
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
