#include "apps/app_briefing.h"
#include "ui/lone_trail_kit.h"
#include "drivers/custom_card_store.h"
#include "ui/m3e_kit.h"
#include "apps/app_audio.h"
#include "drivers/sensors.h"   // V3.8.30: SensorHub::magnusEs() for the dew point
#include <math.h>
#include <stdio.h>

static const char* const BRIEF_WK1_CN[7] = {"日", "一", "二", "三", "四", "五", "六"};
static const char* const BRIEF_WK2_EN[7] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};

static const char* briefWmoCn(uint8_t code) {
    if (code == 0) return "晴";
    if (code == 1) return "少云";
    if (code == 2) return "多云";
    if (code == 3) return "阴";
    if (code == 45 || code == 48) return "大雾";
    if (code >= 51 && code <= 55) return "毛毛雨";
    if (code == 56 || code == 57 || code == 66 || code == 67) return "冻雨";
    if (code == 68) return "雨夹雪";
    if (code == 61) return "小雨";
    if (code == 63) return "中雨";
    if (code == 65) return "大雨";
    if (code == 80) return "阵雨";
    if (code == 81) return "强阵雨";
    if (code == 82) return "暴雨";
    if (code == 71) return "小雪";
    if (code == 73) return "中雪";
    if (code == 75) return "大雪";
    if (code == 77 || code == 85 || code == 86) return "阵雪";
    if (code >= 95) return "雷阵雨";
    return "多云";
}

static const char* briefWmoEn(uint8_t code) {
    if (code == 0) return "SUN";
    if (code == 1 || code == 2) return "CLD";
    if (code == 3) return "OVC";
    if (code == 45 || code == 48) return "FOG";
    if (code >= 51 && code <= 55) return "DRZ";
    if (code == 56 || code == 57 || code == 66 || code == 67) return "FRZ";
    if (code == 68) return "SLEET";
    if (code == 61) return "L-RN";
    if (code == 63) return "M-RN";
    if (code == 65) return "H-RN";
    if (code == 80 || code == 81) return "SHWR";
    if (code == 82) return "DLG";
    if (code >= 71 && code <= 77) return "SNOW";
    if (code == 85 || code == 86) return "SNOW";
    if (code >= 95) return "STRM";
    return "CLD";
}

static uint8_t briefBft(float kmh) {
    if (kmh < 1.0f) return 0;
    if (kmh < 6.0f) return 1;
    if (kmh < 12.0f) return 2;
    if (kmh < 20.0f) return 3;
    if (kmh < 29.0f) return 4;
    if (kmh < 39.0f) return 5;
    if (kmh < 50.0f) return 6;
    if (kmh < 62.0f) return 7;
    if (kmh < 75.0f) return 8;
    return 9;
}

void AppBriefing::drawPageDots(GfxCanvas& gfx, uint8_t activeCard) {
    // FW-33: Upgrade M3E 6 static page dots to 60FPS 260ms Worm liquid dots (x=214..248),
    // preserving the subtle '>' return-to-clock glyph at x=251..252.
    const int toIdx = (activeCard < 6) ? static_cast<int>(activeCard) : 0;
    const int fromIdx = (cardRollPrimed_ && cardRollPrev_ < 6) ? static_cast<int>(cardRollPrev_) : toIdx;
    float prog = 1.0f;
    if (cardRollPrimed_ && cardRollStartMs_ != 0 && (m3eNowMs_ - cardRollStartMs_) < 260UL) {
        prog = static_cast<float>(m3eNowMs_ - cardRollStartMs_) / 260.0f;
    }
    LoneTrailKit::drawWormDots(gfx, 248, 5, 6, fromIdx, toIdx, prog, 6, 1, 2, true, true);
    // Subtle 3px '>' return-to-clock indicator on right edge
    gfx.setPixel(251, 3, true);
    gfx.setPixel(252, 4, true);
    gfx.setPixel(251, 5, true);
}

