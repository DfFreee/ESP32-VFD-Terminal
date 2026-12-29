#include "apps/app_dashboard.h"
#include "ui/m3e_kit.h"
#include "ui/lone_trail_kit.h"
#include "board_pins.h"
#include <Arduino.h>
#include <LittleFS.h>
#include <stdio.h>

bool AppDashboard::onWheel(WheelEvent ev, const SensorSnapshot&, DeviceSettings& cfg) {
    // FW-35: 3 pages = 0:SYS DIAG, 1:LD2410D RADAR, 2:4-GRAY CAL.
    // On page 2, OK_SHORT hot-toggles 4-GRAY <-> 1-BIT instantly; OK_DOUBLE/OK_LONG returns to page 0.
    if (page_ == 2) {
        if (ev == WheelEvent::OK_SHORT) {
            cfg.grayMode = cfg.grayMode ? 0 : 1;
            return true;
        }
        if (ev == WheelEvent::OK_DOUBLE || ev == WheelEvent::OK_LONG) {
            page_ = 0;
            return true;
        }
        return false;
    }
    if (ev == WheelEvent::OK_SHORT) {
        page_ = static_cast<uint8_t>((page_ + 1) % 3);
        return true;
    }
    if (ev == WheelEvent::OK_DOUBLE) {
        cfg.grayMode = cfg.grayMode ? 0 : 1;
        return true;
    }
    return false;
}

void AppDashboard::renderSocStorageThermal(GfxCanvas& gfx, const SensorSnapshot& snap, uint32_t nowMs) {
    char buf[28];

    // V3.8.26 perf fix: query flash partition sizes once and serve from cache
    if (!flashStatsCached_) {
        cachedAppUsedB_ = ESP.getSketchSize();
        const uint32_t freeSp = ESP.getFreeSketchSpace();
        cachedPartCapB_ = (freeSp >= cachedAppUsedB_ && freeSp > 0) ? freeSp : 3145728UL;
        flashStatsCached_ = true;
    }
    const uint32_t appUsedB = cachedAppUsedB_;
    const uint32_t partCapB = cachedPartCapB_;
    const uint32_t appFreeB = (partCapB > appUsedB) ? (partCapB - appUsedB) : 0UL;
    const float appPct  = constrain((static_cast<float>(appUsedB) * 100.0f) / static_cast<float>(partCapB), 2.0f, 94.0f);
    const float sysPct  = 8.0f;
    const float freePct = fmaxf(4.0f, 100.0f - appPct - sysPct);

    // Left Material-You Flash Donut Ring
    gfx.drawSegmentedDonut(32, 33, 23.0f, 16.5f, appPct, sysPct, freePct);
    snprintf(buf, sizeof(buf), "%u%%", static_cast<unsigned>(lroundf(appPct)));
    const int pw = gfx.measureTextWidth(buf, 1);
    gfx.drawText(32 - pw / 2, 27, buf, 1, true);
    gfx.drawText35(24, 37, "FLSH", true, 4);

    // Middle Column (Storage Legend + RAM Bar + Divider)
    gfx.drawText35(64, 3, "ESP32-S3 STORAGE", true, 4);
    gfx.drawHLine(64, 10, 68, true);

    gfx.fillRect(65, 16, 4, 4, true); // Solid bullet = APP
    gfx.drawText35(72, 15, "APP", true, 4);
    snprintf(buf, sizeof(buf), "%.2fM", static_cast<float>(appUsedB) / 1048576.0f);
    gfx.drawText35(103, 15, buf, true, 4);

    gfx.setPixel(65, 26, true); gfx.setPixel(67, 26, true);
    gfx.setPixel(66, 27, true); gfx.setPixel(68, 27, true);
    gfx.setPixel(65, 28, true); gfx.setPixel(67, 28, true);
    gfx.drawText35(72, 25, "SYS", true, 4);
    gfx.drawText35(103, 25, "0.40M", true, 4);

    gfx.drawRect(65, 35, 4, 4, true); // Hollow bullet = FREE
    gfx.drawText35(72, 35, "FREE", true, 4);
    snprintf(buf, sizeof(buf), "%.2fM", static_cast<float>(appFreeB) / 1048576.0f);
    gfx.drawText35(103, 35, buf, true, 4);

    gfx.drawHLine(64, 44, 68, true);
    const uint32_t heapFree = ESP.getFreeHeap();
    const uint32_t heapTot  = (ESP.getHeapSize() > 0) ? ESP.getHeapSize() : 327680UL;
    const uint32_t heapUsed = (heapTot > heapFree) ? (heapTot - heapFree) : 0;
    const int ramPct = static_cast<int>(constrain((heapUsed * 100UL) / heapTot, 0UL, 100UL));
    snprintf(buf, sizeof(buf), "RAM %u%%", static_cast<unsigned>(ramPct));
    gfx.drawText35(64, 48, buf, true, 4);
    snprintf(buf, sizeof(buf), "%uKB", static_cast<unsigned>(heapFree / 1024UL));
    gfx.drawText35(105, 48, buf, true, 4);
    gfx.drawProgressBar(64, 55, 68, 6, static_cast<float>(ramPct) * 0.01f);

    gfx.drawVLine(138, 4, 57, true);

    const float curT = (snap.socTempC > 1.0f) ? snap.socTempC : 45.0f;
    const float minT = (snap.socTempMinC < 90.0f) ? snap.socTempMinC : curT;
    const float maxT = (snap.socTempMaxC > 1.0f) ? snap.socTempMaxC : curT;

    // Right Header + SoC Thermal Numbers
    gfx.drawText35(144, 3, "SOC THERMAL", true, 4);
    const char* psTag = snap.wifiModemSleep ? "COOL-PS" : "ACTIVE";
    gfx.fillRect(215, 2, 37, 7, true);
    gfx.drawText35(217, 3, psTag, false, 4);

    snprintf(buf, sizeof(buf), "%.1fC", curT);
    gfx.drawText(144, 14, buf, 1, true);
    snprintf(buf, sizeof(buf), "MIN %.0fC", minT);
    gfx.drawText35(184, 14, buf, true, 4);
    snprintf(buf, sizeof(buf), "MAX %.0fC", maxT);
    gfx.drawText35(184, 21, buf, true, 4);

    // Thermal Trend Sparkline Box + Curve
    gfx.drawRect(144, 29, 108, 24, true);
    for (int x = 146; x < 250; x += 4) gfx.setPixel(x, 36, true); // 50C ref dashed line

    const int nPts = static_cast<int>(snap.socTempHistCount);
    if (nPts >= 2) {
        const int startIdx = (static_cast<int>(snap.socTempHistHead) - nPts + SensorSnapshot::SOC_HIST_LEN) % SensorSnapshot::SOC_HIST_LEN;
        float lo = minT - 2.0f;
        float hi = maxT + 2.0f;
        if (hi - lo < 8.0f) { const float mid = 0.5f * (lo + hi); lo = mid - 4.0f; hi = mid + 4.0f; }
        const float invSpan = 19.0f / (hi - lo);
        int prevX = -1, prevY = -1;
        for (int i = 0; i < nPts; ++i) {
            const int idx = (startIdx + i) % SensorSnapshot::SOC_HIST_LEN;
            const float tv = static_cast<float>(snap.socTempHistDeci[idx]) * 0.1f;
            const int tx = 146 + (i * 103) / (nPts - 1);
            int ty = 51 - static_cast<int>(roundf((tv - lo) * invSpan));
            if (ty < 31) ty = 31; else if (ty > 51) ty = 51;
            if (prevX >= 0) gfx.drawLine(prevX, prevY, tx, ty, true);
            for (int yy = ty + 2; yy <= 51; ++yy) {
                if (((tx + yy) & 3) == 0 && (yy & 1) == 0) gfx.setPixel(tx, yy, true);
            }
            prevX = tx; prevY = ty;
        }
    } else {
        gfx.drawHLine(146, 41, 104, true);
    }

    // Footer uptime & Wi-Fi RSSI
    const uint32_t upMin = (nowMs / 60000UL);
    snprintf(buf, sizeof(buf), "UP %02lu:%02lu", static_cast<unsigned long>(upMin / 60UL), static_cast<unsigned long>(upMin % 60UL));
    gfx.drawText35(144, 56, buf, true, 4);
    snprintf(buf, sizeof(buf), "WIFI %dDBM", static_cast<int>(snap.rssi));
    gfx.drawText35(189, 56, buf, true, 4);
}

