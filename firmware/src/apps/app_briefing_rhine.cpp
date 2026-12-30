#include "apps/app_briefing_internal.h"
#include "ui/lone_trail_kit.h"
#include "drivers/custom_card_store.h"
#include "ui/m3e_kit.h"
#include "apps/app_audio.h"
#include "drivers/sensors.h"
#include <math.h>
#include <stdio.h>

using namespace briefing_internal;

void AppBriefing::renderLoneTrail(GfxCanvas& gfx, const SensorSnapshot& snap,
                                  const DeviceSettings& cfg, uint32_t nowMs) {
    gfx.clear(false);
    const bool zh = (cfg.language == 1);
    const bool g4 = (cfg.grayMode != 0);
    const uint8_t card = (card_ < 6) ? card_ : 0;
    // FW-19 card switch: 140ms easeOut tick-highlight slide + 100ms content Bayer erase.
    // FW-22: transition timestamp starts at the input event (noteCardChange) so page/temp
    // rolls animate immediately on the first rendered frame after the key press.
    bool motionActive = false;
    const uint8_t prevEarCard = earLastCard_;
    const bool cardChangedNow = (earLastCard_ != card);
    if (cardChangedNow) {
        if (prevEarCard == 255) {
            if (cardRollPrimed_ && cardRollStartMs_ != 0 && cardRollPrev_ != card) {
                // Card was switched before the first render (host/edge path): honor its transition.
                earSlideStartMs_ = cardRollStartMs_;
                wipeStartMs_ = cardRollStartMs_;
                earLastCard_ = card;
            } else {
                cardRollPrev_ = card;
                cardRollDir_ = 1;
                cardRollStartMs_ = 0;
                cardRollPrimed_ = false;
                earSlideStartMs_ = nowMs - 1000UL;
                wipeStartMs_ = nowMs - 1000UL;
                earLastCard_ = card;
            }
        } else {
            bool usedRecorded = cardRollPrimed_ && cardRollPrev_ == prevEarCard && cardRollStartMs_ != 0;
            if (!usedRecorded) {
                cardRollPrev_ = prevEarCard;
                cardRollDir_ = (prevEarCard == 5 && card == 0) ? 1
                             : ((prevEarCard == 0 && card == 5) ? -1 : (card > prevEarCard ? 1 : -1));
                cardRollStartMs_ = nowMs;
                cardRollPrimed_ = true;
            }
            const uint32_t transStart = usedRecorded ? cardRollStartMs_ : nowMs;
            earSlideStartMs_ = transStart;
            wipeStartMs_ = transStart;
            earLastCard_ = card;
        }
    }
    // FW-20 Rhine scientific archive catalogue card names (01..06)
    const char* earCn[6] = {"总览", "媒体", "气象", "环境", "摘要", "待办"};
    const char* earEn[6] = {"OVERVIEW", "MEDIA", "WEATHER", "CLIMATE", "SUMMARY", "TASKS"};
    auto drawDegreeRing = [&](int x, int y) {
        // 4x4 crisp degree ring for OFL temperatures (RH_M30 has '.'/'-' glyphs, no multibyte '°')
        gfx.setPixel(x + 1, y, true);     gfx.setPixel(x + 2, y, true);
        gfx.setPixel(x, y + 1, true);     gfx.setPixel(x + 3, y + 1, true);
        gfx.setPixel(x, y + 2, true);     gfx.setPixel(x + 3, y + 2, true);
        gfx.setPixel(x + 1, y + 3, true); gfx.setPixel(x + 2, y + 3, true);
    };

    // #FW-32 [FW-02]: Clean 3-zone header — ZERO duplicate sliding bar!
    //   Left   : 01/06..06/06 inverse badge (x=0..51, y=0..11, y=12 black moat before y=13 rule)
    //   Middle : clean page label (no redundant hatch/tick slider!)
    //   Right  : SOLE progress indicator — 6-dot M3E Worm liquid bridge (260ms, 60FPS)
    gfx.fillRect(0, 0, 52, 12, true);
    {
        char pgBuf[12];
        snprintf(pgBuf, sizeof(pgBuf), "%02u/06", static_cast<unsigned>(card + 1));
        const int pw = gfx.measureTextWidth(pgBuf, 1);
        gfx.drawText((52 - pw) / 2, 2, pgBuf, 1, false);
    }
    {
        const char* hLbl = zh ? earCn[card] : earEn[card];
        if (zh) gfx.drawTextMix(60, 1, hLbl, true);
        else    gfx.drawText(60, 2, hLbl, 1, true);
    }
    float topWormP = 1.0f;
    if (cardRollPrimed_ && cardRollStartMs_ != 0 && (nowMs - cardRollStartMs_) < 260UL) {
        topWormP = static_cast<float>(nowMs - cardRollStartMs_) / 260.0f;
        motionActive = true;
    }
    LoneTrailKit::drawWormDots(gfx, 248, 6, 6,
                               static_cast<int>(cardRollPrimed_ ? cardRollPrev_ : card),
                               static_cast<int>(card),
                               topWormP, 9, 1, 3, true);
    if (g4) gfx.drawHLineGray(0, 13, 253, GfxCanvas::GRAY_1);
    else    gfx.drawHLine(0, 13, 253, true);

    if (card == 0) {
        // RL-10 archive index briefing: 3 rows y=15/27/39 (end y=48), divider y=50, music y=53..62
        if (g4) gfx.drawVLineGray(142, 15, 33, GfxCanvas::GRAY_1);
        else    gfx.drawVLine(142, 15, 33, true);
        if (g4) gfx.fillRectGray(4, 19, 3, 3, GfxCanvas::GRAY_2);
        else    gfx.fillRect(4, 19, 3, 3, true);
        char l1[48], l2[40], l3[40];
        if (zh) {
            const char* wc = snap.weatherOk ? briefWmoCn(snap.weatherCode) : "同步中";
            const float wxT = (snap.weatherTempC > -0.5f && snap.weatherTempC < 0.0f) ? 0.0f : snap.weatherTempC;
            if (snap.ahtOk) snprintf(l1, sizeof(l1), "%s %.0f° / 室内 %.1f°", wc, wxT, snap.tempC);
            else snprintf(l1, sizeof(l1), "%s %.0f° / 室内 --", wc, wxT);
            snprintf(l2, sizeof(l2), "专注 %uM (%u/%u)", static_cast<unsigned>(snap.todayPomoMin),
                     static_cast<unsigned>(snap.todayPomoRounds), static_cast<unsigned>(cfg.pomoRounds));
            if (snap.biliOk) snprintf(l3, sizeof(l3), "B站粉丝 %d", static_cast<int>(snap.biliFollower));
            else snprintf(l3, sizeof(l3), "B站粉丝 --");
        } else {
            const char* wc = snap.weatherOk ? briefWmoEn(snap.weatherCode) : "SYNC";
            const float wxT = (snap.weatherTempC > -0.5f && snap.weatherTempC < 0.0f) ? 0.0f : snap.weatherTempC;
            if (snap.ahtOk) snprintf(l1, sizeof(l1), "%s %.0fC / IN %.1fC", wc, wxT, snap.tempC);
            else snprintf(l1, sizeof(l1), "%s %.0fC / IN --", wc, wxT);
            snprintf(l2, sizeof(l2), "FOCUS %uM (%u/%u)", static_cast<unsigned>(snap.todayPomoMin),
                     static_cast<unsigned>(snap.todayPomoRounds), static_cast<unsigned>(cfg.pomoRounds));
            if (snap.biliOk) snprintf(l3, sizeof(l3), "BILI %d", static_cast<int>(snap.biliFollower));
            else snprintf(l3, sizeof(l3), "BILI --");
        }
        gfx.drawTextMixClipped(11, 15, 128, l1, true);
        if (g4) gfx.fillRectGray(4, 31, 3, 3, GfxCanvas::GRAY_1);
        else    gfx.fillRect(4, 31, 3, 3, true);
        if (g4) gfx.drawTextMixClippedGray(11, 27, 128, l2, GfxCanvas::GRAY_2);
        else    gfx.drawTextMixClipped(11, 27, 128, l2, true);
        if (g4) gfx.fillRectGray(4, 43, 3, 3, GfxCanvas::GRAY_1);
        else    gfx.fillRect(4, 43, 3, 3, true);
        if (g4) gfx.drawTextMixClippedGray(11, 39, 128, l3, GfxCanvas::GRAY_2);
        else    gfx.drawTextMixClipped(11, 39, 128, l3, true);
        char r1[32], r2[40], r3[32];
        const int pending = store_.pendingTodoCount();
        const int total = store_.todoCount();
        snprintf(r1, sizeof(r1), "TODO %d/%d", pending, total);
        gfx.fillRect(150, 19, 3, 3, true);
        if (zh) gfx.drawTextMixClipped(157, 15, 92, r1, true);
        else gfx.drawText(157, 17, r1, 1, true);
        r2[0] = '\0'; r3[0] = '\0';
        int shown = 0;
        for (int i = 0; i < total && shown < 2; ++i) {
            const SdDataStore::TodoItem& ti = store_.todoAt(i);
            if (ti.done) continue;
            if (shown == 0) snprintf(r2, sizeof(r2), "%s", ti.text);
            else snprintf(r3, sizeof(r3), "%s", ti.text);
            ++shown;
        }
        gfx.fillRect(150, 31, 3, 3, true);
        if (pending == 0) {
            gfx.drawTextMixEllipsis(157, 27, 92, zh ? "暂无待办" : "NO PENDING", true);
        } else if (r2[0]) {
            gfx.drawTextMixEllipsis(157, 27, 92, r2, true);
        }
        // Row 3 stays completely empty unless there are >=2 pending todos (no fake bullet/text).
        if (pending >= 2 && r3[0]) {
            gfx.fillRect(150, 43, 3, 3, true);
            gfx.drawTextMixEllipsis(157, 39, 92, r3, true);
        }
        if (g4) gfx.drawHLineGray(4, 50, 246, GfxCanvas::GRAY_1);
        else    gfx.drawHLine(4, 50, 246, true);
        gfx.fillRect(4, 58, 3, 3, true);
        gfx.drawVLine(7, 55, 7, true);
        gfx.fillRect(8, 55, 3, 2, true);
        const bool hasMusic = snap.mediaValid && snap.mediaTitle[0] != '\0';
        gfx.drawTextMixEllipsis(13, 53, 198, hasMusic ? snap.mediaTitle : (zh ? "暂无播放" : "NO MEDIA"), true);
        char tm[16];
        if (hasMusic) snprintf(tm, sizeof(tm), "%02u:%02u", static_cast<unsigned>(snap.mediaPosSec / 60), static_cast<unsigned>(snap.mediaPosSec % 60));
        else snprintf(tm, sizeof(tm), "--:--");
        const int tmw = gfx.measureTextWidth(tm, 1);
        if (g4) gfx.drawTextGray(249 - tmw, 55, tm, 1, GfxCanvas::GRAY_2);
        else    gfx.drawText(249 - tmw, 55, tm, 1, true);
    } else {
    // Cards 1..5: full-height Rhine dossier (bottom hint text removed; y=14..61 is available)
    // (#FW-32: header title already drawn cleanly once at x=60; duplicate draw at x=134 removed.)
    if (card == 1) {
        // FW-19 media card: real play-state tag + mm:ss/mm:ss + true pos/dur progress rail.
        const bool hasMedia = snap.mediaValid;
        const bool playing = hasMedia && snap.mediaPlaying;
        const char* mt = (hasMedia && snap.mediaTitle[0]) ? snap.mediaTitle : (zh ? "暂无媒体" : "NO MEDIA");
        const char* ma = hasMedia ? (snap.mediaArtist[0] ? snap.mediaArtist : "PC SMTC")
                                  : (zh ? "等待电脑媒体端" : "WAITING PC MEDIA");
        if (!hasMedia) {
            // #FW-30 [修-01]: de-duplicated clean empty state with >=5px gap above dashed line y=58..60
            const char* emptyT = zh ? "暂无媒体" : "NO MEDIA";
            const int ew = gfx.measureTextMix(emptyT);
            gfx.drawTextMix((GfxCanvas::W - ew) / 2, 18, emptyT, true);
            LoneTrailKit::drawInvertedBadge(gfx, (GfxCanvas::W - 64) / 2, 31, 64, 11, "NO MEDIA", nullptr, true);
            const char* wait = zh ? "打开电脑播放器后自动同步" : "OPEN PC PLAYER TO SYNC";
            const int ww = gfx.measureTextMix(wait);
            if (g4) gfx.drawTextMixGray((GfxCanvas::W - ww) / 2, 44, wait, GfxCanvas::GRAY_2);
            else    gfx.drawTextMix((GfxCanvas::W - ww) / 2, 44, wait, true);
            for (int x = 8; x <= 245; x += 6) {
                if (g4) gfx.drawHLineGray(x, 59, 3, GfxCanvas::GRAY_1);
                else    gfx.drawHLine(x, 59, 3, true);
            }
        } else {
            gfx.drawTextMixEllipsis(8, 16, 236, mt, true);
            if (g4) gfx.drawTextMixEllipsisGray(8, 28, 236, ma, GfxCanvas::GRAY_2);
            else    gfx.drawTextMixEllipsis(8, 28, 236, ma, true);
            // #FW-34 [修-06]: centered inside h=12 drawInvertedBadge with >=2px top/bottom margin!
            const char* tag = playing ? "PLAYING" : "PAUSED";
            const int tagW = gfx.measureTextWidth(tag, 1) + 12;
            LoneTrailKit::drawInvertedBadge(gfx, 8, 38, tagW, 12, tag, nullptr, true);
            char tmBuf[24];
            if (snap.mediaDurSec > 0) {
                snprintf(tmBuf, sizeof(tmBuf), "%02u:%02u / %02u:%02u",
                         static_cast<unsigned>(snap.mediaPosSec / 60), static_cast<unsigned>(snap.mediaPosSec % 60),
                         static_cast<unsigned>(snap.mediaDurSec / 60), static_cast<unsigned>(snap.mediaDurSec % 60));
            } else {
                snprintf(tmBuf, sizeof(tmBuf), "%02u:%02u / --:--",
                         static_cast<unsigned>(snap.mediaPosSec / 60), static_cast<unsigned>(snap.mediaPosSec % 60));
            }
            const int tw = gfx.measureTextWidth(tmBuf, 1);
            if (g4) gfx.drawTextGray(245 - tw, 41, tmBuf, 1, GfxCanvas::GRAY_2);
            else    gfx.drawText(245 - tw, 41, tmBuf, 1, true);
            if (snap.mediaDurSec > 0) {
                const float frac = constrain(static_cast<float>(snap.mediaPosSec) /
                                             static_cast<float>(snap.mediaDurSec), 0.0f, 1.0f);
                if (g4) {
                    gfx.drawSwissProgressBarGray(8, 54, 238, 4, frac, true);
                } else {
                    gfx.drawHLine(8, 56, 238, true);
                    const int px = 8 + static_cast<int>(lroundf(frac * 237.0f));
                    if (px > 8) gfx.fillRect(8, 54, px - 8, 3, true);
                    gfx.drawVLine(px, 52, 6, true);
                    if (playing && ((nowMs / 350UL) & 1UL) == 0) gfx.setPixel(px, 51, true);
                }
            } else {
                for (int x = 8; x <= 245; x += 6) {
                    if (g4) gfx.drawHLineGray(x, 56, 3, GfxCanvas::GRAY_1);
                    else    gfx.drawHLine(x, 56, 3, true);
                }
            }
        }
    } else if (card == 2) {
        // FW-19 weather A+: left today hero + Swiss axis slider + right 6-day icons/range bars/hi-lo/weekday.
        int todayLo = static_cast<int>(lroundf(snap.weatherTempC));
        int todayHi = todayLo;
        if (snap.dailyWxCount >= 1) {
            todayLo = snap.dailyWx[0].tMin;
            todayHi = snap.dailyWx[0].tMax;
        } else if (snap.hasWeatherMinMax) {
            todayLo = static_cast<int>(lroundf(snap.weatherTempMinC));
            todayHi = static_cast<int>(lroundf(snap.weatherTempMaxC));
        }
        if (todayLo > todayHi) { const int tt = todayLo; todayLo = todayHi; todayHi = tt; }
        const int days = constrain(static_cast<int>(snap.dailyWxCount), 0, 7);
        // FW-21 left hero (x=4..88, y=16..62):
        //   icon (15,17) + short condition (4,34) | RH_M40 / RH_M30 hero temp top y=16
        //   (y=14..15 strictly pure black) + 4x4 degree ring with >=3px gap to axis x=91
        //   bottom row y=51..61: micro low/high (4,54) + humidity/wind (>=4px gap, <=x88).
        // FW-27: 03/06 left hero centered on axis lcx=46 (x=4..88); y=14..15 strictly pure black
        constexpr int WX_LCX = 46;
        char tempBuf[10];
        snprintf(tempBuf, sizeof(tempBuf), "%.0f", snap.weatherTempC);
        const bool bigHero = (strlen(tempBuf) <= 2);
        const RhineOflFont& tfont = bigHero ? RH_M40 : RH_M30;
        // FW-22: roll hero temperature on card entry or integer change (clipY0=16 keeps y14..15 black).
        if (!wxRollPrimed_) {
            strncpy(wxOldBuf_, tempBuf, sizeof(wxOldBuf_) - 1); wxOldBuf_[sizeof(wxOldBuf_) - 1] = '\0';
            strncpy(wxCurBuf_, tempBuf, sizeof(wxCurBuf_) - 1); wxCurBuf_[sizeof(wxCurBuf_) - 1] = '\0';
            wxRollStartMs_ = 0;
            wxRollDir_ = 1;
            wxRollPrimed_ = true;
        } else if (strcmp(tempBuf, wxCurBuf_) != 0) {
            auto parseTemp = [](const char* s) {
                int sign = 1, v = 0;
                if (*s == '-') { sign = -1; ++s; }
                while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); ++s; }
                return sign * v;
            };
            const int oldV = parseTemp(wxCurBuf_);
            const int newV = parseTemp(tempBuf);
            memcpy(wxOldBuf_, wxCurBuf_, sizeof(wxOldBuf_));
            memcpy(wxCurBuf_, tempBuf, sizeof(wxCurBuf_));
            wxRollDir_ = (newV >= oldV) ? 1 : -1;
            wxRollStartMs_ = (cardChangedNow && cardRollStartMs_ != 0) ? cardRollStartMs_ : nowMs;
        }
        int tw = 0;
        for (const char* p = tempBuf; *p; ++p) tw += LoneTrailKit::measureOflChar(tfont, *p);
        const int totalW = tw + 3 + 4; // digits + 3px gap + 4x4 degree ring
        const int grpW = 20 + 4 + totalW; // icon (~18px) + 4px gap + temp + deg
        int grpX = WX_LCX - grpW / 2;
        if (grpX < 4) grpX = 4;
        if (grpX + grpW - 1 > 87) grpX = 87 - grpW + 1;
        drawTieredWxIcon(gfx, grpX + 9, 17, snap.weatherCode);
        const int tx = grpX + 20 + 4;
        {
            float tprog = 1.0f;
            if (wxRollStartMs_ != 0) {
                const int32_t el = static_cast<int32_t>(nowMs - wxRollStartMs_);
                if (el <= 0) tprog = 0.0f;
                else if (el >= 220) tprog = 1.0f;
                else { tprog = static_cast<float>(el) / 220.0f; motionActive = true; }
            }
            const int ol = static_cast<int>(strlen(wxOldBuf_));
            int dx = tx;
            for (int k = 0; tempBuf[k]; ++k) {
                const char oldC = (k < ol) ? wxOldBuf_[k] : tempBuf[k];
                const int adv = LoneTrailKit::measureOflChar(tfont, tempBuf[k]);
                LoneTrailKit::drawOflDigitTelemetryRoll(gfx, tfont, oldC, tempBuf[k], tprog, dx, 16,
                                                        wxRollDir_, true, true);
                dx += adv;
            }
        }
        const int dx = tx + tw + 3, dy = 18;
        gfx.setPixel(dx + 1, dy, true);     gfx.setPixel(dx + 2, dy, true);
        gfx.setPixel(dx, dy + 1, true);     gfx.setPixel(dx + 3, dy + 1, true);
        gfx.setPixel(dx, dy + 2, true);     gfx.setPixel(dx + 3, dy + 2, true);
        gfx.setPixel(dx + 1, dy + 3, true); gfx.setPixel(dx + 2, dy + 3, true);
        const char* cond = zh ? briefWmoCn(snap.weatherCode) : briefWmoEn(snap.weatherCode);
        const int condW = gfx.measureTextMix(cond);
        // FW-27: center condition cleanly under the weather icon (left of hero digit so 0 overlap with RH_M40!)
        const int iconCx = grpX + 9;
        int condMaxW = (tx - 6 > 12) ? (tx - 6) : 12;
        int condX = iconCx - condW / 2;
        if (condX < 4) condX = 4;
        if (condX + condW > tx - 2) condX = (tx - 2 - condW >= 4) ? (tx - 2 - condW) : 4;
        if (condW <= condMaxW) gfx.drawTextMix(condX, 36, cond, true);
        else gfx.drawTextMixClipped(4, 36, condMaxW, cond, true);
        char lh[20];
        snprintf(lh, sizeof(lh), "%d/%d", todayLo, todayHi);
        const int lhW = static_cast<int>(strlen(lh)) * 4 - 1;
        const int windLv = constrain(static_cast<int>(lroundf(snap.weatherWindKmh / 5.5f)), 0, 9);
        char hwBuf[24];
        if (zh) snprintf(hwBuf, sizeof(hwBuf), "%u%% %d级", static_cast<unsigned>(snap.weatherHum), windLv);
        else snprintf(hwBuf, sizeof(hwBuf), "%u%% %dBFT", static_cast<unsigned>(snap.weatherHum), windLv);
        const int hwW = gfx.measureTextMix(hwBuf);
        const int botTotal = lhW + 4 + hwW;
        int bxL = WX_LCX - botTotal / 2;
        if (bxL < 4) bxL = 4;
        LoneTrailKit::drawMicro35(gfx, bxL, 54, lh, true);
        const int hwX = bxL + lhW + 4;
        if (hwX < 88) gfx.drawTextMixEllipsis(hwX, 52, 88 - hwX, hwBuf, true);

        // Right future 6-day columns x=95..249
        const int futureDays = (days >= 2) ? (days - 1) : 0;
        int minAll = 99, maxAll = -99;
        for (int i = 0; i < 6; ++i) {
            const int idx = i + 1;
            if (idx >= days) break;
            const SensorSnapshot::DailySlot& slot = snap.dailyWx[idx];
            if (slot.tMin < minAll) minAll = slot.tMin;
            if (slot.tMax > maxAll) maxAll = slot.tMax;
        }
        if (futureDays > 0) {
            const int span = (maxAll > minAll) ? (maxAll - minAll) : 1;
            const char* wkc[7] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
            const char* wke[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
            // #FW-30 [修-02]: continuous 6-day high/low temperature trend curves (solid hi + dashed lo)
            int cxs[6]{}, yHis[6]{}, yLos[6]{};
            int nCols = 0;
            for (int i = 0; i < 6; ++i) {
                const int idx = i + 1;
                if (idx >= days) break;
                const SensorSnapshot::DailySlot& slot = snap.dailyWx[idx];
                const int bx = 95 + i * 25;
                const int cx = bx + 12;
                drawTieredWxIcon(gfx, cx, 16, slot.wmoCode);
                int yHi = 29 + ((maxAll - slot.tMax) * 10) / span;
                int yLo = 29 + ((maxAll - slot.tMin) * 10) / span;
                if (yHi < 29) yHi = 29; if (yHi > 39) yHi = 39;
                if (yLo < 29) yLo = 29; if (yLo > 39) yLo = 39;
                if (yLo < yHi) { const int tt = yLo; yLo = yHi; yHi = tt; }
                cxs[nCols] = cx; yHis[nCols] = yHi; yLos[nCols] = yLo;
                nCols++;
                char tb[16];
                snprintf(tb, sizeof(tb), "%d/%d", static_cast<int>(slot.tMin), static_cast<int>(slot.tMax));
                if (g4) gfx.drawText35Gray(cx - (static_cast<int>(strlen(tb)) * 4 - 1) / 2, 43, tb, GfxCanvas::GRAY_2, 4);
                else    LoneTrailKit::drawMicro35Centered(gfx, cx, 43, tb, true);
                if (zh) {
                    const char* wk = wkc[slot.weekday % 7];
                    const int ww = gfx.measureTextMix(wk);
                    if (g4) gfx.drawTextMixGray(bx + (25 - ww) / 2, 52, wk, GfxCanvas::GRAY_2);
                    else    gfx.drawTextMix(bx + (25 - ww) / 2, 52, wk, true);
                } else {
                    const char* wk = wke[slot.weekday % 7];
                    const int ww = gfx.measureTextWidth(wk, 1);
                    if (g4) gfx.drawTextGray(bx + (25 - ww) / 2, 54, wk, 1, GfxCanvas::GRAY_2);
                    else    gfx.drawText(bx + (25 - ww) / 2, 54, wk, 1, true);
                }
            }
            // FW-36: in 4-GRAY mode -> solid L2 low-temp curve vs crisp L3 high-temp curve!
            for (int i = 0; i < nCols; ++i) {
                if (i + 1 < nCols) {
                    if (g4) {
                        gfx.drawLineGray(cxs[i], yLos[i], cxs[i + 1], yLos[i + 1], GfxCanvas::GRAY_2);
                        gfx.drawLineGray(cxs[i], yHis[i], cxs[i + 1], yHis[i + 1], GfxCanvas::GRAY_3);
                    } else {
                        gfx.drawLine(cxs[i], yHis[i], cxs[i + 1], yHis[i + 1], true);
                        const int dx = cxs[i + 1] - cxs[i];
                        const int dy = yLos[i + 1] - yLos[i];
                        const int steps = (dx > 0) ? dx : 1;
                        for (int s = 0; s <= steps; s += 3) {
                            gfx.setPixel(cxs[i] + s, yLos[i] + (dy * s) / steps, true);
                        }
                    }
                }
                gfx.fillRect(cxs[i] - 1, yHis[i] - 1, 3, 3, true); // high-temp L3 3x3 node
                if (g4) gfx.fillRectGray(cxs[i] - 1, yLos[i] - 1, 2, 2, GfxCanvas::GRAY_2);
                else    gfx.fillRect(cxs[i] - 1, yLos[i] - 1, 2, 2, true);
            }
        } else {
            const int ww = gfx.measureTextMix(zh ? "天气同步中..." : "7-DAY SYNC...");
            gfx.drawTextMix(95 + (154 - ww) / 2, 32, zh ? "天气同步中..." : "7-DAY SYNC...", true);
        }
        // Swiss 1px vertical axis x=91 (L1 in gray mode) + L3 3x5 slider moving with current temp.
        if (g4) gfx.drawVLineGray(91, 15, 47, GfxCanvas::GRAY_1);
        else    gfx.drawVLine(91, 15, 47, true);
        int gMin = todayLo, gMax = todayHi;
        if (futureDays > 0) { if (minAll < gMin) gMin = minAll; if (maxAll > gMax) gMax = maxAll; }
        const int gSpan = (gMax > gMin) ? (gMax - gMin) : 1;
        const int sliderY = 15 + constrain((gMax - static_cast<int>(lroundf(snap.weatherTempC))) * 37 / gSpan, 0, 42);
        // FW-21: keep x=88..90 pure black between hero temp/degree ring and axis x=91;
        // place the 3x5 slider on the right side of the axis instead of intruding left.
        gfx.fillRect(92, constrain(sliderY, 15, 57), 3, 5, true);
} else if (card == 3) {
        // #FW-34 [修-08]: rich Swiss climate layout with RH bar + DRY/OK/WET stamp + real GL5528 LIGHT Lux!
        const int roomH = snap.ahtOk ? constrain(static_cast<int>(lroundf(snap.humidityPct)), 0, 100) : 0;
        const float humTarget = static_cast<float>(roomH) / 100.0f;
        // Left column (x=4..126): giant RH_M40 temp + RH Swiss progress bar + DRY/OK/WET comfort stamp
        char mb[16];
        if (snap.ahtOk) snprintf(mb, sizeof(mb), "%.1f", snap.tempC);
        else snprintf(mb, sizeof(mb), "--.-");
        if (!envRollPrimed_) {
            strncpy(envOldBuf_, mb, sizeof(envOldBuf_) - 1); envOldBuf_[sizeof(envOldBuf_) - 1] = '\0';
            strncpy(envCurBuf_, mb, sizeof(envCurBuf_) - 1); envCurBuf_[sizeof(envCurBuf_) - 1] = '\0';
            envRollStartMs_ = 0;
            envRollDir_ = 1;
            envRollPrimed_ = true;
        } else if (strcmp(mb, envCurBuf_) != 0) {
            const float oldV = static_cast<float>(atof(envCurBuf_));
            const float newV = static_cast<float>(atof(mb));
            memcpy(envOldBuf_, envCurBuf_, sizeof(envOldBuf_));
            memcpy(envCurBuf_, mb, sizeof(envCurBuf_));
            envRollDir_ = (newV >= oldV) ? 1 : -1;
            envRollStartMs_ = (cardChangedNow && cardRollStartMs_ != 0) ? cardRollStartMs_ : nowMs;
        }
        int mbw = 0;
        for (const char* p = mb; *p; ++p) mbw += LoneTrailKit::measureOflChar(RH_M30, *p);
        const int envTotalW = mbw + 2 + 4;
        const int envStartX = 64 - envTotalW / 2;
        {
            float eprog = 1.0f;
            if (envRollStartMs_ != 0) {
                const int32_t el = static_cast<int32_t>(nowMs - envRollStartMs_);
                if (el <= 0) eprog = 0.0f;
                else if (el >= 220) eprog = 1.0f;
                else { eprog = static_cast<float>(el) / 220.0f; motionActive = true; }
            }
            const int ol = static_cast<int>(strlen(envOldBuf_));
            int dx = envStartX;
            for (int k = 0; mb[k]; ++k) {
                const char oldC = (k < ol) ? envOldBuf_[k] : mb[k];
                const int adv = LoneTrailKit::measureOflChar(RH_M30, mb[k]);
                LoneTrailKit::drawOflDigitTelemetryRoll(gfx, RH_M30, oldC, mb[k], eprog, dx, 16, envRollDir_, true, true);
                dx += adv;
            }
        }
        drawDegreeRing(envStartX + mbw + 2, 20);
        // Bottom-left: RH badge + Swiss bar + comfort stamp
        const char* comfTag = !snap.ahtOk ? "OFF" : (roomH < 30 ? "DRY" : (roomH <= 65 ? "OK" : "WET"));
        LoneTrailKit::drawInvertedBadge(gfx, 4, 49, 20, 10, "RH", nullptr, true);
        LoneTrailKit::drawSwissProgressBar(gfx, 27, 51, 68, 6, humTarget, true);
        LoneTrailKit::drawInvertedBadge(gfx, 98, 49, 26, 10, comfTag, nullptr, true);

        // Clean 1px vertical Swiss divider
        if (g4) gfx.drawVLineGray(129, 15, 46, GfxCanvas::GRAY_1);
        else    gfx.drawVLine(129, 15, 46, true);

        // Right column (x=135..250): 3 structured Swiss parameter rows (HUMID / LIGHT / SOC)
        char vHum[16], vLux[16], vSoc[16];
        if (snap.ahtOk) snprintf(vHum, sizeof(vHum), "%d%%", roomH);
        else snprintf(vHum, sizeof(vHum), "--%%");
        snprintf(vLux, sizeof(vLux), "%u LX", static_cast<unsigned>(lroundf(snap.ldrLux)));
        if (snap.socTempC > 1.0f) snprintf(vSoc, sizeof(vSoc), "%.1fC", static_cast<double>(snap.socTempC));
        else snprintf(vSoc, sizeof(vSoc), "--.-C");

        struct EnvRow { int y; const char* tag; const char* val; const char* extra; };
        const EnvRow rows[3] = {
            {16, "HUMID", vHum,  nullptr},
            {32, "LIGHT", vLux,  nullptr},
            {48, "SOC",   vSoc,  cfg.ahtAutoComp ? "A" : "M"},
        };
        for (int r = 0; r < 3; ++r) {
            LoneTrailKit::drawInvertedBadge(gfx, 135, rows[r].y, 34, 10, rows[r].tag, nullptr, true);
            const int vw = gfx.measureTextWidth(rows[r].val, 1);
            const int rightEdge = rows[r].extra ? 236 : 249;
            gfx.drawText(rightEdge - vw, rows[r].y + 2, rows[r].val, 1, true);
            if (rows[r].extra) {
                LoneTrailKit::drawInvertedBadge(gfx, 239, rows[r].y, 11, 10, rows[r].extra, nullptr, true);
            }
            if (g4) gfx.drawHLineGray(135, rows[r].y + 12, 115, GfxCanvas::GRAY_1);
            else    gfx.drawHLine(135, rows[r].y + 12, 115, true);
        }
    } else if (card == 4) {
        // #FW-31 [修-03]: 05/06 摘要 — 3 configurable layouts + true 2/4-segment page indicator bar (zero fake /100!)
        //   summaryLayout: 0 = Dual Side-by-Side (2 pages x 2 cards, default)
        //                  1 = Dual Stacked Rows (2 pages x 2 cards)
        //                  2 = Single Hero Card  (4 pages x 1 card)
        const uint8_t layout = (cfg.summaryLayout <= 2) ? cfg.summaryLayout : 0;
        const uint8_t ord[4] = {
            DeviceSettings::isValidSummaryOrder(cfg.summaryOrder) ? cfg.summaryOrder[0] : uint8_t(0),
            DeviceSettings::isValidSummaryOrder(cfg.summaryOrder) ? cfg.summaryOrder[1] : uint8_t(1),
            DeviceSettings::isValidSummaryOrder(cfg.summaryOrder) ? cfg.summaryOrder[2] : uint8_t(2),
            DeviceSettings::isValidSummaryOrder(cfg.summaryOrder) ? cfg.summaryOrder[3] : uint8_t(3),
        };
        const uint8_t pageCount = (layout == 2) ? 4u : 2u;
        const uint8_t pageIdx = static_cast<uint8_t>(rhineSlot_ % pageCount);

        auto splitValUnit = [](const char* raw, char* numOut, size_t nCap, char* unitOut, size_t uCap, size_t& niOut) {
            numOut[0] = '\0'; unitOut[0] = '\0'; niOut = 0;
            if (!raw) return;
            const char* vp = raw;
            while (*vp == ' ') ++vp;
            while (*vp && ((*vp >= '0' && *vp <= '9') || *vp == '.' || *vp == '-') && niOut + 1 < nCap) {
                numOut[niOut++] = *vp++;
            }
            numOut[niOut] = '\0';
            while (*vp == ' ') ++vp;
            snprintf(unitOut, uCap, "%s", vp);
        };
        auto measureNumFont = [](const RhineOflFont& font, const char* num, int dotW, int minusW) -> int {
            int w = 0;
            for (const char* q = num; *q; ++q) {
                if (*q == '.') w += dotW;
                else if (*q == '-') w += minusW;
                else w += LoneTrailKit::measureOflChar(font, *q);
            }
            return w;
        };
        auto drawNumFont = [&](const RhineOflFont& font, const char* num, int x, int y, int dotW, int dotSz, int dotYOff, int minusW, int minusYOff) {
            int gx = x;
            for (const char* q = num; *q; ++q) {
                if (*q == '.') {
                    gfx.fillRect(gx + 1, y + dotYOff, dotSz, dotSz, true);
                    gx += dotW;
                } else if (*q == '-') {
                    gfx.fillRect(gx + 1, y + minusYOff, minusW - 2, 2, true);
                    gx += minusW;
                } else {
                    char one[2] = {*q, '\0'};
                    LoneTrailKit::drawOflText(gfx, font, one, gx, y, true);
                    gx += LoneTrailKit::measureOflChar(font, *q);
                }
            }
        };
        auto drawSummaryWorm = [&](int count, int active, int pitch, int pillHalfW) {
            float sp = 1.0f;
            if (summaryAnimStartMs_ != 0 && (nowMs - summaryAnimStartMs_) < 260UL) {
                sp = static_cast<float>(nowMs - summaryAnimStartMs_) / 260.0f;
                motionActive = true;
            }
            const int fromP = (prevSummaryPage_ < count) ? static_cast<int>(prevSummaryPage_) : active;
            LoneTrailKit::drawWormDots(gfx, 126, 60, count, fromP, active, sp, pitch, 1, pillHalfW, false);
        };

        // Top-right compact page indicator tag ("01/02" or "01/04") above/inside cards
        if (layout == 0) {
            // Layout 0: Dual Side-by-Side (2 pages x 2 cards, each card w=122, y=15..56)
            auto drawHalfCard = [&](int x, int w, uint8_t slotIdx) {
                const CustomCardSlot& cs = customCardStore().slot(slotIdx);
                const bool empty = (cs.title[0] == '\0' && cs.value[0] == '\0');
                if (empty) {
                    LoneTrailKit::drawBayer25Rect(gfx, x, 17, w, 39, true);
                    gfx.fillRect(x + 6, 24, w - 12, 25, false);
                    gfx.drawRect(x + 6, 24, w - 12, 25, true);
                    const char* e1 = zh ? "空槽" : "EMPTY";
                    const char* e2 = zh ? "Studio可配" : "STUDIO EDIT";
                    const int e1w = gfx.measureTextMix(e1);
                    const int e2w = gfx.measureTextMix(e2);
                    gfx.drawTextMix(x + (w - e1w) / 2, 26, e1, true);
                    gfx.drawTextMix(x + (w - e2w) / 2, 37, e2, true);
                    return;
                }
                const char* tStr = cs.title[0] ? cs.title : "CARD";
                const int tw = constrain(gfx.measureTextMix(tStr) + 8, 32, w - 18);
                LoneTrailKit::drawInvertedBadgeMix(gfx, x + 2, 16, tw, 12, tStr, true);
                char tagCh[4];
                snprintf(tagCh, sizeof(tagCh), "S%u", static_cast<unsigned>(slotIdx + 1));
                if (g4) gfx.drawText35Gray(x + w - 10, 19, tagCh, GfxCanvas::GRAY_1, 4);
                else    gfx.drawText35(x + w - 10, 19, tagCh, true, 4);

                char numPart[20], unitPart[24];
                size_t ni = 0;
                splitValUnit(cs.value, numPart, sizeof(numPart), unitPart, sizeof(unitPart), ni);
                if (ni > 0) {
                    const int nw = measureNumFont(RH_JB15, numPart, 4, 7);
                    const int uw = unitPart[0] ? constrain(gfx.measureTextMix(unitPart) + 6, 16, 44) : 0;
                    if (nw + (uw ? uw + 3 : 0) <= w - 4) {
                        drawNumFont(RH_JB15, numPart, x + 2, 31, 4, 2, 10, 7, 5);
                        if (unitPart[0]) {
                            LoneTrailKit::drawInvertedBadgeMix(gfx, x + 5 + nw, 31, uw, 12, unitPart, true);
                        }
                    } else {
                        gfx.drawTextMixEllipsis(x + 2, 32, w - 4, cs.value, true);
                    }
                } else {
                    gfx.drawTextMixEllipsis(x + 2, 32, w - 4, cs.value, true);
                }
                if (cs.sub[0]) {
                    if (g4) gfx.drawTextMixEllipsisGray(x + 2, 46, w - 4, cs.sub, GfxCanvas::GRAY_2);
                    else    gfx.drawTextMixEllipsis(x + 2, 46, w - 4, cs.sub, true);
                }
            };
            drawHalfCard(2, 121, ord[pageIdx * 2]);
            if (g4) gfx.drawVLineGray(126, 16, 40, GfxCanvas::GRAY_1);
            else    gfx.drawVLine(126, 16, 40, true);
            gfx.fillRect(125, 33, 3, 5, true);
            drawHalfCard(130, 121, ord[pageIdx * 2 + 1]);
            drawSummaryWorm(2, pageIdx, 16, 4);
        } else if (layout == 1) {
            // Layout 1: Dual Stacked Rows (2 pages x 2 horizontal strips, y=16..34 & y=38..56)
            auto drawRowCard = [&](int y, uint8_t slotIdx) {
                const CustomCardSlot& cs = customCardStore().slot(slotIdx);
                const bool empty = (cs.title[0] == '\0' && cs.value[0] == '\0');
                if (empty) {
                    LoneTrailKit::drawBayer25Rect(gfx, 3, y, 247, 17, true);
                    gfx.fillRect(58, y + 3, 136, 11, false);
                    const char* em = zh ? "空槽 · Studio可配" : "EMPTY SLOT - STUDIO";
                    const int emw = gfx.measureTextMix(em);
                    gfx.drawTextMix((GfxCanvas::W - emw) / 2, y + 4, em, true);
                    return;
                }
                const char* tStr = cs.title[0] ? cs.title : "CARD";
                const int tw = constrain(gfx.measureTextMix(tStr) + 8, 38, 78);
                LoneTrailKit::drawInvertedBadgeMix(gfx, 3, y + 2, tw, 13, tStr, true);

                char numPart[20], unitPart[24];
                size_t ni = 0;
                splitValUnit(cs.value, numPart, sizeof(numPart), unitPart, sizeof(unitPart), ni);
                const int vx = 6 + tw;
                int vEnd = vx;
                if (ni > 0) {
                    const int nw = measureNumFont(RH_JB15, numPart, 4, 7);
                    const int uw = unitPart[0] ? constrain(gfx.measureTextMix(unitPart) + 6, 16, 42) : 0;
                    if (vx + nw + (uw ? uw + 3 : 0) <= 185) {
                        drawNumFont(RH_JB15, numPart, vx, y + 3, 4, 2, 10, 7, 5);
                        vEnd = vx + nw;
                        if (unitPart[0]) {
                            LoneTrailKit::drawInvertedBadgeMix(gfx, vx + 3 + nw, y + 2, uw, 13, unitPart, true);
                            vEnd = vx + 3 + nw + uw;
                        }
                    } else {
                        gfx.drawTextMixEllipsis(vx, y + 4, 175 - vx, cs.value, true);
                        vEnd = 175;
                    }
                } else {
                    gfx.drawTextMixEllipsis(vx, y + 4, 175 - vx, cs.value, true);
                    vEnd = 175;
                }
                if (cs.sub[0]) {
                    const int maxSubW = 249 - (vEnd + 6);
                    if (maxSubW >= 24) {
                        const int sw = gfx.measureTextMix(cs.sub);
                        const int sx = (sw <= maxSubW) ? (249 - sw) : (vEnd + 6);
                        gfx.drawTextMixEllipsis(sx, y + 4, 249 - sx + 1, cs.sub, true);
                    }
                }
            };
            drawRowCard(16, ord[pageIdx * 2]);
            for (int dx = 4; dx < 249; dx += 4) {
                if (g4) gfx.drawHLineGray(dx, 36, 2, GfxCanvas::GRAY_1);
                else    gfx.drawHLine(dx, 36, 2, true);
            }
            drawRowCard(39, ord[pageIdx * 2 + 1]);
            drawSummaryWorm(2, pageIdx, 16, 4);
        } else {
            // Layout 2: Single Hero Card (4 pages x 1 card, true 4-segment bar at bottom)
            const uint8_t sl = ord[pageIdx];
            const CustomCardSlot& cs = customCardStore().slot(sl);
            char slotBuf[12];
            snprintf(slotBuf, sizeof(slotBuf), "%02u/04", static_cast<unsigned>(pageIdx + 1));
            LoneTrailKit::drawInvertedBadge(gfx, 213, 15, 36, 10, slotBuf, nullptr, true);
            const bool empty = (cs.title[0] == '\0' && cs.value[0] == '\0');
            if (empty) {
                LoneTrailKit::drawInvertedBadgeMix(gfx, 8, 17, 68, 12, zh ? "摘要槽" : "SUMMARY", true);
                const char* msg = zh ? "可在 Studio 配置摘要卡" : "EDIT CARD IN STUDIO";
                const int mw = gfx.measureTextMix(msg);
                gfx.drawTextMix((GfxCanvas::W - mw) / 2, 34, msg, true);
            } else {
                const char* tStr = cs.title[0] ? cs.title : "CARD";
                const int tw = constrain(gfx.measureTextMix(tStr) + 8, 36, 160);
                LoneTrailKit::drawInvertedBadgeMix(gfx, 6, 16, tw, 12, tStr, true);

                char numPart[20], unitPart[24];
                size_t ni = 0;
                splitValUnit(cs.value, numPart, sizeof(numPart), unitPart, sizeof(unitPart), ni);
                if (ni > 0) {
                    const int nw = measureNumFont(RH_JB22, numPart, 5, 9);
                    if (nw > 120) {
                        gfx.drawTextMixClipped(6, 34, 140, cs.value, true);
                    } else {
                        drawNumFont(RH_JB22, numPart, 6, 32, 5, 3, 14, 9, 9);
                        if (unitPart[0]) {
                            const int uw = constrain(gfx.measureTextMix(unitPart) + 8, 18, 60);
                            LoneTrailKit::drawInvertedBadgeMix(gfx, 10 + nw, 35, uw, 13, unitPart, true);
                        }
                    }
                } else {
                    gfx.drawTextMixEllipsis(6, 34, 240, cs.value, true);
                }
                if (cs.sub[0]) {
                    const int subW = gfx.measureTextMix(cs.sub);
                    const int sx = constrain(247 - subW, 132, 247);
                    gfx.drawTextMixEllipsis(sx, 36, 247 - sx + 1, cs.sub, true);
                }
            }
            drawSummaryWorm(4, pageIdx, 12, 3);
        }
    } else {
        // FW-21 06/06 待办: shared pending-first ordering + 3-row sliding window +
        // pure right-angle inverse selected bar (h=12px, y=16/31/46) + clean empty state.
        const int total = store_.todoCount();
        const int pending = store_.pendingTodoCount();
        if (total == 0) {
            const char* msg = zh ? "请在网页添加待办" : "ADD TODOS IN WEBUI";
            const int mw = gfx.measureTextMix(msg);
            gfx.drawTextMix((GfxCanvas::W - mw) / 2, 32, msg, true);
        } else {
            char hb[20];
            snprintf(hb, sizeof(hb), "TODO %d/%d", pending, total);
            gfx.drawText35(146, 4, hb, true, 4);
            int order[SdDataStore::MAX_TODOS];
            int nOrd = 0;
        for (int i = 0; i < total; ++i) if (!store_.todoAt(i).done) order[nOrd++] = i;
        for (int i = 0; i < total; ++i) if (store_.todoAt(i).done) order[nOrd++] = i;
        if (todoSel_ >= nOrd) todoSel_ = 0;
        const int winStart = (todoSel_ > 2) ? (todoSel_ - 2) : 0;
        const int selRow = static_cast<int>(todoSel_) - winStart;
        for (int r = 0; r < 3; ++r) {
                const int idx = winStart + r;
                if (idx >= nOrd) break;
                const SdDataStore::TodoItem& ti = store_.todoAt(order[idx]);
                const int y = 15 + r * 15;
                const bool isSelRow = (selRow >= 0 && selRow < 3 && r == selRow);
                if (isSelRow) {
                    // #FW-38A: crisp L3 solid bar + L0 black text (no gray-on-gray XOR invert!)
                    gfx.fillRect(4, y, 245, 14, true);
                    gfx.drawRect(8, y + 4, 6, 6, false);
                    if (ti.done) gfx.fillRect(9, y + 5, 4, 4, false);
                    gfx.drawTextMixEllipsis(18, y + 2, 230, ti.text, false);
                } else if (g4 && ti.done) {
                    // FW-36: completed todos softly recede to L1 (33%) so pending items pop crisply at L3!
                    gfx.drawRectGray(8, y + 4, 6, 6, GfxCanvas::GRAY_1);
                    gfx.fillRectGray(9, y + 5, 4, 4, GfxCanvas::GRAY_1);
                    gfx.drawTextMixEllipsisGray(18, y + 2, 230, ti.text, GfxCanvas::GRAY_1);
                } else {
                    gfx.drawRect(8, y + 4, 6, 6, true);
                    if (ti.done) gfx.fillRect(9, y + 5, 4, 4, true);
                    gfx.drawTextMixEllipsis(18, y + 2, 230, ti.text, true);
                }
            }
        }
    }
    } // end card != 0 dossier block
    // FW-19 / FW-38A: card switch wipe — true 4-level fade in gray mode, Bayer erase only in 1-bit!
    const uint32_t wipeEl = nowMs - wipeStartMs_;
    if (wipeEl < 100UL) {
        if (g4) {
            const int keepLv = (wipeEl < 35UL) ? 1 : ((wipeEl < 70UL) ? 2 : 3);
            for (int y = 14; y < GfxCanvas::H; ++y) {
                for (int x = 0; x < GfxCanvas::W; ++x) {
                    const uint8_t lv = gfx.getPixelGray(x, y);
                    if (lv > keepLv) gfx.setPixelGray(x, y, static_cast<uint8_t>(keepLv));
                }
            }
        } else {
            static const uint8_t BAYER4[4][4] = {
                { 0,  8,  2, 10},
                {12,  4, 14,  6},
                { 3, 11,  1,  9},
                {15,  7, 13,  5}
            };
            const int th = static_cast<int>((wipeEl * 17UL) / 100UL);
            for (int y = 14; y < GfxCanvas::H; ++y) {
                for (int x = 0; x < GfxCanvas::W; ++x) {
                    if (!gfx.getPixel(x, y)) continue;
                    if (BAYER4[y & 3][x & 3] >= th) gfx.setPixel(x, y, false);
                }
            }
        }
    }
    if (motionActive) {
        frameMs_ = 16UL; // FW-26: 60 FPS while Rhine telemetry motion is active
    } else {
        frameMs_ = ((nowMs - earSlideStartMs_ < 140UL) || (wipeEl < 100UL)) ? 16UL
        : (((card == 1) && snap.mediaValid && snap.mediaPlaying) ? 16UL : 250UL);
    }
}