// ============================================================================
// Approved 12-Icon Tiered Weather Set (13x11 px budget, centered at cx, top y0)
//   SUN / PARTLY / OVC(+FOG) / SLEET (cloud + left raindrop + right 3x3 flake)
//   RAIN1 (1 drop) / RAIN2 (2 drops) / RAIN3 (3 streaks) / RAIN4! (thick storm cloud + 4 deluge)
//   STORM! (thick cloud + dark belly notch + bold Z-bolt + 2 flanking drops)
//   SNOW1 (1 flake) / SNOW2 (2 flakes) / SNOW3 (3 staggered flakes)
// ============================================================================
void AppBriefing::drawTieredWxIcon(GfxCanvas& gfx, int cx, int y0, uint8_t wmo) {
    if (wmo == 0) {
        // SUN: 3x3 solid core + 8 crisp rays
        gfx.fillRect(cx - 1, y0 + 4, 3, 3, true);
        gfx.setPixel(cx,     y0 + 2, true);
        gfx.setPixel(cx,     y0 + 8, true);
        gfx.setPixel(cx - 3, y0 + 5, true);
        gfx.setPixel(cx + 3, y0 + 5, true);
        gfx.setPixel(cx - 2, y0 + 3, true);
        gfx.setPixel(cx + 2, y0 + 3, true);
        gfx.setPixel(cx - 2, y0 + 7, true);
        gfx.setPixel(cx + 2, y0 + 7, true);
        return;
    }

    if (wmo == 1 || wmo == 2) {
        // PARTLY CLOUDY: sun peeking top-right + cloud foreground bottom-left
        gfx.fillRect(cx + 1, y0 + 2, 2, 2, true);
        gfx.setPixel(cx + 2, y0,     true);
        gfx.setPixel(cx + 4, y0 + 1, true);
        gfx.setPixel(cx + 4, y0 + 3, true);
        gfx.setPixel(cx,     y0 + 1, true);
        // Dark separation halo + cloud body
        gfx.fillRect(cx - 4, y0 + 5, 7, 3, true);
        gfx.fillRect(cx - 2, y0 + 4, 4, 1, true);
        gfx.setPixel(cx + 2, y0 + 4, false);
        return;
    }

    if (wmo == 3 || wmo == 45 || wmo == 48) {
        // OVERCAST / FOG: wide layered cloud (+ 2 mist lines for fog)
        gfx.fillRect(cx - 5, y0 + 4, 10, 3, true);
        gfx.fillRect(cx - 3, y0 + 2, 5, 2, true);
        gfx.fillRect(cx + 1, y0 + 3, 3, 1, true);
        if (wmo == 45 || wmo == 48) {
            for (int dx = -4; dx <= 3; dx += 2) gfx.setPixel(cx + dx, y0 + 8, true);
            for (int dx = -3; dx <= 4; dx += 2) gfx.setPixel(cx + dx, y0 + 10, true);
        }
        return;
    }

    if (wmo >= 95) {
        // STORM!: Thick 11x4 storm cloud + dark belly knock-out notch + bold Z-bolt + 2 flanking drops!
        gfx.fillRect(cx - 3, y0,     6, 1, true);
        gfx.fillRect(cx - 5, y0 + 1, 11, 4, true);
        // Dark knock-out notch inside lower cloud belly for high-contrast bolt emergence
        gfx.fillRect(cx - 1, y0 + 3, 3, 2, false);
        // Bold Z-shaped jagged lightning bolt (upper stem + 4px horizontal bar + lower tip)
        gfx.setPixel(cx + 1, y0 + 3, true);
        gfx.setPixel(cx,     y0 + 4, true);
        gfx.setPixel(cx + 1, y0 + 4, true);
        gfx.setPixel(cx - 1, y0 + 5, true);
        gfx.setPixel(cx,     y0 + 5, true);
        gfx.drawHLine(cx - 1, y0 + 6, 4, true); // 4px wide bright Z-elbow
        gfx.setPixel(cx + 1, y0 + 7, true);
        gfx.setPixel(cx + 2, y0 + 7, true);
        gfx.setPixel(cx,     y0 + 8, true);
        gfx.setPixel(cx + 1, y0 + 8, true);
        gfx.setPixel(cx - 1, y0 + 9, true);
        // 2 flanking raindrops
        gfx.setPixel(cx - 4, y0 + 7, true);
        gfx.setPixel(cx - 5, y0 + 8, true);
        gfx.setPixel(cx + 4, y0 + 7, true);
        gfx.setPixel(cx + 3, y0 + 8, true);
        return;
    }

    // Snow tiers: SNOW1 (71,77), SNOW2 (73,85), SNOW3 (75,86)
    if ((wmo >= 71 && wmo <= 77) || wmo == 85 || wmo == 86) {
        auto drawFlake = [&](int fx, int fy) {
            gfx.setPixel(fx,     fy,     true);
            gfx.setPixel(fx - 1, fy,     true);
            gfx.setPixel(fx + 1, fy,     true);
            gfx.setPixel(fx,     fy - 1, true);
            gfx.setPixel(fx,     fy + 1, true);
        };
        if (wmo == 75 || wmo == 86) {
            // SNOW3: thick cloud + 3 staggered flakes
            gfx.fillRect(cx - 3, y0,     6, 1, true);
            gfx.fillRect(cx - 5, y0 + 1, 11, 3, true);
            drawFlake(cx - 4, y0 + 7);
            drawFlake(cx,     y0 + 9);
            drawFlake(cx + 4, y0 + 7);
        } else {
            gfx.fillRect(cx - 2, y0 + 1, 5, 1, true);
            gfx.fillRect(cx - 4, y0 + 2, 9, 3, true);
            if (wmo == 73 || wmo == 85) {
                // SNOW2: 2 flakes
                drawFlake(cx - 3, y0 + 8);
                drawFlake(cx + 3, y0 + 8);
            } else {
                // SNOW1: 1 flake
                drawFlake(cx, y0 + 8);
            }
        }
        return;
    }

    // V3.8.28 Sleet / Freezing Rain (68, 66, 67): standard cloud + left 2px raindrop + right 3x3 cross flake!
    if (wmo == 68 || wmo == 66 || wmo == 67) {
        gfx.fillRect(cx - 2, y0 + 1, 5, 1, true);
        gfx.fillRect(cx - 4, y0 + 2, 9, 3, true);
        // Left: 2px slanted raindrop
        gfx.setPixel(cx - 2, y0 + 7, true);
        gfx.setPixel(cx - 3, y0 + 8, true);
        // Right: 3x3 cross snowflake
        const int fx = cx + 2;
        const int fy = y0 + 8;
        gfx.setPixel(fx,     fy,     true);
        gfx.setPixel(fx - 1, fy,     true);
        gfx.setPixel(fx + 1, fy,     true);
        gfx.setPixel(fx,     fy - 1, true);
        gfx.setPixel(fx,     fy + 1, true);
        return;
    }

    // Rain tiers: RAIN4! (82 torrential), RAIN3 (65,81 heavy), RAIN2 (63,80 mod), RAIN1 (51..61 light)
    if (wmo == 82) {
        // RAIN4!: Thick 11x4 storm cloud + 4 staggered long deluge streaks
        gfx.fillRect(cx - 3, y0,     6, 1, true);
        gfx.fillRect(cx - 5, y0 + 1, 11, 4, true);
        static const int8_t DX4[4] = {-4, -1, 2, 5};
        for (int i = 0; i < 4; ++i) {
            const int sx = cx + DX4[i];
            const int sy = y0 + 6 + (i & 1);
            gfx.setPixel(sx,     sy,     true);
            gfx.setPixel(sx,     sy + 1, true);
            gfx.setPixel(sx - 1, sy + 2, true);
            gfx.setPixel(sx - 1, sy + 3, true);
        }
        return;
    }

    // Standard rain cloud
    gfx.fillRect(cx - 2, y0 + 1, 5, 1, true);
    gfx.fillRect(cx - 4, y0 + 2, 9, 3, true);

    if (wmo == 65 || wmo == 81) {
        // RAIN3: 3 slanted 3px streaks
        static const int8_t DX3[3] = {-3, 0, 3};
        for (int i = 0; i < 3; ++i) {
            const int sx = cx + DX3[i];
            gfx.setPixel(sx,     y0 + 7, true);
            gfx.setPixel(sx - 1, y0 + 8, true);
            gfx.setPixel(sx - 1, y0 + 9, true);
        }
    } else if (wmo == 63 || wmo == 67 || wmo == 80) {
        // RAIN2: 2 crisp drops
        gfx.setPixel(cx - 2, y0 + 7, true);
        gfx.setPixel(cx - 3, y0 + 8, true);
        gfx.setPixel(cx + 2, y0 + 7, true);
        gfx.setPixel(cx + 1, y0 + 8, true);
    } else {
        // RAIN1: 1 crisp centered drop
        gfx.setPixel(cx,     y0 + 7, true);
        gfx.setPixel(cx - 1, y0 + 8, true);
    }
}

void AppBriefing::drawMusicNoteIcon(GfxCanvas& gfx, int x, int y, bool on) {
    // Crisp 7x9 eighth-note glyph
    gfx.drawVLine(x + 3, y, 7, on);
    gfx.drawHLine(x + 4, y,     3, on);
    gfx.drawHLine(x + 4, y + 1, 3, on);
    gfx.setPixel(x + 6, y + 2, on);
    gfx.fillRect(x, y + 6, 4, 3, on);
    gfx.setPixel(x, y + 6, !on);
}

void AppBriefing::drawTransportIcon(GfxCanvas& gfx, int cx, int cy, uint8_t kind, bool playing, bool on) {
    if (kind == 0) {
        // PREV: |<
        gfx.fillRect(cx - 5, cy - 4, 2, 9, on);
        for (int dx = 0; dx <= 5; ++dx) {
            const int h = (dx * 4) / 5;
            gfx.drawVLine(cx - 2 + dx, cy - h, h * 2 + 1, on);
        }
    } else if (kind == 1) {
        if (playing) {
            // PAUSE: ||
            gfx.fillRect(cx - 4, cy - 4, 3, 9, on);
            gfx.fillRect(cx + 2, cy - 4, 3, 9, on);
        } else {
            // PLAY: >
            for (int dx = 0; dx <= 6; ++dx) {
                const int h = ((6 - dx) * 4) / 6;
                gfx.drawVLine(cx - 3 + dx, cy - h, h * 2 + 1, on);
            }
        }
    } else {
        // NEXT: >|
        for (int dx = 0; dx <= 5; ++dx) {
            const int h = ((5 - dx) * 4) / 5;
            gfx.drawVLine(cx - 3 + dx, cy - h, h * 2 + 1, on);
        }
        gfx.fillRect(cx + 4, cy - 4, 2, 9, on);
    }
}

void AppBriefing::onEnter(const SensorSnapshot& snap, const DeviceSettings&) {
    card_ = 0;
    frameMs_ = 250;
    mediaCtrlActive_ = false;
    mediaCtrlExpireMs_ = 0;
    btnFlashIdx_ = -1;
    marqueeStartMs_ = millis();
    marqueeKeyHash_ = 0;
    needsMarquee_ = false;
    // V3.8.30-R4: re-arm the comfort needle so re-entry re-primes without a stale dt.
    comfortGaugeLastMs_ = 0U;
    comfortGaugeSettled_ = true;
    earLastCard_ = 255;
    earSlidePos_ = 0.0f;
    earSlideFromPx_ = 0.0f;
    earSlideToPx_ = 0.0f;
    earSlideStartMs_ = 0;
    wipeStartMs_ = 0;
    rhineSlot_ = 0;
    cardRollPrev_ = 0;
    cardRollDir_ = 1;
    cardRollStartMs_ = 0;
    cardRollPrimed_ = false;
    wxRollPrimed_ = false;
    wxRollStartMs_ = 0;
    wxOldBuf_[0] = '\0';
    wxCurBuf_[0] = '\0';
    envRollPrimed_ = false;
    envRollStartMs_ = 0;
    envOldBuf_[0] = '\0';
    envCurBuf_[0] = '\0';
    envSliderPrimed_ = false;
    envSliderStartMs_ = 0;
    envHumPrimed_ = false;
    envHumStartMs_ = 0;
    todoSelY_.springMode = true;
    todoSelY_.snap(16.0f);
    todoSelLastMs_ = 0;
    todoSelPrimed_ = false;
    store_.refreshDailyStats(snap);
}