// ============================================================================
// FW-07 M3E hardware telemetry (#UI-05 frame 12 + radar 16-gate page)
//   2 columns x 3 rows of 14px outlined pills; each row = left label +
//   right nested solid inverse value pill (single line, never overflows).
// ============================================================================
void AppDashboard::renderM3eSysPage(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    const bool zh = (cfg.language == 1);
    char buf[64];
    // Header: [DIAGNOSTICS] filled + (WIFI -52) outlined + [4-GRAY 75HZ / 1-BIT 60FPS] filled
    M3eKit::drawPillText(gfx, 4, 2, 14, "DIAGNOSTICS", true, true, 6);
    const char* fpsTxt = (cfg.grayMode && vfd_.isGrayActive()) ? "4-GRAY 75HZ" : "1-BIT 60FPS";
    const int fpsW = gfx.measureTextWidth(fpsTxt, 1) + 10;
    const int fpsX = 248 - fpsW;
    M3eKit::drawPillFilled(gfx, fpsX, 2, fpsW, 14, true, true);
    gfx.drawText(fpsX + 5, 5, fpsTxt, 1, false);
    char wifiTxt[24];
    if (snap.wifiConnected) snprintf(wifiTxt, sizeof(wifiTxt), "(WIFI %d)", static_cast<int>(snap.rssi));
    else                    snprintf(wifiTxt, sizeof(wifiTxt), "(WIFI --)");
    const int wifiW = gfx.measureTextWidth(wifiTxt, 1) + 10;
    const int wifiX = fpsX - 4 - wifiW;
    M3eKit::drawSquircleOutlined(gfx, wifiX, 2, wifiW, 14, 7, true, false);
    gfx.drawText(wifiX + 5, 5, wifiTxt, 1, true);

    auto drawRow = [&](int x, int y, const char* label, const char* value) {
        M3eKit::drawSquircleOutlined(gfx, x, y, 120, 14, 7, true, false);
        gfx.drawText(x + 6, y + 4, label, 1, true);
        const int vw = gfx.measureTextWidth(value, 1) + 8;
        const int px = x + 120 - vw - 4;
        M3eKit::drawPillFilled(gfx, px, y + 2, vw, 10, true, false);
        gfx.drawText(px + 4, y + 4, value, 1, false);
    };

    // Values (ASCII strings only, single line per pill)
    char vAht[24];
    if (snap.ahtOk) snprintf(vAht, sizeof(vAht), "%.1fC %.0f%%", static_cast<double>(snap.tempC), static_cast<double>(snap.humidityPct));
    else            snprintf(vAht, sizeof(vAht), "--.-C --%%");
    char vInt[16];
    snprintf(vInt, sizeof(vInt), "%.0f HZ", static_cast<double>(vfd_.intFps()));
    if (fsStatMs_ == 0 || (nowMs - fsStatMs_) >= 5000UL) {
        fsStatMs_ = nowMs;
        fsTotalKB_ = static_cast<uint32_t>(LittleFS.totalBytes() / 1024ULL);
        fsUsedKB_  = static_cast<uint32_t>(LittleFS.usedBytes() / 1024ULL);
    }
    char vFs[24];
    if (snap.sdMounted && fsTotalKB_ > fsUsedKB_) {
        const uint32_t freeKB = fsTotalKB_ - fsUsedKB_;
        if (freeKB >= 1024UL) snprintf(vFs, sizeof(vFs), "%.1fM FREE", static_cast<double>(freeKB) / 1024.0);
        else                  snprintf(vFs, sizeof(vFs), "%luK FREE", static_cast<unsigned long>(freeKB));
    } else {
        snprintf(vFs, sizeof(vFs), "-- FREE");
    }
    const bool radarPresent = snap.radarUartAlive || snap.radarPinPresent || snap.radarProto != 0;
    char vRadar[16];
    snprintf(vRadar, sizeof(vRadar), "%s", radarPresent ? "PRESENT" : "ABSENT");
    char vBright[16];
    snprintf(vBright, sizeof(vBright), "%u/500", static_cast<unsigned>(snap.currentBrightness));
    const bool filOn = digitalRead(BoardPins::VFD_FIL_EN) == HIGH;
    const bool hvOn  = digitalRead(BoardPins::VFD_HV_EN) == HIGH;
    char vIo[24];
    snprintf(vIo, sizeof(vIo), "%s / %s", filOn ? "ON" : "OFF", hvOn ? "ON" : "OFF");

    // 2 cols x 3 rows, each 14px high, 1px gap
    drawRow(4, 17, "AHT20", vAht);
    drawRow(129, 17, "LD2410D", vRadar);
    drawRow(4, 32, "INT FRAME", vInt);
    drawRow(129, 32, "BRIGHT", vBright);
    drawRow(4, 47, "LFS", vFs);
    drawRow(129, 47, "IO14/15", vIo);
    (void)zh; (void)buf;
}

