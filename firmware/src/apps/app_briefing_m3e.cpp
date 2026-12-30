#include "apps/app_briefing_internal.h"
#include "drivers/custom_card_store.h"
#include "ui/m3e_kit.h"
#include "apps/app_audio.h"
#include "drivers/sensors.h"
#include <math.h>
#include <stdio.h>

using namespace briefing_internal;

void AppBriefing::renderOverviewCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    (void)nowMs;
    const bool zh = (cfg.language == 1);
    char buf[64];

    // M3E header: date inverse pill + page dots
    uint8_t wkIdx = snap.weekday % 7;
    if (zh) snprintf(buf, sizeof(buf), "%02u/%02u 周%s", snap.month, snap.day, BRIEF_WK1_CN[wkIdx]);
    else    snprintf(buf, sizeof(buf), "%02u/%02u %s", snap.month, snap.day, BRIEF_WK2_EN[wkIdx]);
    M3eKit::drawPillText(gfx, 4, 2, 14, buf, true, true, 6);
    drawPageDots(gfx, 0);

    // Two M3E rounded cards: solid L1 tonal surfaces in 4-GRAY, crisp 1px outlines in 1-BIT
    const bool g4 = gfx.grayEnabled();
    if (g4) {
        gfx.fillRoundRectGray(4, 19, 120, 41, 8, GfxCanvas::GRAY_1);
        gfx.fillRoundRectGray(129, 19, 120, 41, 8, GfxCanvas::GRAY_1);
    } else {
        M3eKit::drawSquircleOutlined(gfx, 4, 19, 120, 41, 9, true, false);
        M3eKit::drawSquircleOutlined(gfx, 129, 19, 120, 41, 9, true, false);
    }

    // ---- left card ----
    if (snap.weatherOk) {
        if (zh) snprintf(buf, sizeof(buf), "%s %.0f°", briefWmoCn(snap.weatherCode), snap.weatherTempC);
        else    snprintf(buf, sizeof(buf), "%s %.0f°", briefWmoEn(snap.weatherCode), snap.weatherTempC);
    } else {
        snprintf(buf, sizeof(buf), "--");
    }
    int pw = gfx.measureTextMix(buf) + 10;
    if (pw > 108) pw = 108;
    M3eKit::drawPillFilled(gfx, 10, 23, pw, 14, true, false);
    gfx.drawTextMixClipped(15, 25, pw - 10, buf, false);
    if (snap.weatherOk) {
        snprintf(buf, sizeof(buf), zh ? "湿度 %u%% · %u级" : "RH %u%% · W%u",
                 static_cast<unsigned>(snap.weatherHum), static_cast<unsigned>(briefBft(snap.weatherWindKmh)));
        if (g4) gfx.drawTextMixClippedGray(10, 40, 106, buf, GfxCanvas::GRAY_3);
        else    gfx.drawTextMixClipped(10, 40, 106, buf, true);
    } else {
        if (g4) gfx.drawTextMixGray(10, 40, zh ? "天气同步中" : "WX SYNC", GfxCanvas::GRAY_3);
        else    gfx.drawTextMix(10, 40, zh ? "天气同步中" : "WX SYNC", true);
    }
    if (snap.ahtOk) snprintf(buf, sizeof(buf), "IN %.1fC %.0f%%", snap.tempC, snap.humidityPct);
    else snprintf(buf, sizeof(buf), "SOC %.1fC", snap.socTempC);
    if (g4) gfx.drawText35Gray(10, 51, buf, GfxCanvas::GRAY_2, 4);
    else    gfx.drawText35(10, 51, buf, true, 4);

    // ---- right card ----
    const uint16_t todayMin = store_.todayPomoMin();
    const uint8_t rounds = store_.todayPomoRounds();
    const uint16_t goal = constrain(cfg.pomoDailyGoalMin, static_cast<uint16_t>(15), static_cast<uint16_t>(600));
    int focusPct = static_cast<int>(lroundf(constrain(static_cast<float>(todayMin) / static_cast<float>(goal), 0.0f, 1.0f) * 100.0f));
    if (zh) snprintf(buf, sizeof(buf), "专注 %d%%", focusPct);
    else    snprintf(buf, sizeof(buf), "FOCUS %d%%", focusPct);
    const int fpw = gfx.measureTextMix(buf) + 10;
    M3eKit::drawPillFilled(gfx, 135, 22, fpw > 108 ? 108 : fpw, 13, true, false);
    gfx.drawTextMixClipped(140, 23, 104, buf, false);
    if (zh) snprintf(buf, sizeof(buf), "今日 %um %u轮", static_cast<unsigned>(todayMin), static_cast<unsigned>(rounds));
    else    snprintf(buf, sizeof(buf), "TODAY %um %uR", static_cast<unsigned>(todayMin), static_cast<unsigned>(rounds));
    if (g4) gfx.drawTextMixClippedGray(135, 36, 108, buf, GfxCanvas::GRAY_3);
    else    gfx.drawTextMixClipped(135, 36, 108, buf, true);
    const int pend = store_.pendingTodoCount();
    const int tot = store_.todoCount();
    if (zh) snprintf(buf, sizeof(buf), "待办 %d/%d", pend, tot);
    else    snprintf(buf, sizeof(buf), "TODO %d/%d", pend, tot);
    int tw = 0;
    if (g4) {
        tw = gfx.measureTextMix(buf) + 8;
        gfx.drawRoundRectGray(135, 47, tw, 12, 6, GfxCanvas::GRAY_2);
        gfx.drawTextMixGray(139, 48, buf, GfxCanvas::GRAY_3);
    } else {
        tw = M3eKit::drawPillText(gfx, 135, 47, 12, buf, false, false, 4);
    }
    if (snap.unreadNotifCount > 0) {
        if (zh) snprintf(buf, sizeof(buf), "未读 %u", static_cast<unsigned>(snap.unreadNotifCount));
        else    snprintf(buf, sizeof(buf), "NEW %u", static_cast<unsigned>(snap.unreadNotifCount));
        int ux = 135 + tw + 4;
        int uw = gfx.measureTextMix(buf) + 10;
        if (ux + uw <= 247) {
            M3eKit::drawPillFilled(gfx, ux, 47, uw, 12, true, false);
            gfx.drawTextMix(ux + 5, 48, buf, false);
        }
    }
}