void AppBriefing::onExit() {
    mediaCtrlActive_ = false;
    frameMs_ = 250;
}

void AppBriefing::noteCardChange(uint8_t oldCard, uint8_t newCard, uint32_t nowMs) {
    cardRollPrev_ = oldCard;
    cardRollDir_ = (oldCard == 5 && newCard == 0) ? 1
                 : ((oldCard == 0 && newCard == 5) ? -1 : (newCard > oldCard ? 1 : -1));
    cardRollStartMs_ = nowMs;
    cardRollPrimed_ = true;
}

bool AppBriefing::onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) {
    const uint32_t nowMs = millis();
    if (mediaCtrlActive_ && static_cast<int32_t>(nowMs - mediaCtrlExpireMs_) >= 0) {
        mediaCtrlActive_ = false;
    }

    // Active 5-second Media Control Mode on Card 1:
    //   LEFT = Prev Track, OK_SHORT = Play/Pause, RIGHT = Next Track, OK_LONG = Exit Ctrl Mode
    if (card_ == 1 && mediaCtrlActive_) {
        if (ev == WheelEvent::OK_LONG) {
            mediaCtrlActive_ = false;
            return true;
        }
        if (ev == WheelEvent::LEFT) {
            mediaCtrlExpireMs_ = nowMs + 5000UL;
            btnFlashIdx_ = 0;
            btnFlashUntilMs_ = nowMs + 260UL;
            lastMediaCmdOk_ = mediaCmdCb_ ? mediaCmdCb_(AppAudio::CMD_PREV) : false;
            return true;
        }
        if (ev == WheelEvent::OK_SHORT) {
            mediaCtrlExpireMs_ = nowMs + 5000UL;
            btnFlashIdx_ = 1;
            btnFlashUntilMs_ = nowMs + 260UL;
            lastMediaCmdOk_ = mediaCmdCb_ ? mediaCmdCb_(AppAudio::CMD_PLAY_PAUSE) : false;
            return true;
        }
        if (ev == WheelEvent::RIGHT) {
            mediaCtrlExpireMs_ = nowMs + 5000UL;
            btnFlashIdx_ = 2;
            btnFlashUntilMs_ = nowMs + 260UL;
            lastMediaCmdOk_ = mediaCmdCb_ ? mediaCmdCb_(AppAudio::CMD_NEXT) : false;
            return true;
        }
        return true;
    }

    // Browse Mode (Cards 0..5):
    // FW-13 P1: OK_DOUBLE smoothly switches to the next briefing card (esp. card 5 todos)
if (ev == WheelEvent::OK_DOUBLE) {
const uint8_t oldCard = card_;
card_ = static_cast<uint8_t>((card_ + 1) % 6);
noteCardChange(oldCard, card_, nowMs);
mediaCtrlActive_ = false;
if (card_ == 3) comfortGaugeLastMs_ = 0U;
return true;
    }
    // FW-05: on Card 5 (Today Todos), LEFT/RIGHT select a row and OK checks it off.
    if (card_ == 5) {
        const int tot = store_.todoCount();
        int order[SdDataStore::MAX_TODOS];
        int n = 0;
        for (int i = 0; i < tot; ++i) if (!store_.todoAt(i).done) order[n++] = i;
        for (int i = 0; i < tot; ++i) if (store_.todoAt(i).done) order[n++] = i;
        const int navN = n;   // FW-07: all todos selectable; 3-row window scrolls around selection
        if (navN > 0) {
            if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
                todoSel_ = static_cast<uint8_t>((todoSel_ + navN - 1) % navN);
                return true;
            }
            if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
                if (todoSel_ + 1 < navN) {
                    todoSel_ = static_cast<uint8_t>(todoSel_ + 1);
                    return true;
                }
                return false;   // at last row -> main returns to Clock
            }
            if (ev == WheelEvent::OK_SHORT) {
                if (todoSel_ >= navN) todoSel_ = 0;
                store_.toggleTodo(store_.todoAt(order[todoSel_]).id, const_cast<SensorSnapshot&>(snap));
                return true;
            }
        } else if (ev == WheelEvent::RIGHT || ev == WheelEvent::LEFT) {
            return ev == WheelEvent::LEFT;  // empty: LEFT stays, RIGHT returns to Clock
        }
    }
// #FW-31 / #FW-32: Rhine 05/06 summary adapts page count & triggers 260ms bottom Worm liquid dots.
if (card_ == 4 && (ev == WheelEvent::LEFT || ev == WheelEvent::RIGHT)) {
    if (cfg.uiTheme == 1) {
        const uint8_t pages = (cfg.summaryLayout == 2) ? 4u : 2u;
        if (rhineSlot_ >= pages) rhineSlot_ = 0;
        prevSummaryPage_ = rhineSlot_;
        if (ev == WheelEvent::LEFT) rhineSlot_ = static_cast<uint8_t>((rhineSlot_ + pages - 1u) % pages);
        else rhineSlot_ = static_cast<uint8_t>((rhineSlot_ + 1u) % pages);
        summaryAnimStartMs_ = nowMs;
        frameMs_ = 16;
        return true;
    }
    if (ev == WheelEvent::RIGHT && customSlot_ == 1) return false;
    customSlot_ = static_cast<uint8_t>(customSlot_ ^ 1u);
    return true;
}
if (ev == WheelEvent::OK_SHORT) {
const uint8_t oldCard = card_;
card_ = static_cast<uint8_t>((card_ + 1) % 6);
noteCardChange(oldCard, card_, nowMs);
mediaCtrlActive_ = false;
if (card_ == 3) comfortGaugeLastMs_ = 0U;   // V3.8.30-R4: no stale dt on card entry
return true;
    }
    if (ev == WheelEvent::LEFT) {
        if (card_ == 1) {
            // LEFT on Card 1 enters Active 5-second Media Control Mode!
            mediaCtrlActive_ = true;
            mediaCtrlExpireMs_ = nowMs + 5000UL;
            frameMs_ = 16; // FW-26: 60 FPS active animation
            return true;
        }
        // Hard left boundary on Cards 0, 2..5 (never wraps around into Retro Video!)
        return true;
    }
    return false; // RIGHT returns directly to Clock in main.cpp
}