void AppDashboard::renderM3eRadarPage(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg) {
    const bool zh = (cfg.language == 1);
    char buf[64];
    // M3E pill header: [LD2410D] filled + (16 GATES) outlined + [ONLINE/OFFLINE] filled
    const int pw = M3eKit::drawPillText(gfx, 4, 2, 14, "LD2410D", true, true, 6);
    const int ow = M3eKit::drawPillText(gfx, 4 + pw + 4, 2, 14, "16 GATES", false, true, 5);
    const char* stPill = snap.radarUartAlive ? "ONLINE" : "OFFLINE";
    const int sw = gfx.measureTextWidth(stPill, 1) + 10;
    M3eKit::drawPillFilled(gfx, 248 - sw, 2, sw, 14, true, true);
    gfx.drawText(248 - sw + 5, 5, stPill, 1, false);
    (void)ow;

    // Mixed-font state line (CN safe)
    const char* stTxt = (snap.radarState == 0) ? (zh ? "无人" : "EMPTY") :
                        ((snap.radarState == 1) ? (zh ? "运动" : "MOVING") : (zh ? "静止" : "STILL"));
    if (zh) {
        snprintf(buf, sizeof(buf), "%s %ucm 久坐 %um", stTxt, static_cast<unsigned>(snap.detectDistCm),
                 static_cast<unsigned>(snap.sitDurationSec / 60UL));
    } else {
        snprintf(buf, sizeof(buf), "%s %ucm SIT %um", stTxt, static_cast<unsigned>(snap.detectDistCm),
                 static_cast<unsigned>(snap.sitDurationSec / 60UL));
    }
    gfx.drawTextMixClipped(6, 16, 142, buf, true);

    // MV/ST dB right-aligned on the same line as the mixed state text (0 overlap with bars)
    snprintf(buf, sizeof(buf), "MV %udB ST %udB", static_cast<unsigned>(snap.moveEnergy), static_cast<unsigned>(snap.statEnergy));
    {
        const int mbw = gfx.measureText35Width(buf, 4);
        gfx.drawText35(247 - mbw, 19, buf, true, 4);
    }
    gfx.drawText35(4, 31, "MV", true, 4);
    gfx.drawText35(4, 46, "ST", true, 4);
    const bool g4 = gfx.grayEnabled();
    for (int i = 0; i < 16; ++i) {
        const int x = 28 + i * 14;
        float mv = snap.radarMoveGateDb[i];
        float st = snap.radarStatGateDb[i];
        if (mv < 0.0f) mv = 0.0f;
        if (mv > 60.0f) mv = 60.0f;
        if (st < 0.0f) st = 0.0f;
        if (st > 60.0f) st = 60.0f;
        const int mh = static_cast<int>(lroundf((mv / 60.0f) * 12.0f));
        const int sh = static_cast<int>(lroundf((st / 60.0f) * 12.0f));
        if (g4) {
            gfx.fillRectGray(x, 31, 10, 12, GfxCanvas::GRAY_1);
            if (mh > 0) gfx.fillRectGray(x, 43 - mh, 10, mh, GfxCanvas::GRAY_3);
            gfx.fillRectGray(x, 45, 10, 12, GfxCanvas::GRAY_1);
            if (sh > 0) gfx.fillRectGray(x, 57 - sh, 10, sh, GfxCanvas::GRAY_2);
        } else {
            if (mh > 0) gfx.fillRoundRect(x, 43 - mh, 10, mh, 1, true);
            else gfx.fillRect(x, 42, 10, 1, true);
            if (sh > 0) gfx.fillRoundRect(x, 57 - sh, 10, sh, 1, true);
            else gfx.fillRect(x, 56, 10, 1, true);
        }
        if ((i & 3) == 0) {
            char gb[4];
            snprintf(gb, sizeof(gb), "%d", i);
            if (g4) gfx.drawText35Gray(x, 58, gb, GfxCanvas::GRAY_2, 4);
            else    gfx.drawText35(x, 58, gb, true, 4);
        }
    }
}

