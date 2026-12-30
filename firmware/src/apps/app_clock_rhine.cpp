#include "apps/app_clock_internal.h"
#include "ui/m3e_kit.h"
#include "ui/vfd_tube_fx.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

using namespace clock_internal;

void AppClock::renderLoneTrail(GfxCanvas& gfx, const SensorSnapshot& snap,
                               const DeviceSettings& cfg, uint32_t nowMs) {
    gfx.clear(false);
    const uint8_t demoId = (runtimeWxDemo_ >= 2) ? runtimeWxDemo_ : ((cfg.weatherDemo <= 21) ? cfg.weatherDemo : 0);
    uint8_t effWmo = snap.weatherCode;
    bool effDay = snap.weatherIsDay;
    float effWind = snap.weatherWindKmh;
    float effTemp = snap.weatherTempC;
    uint8_t effHum = snap.weatherHum;
    bool hasWx = snap.weatherOk;
    if (demoId >= 2) {
        const WxDemoPreset& d = kWxDemoTable[demoId];
        hasWx = true; effWmo = d.wmo; effDay = d.day; effTemp = d.tempC; effHum = d.hum; effWind = d.windKmh;
    } else if (!snap.weatherOk) {
        effDay = (snap.hour >= 6 && snap.hour < 19);
    }
    (void)effDay; (void)hasWx;
    const uint8_t effBft = kmhToBeaufort(effWind);
    const bool zh = (cfg.language == 1);
    const uint8_t dial = (cfg.clockStyle <= 2) ? cfg.clockStyle : 0;
    activeDial_ = dial;
    const bool mode12h = !cfg.clock24h;
    uint8_t dispHour = snap.hour;
    const char* ampm = "";
    if (mode12h) {
        ampm = (dispHour >= 12) ? "PM" : "AM";
        dispHour = dispHour % 12;
        if (dispHour == 0) dispHour = 12;
    }
    char hm[8], ss[4], dateBuf[32], wxLine[40], envBuf[28];
    snprintf(hm, sizeof(hm), "%02u:%02u", static_cast<unsigned>(dispHour), static_cast<unsigned>(snap.minute));
    snprintf(ss, sizeof(ss), "%02u", static_cast<unsigned>(snap.second));
    if (effTemp > -0.5f && effTemp < 0.0f) effTemp = 0.0f;
    if (zh) {
        snprintf(dateBuf, sizeof(dateBuf), "%02u/%02u %s", static_cast<unsigned>(snap.month),
                 static_cast<unsigned>(snap.day), WEEK_NAMES_CN[snap.weekday % 7]);
        snprintf(wxLine, sizeof(wxLine), "%s %.0f°", wmoCondCn(effWmo), effTemp);
        snprintf(envBuf, sizeof(envBuf), "%u%% · %u级", static_cast<unsigned>(effHum), static_cast<unsigned>(effBft));
    } else {
        snprintf(dateBuf, sizeof(dateBuf), "%02u/%02u %s", static_cast<unsigned>(snap.month),
                 static_cast<unsigned>(snap.day), WEEK_NAMES[snap.weekday % 7]);
        snprintf(wxLine, sizeof(wxLine), "%s %.0fC", wmoCondEn(effWmo, effDay), effTemp);
        snprintf(envBuf, sizeof(envBuf), "%u%% BFT%u", static_cast<unsigned>(effHum), static_cast<unsigned>(effBft));
    }
    const float roomT = snap.ahtOk ? snap.tempC : 24.6f;
    const uint8_t roomH = snap.ahtOk ? static_cast<uint8_t>(snap.humidityPct) : static_cast<uint8_t>(41);

    // FW-22: per-digit telemetry roll tracking with right-to-left 25ms cascade on carry.
    const uint8_t nextD[6] = {
        static_cast<uint8_t>(dispHour / 10),
        static_cast<uint8_t>(dispHour % 10),
        static_cast<uint8_t>(snap.minute / 10),
        static_cast<uint8_t>(snap.minute % 10),
        static_cast<uint8_t>(snap.second / 10),
        static_cast<uint8_t>(snap.second % 10)
    };
    if (!digitsPrimed_) {
        for (int i = 0; i < 6; ++i) {
            prevDigits_[i] = nextD[i];
            curDigits_[i] = nextD[i];
            animStartMs_[i] = 0;
        }
        digitsPrimed_ = true;
    } else {
        int cascade = 0;
        for (int i = 5; i >= 0; --i) {
            if (nextD[i] != curDigits_[i]) {
                prevDigits_[i] = curDigits_[i];
                curDigits_[i] = nextD[i];
                animStartMs_[i] = nowMs + static_cast<uint32_t>(cascade) * 25UL;
                ++cascade;
            }
        }
    }
    auto digitProg = [&](int i) -> float {
        if (animStartMs_[i] == 0) return 1.0f;
        const int32_t el = static_cast<int32_t>(nowMs - animStartMs_[i]);
        if (el <= 0) return 0.0f;
        if (el >= 225) return 1.0f;
        return static_cast<float>(el) / 225.0f;
    };
    auto drawRollDigit = [&](const RhineOflFont& font, int idx, int x, int y, int dir, bool lockLine,
                             bool on = true, int clipY0 = -1, int clipY1 = -1) {
        const char oc = static_cast<char>('0' + prevDigits_[idx]);
        const char nc = static_cast<char>('0' + curDigits_[idx]);
        LoneTrailKit::drawOflDigitTelemetryRoll(gfx, font, oc, nc, digitProg(idx), x, y, dir, on, lockLine, clipY0, clipY1);
    };
    // #FW-33: track dial transitions for 260ms Worm liquid dots on RL-02 / RL-03 (no jump on first entry)
    if (wormPrevDial_ == 255) {
        wormPrevDial_ = wormFromDial_ = dial;
        wormDialStartMs_ = 0;
    } else if (dial != wormPrevDial_) {
        wormFromDial_ = wormPrevDial_;
        wormPrevDial_ = dial;
        wormDialStartMs_ = nowMs;
    }
    const float dialWormP = (wormDialStartMs_ != 0 && (nowMs - wormDialStartMs_) < 260UL)
        ? (static_cast<float>(nowMs - wormDialStartMs_) / 260.0f) : 1.0f;

    if (dial == 0) {
        // #FW-43 Arknights/Lone Trail 1/3: High-contrast chamfer badge 01 + L1 datum line +
        // RH_M48 hero HH:MM + right L3 inverse black-digit mechanical seconds wheel
        // (4-GRAY shows L1 prev/next peeking seconds for depth-of-field; 1-BIT hides them!)
        const bool g4 = (cfg.grayMode != 0) && gfx.grayEnabled();
        // Top datum line (L1) starting cleanly AFTER topMeta (zero stub on left!)
        char topMeta[40];
        snprintf(topMeta, sizeof(topMeta), "%02u/%02u %s  %.0fC %s",
                 static_cast<unsigned>(snap.month), static_cast<unsigned>(snap.day),
                 WEEK_NAMES[snap.weekday % 7], static_cast<double>(effTemp), wmoCondEn(effWmo, effDay));
        const int mw = gfx.measureText35Width(topMeta, 4);
        const int lineX0 = 28 + mw + 4;
        if (lineX0 < 220) {
            if (g4) gfx.drawHLineGray(lineX0, 5, 222 - lineX0, GfxCanvas::GRAY_1);
            else    gfx.drawHLine(lineX0, 5, 222 - lineX0, true);
        }
        // Chamfered solid badge x=0..22, y=0..10 (right-top corner clipped)
        for (int by = 0; by <= 10; ++by) {
            const int maxX = (by < 4) ? (22 - (4 - by)) : 22;
            if (g4) gfx.drawHLineGray(0, by, maxX + 1, GfxCanvas::GRAY_3);
            else    gfx.drawHLine(0, by, maxX + 1, true);
        }
        if (g4) gfx.drawText35Gray(6, 3, "01", GfxCanvas::GRAY_0, 4);
        else    gfx.drawText35(6, 3, "01", false, 4);
        if (g4) gfx.drawText35Gray(28, 3, topMeta, GfxCanvas::GRAY_2, 4);
        else    gfx.drawText35(28, 3, topMeta, true, 4);

        // Top-right 3-dot Worm indicator aligned at y=5 across all 3 dials
        LoneTrailKit::drawWormDots(gfx, 248, 5, 3, static_cast<int>(wormFromDial_), static_cast<int>(dial), dialWormP, 9, 1, 3, true);

        // Center-left oversized Montserrat RH_M48 HH:MM with Swiss negative space
        const int cw0 = LoneTrailKit::measureOflChar(RH_M48, static_cast<char>('0' + curDigits_[0]));
        const int cw1 = LoneTrailKit::measureOflChar(RH_M48, static_cast<char>('0' + curDigits_[1]));
        const int cw2 = LoneTrailKit::measureOflChar(RH_M48, static_cast<char>('0' + curDigits_[2]));
        const int cw3 = LoneTrailKit::measureOflChar(RH_M48, static_cast<char>('0' + curDigits_[3]));
        const int cwColon = LoneTrailKit::measureOflChar(RH_M48, ':');
        int rx = 6;
        drawRollDigit(RH_M48, 0, rx, 14, +1, true); rx += cw0;
        drawRollDigit(RH_M48, 1, rx, 14, +1, true); rx += cw1;
        LoneTrailKit::drawOflText(gfx, RH_M48, ":", rx, 14, true); rx += cwColon;
        drawRollDigit(RH_M48, 2, rx, 14, +1, true); rx += cw2;
        drawRollDigit(RH_M48, 3, rx, 14, +1, true);
        agingDigitRect_ = { static_cast<int16_t>(rx), static_cast<int16_t>(14),
                            static_cast<int16_t>(rx + cw3), static_cast<int16_t>(14 + RH_M48.asc) };

        // Bottom left subtle L2 telemetry footer
        char footL[36];
        if (snap.ahtOk) snprintf(footL, sizeof(footL), "IN %.1fC  RH %u%%", static_cast<double>(roomT), static_cast<unsigned>(roomH));
        else snprintf(footL, sizeof(footL), "IN --.-C  RH --%%");
        if (g4) {
            gfx.drawText35Gray(7, 56, footL, GfxCanvas::GRAY_2, 4);
            if (mode12h) gfx.drawText35Gray(162, 56, ampm, GfxCanvas::GRAY_2, 4);
            gfx.drawHLineGray(7, 52, 184, GfxCanvas::GRAY_1);
        } else {
            gfx.drawText35(7, 56, footL, true, 4);
            if (mode12h) gfx.drawText35(162, 56, ampm, true, 4);
            gfx.drawHLine(7, 52, 184, true);
        }
        // Subtle 1px minute sweep accent along y=52
        const int sweepW = max(1, static_cast<int>(lroundf(184.0f * (static_cast<float>(snap.second) / 60.0f))));
        if (g4) gfx.drawHLineGray(7, 52, sweepW, GfxCanvas::GRAY_3);

        // Right mechanical seconds drum (x=198..251): center active L3 solid inverse badge (y=24..48)
        constexpr int secBx = 198, secBy = 24, secBw = 53, secBh = 25;
        if (g4) {
            // 4-GRAY depth-of-field peeking previous/next seconds in L1!
            char sPrev[4], sNext[4];
            snprintf(sPrev, sizeof(sPrev), "%02u", static_cast<unsigned>((snap.second + 59) % 60));
            snprintf(sNext, sizeof(sNext), "%02u", static_cast<unsigned>((snap.second + 1) % 60));
            const int pw = LoneTrailKit::measureOflText(RH_M28, sPrev);
            const int nw = LoneTrailKit::measureOflText(RH_M28, sNext);
            uint8_t tmp[GfxCanvas::BANDS][GfxCanvas::W]{};
            GfxCanvas sg(tmp);
            LoneTrailKit::drawOflText(sg, RH_M28, sPrev, secBx + (secBw - pw) / 2, 13, true);
            for (int py = 14; py <= 21; ++py)
                for (int px = secBx; px < secBx + secBw; ++px)
                    if (sg.getPixel(px, py)) gfx.setPixelGray(px, py, GfxCanvas::GRAY_1);
            sg.clear(false);
            LoneTrailKit::drawOflText(sg, RH_M28, sNext, secBx + (secBw - nw) / 2, 49, true);
            for (int py = 51; py <= 58; ++py)
                for (int px = secBx; px < secBx + secBw; ++px)
                    if (sg.getPixel(px, py)) gfx.setPixelGray(px, py, GfxCanvas::GRAY_1);
        }
        // Center active solid L3 inverse badge with black cutout rolling RH_M28 seconds
        if (g4) gfx.fillRectGray(secBx, secBy, secBw, secBh, GfxCanvas::GRAY_3);
        else    gfx.fillRect(secBx, secBy, secBw, secBh, true);
        const int sAdv0 = LoneTrailKit::measureOflChar(RH_M28, static_cast<char>('0' + curDigits_[4]));
        const int sAdv1 = LoneTrailKit::measureOflChar(RH_M28, static_cast<char>('0' + curDigits_[5]));
        const int sx0 = secBx + (secBw - (sAdv0 + sAdv1)) / 2;
        const int sy = secBy + (secBh - static_cast<int>(RH_M28.asc)) / 2;
        drawRollDigit(RH_M28, 4, sx0, sy, +1, false, false, secBy + 1, secBy + secBh - 2);
        drawRollDigit(RH_M28, 5, sx0 + sAdv0, sy, +1, false, false, secBy + 1, secBy + secBh - 2);
        if (!g4) {
            // 1-BIT clean label under solid badge (NO peeking ghost seconds!)
            LoneTrailKit::drawMicro35Centered(gfx, secBx + secBw / 2, 54, mode12h ? ampm : "SEC", true);
        }
    } else if (dial == 1) {
        // #FW-43 Arknights/Lone Trail 2/3: REAL NASA 3D Earth Space Horizon (PSRAM LUT + 1-2Hz cache)
        const bool g4 = (cfg.grayMode != 0) && gfx.grayEnabled();
        const float hour24 = static_cast<float>(snap.hour) + static_cast<float>(snap.minute) / 60.0f + static_cast<float>(snap.second) / 3600.0f;
        const float viewLon = EarthHorizonRenderer::lonForTzOffsetSec(cfg.tzOffsetSec);
        gEarthHorizon.renderBackdrop(gfx, hour24, nowMs, g4, viewLon);

        // Gliding L3 orbital satellite dot high in deep space
        const float satP = fmodf(static_cast<float>(nowMs) * 0.000018f, 1.0f);
        const int satX = 128 + static_cast<int>(lroundf(satP * 112.0f));
        const int satY = 12 - static_cast<int>(lroundf(sinf(satP * 3.14159f) * 5.0f));
        if (satX >= 120 && satX < GfxCanvas::W - 2 && satY >= 3 && satY < 16) {
            if (g4) {
                gfx.setPixelGray(satX, satY, GfxCanvas::GRAY_3);
                gfx.setPixelGray(satX - 1, satY, GfxCanvas::GRAY_1);
                gfx.setPixelGray(satX + 1, satY, GfxCanvas::GRAY_1);
            } else {
                gfx.setPixel(satX, satY, true);
            }
        }

        // Top-right 3-dot Worm indicator aligned at y=5
        LoneTrailKit::drawWormDots(gfx, 248, 5, 3, static_cast<int>(wormFromDial_), static_cast<int>(dial), dialWormP, 9, 1, 3, true);

        // Razor-sharp pure-space UI clock in top-left (NO dithering on text!)
        const int timeW = LoneTrailKit::measureOflText(RH_M30, hm);
        const int m2W = LoneTrailKit::measureOflChar(RH_M30, hm[4]);
        drawOflGrayClock(gfx, RH_M30, hm, 4, 2, GfxCanvas::GRAY_3);
        agingDigitRect_ = { static_cast<int16_t>(4 + timeW - m2W), static_cast<int16_t>(2),
                            static_cast<int16_t>(4 + timeW), static_cast<int16_t>(2 + RH_M30.asc) };
        drawOflGrayClock(gfx, RH_JB15, ss, 4 + timeW + 3, 13, GfxCanvas::GRAY_2);
        char phaseWx[32];
        snprintf(phaseWx, sizeof(phaseWx), "%s  %s %.0fC",
                 EarthHorizonRenderer::phaseTagForHour(hour24),
                 wmoCondEn(effWmo, effDay), static_cast<double>(effTemp));
        if (g4) {
            gfx.drawHLineGray(5, 31, 12, GfxCanvas::GRAY_2);
            gfx.drawText35Gray(21, 29, phaseWx, GfxCanvas::GRAY_2, 4);
        } else {
            gfx.drawHLine(5, 31, 12, true);
            gfx.drawText35(21, 29, phaseWx, true, 4);
        }
    } else {
        // #FW-43 Arknights/Lone Trail 3/3: Slanted matte L1 left panel + right pure-black desk dashboard
        const bool g4 = (cfg.grayMode != 0) && gfx.grayEnabled();
        bool pcConn = false;
        uint8_t cpuPct = 0, gpuPct = 0, gpuTempC = 0, sparkN = 0;
        uint8_t cpuSpark[32]{}, gpuSpark[32]{};
        if (pcDashGetter_) pcDashGetter_(nowMs, pcConn, cpuPct, gpuPct, gpuTempC, cpuSpark, gpuSpark, sparkN);
        const bool hasMedia = snap.mediaValid && snap.mediaTitle[0] != '\0';

        // Left slanted L1 matte panel (x=0..108 top slanting to x=0..95 bottom)
        for (int py = 0; py < GfxCanvas::H; ++py) {
            const int edgeX = 108 - (py * 13) / GfxCanvas::H;
            if (g4) {
                gfx.drawHLineGray(0, py, edgeX, GfxCanvas::GRAY_1);
            } else {
                if (py == 0 || py == GfxCanvas::H - 1) gfx.drawHLine(0, py, edgeX, true);
                else { gfx.setPixel(0, py, true); gfx.setPixel(edgeX - 1, py, true); }
            }
        }
        // Inside left panel: crisp HH:MM + SS + date/wx with clean vertical moats
        const int hmW3 = LoneTrailKit::measureOflText(RH_M30, hm);
        const int m2W3 = LoneTrailKit::measureOflChar(RH_M30, hm[4]);
        drawOflGrayClock(gfx, RH_M30, hm, 5, 6, GfxCanvas::GRAY_3);
        agingDigitRect_ = { static_cast<int16_t>(5 + hmW3 - m2W3), static_cast<int16_t>(6),
                            static_cast<int16_t>(5 + hmW3), static_cast<int16_t>(6 + RH_M30.asc) };
        drawOflGrayClock(gfx, RH_JB15, ss, 6, 36, GfxCanvas::GRAY_2);
        char leftSub[28];
        snprintf(leftSub, sizeof(leftSub), "%02u/%02u  %.0fC %s",
                 static_cast<unsigned>(snap.month), static_cast<unsigned>(snap.day),
                 static_cast<double>(effTemp), wmoCondEn(effWmo, effDay));
        if (g4) gfx.drawText35Gray(6, 53, leftSub, GfxCanvas::GRAY_2, 4);
        else    gfx.drawText35(6, 53, leftSub, true, 4);

        // Top-right 3-dot Worm indicator aligned at y=5
        LoneTrailKit::drawWormDots(gfx, 248, 5, 3, static_cast<int>(wormFromDial_), static_cast<int>(dial), dialWormP, 9, 1, 3, true);

        auto drawTag = [&](int tx, int ty, int tw, const char* txt) {
            if (g4) {
                gfx.fillRectGray(tx, ty, tw, 10, GfxCanvas::GRAY_3);
                const int lw = gfx.measureText35Width(txt, 4);
                gfx.drawText35Gray(tx + (tw - lw) / 2, ty + 3, txt, GfxCanvas::GRAY_0, 4);
            } else {
                gfx.fillRect(tx, ty, tw, 10, true);
                const int lw = gfx.measureText35Width(txt, 4);
                gfx.drawText35(tx + (tw - lw) / 2, ty + 3, txt, false, 4);
            }
        };

        // #FW-44: Top row (hasMedia) and Bottom row (pcConn) are 100% DECOUPLED!
        if (hasMedia) {
            drawTag(115, 12, 24, snap.mediaPlaying ? "PLAY" : "PAUS");
            drawClockMarqueeMix(gfx, 143, 12, 106, snap.mediaTitle, nowMs, GfxCanvas::GRAY_3);
            const float pf = (snap.mediaDurSec > 0) ? constrain(static_cast<float>(snap.mediaPosSec) / static_cast<float>(snap.mediaDurSec), 0.0f, 1.0f) : 0.35f;
            const int px0 = 115, pyBar = 26, pw = 133;
            if (g4) {
                gfx.drawHLineGray(px0, pyBar, pw, GfxCanvas::GRAY_1);
                gfx.fillRectGray(px0, pyBar - 1, max(2, static_cast<int>(lroundf(pw * pf))), 3, GfxCanvas::GRAY_3);
            } else {
                gfx.drawHLine(px0, pyBar, pw, true);
                gfx.fillRect(px0, pyBar - 1, max(2, static_cast<int>(lroundf(pw * pf))), 2, true);
            }
        } else {
            char inNum[12], rhBuf[12];
            if (snap.ahtOk) snprintf(inNum, sizeof(inNum), "%.1fC", static_cast<double>(roomT));
            else snprintf(inNum, sizeof(inNum), "--.-C");
            snprintf(rhBuf, sizeof(rhBuf), "%u%%", static_cast<unsigned>(roomH));
            const char* comfort = (!snap.ahtOk) ? "LOCAL" : (roomH < 35 ? "DRY" : (roomH > 68 ? "HUMID" : "COMFORT"));
            drawTag(114, 13, 18, "IN");
            if (g4) {
                gfx.drawTextGray(136, 11, inNum, 2, GfxCanvas::GRAY_3);
                gfx.drawText35Gray(203, 11, rhBuf, GfxCanvas::GRAY_2, 4);
                gfx.drawText35Gray(203, 19, comfort, GfxCanvas::GRAY_2, 4);
            } else {
                gfx.drawText(136, 11, inNum, 2, true);
                gfx.drawText35(203, 11, rhBuf, true, 4);
                gfx.drawText35(203, 19, comfort, true, 4);
            }
        }

        // Precision 1px divider between independent top/bottom panels
        if (g4) gfx.drawHLineGray(111, 31, 138, GfxCanvas::GRAY_1);
        else    gfx.drawHLine(111, 31, 138, true);

        if (pcConn) {
            // Dual mini 4-level area waveforms for CPU / GPU (independent of music!)
            char cb[12], gb[12];
            snprintf(cb, sizeof(cb), "%u%%", static_cast<unsigned>(cpuPct));
            snprintf(gb, sizeof(gb), "%u%%", static_cast<unsigned>(gpuPct));
            drawTag(113, 36, 20, "CPU");
            drawTag(183, 36, 20, "GPU");
            if (g4) {
                gfx.drawTextGray(136, 37, cb, 1, GfxCanvas::GRAY_3);
                gfx.drawTextGray(206, 37, gb, 1, GfxCanvas::GRAY_3);
            } else {
                gfx.drawText(136, 37, cb, 1, true);
                gfx.drawText(206, 37, gb, 1, true);
            }
            drawDashAreaWave(gfx, 113, 59, 64, 11, cpuSpark, sparkN > 1 ? sparkN : 0, false);
            drawDashAreaWave(gfx, 183, 59, 66, 11, gpuSpark, sparkN > 1 ? sparkN : 0, false);
        } else {
            char outNum[12], outTag[18];
            snprintf(outNum, sizeof(outNum), "%.1fC", static_cast<double>(effTemp));
            snprintf(outTag, sizeof(outTag), "%s %u%%", wmoCondEn(effWmo, effDay), static_cast<unsigned>(effHum));
            drawTag(113, 36, 22, "OUT");
            if (g4) {
                gfx.drawTextGray(139, 34, outNum, 2, GfxCanvas::GRAY_3);
                gfx.drawText35Gray(205, 38, outTag, GfxCanvas::GRAY_2, 4);
            } else {
                gfx.drawText(139, 34, outNum, 2, true);
                gfx.drawText35(205, 38, outTag, true, 4);
            }
            // Bottom precision temperature-delta caliper bar (-10C .. +40C)
            const int cx0 = 109, cx1 = 246, cyBar = 55;
            const int pIn  = cx0 + static_cast<int>(lroundf(constrain((roomT + 10.0f) / 50.0f, 0.0f, 1.0f) * (cx1 - cx0)));
            const int pOut = cx0 + static_cast<int>(lroundf(constrain((effTemp + 10.0f) / 50.0f, 0.0f, 1.0f) * (cx1 - cx0)));
            const int pLo = min(pIn, pOut), pHi = max(pIn, pOut);
            if (g4) {
                gfx.drawHLineGray(cx0, cyBar - 2, cx1 - cx0, GfxCanvas::GRAY_1);
                gfx.drawHLineGray(cx0, cyBar + 2, cx1 - cx0, GfxCanvas::GRAY_1);
                gfx.fillRectGray(pLo, cyBar - 1, max(2, pHi - pLo), 3, GfxCanvas::GRAY_3);
                gfx.drawVLineGray(pIn, cyBar - 3, 7, GfxCanvas::GRAY_3);
                gfx.drawVLineGray(pOut, cyBar - 3, 7, GfxCanvas::GRAY_3);
            } else {
                gfx.drawHLine(cx0, cyBar, cx1 - cx0, true);
                gfx.drawVLine(pIn, cyBar - 3, 7, true);
                gfx.drawVLine(pOut, cyBar - 3, 7, true);
            }
        }
    }
}