// ============================================================================
// #FW-41 M3E Card 2: 7-Day Weather Forecast — solid L1 left tonal hero card +
//   pure L0 right chart (L3 high curve vs L1 low curve, 3x real-glass contrast!)
//   + restrained L1 vertical range ticks + rounded L3 [今]/[TD] capsule.
// ============================================================================
void AppBriefing::renderWeather7dCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg) {
    const bool cn = (cfg.language == 1);
    const bool m3g4 = gfx.grayEnabled();
    char buf[40];

    // M3E header pill + city + Worm page dots
    const char* hdr = cn ? "气象" : "WEATHER";
    int hw = M3eKit::drawPillText(gfx, 4, 1, 12, hdr, true, true, 5);
    int cityX = 4 + hw + 5;
    if (cityX < 74) {
        if (m3g4) gfx.drawTextMixClippedGray(cityX, 2, 198 - cityX, cfg.weatherCity, GfxCanvas::GRAY_2);
        else      gfx.drawTextMixClipped(cityX, 2, 198 - cityX, cfg.weatherCity, true);
    }
    drawPageDots(gfx, 2);

    // Left main card (x=2..73, y=14..61, w=72, h=48, r=7): solid L1 in 4-GRAY, 1px outline in 1-BIT
    if (m3g4) gfx.fillRoundRectGray(2, 14, 72, 48, 7, GfxCanvas::GRAY_1);
    else      gfx.drawRoundRect(2, 14, 72, 48, 7, true);

    if (snap.weatherOk) {
        float tv = snap.weatherTempC;
        if (tv > -0.5f && tv < 0.0f) tv = 0.0f;
        snprintf(buf, sizeof(buf), "%.0f", static_cast<double>(tv));
        const int tw = gfx.measureTextWidth(buf, 2);
        if (m3g4) gfx.drawTextGray(8, 18, buf, 2, GfxCanvas::GRAY_3);
        else      gfx.drawText(8, 18, buf, 2, true);
        // crisp hollow degree ring beside big temp
        const int dx = 8 + tw + 1;
        const int dy = 19;
        if (m3g4) {
            gfx.setPixelGray(dx + 1, dy, GfxCanvas::GRAY_3);
            gfx.setPixelGray(dx, dy + 1, GfxCanvas::GRAY_3);
            gfx.setPixelGray(dx + 2, dy + 1, GfxCanvas::GRAY_3);
            gfx.setPixelGray(dx + 1, dy + 2, GfxCanvas::GRAY_3);
        } else {
            gfx.setPixel(dx + 1, dy, true);
            gfx.setPixel(dx, dy + 1, true);
            gfx.setPixel(dx + 2, dy + 1, true);
            gfx.setPixel(dx + 1, dy + 2, true);
        }
        const char* cond = cn ? briefWmoCn(snap.weatherCode) : briefWmoEn(snap.weatherCode);
        if (m3g4) gfx.drawTextMixClippedGray(8, 34, 60, cond, GfxCanvas::GRAY_3);
        else      gfx.drawTextMixClipped(8, 34, 60, cond, true);

        if (snap.hasWeatherMinMax)
            snprintf(buf, sizeof(buf), "H%.0f L%.0f", static_cast<double>(snap.weatherTempMaxC), static_cast<double>(snap.weatherTempMinC));
        else
            snprintf(buf, sizeof(buf), "RH%u%%", static_cast<unsigned>(snap.weatherHum));
        if (m3g4) gfx.drawText35Gray(8, 46, buf, GfxCanvas::GRAY_2, 4);
        else      gfx.drawText35(8, 46, buf, true, 4);

        if (snap.ahtOk) snprintf(buf, sizeof(buf), "IN%.1fC", static_cast<double>(snap.tempC));
        else            snprintf(buf, sizeof(buf), "SOC%.1fC", static_cast<double>(snap.socTempC));
        if (m3g4) gfx.drawText35Gray(8, 53, buf, GfxCanvas::GRAY_2, 4);
        else      gfx.drawText35(8, 53, buf, true, 4);
    } else {
        if (m3g4) gfx.drawTextMixGray(8, 22, cn ? "同步中" : "SYNCING", GfxCanvas::GRAY_3);
        else      gfx.drawTextMix(8, 22, cn ? "同步中" : "SYNCING", true);
        snprintf(buf, sizeof(buf), snap.ahtOk ? "IN %.1fC" : "SOC %.1fC", static_cast<double>(snap.ahtOk ? snap.tempC : snap.socTempC));
        if (m3g4) gfx.drawText35Gray(8, 48, buf, GfxCanvas::GRAY_2, 4);
        else      gfx.drawText35(8, 48, buf, true, 4);
    }

    // Right 7-day chart (x=77..250, y=14..61) on pure L0 black background!
    SensorSnapshot::DailySlot days[7];
    int nDays = 0;
    if (snap.dailyWxCount >= 2) {
        nDays = (snap.dailyWxCount > 7) ? 7 : snap.dailyWxCount;
        for (int i = 0; i < nDays; ++i) days[i] = snap.dailyWx[i];
    } else {
        if (m3g4) gfx.drawText35Gray(118, 34, "7-DAY SYNC...", GfxCanvas::GRAY_2, 4);
        else      gfx.drawText35(118, 34, "7-DAY SYNC...", true, 4);
        return;
    }

    int loAll = 127, hiAll = -128;
    for (int i = 0; i < nDays; ++i) {
        if (days[i].tMin < loAll) loAll = days[i].tMin;
        if (days[i].tMax > hiAll) hiAll = days[i].tMax;
    }
    if (hiAll - loAll < 6) {
        const int mid = (hiAll + loAll) / 2;
        loAll = mid - 3;
        hiAll = mid + 3;
    }
    const int Y_TOP = 33;
    const int Y_BOT = 45;
    const int spanY = Y_BOT - Y_TOP;
    const int spanT = hiAll - loAll;
    int cx[7]{}, yHi[7]{}, yLo[7]{};
    const int stepX = (nDays > 1) ? ((239 - 88) / (nDays - 1)) : 25;
    for (int i = 0; i < nDays; ++i) {
        cx[i] = 88 + i * stepX;
        yHi[i] = Y_BOT - ((static_cast<int>(days[i].tMax) - loAll) * spanY) / spanT;
        yLo[i] = Y_BOT - ((static_cast<int>(days[i].tMin) - loAll) * spanY) / spanT;
        if (yLo[i] < yHi[i] + 3) {
            if (yLo[i] + 1 <= Y_BOT) yLo[i] = yHi[i] + 3;
            else yHi[i] = yLo[i] - 3;
        }
    }

    // Restrained L1 vertical temperature-band ticks between high & low curves (zero clutter!)
    if (m3g4) {
        for (int i = 0; i < nDays - 1; ++i) {
            const int x0 = cx[i], x1 = cx[i + 1];
            const int dx = (x1 > x0) ? (x1 - x0) : 1;
            for (int x = x0 + 3; x < x1 - 2; x += 4) {
                const int yt = yHi[i] + ((yHi[i + 1] - yHi[i]) * (x - x0)) / dx;
                const int yb = yLo[i] + ((yLo[i + 1] - yLo[i]) * (x - x0)) / dx;
                if (yb > yt + 1) gfx.drawVLineGray(x, yt + 1, yb - yt - 1, GfxCanvas::GRAY_1);
            }
        }
    }

    // Volumetric 4-gray icons row (y=15..25)
    for (int i = 0; i < nDays; ++i) drawTieredWxIcon(gfx, cx[i], 15, days[i].wmoCode);

    // High (L3 100%) vs Low (L1 33% -> 3x real-glass contrast!) curves; 1-BIT solid vs dashed
    for (int i = 0; i < nDays - 1; ++i) {
        const int x0 = cx[i], x1 = cx[i + 1];
        if (m3g4) {
            gfx.drawLineGray(x0, yLo[i], x1, yLo[i + 1], GfxCanvas::GRAY_1);
            gfx.drawLineGray(x0, yHi[i], x1, yHi[i + 1], GfxCanvas::GRAY_3);
            gfx.drawLineGray(x0, yHi[i] + 1, x1, yHi[i + 1] + 1, GfxCanvas::GRAY_2); // subtle bold weight on high curve
        } else {
            gfx.drawLine(x0, yHi[i], x1, yHi[i + 1], true);
            const int dx = x1 - x0;
            for (int x = x0; x <= x1; ++x) {
                const int yl = yLo[i] + ((yLo[i + 1] - yLo[i]) * (x - x0)) / (dx ? dx : 1);
                if (((x - x0) % 3) != 2) gfx.setPixel(x, yl, true);
            }
        }
    }
    // Nodes + high/low temp labels
    for (int i = 0; i < nDays; ++i) {
        if (m3g4) {
            gfx.fillRectGray(cx[i] - 1, yHi[i] - 1, 3, 3, GfxCanvas::GRAY_3);
            gfx.fillRectGray(cx[i] - 1, yLo[i] - 1, 2, 2, GfxCanvas::GRAY_1);
        } else {
            gfx.fillRect(cx[i] - 1, yHi[i] - 1, 3, 3, true);
            gfx.setPixel(cx[i], yLo[i], true);
        }
        snprintf(buf, sizeof(buf), "%d", static_cast<int>(days[i].tMax));
        const int hw2 = gfx.measureText35Width(buf, 4);
        int hy = yHi[i] - 7;
        if (hy < 27) hy = 27;
        if (m3g4) gfx.drawText35Gray(cx[i] - hw2 / 2, hy, buf, GfxCanvas::GRAY_3, 4);
        else      gfx.drawText35(cx[i] - hw2 / 2, hy, buf, true, 4);

        snprintf(buf, sizeof(buf), "%d", static_cast<int>(days[i].tMin));
        const int lw2 = gfx.measureText35Width(buf, 4);
        int ly = yLo[i] + 3;
        if (ly > 46) ly = 46;
        if (m3g4) gfx.drawText35Gray(cx[i] - lw2 / 2, ly, buf, GfxCanvas::GRAY_1, 4);
        else      gfx.drawText35(cx[i] - lw2 / 2, ly, buf, true, 4);
    }

    // Weekday row: rounded L3 inverse capsule [今]/[TD] for today, L2 weekday labels for rest
    for (int i = 0; i < nDays; ++i) {
        const uint8_t wk = days[i].weekday % 7;
        if (i == 0) {
            if (m3g4) {
                gfx.fillRoundRectGray(cx[i] - 7, 51, 15, 11, 5, GfxCanvas::GRAY_3);
                if (cn) gfx.drawTextMixGray(cx[i] - 4, 52, "今", GfxCanvas::GRAY_0);
                else    gfx.drawText35Gray(cx[i] - 3, 54, "TD", GfxCanvas::GRAY_0, 4);
            } else {
                gfx.fillRoundRect(cx[i] - 7, 51, 15, 11, 5, true);
                if (cn) gfx.drawTextMix(cx[i] - 4, 52, "今", false);
                else    gfx.drawText35(cx[i] - 3, 54, "TD", false, 4);
            }
        } else {
            if (m3g4) {
                if (cn) gfx.drawTextMixGray(cx[i] - 4, 52, BRIEF_WK1_CN[wk], GfxCanvas::GRAY_2);
                else    gfx.drawText35Gray(cx[i] - 3, 54, BRIEF_WK2_EN[wk], GfxCanvas::GRAY_2, 4);
            } else {
                if (cn) gfx.drawTextMix(cx[i] - 4, 52, BRIEF_WK1_CN[wk], true);
                else    gfx.drawText35(cx[i] - 3, 54, BRIEF_WK2_EN[wk], true, 4);
            }
        }
    }
}