void AppDashboard::renderGrayCalPage(GfxCanvas& gfx, const SensorSnapshot& snap,
                                     const DeviceSettings& cfg, uint32_t nowMs) {
    // FW-35: true 4-level BAM grayscale calibration & instant A/B compare page
    const bool grayOn = (cfg.grayMode != 0);
    const float intHz = vfd_.intFps() > 0.5f ? vfd_.intFps() : snap.vfdIntHz;
    const float bamHz = vfd_.bamHz() > 0.5f ? vfd_.bamHz() : snap.vfdBamHz;

    if (cfg.uiTheme == 1) {
        if (wormPrevPage_ == 255) { wormPrevPage_ = wormFromPage_ = 2; wormPageStartMs_ = 0; }
        else if (wormPrevPage_ != 2) { wormFromPage_ = wormPrevPage_; wormPrevPage_ = 2; wormPageStartMs_ = nowMs; }
        const float wp = (wormPageStartMs_ != 0 && (nowMs - wormPageStartMs_) < 260UL)
            ? (static_cast<float>(nowMs - wormPageStartMs_) / 260.0f) : 1.0f;
        gfx.fillRect(0, 0, GfxCanvas::W, 12, true);
        gfx.drawText(5, 3, "04C 4-GRAY CAL", 1, false);
        const char* modeTag = grayOn ? "4-GRAY" : "1-BIT";
        gfx.fillRect(102, 2, 42, 8, false);
        gfx.drawText(105, 3, modeTag, 1, true);
        LoneTrailKit::drawWormDots(gfx, 248, 6, 3, static_cast<int>(wormFromPage_), 2, wp, 10, 1, 3, true, false);
    } else {
        M3eKit::drawPillText(gfx, 4, 2, 14, "4-GRAY CAL", true, true, 6);
        const char* modeTag = grayOn ? "4-GRAY ON" : "1-BIT MODE";
        const int mw = gfx.measureTextWidth(modeTag, 1) + 10;
        M3eKit::drawPillFilled(gfx, 248 - mw, 2, mw, 14, true, true);
        gfx.drawText(248 - mw + 5, 5, modeTag, 1, false);
    }

    // 4 large luminance calibration blocks: 0% OFF / 33% L1 / 67% L2 / 100% L3
    const int yCard = (cfg.uiTheme == 1) ? 15 : 18;
    const int hCard = 21;
    struct CalSpec { uint8_t lv; const char* pct; const char* name; uint8_t fg; };
    const CalSpec specs[4] = {
        {GfxCanvas::GRAY_0, "0%",   "OFF", GfxCanvas::GRAY_2},
        {GfxCanvas::GRAY_1, "33%",  "L1",  GfxCanvas::GRAY_3},
        {GfxCanvas::GRAY_2, "67%",  "L2",  GfxCanvas::GRAY_0},
        {GfxCanvas::GRAY_3, "100%", "L3",  GfxCanvas::GRAY_0},
    };
    for (int i = 0; i < 4; ++i) {
        const int cx = 4 + i * 62;
        constexpr int cw = 59;
        gfx.fillRectGray(cx, yCard, cw, hCard, specs[i].lv);
        if (i == 0) gfx.drawRectGray(cx, yCard, cw, hCard, GfxCanvas::GRAY_1);
        const int pw = gfx.measureTextWidth(specs[i].pct, 1);
        gfx.drawTextGray(cx + (cw - pw) / 2, yCard + 3, specs[i].pct, 1, specs[i].fg);
        const int nw = gfx.measureText35Width(specs[i].name, 4);
        gfx.drawText35Gray(cx + (cw - nw) / 2, yCard + 13, specs[i].name, specs[i].fg, 4);
    }

    // Full-width 4-step continuous gradient bar (L0 | L1 | L2 | L3)
    const int yRamp = yCard + hCard + 4;
    for (int i = 0; i < 4; ++i) {
        gfx.fillRectGray(4 + i * 61, yRamp, 61, 7, static_cast<uint8_t>(i));
    }
    gfx.drawRectGray(4, yRamp, 244, 7, GfxCanvas::GRAY_1);

    // Bottom live INT / BAM telemetry + instant OK toggle hint
    char tbuf[40];
    if (grayOn && bamHz > 1.0f) {
        snprintf(tbuf, sizeof(tbuf), "INT:%3.0fHZ BAM:%4.1fHZ", static_cast<double>(intHz), static_cast<double>(bamHz));
    } else if (grayOn) {
        snprintf(tbuf, sizeof(tbuf), "INT:%3.0fHZ BAM:WAIT", static_cast<double>(intHz));
    } else {
        snprintf(tbuf, sizeof(tbuf), "INT:%3.0fHZ 1-BIT 60FPS", static_cast<double>(intHz));
    }
    gfx.drawText35Gray(4, 54, tbuf, GfxCanvas::GRAY_2, 4);
    const char* hint = "OK:4G/1B  OKx2:DIAG";
    const int hw = gfx.measureText35Width(hint, 4);
    gfx.drawText35Gray(249 - hw, 54, hint, GfxCanvas::GRAY_1, 4);
}

void AppDashboard::render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    gfx.clear(false);
    if (page_ >= 3) page_ = 0;
    if (page_ == 2) { renderGrayCalPage(gfx, snap, cfg, nowMs); return; }
    if (cfg.uiTheme == 1) { renderLoneTrail(gfx, snap, cfg, nowMs); return; }
    if (page_ == 0) renderM3eSysPage(gfx, snap, cfg, nowMs);
    else renderM3eRadarPage(gfx, snap, cfg);
}