// ============================================================================
// Card 0 (Default): High-Density 3-Column Overview Homepage (今日总览)
//   - Left (x=2..72)    : Date + Current Temp/Condition + Hi/Lo + RH/Wind + IN/SOC
//   - Middle (x=75..143): 今日专注 + Material-You Segmented Ring + Rounds / Weekly
//   - Right (x=146..254): Mini Now-Playing (animated sine wave) + Compact Todo Strip
// ============================================================================
void AppBriefing::renderOverviewCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    (void)nowMs;
    const bool zh = (cfg.language == 1);
    char buf[64];
    needsMarquee_ = false;

    // M3E header: date inverse pill + page dots
    uint8_t wkIdx = snap.weekday % 7;
    if (zh) snprintf(buf, sizeof(buf), "%02u/%02u 周%s", snap.month, snap.day, BRIEF_WK1_CN[wkIdx]);
    else    snprintf(buf, sizeof(buf), "%02u/%02u %s", snap.month, snap.day, BRIEF_WK2_EN[wkIdx]);
    M3eKit::drawPillText(gfx, 4, 2, 14, buf, true, true, 6);
    drawPageDots(gfx, 0);

    // Two M3E rounded cards: left weather/outdoor, right focus/todo/unread
    M3eKit::drawSquircleOutlined(gfx, 4, 19, 120, 41, 9, true, false);
    M3eKit::drawSquircleOutlined(gfx, 129, 19, 120, 41, 9, true, false);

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
        gfx.drawTextMixClipped(10, 40, 106, buf, true);
    } else {
        gfx.drawTextMix(10, 40, zh ? "天气同步中" : "WX SYNC", true);
    }
    if (snap.ahtOk) snprintf(buf, sizeof(buf), "IN %.1fC %.0f%%", snap.tempC, snap.humidityPct);
    else snprintf(buf, sizeof(buf), "SOC %.1fC", snap.socTempC);
    gfx.drawText35(10, 51, buf, true, 4);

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
    gfx.drawTextMixClipped(135, 36, 108, buf, true);
    const int pend = store_.pendingTodoCount();
    const int tot = store_.todoCount();
    if (zh) snprintf(buf, sizeof(buf), "待办 %d/%d", pend, tot);
    else    snprintf(buf, sizeof(buf), "TODO %d/%d", pend, tot);
    int tw = M3eKit::drawPillText(gfx, 135, 47, 12, buf, false, false, 4);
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
// Card 2: 7-Day Weather Forecast + Dual High/Low Temp Curve + 11 Tiered Icons
// ============================================================================
void AppBriefing::renderWeather7dCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg) {
    const bool cn = (cfg.language == 1);
    char buf[40];
    needsMarquee_ = false;

    // M3E header pill + city + page dots
    const char* hdr = cn ? "气象" : "WEATHER";
    int hw = M3eKit::drawPillText(gfx, 4, 1, 12, hdr, true, true, 5);
    int cityX = 4 + hw + 4;
    if (cityX < 70) gfx.drawTextMixClipped(cityX, 2, 74 - cityX, cfg.weatherCity, true);
    drawPageDots(gfx, 2);

    // Left column (x=3..72, y=16..60): temp / condition / HI-LO / RH-W / IN
    if (snap.weatherOk) {
        snprintf(buf, sizeof(buf), "%.0f", snap.weatherTempC);
        gfx.drawText(3, 15, buf, 2, true);        // rows 15..28; 2px black gap y=13..14 below h=12 header
        const int tw = gfx.measureTextWidth(buf, 2);
        if (tw + 14 < 68) gfx.drawText(tw + 7, 17, "C", 1, true);
        gfx.drawTextMixClipped(3, 31, 70, cn ? briefWmoCn(snap.weatherCode) : briefWmoEn(snap.weatherCode), true);
        if (snap.hasWeatherMinMax) snprintf(buf, sizeof(buf), "HI %.0f LO %.0f", snap.weatherTempMaxC, snap.weatherTempMinC);
        else snprintf(buf, sizeof(buf), "HI -- LO --");
        gfx.drawText35(3, 43, buf, true, 4);
        snprintf(buf, sizeof(buf), "RH%u%% W%u", static_cast<unsigned>(snap.weatherHum), static_cast<unsigned>(briefBft(snap.weatherWindKmh)));
        gfx.drawText35(3, 50, buf, true, 4);
        if (snap.ahtOk) snprintf(buf, sizeof(buf), "IN%.1fC", snap.tempC);
        else snprintf(buf, sizeof(buf), "SOC%.1fC", snap.socTempC);
        gfx.drawText35(3, 57, buf, true, 4);
    } else {
        gfx.drawTextMix(3, 20, cn ? "天气同步中" : "WX SYNC", true);
        gfx.drawHLine(3, 41, 68, true);
        snprintf(buf, sizeof(buf), snap.ahtOk ? "IN %.1fC" : "SOC %.1fC", snap.ahtOk ? snap.tempC : snap.socTempC);
        gfx.drawText35(3, 49, buf, true, 4);
    }
    // dotted divider
    for (int y = 16; y <= 60; y += 3) gfx.setPixel(75, y, true);

    SensorSnapshot::DailySlot days[7];
    int nDays = 0;
    if (snap.dailyWxCount >= 2) {
        nDays = (snap.dailyWxCount > 7) ? 7 : snap.dailyWxCount;
        for (int i = 0; i < nDays; ++i) days[i] = snap.dailyWx[i];
    } else {
        gfx.drawText35(80, 30, "7-DAY SYNC...", true, 4);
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
    const int Y_TOP = 32;
    const int Y_BOT = 44;
    const int spanY = Y_BOT - Y_TOP;
    const int spanT = hiAll - loAll;
    int cx[7]{}, yHi[7]{}, yLo[7]{};
    for (int i = 0; i < nDays; ++i) {
        cx[i] = 88 + i * 26;
        yHi[i] = Y_BOT - ((static_cast<int>(days[i].tMax) - loAll) * spanY) / spanT;
        yLo[i] = Y_BOT - ((static_cast<int>(days[i].tMin) - loAll) * spanY) / spanT;
        if (yLo[i] < yHi[i] + 2) {
            if (yLo[i] + 1 <= Y_BOT) yLo[i] = yHi[i] + 2;
            else yHi[i] = yLo[i] - 2;
        }
    }
    // 12-tier icons row (y=16..26)
    for (int i = 0; i < nDays; ++i) drawTieredWxIcon(gfx, cx[i], 16, days[i].wmoCode);
    // Dual high/low curves (clean 1-bit lines; no Bayer ribbon under labels)
    for (int i = 0; i < nDays - 1; ++i) {
        const int x0 = cx[i], x1 = cx[i + 1];
        gfx.drawLine(x0, yHi[i], x1, yHi[i + 1], true);
        const int dx = x1 - x0;
        for (int x = x0; x <= x1; ++x) {
            const int yl = yLo[i] + ((yLo[i + 1] - yLo[i]) * (x - x0)) / dx;
            if (((x - x0) % 3) != 2) gfx.setPixel(x, yl, true);
        }
    }
    // nodes + high/low labels (clamped between icons and weekday row)
    for (int i = 0; i < nDays; ++i) {
        gfx.fillRect(cx[i] - 1, yHi[i] - 1, 3, 3, true);
        gfx.setPixel(cx[i], yLo[i], true);
        snprintf(buf, sizeof(buf), "%d", static_cast<int>(days[i].tMax));
        const int hw2 = gfx.measureText35Width(buf, 4);
        int hy = yHi[i] - 7;
        if (hy < 27) hy = 27;
        gfx.drawText35(cx[i] - hw2 / 2, hy, buf, true, 4);
        snprintf(buf, sizeof(buf), "%d", static_cast<int>(days[i].tMin));
        const int lw2 = gfx.measureText35Width(buf, 4);
        int ly = yLo[i] + 3;
        if (ly > 46) ly = 46;
        gfx.drawText35(cx[i] - lw2 / 2, ly, buf, true, 4);
    }
    // Weekday row: 11x11 symmetric "今" box + weekday labels
    for (int i = 0; i < nDays; ++i) {
        const uint8_t wk = days[i].weekday % 7;
        if (i == 0) {
            gfx.fillRoundRect(cx[i] - 5, 52, 11, 11, 1, true);
            if (cn) gfx.drawTextMix(cx[i] - 4, 53, "今", false);
            else    gfx.drawText35(cx[i] - 3, 55, "TD", false, 4);
        } else {
            if (cn) gfx.drawTextMix(cx[i] - 4, 53, BRIEF_WK1_CN[wk], true);
            else    gfx.drawText35(cx[i] - 3, 55, BRIEF_WK2_EN[wk], true, 4);
        }
    }
}

// ============================================================================
// Card 4: 7-Day Pomodoro Focus Dashboard (Dead-Center Ring + Live Pill + 7D Bars)
// ============================================================================
void AppBriefing::renderFocus7dCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg) {
    const bool cn = (cfg.language == 1);
    char buf[36];

    const uint16_t todayMin = store_.todayPomoMin();
    const uint8_t rounds = store_.todayPomoRounds();
    const uint16_t goalMin = constrain(cfg.pomoDailyGoalMin, static_cast<uint16_t>(15), static_cast<uint16_t>(600));
    float frac = static_cast<float>(todayMin) / static_cast<float>(goalMin);
    if (frac > 1.0f) frac = 1.0f;
    const uint8_t pct = static_cast<uint8_t>(lroundf(frac * 100.0f));

    // Left Title + Material-You Donut Ring + inner values
    if (cn) gfx.drawTextMix(4, 1, "今日专注", true);
    else    gfx.drawText35(4, 3, "TODAY FOCUS", true, 4);

    const int rCx = 26, rCy = 31;
    gfx.drawSegmentedDonut(rCx, rCy, 18.5f, 13.8f,
                           (frac > 0.01f) ? frac : 0.0f,
                           0.0f,
                           (1.0f - frac > 0.01f) ? (1.0f - frac) : 0.0f);

    if (todayMin < 100) {
        snprintf(buf, sizeof(buf), "%uM", static_cast<unsigned>(todayMin));
        const int vw = gfx.measureTextWidth(buf, 1);
        gfx.drawText(rCx - vw / 2, rCy - 6, buf, 1, true);
    } else {
        snprintf(buf, sizeof(buf), "%uH%02u",
                 static_cast<unsigned>(todayMin / 60), static_cast<unsigned>(todayMin % 60));
        const int vw = gfx.measureText35Width(buf, 4);
        gfx.drawText35(rCx - vw / 2, rCy - 5, buf, true, 4);
    }
    snprintf(buf, sizeof(buf), "%u%%", static_cast<unsigned>(pct));
    const int pw = gfx.measureText35Width(buf, 4);
    gfx.drawText35(rCx - pw / 2, rCy + 3, buf, true, 4);

    // Left KPI stack + Bottom inverted live Pomodoro status pill + Divider
    gfx.drawText35(50, 15, "GOAL", true, 4);
    snprintf(buf, sizeof(buf), "%uM", static_cast<unsigned>(goalMin));
    gfx.drawText35(50, 22, buf, true, 4);
    gfx.drawText35(50, 33, "DONE", true, 4);
    snprintf(buf, sizeof(buf), "%u RND", static_cast<unsigned>(rounds));
    gfx.drawText35(50, 40, buf, true, 4);

    gfx.fillRoundRect(2, 52, 86, 11, 2, true);
    if (pomo_.isSessionActive()) {
        const uint32_t rem = pomo_.remainSecInt();
        const unsigned mm = static_cast<unsigned>(rem / 60UL);
        const unsigned ss = static_cast<unsigned>(rem % 60UL);
        if (pomo_.isWaitingConfirm()) {
            snprintf(buf, sizeof(buf), "POMO: DONE! OK");
        } else if (pomo_.isPaused()) {
            snprintf(buf, sizeof(buf), "PAUSE %02u:%02u", mm, ss);
        } else {
            const char* pTag = (pomo_.currentPhase() == AppPomodoro::Phase::FOCUS) ? "FOCUS" : "BREAK";
            snprintf(buf, sizeof(buf), "%s %02u:%02u", pTag, mm, ss);
        }
    } else {
        snprintf(buf, sizeof(buf), "POMO: READY %u/%u",
                 static_cast<unsigned>(cfg.pomoFocusMin), static_cast<unsigned>(cfg.pomoShortMin));
    }
    const int pillW = gfx.measureText35Width(buf, 4);
    gfx.drawText35(45 - pillW / 2, 55, buf, false, 4);

    gfx.drawVLine(91, 2, 60, true);

    const uint16_t* wk = store_.weekPomoMin();
    uint32_t wkSum = 0;
    uint16_t maxM = goalMin;
    for (int i = 0; i < 7; ++i) {
        wkSum += wk[i];
        if (wk[i] > maxM) maxM = wk[i];
    }
    static constexpr int BASE_Y = 49;
    static constexpr int MAX_H = 25;

    // Right header + WK/AVG stats + Page dots + baseline & goal dotted line
    if (cn) gfx.drawTextMix(95, 1, "近7天专注", true);
    else    gfx.drawText35(95, 3, "7D FOCUS", true, 4);

    const uint32_t avgM = (wkSum + 3UL) / 7UL;
    snprintf(buf, sizeof(buf), "WK %luM", static_cast<unsigned long>(wkSum));
    gfx.drawText35(147, 4, buf, true, 4);
    snprintf(buf, sizeof(buf), "AVG %luM", static_cast<unsigned long>(avgM));
    gfx.drawText35(181, 4, buf, true, 4);
    drawPageDots(gfx, 4);
    gfx.drawHLine(95, 12, 159, true);
    gfx.drawHLine(95, BASE_Y + 1, 157, true);

    const int goalH = static_cast<int>((static_cast<uint32_t>(goalMin) * static_cast<uint32_t>(MAX_H)) / maxM);
    const int goalY = BASE_Y - goalH;
    if (goalY >= 16 && goalY < BASE_Y - 2) {
        for (int x = 96; x < 252; x += 4) gfx.setPixel(x, goalY, true);
    }

    // 7-Day Focus Bars + Values
    for (int i = 0; i < 7; ++i) {
        const int bx = 99 + i * 22;
        const int barW = 13;
        int bh = static_cast<int>((static_cast<uint32_t>(wk[i]) * static_cast<uint32_t>(MAX_H)) / maxM);
        if (wk[i] > 0 && bh < 3) bh = 3;
        if (bh > MAX_H) bh = MAX_H;

        if (bh > 0) {
            if (i == 6) {
                gfx.fillRect(bx, BASE_Y - bh, barW, bh, true);
            } else {
                gfx.drawRect(bx, BASE_Y - bh, barW, bh, true);
                if (bh > 2) gfx.drawHalftoneRect(bx + 1, BASE_Y - bh + 1, barW - 2, bh - 2, 8, false);
            }
            snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(wk[i]));
            const int mw = gfx.measureText35Width(buf, 4);
            int my = BASE_Y - bh - 7;
            if (my < 14) my = 14;
            gfx.drawText35(bx + barW / 2 - mw / 2, my, buf, true, 4);
        } else {
            gfx.drawHLine(bx + 3, BASE_Y - 1, 7, true);
            gfx.drawText35(bx + 5, BASE_Y - 8, "0", true, 4);
        }
    }

    // Bottom Weekday Row
    for (int i = 0; i < 7; ++i) {
        const int bx = 99 + i * 22;
        const int barW = 13;
        const uint8_t dWk = static_cast<uint8_t>((snap.weekday + 7 - (6 - i)) % 7);
        const int cx = bx + barW / 2;
        if (i == 6) {
            gfx.fillRoundRect(cx - 5, 52, 11, 11, 1, true);
            if (cn) gfx.drawTextMix(cx - 4, 53, "今", false);
            else    gfx.drawText35(cx - 3, 55, "TD", false, 4);
        } else {
            if (cn) gfx.drawTextMix(cx - 4, 53, BRIEF_WK1_CN[dWk], true);
            else    gfx.drawText35(cx - 3, 55, BRIEF_WK2_EN[dWk], true, 4);
        }
    }
}