// ============================================================================
// Card 4: 7-Day Pomodoro Focus Dashboard (Dead-Center Ring + Live Pill + 7D Bars)
// ============================================================================

void AppBriefing::renderTodoListCard(GfxCanvas& gfx, const SensorSnapshot&, const DeviceSettings& cfg, uint32_t nowMs) {
    (void)nowMs;
    const bool cn = (cfg.language == 1);
    char buf[40];
    const int tot = store_.todoCount();
    const int pend = store_.pendingTodoCount();

    // M3E header: [今日待办] filled pill + count pill + page dots
    int hw = M3eKit::drawPillText(gfx, 4, 2, 14, cn ? "待办" : "TASKS", true, true, 6);
    snprintf(buf, sizeof(buf), "%d/%d", pend, tot);
    M3eKit::drawPillText(gfx, 4 + hw + 4, 2, 14, buf, false, true, 5);
    drawPageDots(gfx, 5);

    if (tot == 0) {
        M3eKit::drawSquircleOutlined(gfx, 8, 20, 237, 38, 10, true, false);
        const char* msg = cn ? "请在网页添加待办事项" : "ADD TODOS IN WEBUI";
        int mw = gfx.measureTextMix(msg);
        gfx.drawTextMix((253 - mw) / 2, 35, msg, true);
        return;
    }
    int order[SdDataStore::MAX_TODOS];
    int nOrd = 0;
    for (int i = 0; i < tot; ++i) if (!store_.todoAt(i).done) order[nOrd++] = i;
    for (int i = 0; i < tot; ++i) if (store_.todoAt(i).done)  order[nOrd++] = i;
    if (todoSel_ >= nOrd) todoSel_ = 0;
    const int winStart = (todoSel_ > 2) ? (todoSel_ - 2) : 0;
    for (int r = 0; r < 3; ++r) {
        const int idx = winStart + r;
        if (idx >= nOrd) break;
        const SdDataStore::TodoItem& it = store_.todoAt(order[idx]);
        const bool sel = (idx == static_cast<int>(todoSel_));
        const int y = 17 + r * 15;
        if (sel) {
            M3eKit::drawPillFilled(gfx, 4, y, 245, 14, true, true);
        } else if (gfx.grayEnabled()) {
            gfx.fillRoundRectGray(4, y, 245, 14, 7, GfxCanvas::GRAY_1);
        } else {
            M3eKit::drawSquircleOutlined(gfx, 4, y, 245, 14, 7, true, false);
        }
        // checkbox
        const int bx = 9, by = y + 4;
        const bool dimDone = gfx.grayEnabled() && !sel && it.done;
        if (!sel) {
            if (dimDone) {
                gfx.drawRectGray(bx, by, 6, 6, GfxCanvas::GRAY_2);
                gfx.fillRectGray(bx + 1, by + 1, 4, 4, GfxCanvas::GRAY_2);
            } else {
                gfx.drawRect(bx, by, 6, 6, true);
                if (it.done) gfx.fillRect(bx + 1, by + 1, 4, 4, true);
            }
        } else {
            gfx.drawRect(bx, by, 6, 6, false);
            if (it.done) gfx.fillRect(bx + 1, by + 1, 4, 4, false);
        }
        // time + repeat tag + title (mixed font)
        if (it.hour <= 23) snprintf(buf, sizeof(buf), "%02u:%02u", static_cast<unsigned>(it.hour), static_cast<unsigned>(it.minute));
        else snprintf(buf, sizeof(buf), "--:--");
        if (dimDone) {
            gfx.drawText35Gray(19, y + 4, buf, GfxCanvas::GRAY_2, 4);
            gfx.drawTextMixClippedGray(48, y + 2, 195, it.text, GfxCanvas::GRAY_2);
        } else if (gfx.grayEnabled() && !sel) {
            gfx.drawText35Gray(19, y + 4, buf, GfxCanvas::GRAY_2, 4);
            gfx.drawTextMixClipped(48, y + 2, 195, it.text, true);
        } else {
            gfx.drawText35(19, y + 4, buf, !sel, 4);
            gfx.drawTextMixClipped(48, y + 2, 195, it.text, !sel);
        }
    }
}