// ============================================================================
// FW-21/FW-35 Rhine 3-page diagnostics/radar/gray-cal (zero rounded capsules)
//   1/3 SYS DIAGNOSTICS : header + 3-dot Worm + FPS/WIFI + Swiss axis
//   2/3 LD2410D 16-GATE : header + ONLINE badge + 3-dot Worm + MV/ST bars
//   3/3 4-GRAY CAL      : luminance blocks + ramp + INT/BAM live readout
// ============================================================================
void AppDashboard::renderLoneTrail(GfxCanvas& gfx, const SensorSnapshot& snap,
                                   const DeviceSettings& cfg, uint32_t nowMs) {
    const bool zh = (cfg.language == 1);
    const bool g4 = gfx.grayEnabled();
    const uint8_t curPage = (page_ < 3) ? page_ : 0;
    if (wormPrevPage_ == 255) {
        wormPrevPage_ = curPage;
        wormFromPage_ = curPage;
        wormPageStartMs_ = 0;
    } else if (curPage != wormPrevPage_) {
        wormFromPage_ = wormPrevPage_;
        wormPrevPage_ = curPage;
        wormPageStartMs_ = nowMs;
    }
    float wormProg = 1.0f;
    if (wormPageStartMs_ != 0) {
        const uint32_t el = nowMs - wormPageStartMs_;
        wormProg = (el >= 260UL) ? 1.0f : (static_cast<float>(el) / 260.0f);
    }
    if (curPage == 0) {
        // #FW-29 / #FW-30 [修-12]: Swiss Brutalist Split Hardware Diagnostics + damping & deadband
        const uint32_t heapFree = ESP.getFreeHeap();
        const uint32_t heapTot = (ESP.getHeapSize() > 0) ? ESP.getHeapSize() : 327680UL;
        const int rawHeapKB = static_cast<int>(heapFree / 1024UL);
        const int rawRssi = static_cast<int>(snap.rssi);
        const int rawRadarCm = static_cast<int>(snap.detectDistCm);
        const int rawSocC = (snap.socTempC > 1.0f) ? static_cast<int>(lroundf(snap.socTempC)) : 0;

        const float rawHeapFrac = constrain(static_cast<float>(heapFree) / static_cast<float>(heapTot), 0.0f, 1.0f);
        const float rawWifiFrac = snap.wifiConnected ? constrain((static_cast<float>(snap.rssi) + 95.0f) / 60.0f, 0.05f, 1.0f) : 0.0f;
        const float rawRadarFrac = snap.radarUartAlive ? constrain(1.0f - (static_cast<float>(snap.detectDistCm) / 400.0f), 0.05f, 1.0f) : 0.0f;
        const float rawSocFrac = (snap.socTempC > 1.0f) ? constrain((snap.socTempC - 20.0f) / 65.0f, 0.05f, 1.0f) : 0.0f;

        if (!diagPrimed_) {
            diagPrimed_ = true;
            diagTxtMs_ = nowMs;
            dHeapFrac_ = rawHeapFrac; dWifiFrac_ = rawWifiFrac;
            dRadarFrac_ = rawRadarFrac; dSocFrac_ = rawSocFrac;
            dispHeapKB_ = rawHeapKB; dispRssi_ = rawRssi;
            dispRadarCm_ = rawRadarCm; dispSocC_ = rawSocC;
        } else {
            // Smooth 60FPS EMA bar ratios
            dHeapFrac_  += (rawHeapFrac  - dHeapFrac_)  * 0.12f;
            dWifiFrac_  += (rawWifiFrac  - dWifiFrac_)  * 0.12f;
            dRadarFrac_ += (rawRadarFrac - dRadarFrac_) * 0.12f;
            dSocFrac_   += (rawSocFrac   - dSocFrac_)   * 0.12f;
            // 600ms throttle + anti-jitter hysteresis deadbands
            if ((nowMs - diagTxtMs_) >= 600UL) {
                diagTxtMs_ = nowMs;
                if (abs(rawHeapKB - dispHeapKB_) >= 2)   dispHeapKB_ = rawHeapKB;
                if (abs(rawRssi - dispRssi_) >= 2)       dispRssi_ = rawRssi;
                if (abs(rawRadarCm - dispRadarCm_) >= 4) dispRadarCm_ = rawRadarCm;
                if (abs(rawSocC - dispSocC_) >= 1)       dispSocC_ = rawSocC;
            }
        }

        const bool allOk = snap.ahtOk && snap.rtcOk && snap.radarUartAlive;
        LoneTrailKit::drawSwissPosterRail(gfx, 0, 0, 70, 63, "04", "SYS DIAG", !g4);
        if (g4) gfx.drawDiagHatch45Gray(0, 0, 70, 5, 6, 2, GfxCanvas::GRAY_1);
        gfx.fillRect(5, 44, 60, 14, false);
        const char* stLbl = allOk ? "ALL OK" : "CHECK";
        const int stW = gfx.measureTextWidth(stLbl, 1);
        gfx.drawText(5 + (60 - stW) / 2, 48, stLbl, 1, true);

        char heapBuf[16], wifiVal[16], radarVal[16], socVal[16];
        snprintf(heapBuf, sizeof(heapBuf), "%dK", dispHeapKB_);
        if (snap.wifiConnected) snprintf(wifiVal, sizeof(wifiVal), "%ddB", dispRssi_);
        else snprintf(wifiVal, sizeof(wifiVal), "OFF");
        if (snap.radarUartAlive && dispRadarCm_ > 0) snprintf(radarVal, sizeof(radarVal), "%dcm", dispRadarCm_);
        else snprintf(radarVal, sizeof(radarVal), snap.radarUartAlive ? "CLEAR" : "OFF");
        if (dispSocC_ > 0) snprintf(socVal, sizeof(socVal), "%dC", dispSocC_);
        else snprintf(socVal, sizeof(socVal), "--C");

        struct DiagCell { int x, y; const char* tag; const char* val; float frac; };
        const DiagCell cells[4] = {
            {76, 4,  "HEAP",  heapBuf,  dHeapFrac_},
            {168, 4, "WIFI",  wifiVal,  dWifiFrac_},
            {76, 34, "RADAR", radarVal, dRadarFrac_},
            {168, 34,"SOC",   socVal,   dSocFrac_},
        };
        for (int i = 0; i < 4; ++i) {
            const DiagCell& c = cells[i];
            LoneTrailKit::drawInvertedBadge(gfx, c.x, c.y, 38, 9, c.tag, nullptr, true);
            gfx.drawText(c.x, c.y + 12, c.val, 1, true);
            LoneTrailKit::drawSwissProgressBar(gfx, c.x, c.y + 21, 80, 5, c.frac, false);
        }
        // #FW-33 / #FW-35: 3-dot Worm liquid indicator top-right
        LoneTrailKit::drawWormDots(gfx, 248, 8, 3, static_cast<int>(wormFromPage_), static_cast<int>(curPage),
                                   wormProg, 10, 1, 3, true, true);
    } else {
        // #FW-29 04B LD2410D 16-GATE: top inverse banner + crisp rectangular Bayer/solid bars
        const bool radarOnline = snap.radarUartAlive;
        gfx.fillRect(0, 0, GfxCanvas::W, 12, true);
        gfx.drawText(5, 3, radarOnline ? "04B LD2410D | ONLINE" : "04B LD2410D | OFFLINE", 1, false);
        // #FW-33 / #FW-35: leave black cutout on right for 3-dot Worm indicator
        LoneTrailKit::drawDiagHatch45(gfx, 155, 0, 52, 12, 6, 2, false);
        gfx.fillRect(212, 0, 41, 12, false);
        LoneTrailKit::drawWormDots(gfx, 248, 6, 3, static_cast<int>(wormFromPage_), static_cast<int>(curPage),
                                   wormProg, 10, 1, 3, true, true);
        char eb[32];
        snprintf(eb, sizeof(eb), "MV %u  ST %u", static_cast<unsigned>(snap.moveEnergy),
                 static_cast<unsigned>(snap.statEnergy));
        const int ew = gfx.measureText35Width(eb, 4);
        if (g4) gfx.drawText35Gray(249 - ew, 16, eb, GfxCanvas::GRAY_2, 4);
        else    gfx.drawText35(249 - ew, 16, eb, true, 4);

        char stateBuf[64];
        const char* stTxt = (snap.radarState == 0) ? (zh ? "无人" : "EMPTY") :
                            ((snap.radarState == 1) ? (zh ? "运动" : "MOVING") : (zh ? "静止" : "STILL"));
        if (zh) snprintf(stateBuf, sizeof(stateBuf), "%s %ucm 久坐 %um", stTxt,
                         static_cast<unsigned>(snap.detectDistCm), static_cast<unsigned>(snap.sitDurationSec / 60UL));
        else snprintf(stateBuf, sizeof(stateBuf), "%s %ucm SIT %um", stTxt,
                      static_cast<unsigned>(snap.detectDistCm), static_cast<unsigned>(snap.sitDurationSec / 60UL));
        gfx.drawTextMixClipped(4, 14, 165, stateBuf, true);

        const int x0 = 16, step = 14, barW = 10;
        if (g4) {
            gfx.drawText35Gray(4, 28, "MV", GfxCanvas::GRAY_2, 4);
            gfx.drawText35Gray(4, 47, "ST", GfxCanvas::GRAY_2, 4);
        } else {
            gfx.drawText35(4, 28, "MV", true, 4);
            gfx.drawText35(4, 47, "ST", true, 4);
        }
        for (int i = 0; i < 16; ++i) {
            const int x = x0 + i * step;
            float mv = snap.radarMoveGateDb[i];
            float sv = snap.radarStatGateDb[i];
            if (mv < 0.0f) mv = 0.0f; if (mv > 60.0f) mv = 60.0f;
            if (sv < 0.0f) sv = 0.0f; if (sv > 60.0f) sv = 60.0f;
            int mh = static_cast<int>(lroundf((mv / 60.0f) * 14.0f));
            int sh = static_cast<int>(lroundf((sv / 60.0f) * 9.0f));
            LoneTrailKit::drawBayer25Rect(gfx, x, 30, barW, 14, true);
            if (mh > 0) gfx.fillRect(x, 44 - mh, barW, mh, true);
            if (g4) {
                gfx.fillRectGray(x, 47, barW, 9, GfxCanvas::GRAY_1);
                if (sh > 0) gfx.fillRectGray(x, 56 - sh, barW, sh, GfxCanvas::GRAY_2);
            } else {
                if (sh > 0) gfx.fillRect(x, 56 - sh, barW, sh, true);
                else gfx.fillRect(x, 55, barW, 1, true);
            }
            if ((i & 3) == 0) {
                char gb[4];
                snprintf(gb, sizeof(gb), "%d", i);
                if (g4) gfx.drawText35Gray(x, 58, gb, GfxCanvas::GRAY_1, 4);
                else    gfx.drawText35(x, 58, gb, true, 4);
            }
        }
    }
}

