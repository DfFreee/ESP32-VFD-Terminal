#include "apps/app_briefing_internal.h"
#include "ui/lone_trail_kit.h"
#include "drivers/custom_card_store.h"
#include "ui/m3e_kit.h"
#include "apps/app_audio.h"
#include "drivers/sensors.h"
#include <math.h>
#include <stdio.h>

namespace briefing_internal {
const char* const BRIEF_WK1_CN[7] = {"日", "一", "二", "三", "四", "五", "六"};
const char* const BRIEF_WK2_EN[7] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};

const char* briefWmoCn(uint8_t code) {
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

const char* briefWmoEn(uint8_t code) {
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

uint8_t briefBft(float kmh) {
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
    const bool g4 = gfx.grayEnabled();
    if (wmo == 0) {
        // SUN: L3 solid core + L2 cardinal / L1 diagonal rays in 4-gray mode
        if (g4) {
            gfx.fillRectGray(cx - 1, y0 + 4, 3, 3, GfxCanvas::GRAY_3);
            gfx.setPixelGray(cx,     y0 + 2, GfxCanvas::GRAY_2);
            gfx.setPixelGray(cx,     y0 + 8, GfxCanvas::GRAY_2);
            gfx.setPixelGray(cx - 3, y0 + 5, GfxCanvas::GRAY_2);
            gfx.setPixelGray(cx + 3, y0 + 5, GfxCanvas::GRAY_2);
            gfx.setPixelGray(cx - 2, y0 + 3, GfxCanvas::GRAY_1);
            gfx.setPixelGray(cx + 2, y0 + 3, GfxCanvas::GRAY_1);
            gfx.setPixelGray(cx - 2, y0 + 7, GfxCanvas::GRAY_1);
            gfx.setPixelGray(cx + 2, y0 + 7, GfxCanvas::GRAY_1);
        } else {
            gfx.fillRect(cx - 1, y0 + 4, 3, 3, true);
            gfx.setPixel(cx,     y0 + 2, true);
            gfx.setPixel(cx,     y0 + 8, true);
            gfx.setPixel(cx - 3, y0 + 5, true);
            gfx.setPixel(cx + 3, y0 + 5, true);
            gfx.setPixel(cx - 2, y0 + 3, true);
            gfx.setPixel(cx + 2, y0 + 3, true);
            gfx.setPixel(cx - 2, y0 + 7, true);
            gfx.setPixel(cx + 2, y0 + 7, true);
        }
        return;
    }

    if (wmo == 1 || wmo == 2) {
        // PARTLY CLOUDY: glowing sun behind volumetric L2/L1 cloud
        if (g4) {
            gfx.fillRectGray(cx + 1, y0 + 2, 2, 2, GfxCanvas::GRAY_3);
            gfx.setPixelGray(cx + 2, y0,     GfxCanvas::GRAY_2);
            gfx.setPixelGray(cx + 4, y0 + 1, GfxCanvas::GRAY_1);
            gfx.setPixelGray(cx + 4, y0 + 3, GfxCanvas::GRAY_1);
            gfx.setPixelGray(cx,     y0 + 1, GfxCanvas::GRAY_1);
            gfx.fillRectGray(cx - 4, y0 + 5, 7, 2, GfxCanvas::GRAY_2);
            gfx.fillRectGray(cx - 4, y0 + 7, 7, 1, GfxCanvas::GRAY_1);
            gfx.fillRectGray(cx - 2, y0 + 4, 4, 1, GfxCanvas::GRAY_3);
        } else {
            gfx.fillRect(cx + 1, y0 + 2, 2, 2, true);
            gfx.setPixel(cx + 2, y0,     true);
            gfx.setPixel(cx + 4, y0 + 1, true);
            gfx.setPixel(cx + 4, y0 + 3, true);
            gfx.setPixel(cx,     y0 + 1, true);
            gfx.fillRect(cx - 4, y0 + 5, 7, 3, true);
            gfx.fillRect(cx - 2, y0 + 4, 4, 1, true);
            gfx.setPixel(cx + 2, y0 + 4, false);
        }
        return;
    }

    if (wmo == 3 || wmo == 45 || wmo == 48) {
        if (g4) {
            gfx.fillRectGray(cx - 5, y0 + 4, 10, 2, GfxCanvas::GRAY_2);
            gfx.fillRectGray(cx - 5, y0 + 6, 10, 1, GfxCanvas::GRAY_1);
            gfx.fillRectGray(cx - 3, y0 + 2, 5, 2, GfxCanvas::GRAY_2);
            gfx.fillRectGray(cx + 1, y0 + 3, 3, 1, GfxCanvas::GRAY_3);
            if (wmo == 45 || wmo == 48) {
                gfx.drawHLineGray(cx - 4, y0 + 8,  8, GfxCanvas::GRAY_1);
                gfx.drawHLineGray(cx - 3, y0 + 10, 8, GfxCanvas::GRAY_1);
            }
        } else {
            gfx.fillRect(cx - 5, y0 + 4, 10, 3, true);
            gfx.fillRect(cx - 3, y0 + 2, 5, 2, true);
            gfx.fillRect(cx + 1, y0 + 3, 3, 1, true);
            if (wmo == 45 || wmo == 48) {
                for (int dx = -4; dx <= 3; dx += 2) gfx.setPixel(cx + dx, y0 + 8, true);
                for (int dx = -3; dx <= 4; dx += 2) gfx.setPixel(cx + dx, y0 + 10, true);
            }
        }
        return;
    }

    if (wmo >= 95) {
        // STORM!: L1/L2 storm cloud + blazing L3 Z-bolt + L2 drops
        if (g4) {
            gfx.fillRectGray(cx - 3, y0,     6, 1, GfxCanvas::GRAY_2);
            gfx.fillRectGray(cx - 5, y0 + 1, 11, 3, GfxCanvas::GRAY_1);
            gfx.fillRectGray(cx - 5, y0 + 4, 11, 1, GfxCanvas::GRAY_1);
            gfx.setPixelGray(cx + 1, y0 + 3, GfxCanvas::GRAY_3);
            gfx.setPixelGray(cx,     y0 + 4, GfxCanvas::GRAY_3);
            gfx.setPixelGray(cx + 1, y0 + 4, GfxCanvas::GRAY_3);
            gfx.setPixelGray(cx - 1, y0 + 5, GfxCanvas::GRAY_3);
            gfx.setPixelGray(cx,     y0 + 5, GfxCanvas::GRAY_3);
            gfx.drawHLineGray(cx - 1, y0 + 6, 4, GfxCanvas::GRAY_3);
            gfx.setPixelGray(cx + 1, y0 + 7, GfxCanvas::GRAY_3);
            gfx.setPixelGray(cx + 2, y0 + 7, GfxCanvas::GRAY_3);
            gfx.setPixelGray(cx,     y0 + 8, GfxCanvas::GRAY_3);
            gfx.setPixelGray(cx + 1, y0 + 8, GfxCanvas::GRAY_3);
            gfx.setPixelGray(cx - 1, y0 + 9, GfxCanvas::GRAY_3);
            gfx.setPixelGray(cx - 4, y0 + 7, GfxCanvas::GRAY_1); gfx.setPixelGray(cx - 5, y0 + 8, GfxCanvas::GRAY_2);
            gfx.setPixelGray(cx + 4, y0 + 7, GfxCanvas::GRAY_1); gfx.setPixelGray(cx + 3, y0 + 8, GfxCanvas::GRAY_2);
        } else {
            gfx.fillRect(cx - 3, y0,     6, 1, true);
            gfx.fillRect(cx - 5, y0 + 1, 11, 4, true);
            gfx.fillRect(cx - 1, y0 + 3, 3, 2, false);
            gfx.setPixel(cx + 1, y0 + 3, true);
            gfx.setPixel(cx,     y0 + 4, true);
            gfx.setPixel(cx + 1, y0 + 4, true);
            gfx.setPixel(cx - 1, y0 + 5, true);
            gfx.setPixel(cx,     y0 + 5, true);
            gfx.drawHLine(cx - 1, y0 + 6, 4, true);
            gfx.setPixel(cx + 1, y0 + 7, true);
            gfx.setPixel(cx + 2, y0 + 7, true);
            gfx.setPixel(cx,     y0 + 8, true);
            gfx.setPixel(cx + 1, y0 + 8, true);
            gfx.setPixel(cx - 1, y0 + 9, true);
            gfx.setPixel(cx - 4, y0 + 7, true);
            gfx.setPixel(cx - 5, y0 + 8, true);
            gfx.setPixel(cx + 4, y0 + 7, true);
            gfx.setPixel(cx + 3, y0 + 8, true);
        }
        return;
    }

    // Snow tiers: SNOW1 (71,77), SNOW2 (73,85), SNOW3 (75,86)
    if ((wmo >= 71 && wmo <= 77) || wmo == 85 || wmo == 86) {
        auto drawFlake = [&](int fx, int fy, uint8_t lv) {
            if (g4) {
                gfx.setPixelGray(fx,     fy,     GfxCanvas::GRAY_3);
                gfx.setPixelGray(fx - 1, fy,     lv);
                gfx.setPixelGray(fx + 1, fy,     lv);
                gfx.setPixelGray(fx,     fy - 1, lv);
                gfx.setPixelGray(fx,     fy + 1, lv);
            } else {
                gfx.setPixel(fx,     fy,     true);
                gfx.setPixel(fx - 1, fy,     true);
                gfx.setPixel(fx + 1, fy,     true);
                gfx.setPixel(fx,     fy - 1, true);
                gfx.setPixel(fx,     fy + 1, true);
            }
        };
        if (wmo == 75 || wmo == 86) {
            if (g4) {
                gfx.fillRectGray(cx - 3, y0,     6, 1, GfxCanvas::GRAY_2);
                gfx.fillRectGray(cx - 5, y0 + 1, 11, 2, GfxCanvas::GRAY_2);
                gfx.fillRectGray(cx - 5, y0 + 3, 11, 1, GfxCanvas::GRAY_1);
            } else {
                gfx.fillRect(cx - 3, y0,     6, 1, true);
                gfx.fillRect(cx - 5, y0 + 1, 11, 3, true);
            }
            drawFlake(cx - 4, y0 + 7, GfxCanvas::GRAY_2);
            drawFlake(cx,     y0 + 9, GfxCanvas::GRAY_3);
            drawFlake(cx + 4, y0 + 7, GfxCanvas::GRAY_1);
        } else {
            if (g4) {
                gfx.fillRectGray(cx - 2, y0 + 1, 5, 1, GfxCanvas::GRAY_2);
                gfx.fillRectGray(cx - 4, y0 + 2, 9, 2, GfxCanvas::GRAY_2);
                gfx.fillRectGray(cx - 4, y0 + 4, 9, 1, GfxCanvas::GRAY_1);
            } else {
                gfx.fillRect(cx - 2, y0 + 1, 5, 1, true);
                gfx.fillRect(cx - 4, y0 + 2, 9, 3, true);
            }
            if (wmo == 73 || wmo == 85) {
                drawFlake(cx - 3, y0 + 8, GfxCanvas::GRAY_2);
                drawFlake(cx + 3, y0 + 8, GfxCanvas::GRAY_1);
            } else {
                drawFlake(cx, y0 + 8, GfxCanvas::GRAY_2);
            }
        }
        return;
    }

    // V3.8.28 Sleet / Freezing Rain (68, 66, 67): volumetric cloud + L2/L3 drop + L3/L2 flake
    if (wmo == 68 || wmo == 66 || wmo == 67) {
        if (g4) {
            gfx.fillRectGray(cx - 2, y0 + 1, 5, 1, GfxCanvas::GRAY_2);
            gfx.fillRectGray(cx - 4, y0 + 2, 9, 2, GfxCanvas::GRAY_2);
            gfx.fillRectGray(cx - 4, y0 + 4, 9, 1, GfxCanvas::GRAY_1);
            gfx.setPixelGray(cx - 2, y0 + 7, GfxCanvas::GRAY_1);
            gfx.setPixelGray(cx - 3, y0 + 8, GfxCanvas::GRAY_3);
        } else {
            gfx.fillRect(cx - 2, y0 + 1, 5, 1, true);
            gfx.fillRect(cx - 4, y0 + 2, 9, 3, true);
            gfx.setPixel(cx - 2, y0 + 7, true);
            gfx.setPixel(cx - 3, y0 + 8, true);
        }
        const int fx = cx + 2;
        const int fy = y0 + 8;
        const uint8_t flv = g4 ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_3;
        if (g4) {
            gfx.setPixelGray(fx,     fy,     GfxCanvas::GRAY_3);
            gfx.setPixelGray(fx - 1, fy,     flv);
            gfx.setPixelGray(fx + 1, fy,     flv);
            gfx.setPixelGray(fx,     fy - 1, flv);
            gfx.setPixelGray(fx,     fy + 1, flv);
        } else {
            gfx.setPixel(fx,     fy,     true);
            gfx.setPixel(fx - 1, fy,     true);
            gfx.setPixel(fx + 1, fy,     true);
            gfx.setPixel(fx,     fy - 1, true);
            gfx.setPixel(fx,     fy + 1, true);
        }
        return;
    }

    // Rain tiers: RAIN4! (82 torrential), RAIN3 (65,81 heavy), RAIN2 (63,80 mod), RAIN1 (51..61 light)
    if (wmo == 82) {
        if (g4) {
            gfx.fillRectGray(cx - 3, y0,     6, 1, GfxCanvas::GRAY_2);
            gfx.fillRectGray(cx - 5, y0 + 1, 11, 2, GfxCanvas::GRAY_2);
            gfx.fillRectGray(cx - 5, y0 + 3, 11, 2, GfxCanvas::GRAY_1);
        } else {
            gfx.fillRect(cx - 3, y0,     6, 1, true);
            gfx.fillRect(cx - 5, y0 + 1, 11, 4, true);
        }
        static const int8_t DX4[4] = {-4, -1, 2, 5};
        for (int i = 0; i < 4; ++i) {
            const int sx = cx + DX4[i];
            const int sy = y0 + 6 + (i & 1);
            if (g4) {
                gfx.setPixelGray(sx,     sy,     GfxCanvas::GRAY_1);
                gfx.setPixelGray(sx,     sy + 1, GfxCanvas::GRAY_2);
                gfx.setPixelGray(sx - 1, sy + 2, GfxCanvas::GRAY_2);
                gfx.setPixelGray(sx - 1, sy + 3, GfxCanvas::GRAY_3);
            } else {
                gfx.setPixel(sx,     sy,     true);
                gfx.setPixel(sx,     sy + 1, true);
                gfx.setPixel(sx - 1, sy + 2, true);
                gfx.setPixel(sx - 1, sy + 3, true);
            }
        }
        return;
    }

    // Standard rain cloud
    if (g4) {
        gfx.fillRectGray(cx - 2, y0 + 1, 5, 1, GfxCanvas::GRAY_2);
        gfx.fillRectGray(cx - 4, y0 + 2, 9, 2, GfxCanvas::GRAY_2);
        gfx.fillRectGray(cx - 4, y0 + 4, 9, 1, GfxCanvas::GRAY_1);
    } else {
        gfx.fillRect(cx - 2, y0 + 1, 5, 1, true);
        gfx.fillRect(cx - 4, y0 + 2, 9, 3, true);
    }

    if (wmo == 65 || wmo == 81) {
        static const int8_t DX3[3] = {-3, 0, 3};
        for (int i = 0; i < 3; ++i) {
            const int sx = cx + DX3[i];
            if (g4) {
                gfx.setPixelGray(sx,     y0 + 7, GfxCanvas::GRAY_1);
                gfx.setPixelGray(sx - 1, y0 + 8, GfxCanvas::GRAY_2);
                gfx.setPixelGray(sx - 1, y0 + 9, GfxCanvas::GRAY_3);
            } else {
                gfx.setPixel(sx,     y0 + 7, true);
                gfx.setPixel(sx - 1, y0 + 8, true);
                gfx.setPixel(sx - 1, y0 + 9, true);
            }
        }
    } else if (wmo == 63 || wmo == 67 || wmo == 80) {
        if (g4) {
            gfx.setPixelGray(cx - 2, y0 + 7, GfxCanvas::GRAY_2);
            gfx.setPixelGray(cx - 3, y0 + 8, GfxCanvas::GRAY_3);
            gfx.setPixelGray(cx + 2, y0 + 7, GfxCanvas::GRAY_2);
            gfx.setPixelGray(cx + 1, y0 + 8, GfxCanvas::GRAY_3);
        } else {
            gfx.setPixel(cx - 2, y0 + 7, true);
            gfx.setPixel(cx - 3, y0 + 8, true);
            gfx.setPixel(cx + 2, y0 + 7, true);
            gfx.setPixel(cx + 1, y0 + 8, true);
        }
    } else {
        if (g4) {
            gfx.setPixelGray(cx,     y0 + 7, GfxCanvas::GRAY_2);
            gfx.setPixelGray(cx - 1, y0 + 8, GfxCanvas::GRAY_3);
        } else {
            gfx.setPixel(cx,     y0 + 7, true);
            gfx.setPixel(cx - 1, y0 + 8, true);
        }
    }
}

void AppBriefing::onEnter(const SensorSnapshot& snap, const DeviceSettings&) {
    card_ = 0;
    frameMs_ = 250;
    mediaCtrlActive_ = false;
    mediaCtrlExpireMs_ = 0;
    btnFlashIdx_ = -1;
    // V3.8.30-R4: re-arm the comfort needle so re-entry re-primes without a stale dt.
    earLastCard_ = 255;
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
// #FW-41: Both Rhine AND M3E summary cards adapt page count (2/4) & trigger 260ms Worm dots!
if (card_ == 4 && (ev == WheelEvent::LEFT || ev == WheelEvent::RIGHT)) {
    const uint8_t pages = (cfg.summaryLayout == 2) ? 4u : 2u;
    if (cfg.uiTheme == 1) {
        if (rhineSlot_ >= pages) rhineSlot_ = 0;
        prevSummaryPage_ = rhineSlot_;
        if (ev == WheelEvent::LEFT) rhineSlot_ = static_cast<uint8_t>((rhineSlot_ + pages - 1u) % pages);
        else rhineSlot_ = static_cast<uint8_t>((rhineSlot_ + 1u) % pages);
        summaryAnimStartMs_ = nowMs;
        frameMs_ = 16;
        return true;
    }
    if (customSlot_ >= pages) customSlot_ = 0;
    prevSummaryPage_ = customSlot_;
    if (ev == WheelEvent::RIGHT && customSlot_ + 1u >= pages) {
        customSlot_ = static_cast<uint8_t>((customSlot_ + 1u) % pages);
        summaryAnimStartMs_ = nowMs;
        frameMs_ = 16;
        return true;
    }
    if (ev == WheelEvent::LEFT) customSlot_ = static_cast<uint8_t>((customSlot_ + pages - 1u) % pages);
    else customSlot_ = static_cast<uint8_t>((customSlot_ + 1u) % pages);
    summaryAnimStartMs_ = nowMs;
    frameMs_ = 16;
    return true;
}
if (ev == WheelEvent::OK_SHORT) {
const uint8_t oldCard = card_;
card_ = static_cast<uint8_t>((card_ + 1) % 6);
noteCardChange(oldCard, card_, nowMs);
mediaCtrlActive_ = false;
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

void AppBriefing::render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    gfx.clear(false);
    m3eNowMs_ = nowMs;
    if (cfg.uiTheme == 1) { renderLoneTrail(gfx, snap, cfg, nowMs); return; }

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
    if (wormDotsAnimating) {
        frameMs_ = 16UL;
    } else if (card_ == 0) {
        frameMs_ = (snap.mediaValid && snap.mediaPlaying) ? 16UL : 250UL;
    } else if (card_ == 1) {
        frameMs_ = ((snap.mediaValid && snap.mediaPlaying) || mediaCtrlActive_ || btnFlashIdx_ >= 0) ? 16UL : 250UL;
    } else {
        frameMs_ = 250UL;
    }
}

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