// ============================================================================
// Card 1: Material-You Squiggly Sine-Wave Media Player + Physical VFD Control
// ============================================================================
void AppBriefing::renderMediaCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    // FW-13 P1: release 15FPS button flash lock once expired
    if (btnFlashIdx_ >= 0 && static_cast<int32_t>(nowMs - btnFlashUntilMs_) >= 0) btnFlashIdx_ = -1;
    const bool zh = (cfg.language == 1);
    char buf[64];

    M3eKit::drawPillText(gfx, 4, 2, 14, zh ? "媒体" : "MEDIA", true, true, 6);
    drawPageDots(gfx, 1);

    if (gfx.grayEnabled()) gfx.fillRoundRectGray(4, 19, 245, 41, 8, GfxCanvas::GRAY_1);
    else                   M3eKit::drawSquircleOutlined(gfx, 4, 19, 245, 41, 9, true, false);
    const bool hasMedia = snap.mediaValid && (snap.mediaTitle[0] || snap.mediaArtist[0]);
    const bool playing = hasMedia && snap.mediaPlaying;
    // Status pill [PLAY]/[PAUSE]/[切歌控制] and content start avoiding its real width
    const char* st = mediaCtrlActive_ ? (zh ? "切歌控制" : "CTRL 5S") : (playing ? "PLAY" : "PAUSE");
    const int stPillW = M3eKit::drawPillText(gfx, 10, 23, 14, st, playing || mediaCtrlActive_, true, 5);

    if (hasMedia) {
        // Title + artist centered in content area right of the actual status pill width
        const int c0 = 10 + stPillW + 5;
        const int cw = 243 - c0;
        int tw = gfx.measureTextMix(snap.mediaTitle);
        if (tw <= cw) gfx.drawTextMix(c0 + (cw - tw) / 2, 23, snap.mediaTitle, true);
        else gfx.drawTextMixClipped(c0, 23, cw, snap.mediaTitle, true);
        const char* ar = snap.mediaArtist[0] ? snap.mediaArtist : (snap.mediaSource[0] ? snap.mediaSource : "PC SMTC");
        int aw = gfx.measureTextMix(ar);
        if (aw <= cw) gfx.drawTextMix(c0 + (cw - aw) / 2, 35, ar, true);
        else gfx.drawTextMixClipped(c0, 35, cw, ar, true);
        char tbuf[16];
        unsigned pm = snap.mediaPosSec / 60u, ps = snap.mediaPosSec % 60u;
        unsigned dm = snap.mediaDurSec / 60u, ds = snap.mediaDurSec % 60u;
        snprintf(tbuf, sizeof(tbuf), "%02u:%02u", pm, ps);
        M3eKit::drawText35Halo(gfx, tbuf, 14, 53, true, 4);
        snprintf(tbuf, sizeof(tbuf), "%02u:%02u", dm, ds);
        M3eKit::drawText35RightHalo(gfx, tbuf, 240, 53, true, 4);
    } else {
        const char* m1 = zh ? "等待电脑播放" : "WAIT PC MEDIA";
        int w1 = gfx.measureTextMix(m1);
        gfx.drawTextMix((253 - w1) / 2, 31, m1, true);
        M3eKit::drawText35Halo(gfx, "UDP 4214 - SMTC", 81, 53, true, 4);
    }
    // Progress bar (M3 gap track) + moving dot
    float frac = 0.0f;
    if (hasMedia && snap.mediaDurSec > 0) frac = constrain(static_cast<float>(snap.mediaPosSec) / static_cast<float>(snap.mediaDurSec), 0.0f, 1.0f);
    M3eKit::drawM3LinearGapTrack(gfx, 14, 238, 47, frac, true);
    if (hasMedia) {
        const int dx = 14 + static_cast<int>(lroundf(frac * static_cast<float>(238 - 14)));
        gfx.fillCircle(dx, 44, 2, true);
    }
    (void)buf;
}