void AppDashboard::renderSdBlackBox(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg) {
    const bool cn = (cfg.language == 1);
    char buf[44];

    const int gx = 3, gy = 14, gw = 136, gh = 38;
    const int cnt = store_.envHistCount();

    // ---------------- title pill ----------------
    const char* title = cn ? "24H黑匣子 4/4 [OK]" : "24H BLACKBOX 4/4 [OK]";
    const int tw = gfx.measureTextMix(title);
    gfx.fillRoundRect(56, 0, tw + 8, 11, 1, true);
    gfx.drawTextMix(60, 1, title, false);

    // ---------------- left: 24h dual-curve graph ----------------
    gfx.drawRect(gx, gy, gw, gh, true);
    for (int x = gx + 3; x < gx + gw - 3; x += 4) gfx.setPixel(x, gy + gh / 2, true);

    if (cnt >= 2) {
        // --- temperature range (min span 2.0 C) ---
        int16_t tLo = 9999, tHi = -9999;
        int rhLo = 999, rhHi = -999;
        for (int i = 0; i < cnt; ++i) {
            const SdDataStore::EnvSample& p = store_.envHistAt(i);
            if (p.roomTempDeci < tLo) tLo = p.roomTempDeci;
            if (p.roomTempDeci > tHi) tHi = p.roomTempDeci;
            if (static_cast<int>(p.roomRhPct) < rhLo) rhLo = p.roomRhPct;
            if (static_cast<int>(p.roomRhPct) > rhHi) rhHi = p.roomRhPct;
        }
        const int16_t realLo = tLo, realHi = tHi;
        const int realRhLo = rhLo, realRhHi = rhHi;
        if (tHi - tLo < 20) { const int16_t mid = (tLo + tHi) / 2; tLo = mid - 10; tHi = mid + 10; }
        if (rhHi - rhLo < 20) { const int mid = (rhLo + rhHi) / 2; rhLo = mid - 10; rhHi = mid + 10; }
        if (tHi <= tLo) tHi = tLo + 20;
        if (rhHi <= rhLo) rhHi = rhLo + 20;

        const int innerW = gw - 5;
        const int innerH = gh - 6;
        auto sampleX = [&](int i) -> int { return gx + 2 + (i * innerW) / (cnt - 1); };
        auto tempY   = [&](int deci) -> int {
            return gy + gh - 3 - ((static_cast<int>(deci) - tLo) * innerH) / (tHi - tLo);
        };
        auto rhY = [&](int pct) -> int {
            return gy + gh - 3 - ((pct - rhLo) * innerH) / (rhHi - rhLo);
        };

        // Temperature: solid polyline
        int px = -1, py = -1;
        for (int i = 0; i < cnt; ++i) {
            const int sx = sampleX(i);
            const int sy = tempY(store_.envHistAt(i).roomTempDeci);
            if (px >= 0) gfx.drawLine(px, py, sx, sy, true);
            else         gfx.setPixel(sx, sy, true);
            px = sx;
            py = sy;
        }
        // Humidity: 2-px dotted polyline (clearly distinguishable in 1-bit)
        for (int i = 0; i < cnt; i += 2) {
            const int sx = sampleX(i);
            const int sy = rhY(store_.envHistAt(i).roomRhPct);
            gfx.setPixel(sx, sy, true);
            if ((i & 2) == 0) gfx.setPixel(sx + 1, sy, true);
        }
        // Latest temperature sample: 3x3 solid marker
        const int lx = sampleX(cnt - 1);
        const int ly = tempY(store_.envHistAt(cnt - 1).roomTempDeci);
        gfx.fillRect(lx - 1, ly - 1, 3, 3, true);

        // Bottom legend: real extremes of both curves (kept inside x <= 140)
        snprintf(buf, sizeof(buf), "T%.1f~%.1f H%d-%d%%",
                 static_cast<float>(realLo) * 0.1f, static_cast<float>(realHi) * 0.1f,
                 realRhLo, realRhHi);
        gfx.drawText35(3, 56, buf, true, 4);
    } else {
        gfx.drawText35(14, 28, "SAMPLING ENV LOG...", true, 4);
        snprintf(buf, sizeof(buf), snap.ahtOk ? "NOW %.1fC %.0f%%" : "SOC %.1fC",
                 snap.ahtOk ? snap.tempC : snap.socTempC, snap.humidityPct);
        gfx.drawText35(3, 56, buf, true, 4);
    }

    // ---------------- right: status deck ----------------
    gfx.drawVLine(142, 14, 48, true);
    gfx.drawTextMix(146, 14, cn ? "环境与存储" : "ENV & SD LOG", true);
    gfx.drawHLine(146, 25, 106, true);

    if (snap.sdMounted) {
        snprintf(buf, sizeof(buf), "SD:OK %d/%d PTS", cnt, SdDataStore::ENV_HIST_MAX);
    } else {
        snprintf(buf, sizeof(buf), "SD:RAM %d PTS", cnt);
    }
    gfx.drawText35(146, 28, buf, true, 4);

    if (store_.fontReady()) {
        snprintf(buf, sizeof(buf), "FONT: SD %lu", static_cast<unsigned long>(store_.fontGlyphCount()));
    } else {
        snprintf(buf, sizeof(buf), "FONT: FLASH 3779");
    }
    gfx.drawText35(146, 36, buf, true, 4);

    if (snap.ahtOk) {
        snprintf(buf, sizeof(buf), "NOW %.1fC %.0f%%RH", snap.tempC, snap.humidityPct);
    } else {
        snprintf(buf, sizeof(buf), "NOW --.-C --RH");
    }
    gfx.drawText35(146, 45, buf, true, 4);

    // SoC temperature + live compensation readout
    if (cfg.ahtAutoComp != 0 && snap.ahtOk && fabsf(snap.ahtCompDeltaC) >= 0.05f) {
        snprintf(buf, sizeof(buf), "SOC %.0fC CAL %+.1f", snap.socTempC, snap.ahtCompDeltaC);
    } else if (snap.ahtOk) {
        snprintf(buf, sizeof(buf), "SOC %.0fC RAW %.1fC", snap.socTempC, snap.rawTempC);
    } else {
        snprintf(buf, sizeof(buf), "SOC %.0fC AHT --", snap.socTempC);
    }
    gfx.drawText35(146, 55, buf, true, 4);
}