void AppBriefing::renderTodoListCard(GfxCanvas& gfx, const SensorSnapshot&, const DeviceSettings& cfg, uint32_t nowMs) {
    (void)nowMs;
    const bool cn = (cfg.language == 1);
    char buf[40];
    needsMarquee_ = false;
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
        if (sel) M3eKit::drawPillFilled(gfx, 4, y, 245, 14, true, true);
        else     M3eKit::drawSquircleOutlined(gfx, 4, y, 245, 14, 7, true, false);
        // checkbox
        const int bx = 9, by = y + 4;
        if (!sel) {
            gfx.drawRect(bx, by, 6, 6, true);
            if (it.done) gfx.fillRect(bx + 1, by + 1, 4, 4, true);
        } else {
            gfx.drawRect(bx, by, 6, 6, false);
            if (it.done) gfx.fillRect(bx + 1, by + 1, 4, 4, false);
        }
        // time + repeat tag + title (mixed font)
        if (it.hour <= 23) snprintf(buf, sizeof(buf), "%02u:%02u", static_cast<unsigned>(it.hour), static_cast<unsigned>(it.minute));
        else snprintf(buf, sizeof(buf), "--:--");
        gfx.drawText35(19, y + 4, buf, !sel, 4);
        gfx.drawTextMixClipped(48, y + 2, 195, it.text, !sel);
    }
}

// ============================================================================
// Card 1: Material-You Squiggly Sine-Wave Media Player + Physical VFD Control
// ============================================================================
void AppBriefing::renderMediaCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    // FW-13 P1: release 15FPS button flash lock once expired
    if (btnFlashIdx_ >= 0 && static_cast<int32_t>(nowMs - btnFlashUntilMs_) >= 0) btnFlashIdx_ = -1;
    const bool zh = (cfg.language == 1);
    needsMarquee_ = false;
    char buf[64];

    M3eKit::drawPillText(gfx, 4, 2, 14, zh ? "媒体" : "MEDIA", true, true, 6);
    drawPageDots(gfx, 1);

    M3eKit::drawSquircleOutlined(gfx, 4, 19, 245, 41, 9, true, false);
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
    needsMarquee_ = false;

    // Header: [环境] h=12 filled capsule (y=1..12, inner text y=2) + right (24H 曲线)
    M3eKit::drawPillText(gfx, 4, 1, 12, cn ? "环境" : "CLIMATE", true, true, 6);
    const char* rt = cn ? "24H 曲线" : "24H CURVE";
    int rw = gfx.measureTextMix(rt) + 12;
    M3eKit::drawSquircleOutlined(gfx, 249 - rw, 1, rw, 12, 6, true, false);
    gfx.drawTextMix(249 - rw + 6, 2, rt, true);

    const bool ahtOk = snap.ahtOk;
    const float tIn = ahtOk ? snap.tempC : 0.0f;
    const float rhIn = ahtOk ? snap.humidityPct : 0.0f;
    // 21px rounded hero temperature at left (x=4, rows 16..36; 3px gap y=13..15 below header)
    if (ahtOk) {
        snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(tIn));
        int tw = M3eKit::drawHeroText(gfx, buf, 4, 16, 21, true, true);
        gfx.drawTextMix(4 + tw + 3, 18, "°C", true);
    } else {
        gfx.drawTextMix(4, 22, "AHT N/A", true);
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
        gfx.drawTextMixClipped(4, 40, 104, buf, true);
        float tErr = 0.0f, hErr = 0.0f;
        if (tIn < 20.5f) tErr = 20.5f - tIn; else if (tIn > 25.5f) tErr = tIn - 25.5f;
        if (rhIn < 42.0f) hErr = 42.0f - rhIn; else if (rhIn > 58.0f) hErr = rhIn - 58.0f;
        float couple = 0.0f;
        if (tIn > 25.5f && rhIn > 58.0f) couple = 0.15f * tErr * hErr;
        else if (tIn < 19.0f && rhIn > 65.0f) couple = 0.10f * (19.0f - tIn) * (rhIn - 65.0f);
        int comfort = static_cast<int>(lroundf(constrain(100.0f - 11.0f * tErr - 1.8f * hErr - couple, 0.0f, 100.0f)));
        if (cn) snprintf(buf, sizeof(buf), "舒适%d·体感%.0f°", comfort, static_cast<double>(at));
        else    snprintf(buf, sizeof(buf), "OK%d·FL%.0fC", comfort, static_cast<double>(at));
        gfx.drawTextMixClipped(4, 52, 104, buf, true);   // rows 52..61; 2px black gap rows 50..51
    } else {
        gfx.drawTextMix(4, 44, cn ? "传感器离线" : "SENSOR OFFLINE", true);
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
// FW-07 Card 4: CustomCardStore 2 M3E cards + bottom third-slot pill
//   view 0 = slots (0 big, 1 big, 2 bottom) | view 1 = slots (2 big, 3 big, 0 bottom)
// ============================================================================
void AppBriefing::renderCustomCard(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    (void)snap; (void)nowMs;
    const bool zh = (cfg.language == 1);
    CustomCardStore& cs = customCardStore();
    cs.begin();
    const uint8_t view = (customSlot_ == 0) ? 0 : 1;
    const uint8_t li = (view == 0) ? 0 : 2;
    const uint8_t ri = (view == 0) ? 1 : 3;
    const uint8_t bi = (view == 0) ? 2 : 0;

    auto drawCard = [&](int x, const CustomCardSlot& sl) {
        M3eKit::drawSquircleOutlined(gfx, x, 3, 120, 46, 9, true, false);
        // title filled pill + badge outlined pill (clipped safely inside card)
        const char* title = sl.title[0] ? sl.title : "--";
        const char* badge = sl.badge;
        int badgeW = 0;
        if (badge[0]) badgeW = gfx.measureTextMix(badge) + 10;
        if (badgeW > 42) badgeW = 42;
        int titleW = gfx.measureTextMix(title) + 10;
        if (titleW > 108 - (badgeW ? (badgeW + 4) : 0)) titleW = 108 - (badgeW ? (badgeW + 4) : 0);
        if (titleW < 24) titleW = 24;
        M3eKit::drawPillFilled(gfx, x + 5, 5, titleW, 14, true, true);
        gfx.drawTextMixClipped(x + 10, 7, titleW - 10, title, false);
        if (badgeW > 0) {
            const int bx = x + 5 + titleW + 4;
            M3eKit::drawSquircleOutlined(gfx, bx, 5, badgeW, 14, 7, true, true);
            gfx.drawTextMixClipped(bx + 4, 7, badgeW - 8, badge, true);
        }
        // value: hero numeric prefix (16px) + mixed suffix
        const char* val = sl.value[0] ? sl.value : "--";
        char num[24];
        int ni = 0;
        while (val[ni] && ni < 23) {
            const char c = val[ni];
            const bool ok = (c >= '0' && c <= '9') || c == '.' || c == ',' || c == '-' || c == '+' || c == ':' || c == '/' || c == ' ';
            if (!ok) break;
            num[ni] = c;
            ++ni;
        }
        while (ni > 0 && num[ni - 1] == ' ') --ni;
        num[ni] = '\0';
        // FW-13 P1: hero digits support only 0-9 and '-'. Values containing ',', '+', '/', '.', ':'
        // (e.g. Bilibili "1,284") or wider than 98px gracefully fall back to clipped mixed text.
        bool heroOk = (ni > 0);
        for (int k = 0; k < ni && heroOk; ++k) {
            const char c = num[k];
            if (!((c >= '0' && c <= '9') || c == '-')) heroOk = false;
        }
        if (heroOk && M3eKit::heroMeasure(num, 16) > 98) heroOk = false;
        if (heroOk) {
            const int vw = M3eKit::drawHeroText(gfx, num, x + 8, 20, 16, true, true);
            const char* suffix = val + ni;
            while (*suffix == ' ') ++suffix;
            if (suffix[0]) gfx.drawTextMixClipped(x + 8 + vw + 3, 23, 106 - vw, suffix, true);
        } else {
            gfx.drawTextMixClipped(x + 10, 24, 102, val, true);
        }
        // sub line (rows 36..45 -> 2px clean gap above card bottom + pill)
        gfx.drawTextMixClipped(x + 10, 36, 102, sl.sub[0] ? sl.sub : "--", true);
    };
    drawCard(4, cs.slot(li));
    drawCard(129, cs.slot(ri));

    // bottom third-slot pill (full width, 14px high)
    const CustomCardSlot& bs = cs.slot(bi);
    char third[96];
    if (bs.title[0] && bs.value[0]) snprintf(third, sizeof(third), "%s  %s", bs.title, bs.value);
    else if (bs.title[0]) snprintf(third, sizeof(third), "%s  %s", bs.title, bs.sub);
    else snprintf(third, sizeof(third), zh ? "第 %u 槽 待推送" : "SLOT %u EMPTY", static_cast<unsigned>(bi));
    M3eKit::drawSquircleOutlined(gfx, 4, 50, 245, 12, 6, true, false);
    gfx.drawTextMixClipped(11, 51, 232, third, true);
}


// ============================================================================
// FW-17A Lone Trail v3 LONE THEME Minus-One Screen:
//   unified Columbia dossier index ears 01..06; Card 0 LT3-10 Trimount control
//   tower breach-trajectory console; Cards 1..5 keep real data in Lone
//   chamfer containers (media/weather/microclimate/custom/todo), zero overlap.
// ============================================================================
void AppBriefing::renderLoneTrail(GfxCanvas& gfx, const SensorSnapshot& snap,
                                  const DeviceSettings& cfg, uint32_t nowMs) {
    gfx.clear(false);
    const bool zh = (cfg.language == 1);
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
                earSlideFromPx_ = static_cast<float>(cardRollPrev_);
                earSlideToPx_ = earSlidePos_ = static_cast<float>(card);
                earSlideStartMs_ = cardRollStartMs_;
                wipeStartMs_ = cardRollStartMs_;
                earLastCard_ = card;
            } else {
                cardRollPrev_ = card;
                cardRollDir_ = 1;
                cardRollStartMs_ = 0;
                cardRollPrimed_ = false;
                earSlideFromPx_ = earSlideToPx_ = earSlidePos_ = static_cast<float>(card);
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
            earSlideFromPx_ = earSlidePos_;
            earSlideToPx_ = static_cast<float>(card);
            earSlideStartMs_ = transStart;
            wipeStartMs_ = transStart;
            earLastCard_ = card;
        }
    }
    const uint32_t earEl = nowMs - earSlideStartMs_;
    if (earEl < 140UL) {
        const float u = constrain(static_cast<float>(earEl) / 140.0f, 0.0f, 1.0f);
        const float q = 1.0f - u;
        earSlidePos_ = earSlideFromPx_ + (earSlideToPx_ - earSlideFromPx_) * (1.0f - q * q);
    } else {
        earSlidePos_ = earSlideToPx_;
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
    gfx.drawHLine(0, 13, 253, true);

    if (card == 0) {
        // RL-10 archive index briefing: 3 rows y=16/28/40 (CN ink ends y=25/37/49); divider y=52; music y=55..61
        // FW-27: 01/06 rows y=15/27/39 (end y=48), divider y=50, music y=53..62 -> >=2px pure black gap!
        gfx.drawVLine(142, 15, 33, true);
        gfx.drawVLine(142, 16, 45, true);
        gfx.fillRect(4, 19, 3, 3, true);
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
        gfx.fillRect(4, 31, 3, 3, true);
        gfx.drawTextMixClipped(11, 27, 128, l2, true);
        gfx.fillRect(4, 43, 3, 3, true);
        gfx.drawTextMixClipped(11, 39, 128, l3, true);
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
        gfx.drawHLine(4, 50, 246, true);
        gfx.fillRect(4, 58, 3, 3, true);
        gfx.drawVLine(7, 55, 7, true);
        gfx.fillRect(8, 55, 3, 2, true);
        const bool hasMusic = snap.mediaValid && snap.mediaTitle[0] != '\0';
        gfx.drawTextMixEllipsis(13, 53, 198, hasMusic ? snap.mediaTitle : (zh ? "暂无播放" : "NO MEDIA"), true);
        char tm[16];
        if (hasMusic) snprintf(tm, sizeof(tm), "%02u:%02u", static_cast<unsigned>(snap.mediaPosSec / 60), static_cast<unsigned>(snap.mediaPosSec % 60));
        else snprintf(tm, sizeof(tm), "--:--");
        const int tmw = gfx.measureTextWidth(tm, 1);
        gfx.drawText(249 - tmw, 55, tm, 1, true);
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
            gfx.drawTextMix((GfxCanvas::W - ww) / 2, 44, wait, true);
            for (int x = 8; x <= 245; x += 6) gfx.drawHLine(x, 59, 3, true);
        } else {
            gfx.drawTextMixEllipsis(8, 16, 236, mt, true);
            gfx.drawTextMixEllipsis(8, 28, 236, ma, true);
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
            gfx.drawText(245 - tw, 41, tmBuf, 1, true);
            if (snap.mediaDurSec > 0) {
                const float frac = constrain(static_cast<float>(snap.mediaPosSec) /
                                             static_cast<float>(snap.mediaDurSec), 0.0f, 1.0f);
                gfx.drawHLine(8, 56, 238, true);
                const int px = 8 + static_cast<int>(lroundf(frac * 237.0f));
                if (px > 8) gfx.fillRect(8, 54, px - 8, 3, true);
                gfx.drawVLine(px, 52, 6, true);
                if (playing && ((nowMs / 350UL) & 1UL) == 0) gfx.setPixel(px, 51, true);
            } else {
                for (int x = 8; x <= 245; x += 6) gfx.drawHLine(x, 56, 3, true);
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
                LoneTrailKit::drawMicro35Centered(gfx, cx, 43, tb, true);
                if (zh) {
                    const char* wk = wkc[slot.weekday % 7];
                    const int ww = gfx.measureTextMix(wk);
                    gfx.drawTextMix(bx + (25 - ww) / 2, 52, wk, true);
                } else {
                    const char* wk = wke[slot.weekday % 7];
                    const int ww = gfx.measureTextWidth(wk, 1);
                    gfx.drawText(bx + (25 - ww) / 2, 54, wk, 1, true);
                }
            }
            for (int i = 0; i < nCols; ++i) {
                if (i + 1 < nCols) {
                    gfx.drawLine(cxs[i], yHis[i], cxs[i + 1], yHis[i + 1], true);
                    // Dashed low-temp curve
                    const int dx = cxs[i + 1] - cxs[i];
                    const int dy = yLos[i + 1] - yLos[i];
                    const int steps = (dx > 0) ? dx : 1;
                    for (int s = 0; s <= steps; s += 3) {
                        gfx.setPixel(cxs[i] + s, yLos[i] + (dy * s) / steps, true);
                    }
                }
                gfx.fillRect(cxs[i] - 1, yHis[i] - 1, 3, 3, true); // high-temp 3x3 node
                gfx.fillRect(cxs[i] - 1, yLos[i] - 1, 2, 2, true); // low-temp 2x2 node
            }
        } else {
            const int ww = gfx.measureTextMix(zh ? "天气同步中..." : "7-DAY SYNC...");
            gfx.drawTextMix(95 + (154 - ww) / 2, 32, zh ? "天气同步中..." : "7-DAY SYNC...", true);
        }
        // Swiss 1px vertical axis x=91 + 3x5 slider moving with current temp.
        gfx.drawVLine(91, 15, 47, true);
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
        gfx.drawVLine(129, 15, 46, true);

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
            gfx.drawHLine(135, rows[r].y + 12, 115, true);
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
                gfx.drawText35(x + w - 10, 19, tagCh, true, 4);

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
                    gfx.drawTextMixEllipsis(x + 2, 46, w - 4, cs.sub, true);
                }
            };
            drawHalfCard(2, 121, ord[pageIdx * 2]);
            gfx.drawVLine(126, 16, 40, true);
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
            for (int dx = 4; dx < 249; dx += 4) gfx.drawHLine(dx, 36, 2, true);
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
        const int targetBarY = (selRow >= 0 && selRow < 3) ? (15 + selRow * 15) : 15;
        // FW-22/FW-27: tactile spring on 14px inverse selected bar (text y+2 -> exact 2px top + 2px bottom pad)
        if (!todoSelPrimed_ || cardChangedNow) {
            todoSelY_.springMode = true;
            todoSelY_.snap(static_cast<float>(targetBarY));
            todoSelLastMs_ = nowMs;
            todoSelPrimed_ = true;
        } else {
            float dt = 0.0f;
            if (todoSelLastMs_ != 0 && nowMs > todoSelLastMs_) {
                dt = static_cast<float>(nowMs - todoSelLastMs_) * 0.001f;
            }
            todoSelLastMs_ = nowMs;
            if (dt > 0.0f) {
                todoSelY_.setTarget(static_cast<float>(targetBarY));
                todoSelY_.step(dt);
            }
            if (!todoSelY_.settled()) motionActive = true;
        }
        for (int r = 0; r < 3; ++r) {
                const int idx = winStart + r;
                if (idx >= nOrd) break;
                const SdDataStore::TodoItem& ti = store_.todoAt(order[idx]);
                const int y = 15 + r * 15;
                gfx.drawRect(8, y + 4, 6, 6, true);
                if (ti.done) gfx.fillRect(9, y + 5, 4, 4, true);
                gfx.drawTextMixEllipsis(18, y + 2, 230, ti.text, true);
            }
        if (selRow >= 0 && selRow < 3 && (winStart + selRow) < nOrd) {
            const int barY = constrain(static_cast<int>(lroundf(todoSelY_.val)), 15, 45);
            gfx.invertRect(4, barY, 245, 14);
        }
        }
    }
    } // end card != 0 dossier block
    // FW-19: 100ms lightweight Bayer erase over content area y=14..62 on card switch.
    const uint32_t wipeEl = nowMs - wipeStartMs_;
    if (wipeEl < 100UL) {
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
    if (motionActive) {
        frameMs_ = 16UL; // FW-26: 60 FPS while Rhine telemetry motion is active
    } else {
        frameMs_ = ((nowMs - earSlideStartMs_ < 140UL) || (wipeEl < 100UL)) ? 16UL
        : (((card == 1) && snap.mediaValid && snap.mediaPlaying) ? 16UL : 250UL);
    }
}
void AppBriefing::render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    gfx.clear(false);
    m3eNowMs_ = nowMs;
    if (cfg.uiTheme == 1) { renderLoneTrail(gfx, snap, cfg, nowMs); return; }

    // Reset marquee head-pause timer cleanly whenever track title/artist or active card changes
    uint32_t kh = 2166136261UL ^ static_cast<uint32_t>(card_);
    if (snap.mediaValid) {
        for (const char* p = snap.mediaTitle; *p; ++p) kh = (kh ^ static_cast<uint8_t>(*p)) * 16777619UL;
        for (const char* p = snap.mediaArtist; *p; ++p) kh = (kh ^ static_cast<uint8_t>(*p)) * 16777619UL;
    }
    if (kh != marqueeKeyHash_) {
        marqueeKeyHash_ = kh;
        marqueeStartMs_ = nowMs;
    }

    needsMarquee_ = false;
    switch (card_) {
        case 0:  renderOverviewCard(gfx, snap, cfg, nowMs); break;
        case 1:  renderMediaCard(gfx, snap, cfg, nowMs); break;
        case 2:  renderWeather7dCard(gfx, snap, cfg); break;
        case 3:  renderMicroclimateCard(gfx, snap, cfg, nowMs); break;
        case 4:  renderCustomCard(gfx, snap, cfg, nowMs); break;
        default: renderTodoListCard(gfx, snap, cfg, nowMs); break;
    }

    // FW-26/FW-33: 60 FPS (16ms) for smooth sine wave, marquee, comfort needle, or Worm dot bridge; 250ms when static
    const bool wormDotsAnimating = cardRollPrimed_ && cardRollStartMs_ != 0 && (nowMs - cardRollStartMs_) < 260UL;
    if (needsMarquee_ || wormDotsAnimating) {
        frameMs_ = 16UL;
    } else if (card_ == 0) {
        frameMs_ = (snap.mediaValid && snap.mediaPlaying) ? 16UL : 250UL;
    } else if (card_ == 1) {
        frameMs_ = ((snap.mediaValid && snap.mediaPlaying) || mediaCtrlActive_ || btnFlashIdx_ >= 0) ? 16UL : 250UL;
    } else if (card_ == 3 && !comfortGaugeSettled_) {
        frameMs_ = 16UL;   // comfort needle still gliding
    } else {
        frameMs_ = 250UL;
    }
}

// ============================================================================
// V3.8.30-R2: Semantic spatial ignition zones for the physical VFD micro-arc
// engine. One table per card, every box derived from the exact render*Card()
// draw calls. Generic zones never exceed the 256x64 panel bounds.
//   Card 0 (Overview): 12 zones = 2 fast dividers + 3 left + 3 middle + 4 right
//   Card 1 (Media)   : 16 zones = 4 frame edges + 4 info + 4 sine/timestamps
//                                + 3 transport buttons + 1 legend
//   Card 2 (7D WX)   : 4 + 1 + N zones (N = 2..7 known days), the last day is
//                      the stubborn tail; 6 zones while the forecast is syncing
//   Card 3 (Microclimate): 9 zones = 2 fast rules + 3 left + 3 right + gauge halves
//   Card 4 (7D Focus): 12 zones = divider + ring + KPI + pomo pill + header
//                                + 7 daily bars
//   Card 5 (Todos)   : 1 + 2 * visible rows (2 when the list is empty)
// ============================================================================
uint8_t AppBriefing::getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                              WakeZone* outZones, uint8_t maxZones) const {
    (void)snap; (void)cfg;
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
    const uint8_t card = (card_ < 6) ? card_ : 0;
    if (cfg.uiTheme == 1) {
        add(2, 0, 251, 11, 4, 20, WZ_FAST | WZ_NO_JITTER, 0); // dossier index ears + status
        if (card == 0) {
            add(2, 14, 144, 33, 8, 34, WZ_FAST, 1);            // Terra trajectory console
            add(150, 14, 101, 33, 18, 48, 0, 2);               // TODO card
            add(2, 50, 249, 13, 42, 76, 0, 3);                 // tape audio strip
            return n;
        }
        add(2, 14, 249, 48, 16, 84, 0, 1);                     // full-height Rhine card content (no hint legend)
        return n;
    }
    if (card == 0) {
        add(4, 2, 75, 14, 5, 24, WZ_FAST, 0);
        add(4, 19, 120, 41, 18, 58, 0, 1);
        add(129, 19, 120, 41, 34, 78, 0, 2);
        add(135, 52, 108, 12, 72, 95, WZ_STUBBORN, 2);
        return n;
    }
    if (card == 1) {
        add(4, 2, 100, 14, 5, 24, WZ_FAST, 0);
        add(4, 19, 245, 41, 16, 54, 0, 1);
        add(10, 23, 46, 14, 20, 42, 0, 1);
        add(128, 36, 112, 10, 50, 80, 0, 2);
        add(10, 41, 110, 18, 46, 82, 0, 2);
        add(160, 2, 85, 14, 74, 95, WZ_STUBBORN, 3);
        return n;
    }
    if (card == 2) {
        add(4, 1, 74, 12, 5, 24, WZ_FAST, 0);
        add(3, 16, 70, 18, 12, 34, 0, 1);
        add(3, 34, 70, 28, 24, 52, 0, 1);
        // 7 day columns: icon + curve + label + weekday, one zone per day
        for (int i = 0; i < 7; ++i) {
            const int cx = 88 + i * 26;
            const uint8_t s0 = static_cast<uint8_t>(28 + i * 8);
            add(cx - 11, 16, 23, 40, s0, static_cast<uint8_t>(s0 + 34), 0, 2);
        }
        add(80, 51, 168, 12, 86, 98, WZ_STUBBORN, 3);
        return n;
    }
    if (card == 3) {
        add(4, 1, 80, 12, 5, 24, WZ_FAST, 0);
        add(150, 1, 100, 12, 12, 36, WZ_NO_JITTER, 0);
        add(4, 16, 62, 21, 16, 44, 0, 1);       // 21px hero temp rows 16..36
        add(4, 40, 106, 10, 30, 54, 0, 1);      // humidity/dew rows 40..49
        add(4, 52, 106, 10, 56, 80, 0, 1);      // comfort/feels rows 52..61
        add(112, 18, 136, 34, 38, 78, 0, 2);    // 24h curves
        add(106, 57, 142, 6, 74, 96, WZ_STUBBORN, 2);
        return n;
    }
    if (card == 4) {
        add(4, 3, 120, 46, 6, 44, 0, 0);
        add(129, 3, 120, 46, 24, 62, 0, 1);
        add(4, 51, 245, 12, 48, 90, WZ_STUBBORN, 2);
        add(8, 6, 108, 14, 12, 30, WZ_FAST, 0);
        add(133, 6, 108, 14, 30, 48, WZ_FAST, 1);
        return n;
    }
    // card 5 todos
    add(4, 2, 116, 14, 5, 24, WZ_FAST, 0);
    add(4, 17, 245, 14, 16, 46, 0, 1);
    add(4, 32, 245, 14, 32, 66, 0, 1);
    add(4, 47, 245, 14, 48, 88, WZ_STUBBORN, 1);
    return n;
}