void AppBriefing::renderMicroclimateCard(GfxCanvas& gfx, const SensorSnapshot& snap,
                                         const DeviceSettings& cfg, uint32_t nowMs) {
    (void)nowMs;
    const bool cn = (cfg.language == 1);
    char buf[64];

    // Header: [环境] h=12 filled capsule (y=1..12, inner text y=2) + right (24H 曲线)
    M3eKit::drawPillText(gfx, 4, 1, 12, cn ? "环境" : "CLIMATE", true, true, 6);
    const char* rt = cn ? "24H 曲线" : "24H CURVE";
    int rw = gfx.measureTextMix(rt) + 12;
    M3eKit::drawSquircleOutlined(gfx, 249 - rw, 1, rw, 12, 6, true, false);
    gfx.drawTextMix(249 - rw + 6, 2, rt, true);

    const bool ahtOk = snap.ahtOk;
    const float tIn = ahtOk ? snap.tempC : 0.0f;
    const float rhIn = ahtOk ? snap.humidityPct : 0.0f;
    // #FW-41: Left L1 tonal microclimate card in 4-GRAY; right 24H curves on pure L0 black!
    const bool m3g4 = gfx.grayEnabled();
    if (m3g4) gfx.fillRoundRectGray(2, 15, 106, 46, 7, GfxCanvas::GRAY_1);
    // 21px rounded hero temperature at left (x=7, rows 19..39)
    if (ahtOk) {
        snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(tIn));
        int tw = M3eKit::drawHeroText(gfx, buf, 7, 19, 20, true, !m3g4);
        if (m3g4) gfx.drawTextMixGray(7 + tw + 3, 21, "°C", GfxCanvas::GRAY_3);
        else      gfx.drawTextMix(7 + tw + 3, 21, "°C", true);
    } else {
        if (m3g4) gfx.drawTextMixGray(7, 25, "AHT N/A", GfxCanvas::GRAY_3);
        else      gfx.drawTextMix(7, 25, "AHT N/A", true);
    }
    if (ahtOk) {
        float dp = 0.0f;
        if (rhIn > 2.0f) {
            const float lnRatio = logf((rhIn * 0.01f) * (SensorHub::magnusEs(tIn) / 6.112f));
            if (fabsf(17.62f - lnRatio) > 0.01f) dp = (243.12f * lnRatio) / (17.62f - lnRatio);
        }
        // Steadman apparent temperature + comfort score
        const float e = (rhIn * 0.01f) * 6.105f * expf((17.27f * tIn) / (237.7f + tIn));
        float at = tIn + 0.33f * e - 0.70f * 0.3f - 4.00f;
        if (at < tIn - 6.0f) at = tIn - 6.0f;
        if (at > tIn + 6.0f) at = tIn + 6.0f;
        if (cn) snprintf(buf, sizeof(buf), "湿度%u%%·露点%.1f°", static_cast<unsigned>(lroundf(rhIn)), static_cast<double>(dp));
        else    snprintf(buf, sizeof(buf), "RH%u%%·DP%.1fC", static_cast<unsigned>(lroundf(rhIn)), static_cast<double>(dp));
        if (m3g4) gfx.drawTextMixClippedGray(7, 41, 96, buf, GfxCanvas::GRAY_3);
        else      gfx.drawTextMixClipped(7, 41, 96, buf, true);
        float tErr = 0.0f, hErr = 0.0f;
        if (tIn < 20.5f) tErr = 20.5f - tIn; else if (tIn > 25.5f) tErr = tIn - 25.5f;
        if (rhIn < 42.0f) hErr = 42.0f - rhIn; else if (rhIn > 58.0f) hErr = rhIn - 58.0f;
        float couple = 0.0f;
        if (tIn > 25.5f && rhIn > 58.0f) couple = 0.15f * tErr * hErr;
        else if (tIn < 19.0f && rhIn > 65.0f) couple = 0.10f * (19.0f - tIn) * (rhIn - 65.0f);
        int comfort = static_cast<int>(lroundf(constrain(100.0f - 11.0f * tErr - 1.8f * hErr - couple, 0.0f, 100.0f)));
        if (cn) snprintf(buf, sizeof(buf), "舒适%d·体感%.0f°", comfort, static_cast<double>(at));
        else    snprintf(buf, sizeof(buf), "OK%d·FL%.0fC", comfort, static_cast<double>(at));
        if (m3g4) gfx.drawTextMixClippedGray(7, 51, 96, buf, GfxCanvas::GRAY_2);
        else      gfx.drawTextMixClipped(7, 51, 96, buf, true);
    } else {
        if (m3g4) gfx.drawTextMixGray(7, 46, cn ? "传感器离线" : "SENSOR OFFLINE", GfxCanvas::GRAY_2);
        else      gfx.drawTextMix(7, 46, cn ? "传感器离线" : "SENSOR OFFLINE", true);
    }

    // Right: spacious 24h trend curves (solid temp + dashed RH) + 00/06/12/18/24 ticks
    const int n = store_.envHistCount();
    const int cx0 = 112, cx1 = 247, cy0 = 18, cy1 = 52;
    if (n >= 2) {
        int minT = 32767, maxT = -32768;
        for (int i = 0; i < n; ++i) {
            const SdDataStore::EnvSample& es = store_.envHistAt(i);
            if (es.roomTempDeci < minT) minT = es.roomTempDeci;
            if (es.roomTempDeci > maxT) maxT = es.roomTempDeci;
        }
        int spanT = maxT - minT;
        if (spanT < 10) { const int mid = (minT + maxT) / 2; minT = mid - 5; maxT = mid + 5; spanT = 10; }
        int prevX = -1, prevYT = 0, prevYR = 0;
        for (int i = 0; i < n; ++i) {
            const SdDataStore::EnvSample& es = store_.envHistAt(i);
            const int x = cx0 + (i * (cx1 - cx0)) / (n - 1);
            int yT = cy1 - ((es.roomTempDeci - minT) * (cy1 - cy0)) / spanT;
            yT = constrain(yT, cy0, cy1);
            int yR = cy1 - (static_cast<int>(es.roomRhPct) * (cy1 - cy0)) / 100;
            yR = constrain(yR, cy0, cy1);
            if (prevX >= 0) {
                gfx.drawLine(prevX, prevYT, x, yT, true);
                const int steps = x - prevX;
                for (int k = 0; k <= steps; k += 2) {
                    const int rx = prevX + k;
                    const int ry = prevYR + ((yR - prevYR) * k) / (steps ? steps : 1);
                    if (((rx + ry) & 1) == 0) gfx.setPixel(rx, ry, true);
                }
            }
            if (i == n - 1) gfx.fillRect(x - 1, yT - 1, 3, 3, true);
            prevX = x; prevYT = yT; prevYR = yR;
        }
    } else {
        const char* msg = cn ? "记录中..." : "LOGGING...";
        int mw = gfx.measureTextMix(msg);
        gfx.drawTextMix(cx0 + (cx1 - cx0 - mw) / 2, 33, msg, true);
    }
    // dotted grid baseline + 00/06/12/18/24 ticks (3x5 ASCII)
    for (int x = cx0; x <= cx1; x += 3) gfx.setPixel(x, cy1 + 1, true);
    const char* ticks[5] = {"00", "06", "12", "18", "24"};
    for (int i = 0; i < 5; ++i) {
        int tx = cx0 + ((cx1 - cx0) * i) / 4;
        tx -= gfx.measureText35Width(ticks[i], 4) / 2;
        if (tx < 104) tx = 104;
        if (tx > 246) tx = 246;
        gfx.drawText35(tx, 58, ticks[i], true, 4);
    }
}