bool AppPixelWash::onWheel(WheelEvent ev, const SensorSnapshot&, DeviceSettings&) {
    if (ev == WheelEvent::OK_SHORT) {
        pattern_ = (pattern_ + 1) % 2;
        return true;
    }
    return false;
}

void AppPixelWash::render(GfxCanvas& gfx, const SensorSnapshot&, const DeviceSettings&, uint32_t nowMs) {
    gfx.clear(false);
    if (pattern_ == 0) {
        // Gentle sweeping equalizer bar (32px wide, wraps around both edges)
        const int barW = 32;
        const int x = static_cast<int>((nowMs / 18) % (GfxCanvas::W + 32)) - 32;
        gfx.fillRect(x, 0, barW, GfxCanvas::H, true);
        if (x + barW > GfxCanvas::W) {
            gfx.fillRect(0, 0, (x + barW) - GfxCanvas::W, GfxCanvas::H, true);
        }
    } else {
        // Slow alternating fine checkerboard across all 8 bands
        const uint8_t phase = static_cast<uint8_t>((nowMs / 1000) & 1);
        for (int b = 0; b < GfxCanvas::BANDS; ++b) {
            for (int x = 0; x < GfxCanvas::W; ++x) {
                const uint8_t pat = ((x + phase) & 1) ? 0xAA : 0x55;
                gfx.raw()[b][x] = pat;
                if (gfx.rawLsb()) (*gfx.rawLsb())[b][x] = gfx.grayEnabled() ? pat : 0x00;
            }
        }
    }
}

// ============================================================================
// V3.8.30-R2: Semantic spatial ignition zones for the physical VFD micro-arc
// engine. One descriptor table per dashboard page (page_ 0..3).
//   Page 0 (Donut + SoC thermal): 13 zones
//     3 flash ring (top arc / bottom arc / centre %) + 5 middle storage
//     (header + APP/SYS/FREE/RAM) + 1 fast divider + 4 right thermal blocks
//   Page 1 (HW diag 2/4)       : 6~7 zones
//     title capsule + AHT20/RTC/LDR1/IMU rows + bubble dial (+ live bubble)
//   Page 2 (HW diag 3/4)       : 5 zones
//     title capsule + RADAR/SD/WIFI/VFD rows
//   Page 3 (SD black box)      : 8 zones
//     title pill + 24h curve + fast divider + right header/SD/LOG/FONT/footer
// ============================================================================
uint8_t AppDashboard::getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                                   WakeZone* outZones, uint8_t maxZones) const {
    (void)cfg;
    if (!outZones || maxZones == 0) return 0;
    uint8_t n = 0;
    auto add = [&](int x, int y, int w, int h, uint8_t s, uint8_t l, uint8_t f, uint8_t g) {
        if (n >= maxZones) return;
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x > 252) x = 252;
        if (y > 62) y = 62;
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        if (w > 253 - x) w = 253 - x;
        if (h > 63 - y) h = 63 - y;
        outZones[n].x = static_cast<uint16_t>(x);
        outZones[n].y = static_cast<uint8_t>(y);
        outZones[n].w = static_cast<uint16_t>(w);
        outZones[n].h = static_cast<uint8_t>(h);
        outZones[n].startPct = s;
        outZones[n].lockPct = l;
        outZones[n].flags = f;
        outZones[n].group = g;
        ++n;
    };
    // FW-21 Rhine theme 2-page diagnostics/radar wake zones
    if (cfg.uiTheme == 1) {
        if (page_ == 0) {
            add(0, 0, 253, 13, 5, 24, WZ_FAST | WZ_NO_JITTER, 0); // SYS DIAGNOSTICS + nodes + FPS/WIFI
            add(4, 16, 116, 14, 16, 42, 0, 1);                     // HEAP
            add(4, 31, 116, 14, 28, 54, 0, 1);                     // INT HZ
            add(4, 46, 116, 14, 40, 68, 0, 1);                     // SD / LFS
            add(125, 15, 4, 47, 50, 86, WZ_NO_JITTER, 2);          // Swiss axis + slider
            add(132, 16, 117, 14, 20, 48, 0, 3);                   // WIFI / RSSI
            add(132, 31, 117, 14, 34, 62, 0, 3);                   // BRIGHT
            add(132, 46, 117, 14, 48, 76, 0, 3);                   // SOC / IO
            return n;
        }
        add(0, 0, 253, 13, 5, 24, WZ_FAST | WZ_NO_JITTER, 0);     // LD2410D header + badge + nodes
        add(4, 14, 245, 11, 14, 38, 0, 1);                         // state + MV/ST dB micro
        add(4, 27, 245, 18, 30, 64, 0, 2);                         // MV 16-gate bars
        add(4, 46, 245, 12, 54, 84, 0, 3);                         // ST 16-gate bars
        add(4, 58, 245, 5, 78, 96, WZ_STUBBORN, 3);                // gate index labels
        return n;
    }
    if (page_ == 0) {
        // #UI-05 frame 12: header pills + 2 cols x 3 rows of nested pills
        add(4, 2, 120, 14, 5, 26, WZ_FAST, 0);          // DIAGNOSTICS + (WIFI)
        add(160, 2, 88, 14, 12, 36, WZ_NO_JITTER, 0);   // 1-BIT 60FPS
        add(4, 17, 120, 14, 18, 44, 0, 1);              // AHT20
        add(129, 17, 120, 14, 24, 50, 0, 1);            // LD2410D
        add(4, 32, 120, 14, 30, 56, 0, 2);              // INT FRAME
        add(129, 32, 120, 14, 36, 62, 0, 2);            // BRIGHT
        add(4, 47, 120, 14, 42, 70, 0, 3);              // LITTLEFS
        add(129, 47, 120, 14, 50, 80, WZ_STUBBORN, 3);  // IO14/15
        (void)snap;
        return n;
    }
    // Page 1: radar 16-gate bars
    add(4, 2, 240, 14, 5, 26, WZ_FAST, 0);
    add(6, 16, 142, 10, 14, 42, 0, 1);
    add(184, 18, 64, 7, 26, 52, WZ_NO_JITTER, 1);       // MV/ST dB (same line, right)
    add(28, 32, 225, 12, 36, 72, 0, 2);                 // MOVE bars
    add(28, 46, 225, 12, 52, 88, 0, 3);                 // STAT bars
    add(28, 58, 225, 5, 78, 96, WZ_STUBBORN, 3);        // gate index ticks
    return n;
}

uint8_t AppPixelWash::getWakeZones(const SensorSnapshot&, const DeviceSettings&,
                                   WakeZone* outZones, uint8_t maxZones) const {
    if (!outZones || maxZones == 0) return 0;

    uint8_t n = 0;
    auto addZone = [&](uint16_t x, uint8_t y, uint16_t w, uint8_t h,
                       uint8_t startPct, uint8_t lockPct, uint8_t flags, uint8_t group) {
        if (n >= maxZones) return;
        WakeZone& z = outZones[n++];
        z.x = x;
        z.y = y;
        z.w = w;
        z.h = h;
        z.startPct = startPct;
        z.lockPct = lockPct;
        z.flags = flags;
        z.group = group;
    };

    if (pattern_ == 0) {
        // Sweeping bar: four vertical segments ignite top -> bottom
        addZone(0, 0, 256, 16, 4, 22, WZ_FAST | WZ_NO_JITTER, 0);
        addZone(0, 16, 256, 16, 10, 28, WZ_FAST | WZ_NO_JITTER, 0);
        addZone(0, 32, 256, 16, 16, 34, WZ_FAST | WZ_NO_JITTER, 0);
        addZone(0, 48, 256, 16, 22, 40, WZ_FAST | WZ_NO_JITTER, 0);
    } else {
        // Checkerboard: eight staggered 64x32 blocks (4x2 grid); the last block
        // keeps a long late-locking window so the tail never dies abruptly
        for (int k = 0; k < 8; ++k) {
            const uint8_t st = (k == 7) ? static_cast<uint8_t>(58) : static_cast<uint8_t>(6 + k * 8);
            const uint8_t lk = (k == 7) ? static_cast<uint8_t>(96) : static_cast<uint8_t>(st + 18);
            addZone(static_cast<uint16_t>((k & 3) * 64), static_cast<uint8_t>((k >> 2) * 32),
                    64, 32, st, lk, WZ_SPARSE_SPARK | WZ_NO_JITTER, static_cast<uint8_t>(k & 3));
        }
    }
    return n;
}