// ============================================================================
// #FW-41 M3E Card 4: Configurable Summary Cards — 100% honors cfg.summaryLayout
//   & cfg.summaryOrder[4] (0=Dual Side-by-Side 2x2, 1=Dual Stacked Rows 2x2,
//   2=Single Hero Card 4x1), with live 2/4-page Worm dots & 1-BIT outline fallback!
// ============================================================================
void AppBriefing::renderCustomCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    (void)snap;
    const bool zh = (cfg.language == 1);
    const bool g4 = gfx.grayEnabled();
    CustomCardStore& cs = customCardStore();
    cs.begin();

    const uint8_t layout = (cfg.summaryLayout <= 2) ? cfg.summaryLayout : 0;
    const uint8_t ord[4] = {
        DeviceSettings::isValidSummaryOrder(cfg.summaryOrder) ? cfg.summaryOrder[0] : uint8_t(0),
        DeviceSettings::isValidSummaryOrder(cfg.summaryOrder) ? cfg.summaryOrder[1] : uint8_t(1),
        DeviceSettings::isValidSummaryOrder(cfg.summaryOrder) ? cfg.summaryOrder[2] : uint8_t(2),
        DeviceSettings::isValidSummaryOrder(cfg.summaryOrder) ? cfg.summaryOrder[3] : uint8_t(3),
    };
    const uint8_t pageCount = (layout == 2) ? 4u : 2u;
    const uint8_t pageIdx = static_cast<uint8_t>(customSlot_ % pageCount);

    // M3E header: [摘要] inverse capsule + layout/slot info + dynamic 2/4 Worm page dots
    const int hw = M3eKit::drawPillText(gfx, 4, 1, 12, zh ? "摘要" : "CARDS", true, true, 5);
    char pgTag[24];
    snprintf(pgTag, sizeof(pgTag), "%u/%u", static_cast<unsigned>(pageIdx + 1), static_cast<unsigned>(pageCount));
    if (g4) gfx.drawText35Gray(4 + hw + 5, 5, pgTag, GfxCanvas::GRAY_2, 4);
    else    gfx.drawText35(4 + hw + 5, 5, pgTag, true, 4);

    // Dynamic 2-dot or 4-dot Worm liquid indicator at top-right (replaces fixed 6-dot strip on Card 4)
    const int fromIdx = (prevSummaryPage_ < pageCount) ? static_cast<int>(prevSummaryPage_) : static_cast<int>(pageIdx);
    float wormProg = 1.0f;
    if (summaryAnimStartMs_ != 0 && (nowMs - summaryAnimStartMs_) < 260UL) {
        wormProg = static_cast<float>(nowMs - summaryAnimStartMs_) / 260.0f;
    }
    LoneTrailKit::drawWormDots(gfx, 246, 6, pageCount, fromIdx, pageIdx, wormProg, 7, 1, 3, true, true);

    auto drawTile = [&](int x, int y, int w, int h, int r) {
        if (g4) gfx.fillRoundRectGray(x, y, w, h, r, GfxCanvas::GRAY_1);
        else    gfx.drawRoundRect(x, y, w, h, r, true);
    };
    auto drawTitlePill = [&](int px, int py, int maxW, const CustomCardSlot& sl) -> int {
        const char* title = sl.title[0] ? sl.title : "--";
        int pw = gfx.measureTextMix(title) + 12;
        if (pw > maxW) pw = maxW;
        if (pw < 24) pw = 24;
        if (g4) {
            gfx.fillRoundRectGray(px, py, pw, 12, 6, GfxCanvas::GRAY_3);
            gfx.drawTextMixClippedGray(px + 5, py + 1, pw - 9, title, GfxCanvas::GRAY_0);
        } else {
            gfx.fillRoundRect(px, py, pw, 12, 6, true);
            gfx.drawTextMixClipped(px + 5, py + 1, pw - 9, title, false);
        }
        return pw;
    };
    auto drawBigVal = [&](int x, int y, int maxW, int heroH, const char* val, bool center) {
        const char* v = (val && val[0]) ? val : "--";
        char num[24];
        int ni = 0;
        while (v[ni] && ni < 23) {
            const char c = v[ni];
            if (!((c >= '0' && c <= '9') || c == '-')) break;
            num[ni++] = c;
        }
        num[ni] = '\0';
        const bool pureHero = (ni > 0 && v[ni] == '\0' && M3eKit::heroMeasure(num, heroH) <= maxW);
        if (pureHero) {
            const int vw = M3eKit::heroMeasure(num, heroH);
            const int dx = center ? (x + (maxW - vw) / 2) : x;
            M3eKit::drawHeroText(gfx, num, dx, y, heroH, true, false);
        } else {
            const int s2w = gfx.measureTextWidth(v, 2);
            bool asciiOnly = true;
            for (const char* p = v; *p; ++p) if (static_cast<uint8_t>(*p) >= 0x80u) { asciiOnly = false; break; }
            if (asciiOnly && heroH >= 16 && s2w <= maxW) {
                const int dx = center ? (x + (maxW - s2w) / 2) : x;
                if (g4) gfx.drawTextGray(dx, y + (heroH - 14) / 2, v, 2, GfxCanvas::GRAY_3);
                else    gfx.drawText(dx, y + (heroH - 14) / 2, v, 2, true);
            } else {
                const int mw = gfx.measureTextMix(v);
                const int dx = (center && mw < maxW) ? (x + (maxW - mw) / 2) : x;
                if (g4) gfx.drawTextMixClippedGray(dx, y + (heroH - 10) / 2, maxW, v, GfxCanvas::GRAY_3);
                else    gfx.drawTextMixClipped(dx, y + (heroH - 10) / 2, maxW, v, true);
            }
        }
    };

    if (layout == 0) {
        // ---- Layout 0: Dual Side-by-Side (2 pages x 2 equal L1 tonal cards, NO bottom 3rd strip!) ----
        const CustomCardSlot& sL = cs.slot(ord[pageIdx * 2]);
        const CustomCardSlot& sR = cs.slot(ord[pageIdx * 2 + 1]);
        const CustomCardSlot* pair[2] = { &sL, &sR };
        for (int i = 0; i < 2; ++i) {
            const int x = (i == 0) ? 2 : 129;
            const int w = 122;
            drawTile(x, 16, w, 45, 7);
            drawTitlePill(x + 6, 20, w - 12, *pair[i]);
            drawBigVal(x + 6, 33, w - 12, 16, pair[i]->value, false);
            const char* sub = pair[i]->sub[0] ? pair[i]->sub : (pair[i]->badge[0] ? pair[i]->badge : "--");
            if (g4) gfx.drawTextMixClippedGray(x + 7, 50, w - 14, sub, GfxCanvas::GRAY_2);
            else    gfx.drawTextMixClipped(x + 7, 50, w - 14, sub, true);
        }
    } else if (layout == 1) {
        // ---- Layout 1: Dual Stacked Rows (2 pages x 2 full-width L1 horizontal bars) ----
        const CustomCardSlot& sT = cs.slot(ord[pageIdx * 2]);
        const CustomCardSlot& sB = cs.slot(ord[pageIdx * 2 + 1]);
        const CustomCardSlot* pair[2] = { &sT, &sB };
        for (int i = 0; i < 2; ++i) {
            const int y = (i == 0) ? 16 : 40;
            drawTile(2, y, 249, 21, 6);
            const int pw = drawTitlePill(8, y + 4, 82, *pair[i]);
            const int vx = 8 + pw + 8;
            drawBigVal(vx, y + 3, 66, 15, pair[i]->value, false);
            const char* sub = pair[i]->sub[0] ? pair[i]->sub : "--";
            const int sw = gfx.measureTextMix(sub) + 2;
            const int sx = max(vx + 62, 245 - min(sw, 96));
            if (g4) gfx.drawTextMixClippedGray(sx, y + 6, 246 - sx, sub, GfxCanvas::GRAY_2);
            else    gfx.drawTextMixClipped(sx, y + 6, 246 - sx, sub, true);
        }
    } else {
        // ---- Layout 2: Single Hero Card (4 pages x 1 full-width L1 hero card!) ----
        const CustomCardSlot& s = cs.slot(ord[pageIdx]);
        drawTile(2, 16, 249, 45, 8);
        const int pw = drawTitlePill(10, 21, 130, s);
        if (s.badge[0]) {
            const int bw = min(gfx.measureTextMix(s.badge) + 12, 80);
            const int bx = 243 - bw;
            if (bx > 10 + pw + 4) {
                if (g4) {
                    gfx.drawRoundRectGray(bx, 21, bw, 12, 6, GfxCanvas::GRAY_2);
                    gfx.drawTextMixClippedGray(bx + 5, 22, bw - 9, s.badge, GfxCanvas::GRAY_3);
                } else {
                    M3eKit::drawSquircleOutlined(gfx, bx, 21, bw, 12, 6, true, false);
                    gfx.drawTextMixClipped(bx + 5, 22, bw - 9, s.badge, true);
                }
            }
        }
        drawBigVal(14, 30, 225, 22, s.value, true);
        const char* sub = s.sub[0] ? s.sub : "--";
        const int sw = gfx.measureTextMix(sub);
        const int sx = (sw < 225) ? (2 + (249 - sw) / 2) : 14;
        if (g4) gfx.drawTextMixClippedGray(sx, 50, 225, sub, GfxCanvas::GRAY_2);
        else    gfx.drawTextMixClipped(sx, 50, 225, sub, true);
    }
}


// ============================================================================
// FW-17A Lone Trail v3 LONE THEME Minus-One Screen:
