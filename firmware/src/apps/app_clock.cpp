#include "apps/app_clock.h"
#include "apps/clock_earth_horizon.h"
#include "ui/m3e_kit.h"
#include "ui/lone_trail_kit.h"
#include <math.h>
#include <stdio.h>

AppClock::PcDashGetter AppClock::pcDashGetter_ = nullptr;
AppClock::ShortEmpFn AppClock::shortEmpFn_ = nullptr;
AppClock::PcAutoDashFn AppClock::pcAutoDashFn_ = nullptr;
static EarthHorizonRenderer gEarthHorizon;

bool AppClock::setLiveEarthClouds(const uint8_t* data, size_t len, uint32_t nowMs) {
    return gEarthHorizon.setLiveClouds(data, len, nowMs);
}
bool AppClock::liveEarthCloudsOk(uint32_t nowMs) {
    return gEarthHorizon.liveCloudsOk(nowMs);
}
uint32_t AppClock::liveEarthCloudsAgeSec(uint32_t nowMs) {
    return gEarthHorizon.liveCloudsAgeSec(nowMs);
}
float AppClock::earthLonForTzSec(int32_t tzSec) {
    return EarthHorizonRenderer::lonForTzOffsetSec(tzSec);
}

static void drawOflGrayClock(GfxCanvas& gfx, const RhineOflFont& font, const char* txt, int x, int y, uint8_t lv) {
    uint8_t tmp[GfxCanvas::BANDS][GfxCanvas::W]{};
    GfxCanvas sg(tmp);
    LoneTrailKit::drawOflText(sg, font, txt, x, y, true);
    const int y1 = min(GfxCanvas::H, y + static_cast<int>(font.asc) + 8);
    for (int py = max(0, y - 2); py < y1; ++py) {
        for (int px = max(0, x - 2); px < GfxCanvas::W; ++px) {
            if (sg.getPixel(px, py)) {
                if (gfx.grayEnabled()) gfx.setPixelGray(px, py, lv);
                else gfx.setPixel(px, py, true);
            }
        }
    }
}

// Smooth single-line marquee for Chinese/ASCII song titles (NEVER truncated!)
static void drawClockMarqueeMix(GfxCanvas& gfx, int x, int y, int maxW, const char* txt, uint32_t nowMs, uint8_t lv) {
    if (!txt || !txt[0] || maxW <= 4) return;
    const int tw = gfx.measureTextMix(txt);
    if (tw <= maxW) {
        if (gfx.grayEnabled()) gfx.drawTextMixClippedGray(x, y, maxW, txt, lv);
        else gfx.drawTextMixClipped(x, y, maxW, txt, true);
        return;
    }
    const int span = tw - maxW;
    // 1.2s pause at head -> smooth 24px/s scroll -> 1.6s hold at tail -> loop
    const uint32_t scrollMs = static_cast<uint32_t>(span * 42);
    const uint32_t cycleMs = 1200UL + scrollMs + 1600UL;
    const uint32_t ph = nowMs % cycleMs;
    int off = 0;
    if (ph > 1200UL && ph < 1200UL + scrollMs) {
        off = static_cast<int>(((ph - 1200UL) * static_cast<uint32_t>(span)) / scrollMs);
    } else if (ph >= 1200UL + scrollMs) {
        off = span;
    }
    uint8_t tmp[GfxCanvas::BANDS][GfxCanvas::W]{};
    GfxCanvas sg(tmp);
    const int drawX = x - off;
    sg.drawTextMixClipped(max(0, drawX < 0 ? 0 : drawX), y, GfxCanvas::W - max(0, drawX), txt, true);
    if (drawX < 0) {
        // Render full text onto wide scratch? Use negative-safe manual offset copy via clip window
        sg.clear(false);
        const char* p = txt;
        int penX = drawX;
        while (*p && penX < x + maxW) {
            uint8_t ch = static_cast<uint8_t>(*p);
            char one[5]{};
            int adv = 0;
            if (ch < 0x80u) {
                one[0] = *p++;
                adv = sg.measureTextWidth(one, 1);
                if (penX + adv >= x && penX < x + maxW) {
                    if (penX >= 0) sg.drawText(penX, y + 1, one, 1, true);
                }
            } else {
                int len = (ch >= 0xF0u) ? 4 : ((ch >= 0xE0u) ? 3 : 2);
                for (int k = 0; k < len && *p; ++k) one[k] = *p++;
                adv = sg.measureTextMix(one);
                if (penX + adv >= x && penX < x + maxW) {
                    if (penX >= 0) sg.drawTextMix(penX, y, one, true);
                }
            }
            penX += adv;
        }
    }
    const int yEnd = min(GfxCanvas::H, y + 12);
    const int xEnd = min(GfxCanvas::W, x + maxW);
    for (int py = max(0, y); py < yEnd; ++py) {
        for (int px = max(0, x); px < xEnd; ++px) {
            if (sg.getPixel(px, py)) {
                if (gfx.grayEnabled()) gfx.setPixelGray(px, py, lv);
                else gfx.setPixel(px, py, true);
            }
        }
    }
}

static void drawDashAreaWave(GfxCanvas& gfx, int x0, int yBot, int w, int maxH,
                             const uint8_t* vals, uint8_t n, bool onL1) {
    if (!vals || n < 2) return;
    const bool g4 = gfx.grayEnabled();
    for (int i = 0; i < w; ++i) {
        const float pos = static_cast<float>(i) * static_cast<float>(n - 1) / static_cast<float>(max(1, w - 1));
        const int idx = static_cast<int>(pos);
        const int idx2 = min(static_cast<int>(n - 1), idx + 1);
        const float frac = pos - static_cast<float>(idx);
        const float v = vals[idx] * (1.0f - frac) + vals[idx2] * frac;
        const int h = max(1, static_cast<int>(lroundf((v / 100.0f) * maxH)));
        const int top = yBot - h;
        if (g4) {
            if (h >= 2 && (!onL1 || ((i & 1) == 0))) {
                gfx.drawVLineGray(x0 + i, top + 1, h - 1, onL1 ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_1);
            }
            gfx.setPixelGray(x0 + i, top, (onL1 || v > 65.0f) ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_2);
        } else {
            gfx.setPixel(x0 + i, top, true);
        }
    }
}

static void drawCompactWxIcon(GfxCanvas& gfx, int x, int y, uint8_t wmo, bool isDay) {
    const bool g4 = gfx.grayEnabled();
    if (wmo == 0) {
        if (isDay) {
            if (g4) {
                gfx.fillCircle(x + 5, y + 3, 2, true);
                gfx.drawCircleGray(x + 5, y + 3, 4, GfxCanvas::GRAY_1);
            } else {
                gfx.fillCircle(x + 5, y + 3, 2, true);
            }
        } else {
            for (int dy = -3; dy <= 3; ++dy) {
                for (int dx = -3; dx <= 3; ++dx) {
                    if (dx * dx + dy * dy > 9) continue;
                    const bool cut = ((dx - 2) * (dx - 2) + (dy + 1) * (dy + 1) < 8);
                    if (!cut) {
                        if (g4) gfx.setPixelGray(x + 5 + dx, y + 3 + dy, GfxCanvas::GRAY_3);
                        else gfx.setPixel(x + 5 + dx, y + 3 + dy, true);
                    }
                }
            }
        }
    } else {
        if (g4) {
            gfx.fillRoundRectGray(x, y + 2, 11, 5, 2, GfxCanvas::GRAY_2);
            gfx.fillRoundRectGray(x + 2, y, 6, 4, 2, GfxCanvas::GRAY_3);
        } else {
            gfx.fillRoundRect(x, y + 2, 11, 5, 2, true);
            gfx.fillRoundRect(x + 2, y, 6, 4, 2, true);
        }
    }
}

static const char* const WEEK_NAMES[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
static const char* const WEEK_NAMES_CN[7] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};

static const char* wmoCondCn(uint8_t code) {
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
    if (code == 77 || code == 85) return "阵雪";
    if (code == 86) return "暴雪";
    if (code == 95) return "雷阵雨";
    if (code >= 96) return "雷冰雹";
    return "晴";
}

static const char* wmoCondEn(uint8_t code, bool isDay = true) {
    if (code == 0) return isDay ? "SUN" : "CLR";
    if (code == 1) return "FAIR";
    if (code == 2) return "CLD";
    if (code == 3) return "OVC";
    if (code == 45 || code == 48) return "FOG";
    if (code >= 51 && code <= 55) return "DRZ";
    if (code == 56 || code == 57 || code == 66 || code == 67) return "FRZ";
    if (code == 68) return "SLEET";
    if (code == 61) return "L-RN";
    if (code == 63) return "M-RN";
    if (code == 65) return "H-RN";
    if (code == 80) return "SHWR";
    if (code == 81) return "H-SH";
    if (code == 82) return "HVY"; // FW-13 P1: compact 3-char condition, never overflows weather pill
    if (code == 71) return "L-SN";
    if (code == 73) return "M-SN";
    if (code == 75) return "H-SN";
    if (code == 77 || code == 85) return "SNOW";
    if (code == 86) return "BLIZZ";
    if (code == 95) return "STRM";
    if (code >= 96) return "HAIL";
    return "SUN";
}

// Rain visual tier: 0=none, 1=drizzle, 2=light/sleet, 3=moderate/shower, 4=heavy/storm
static uint8_t wmoRainTier(uint8_t code) {
    if (code >= 51 && code <= 55) return 1;
    if (code == 56 || code == 57 || code == 61 || code == 66 || code == 68) return 2;
    if (code == 63 || code == 67 || code == 80 || code == 81) return 3;
    if (code == 65 || code == 82 || code >= 95) return 4;
    return 0;
}

static bool wmoIsSnow(uint8_t code) {
    return code == 68 || (code >= 71 && code <= 77) || code == 85 || code == 86;
}

static bool wmoIsShower(uint8_t code) {
    return code >= 80 && code <= 82;
}

uint8_t AppClock::kmhToBeaufort(float kmh) {
    if (kmh < 1.0f) return 0;
    if (kmh < 6.0f) return 1;
    if (kmh < 12.0f) return 2;
    if (kmh < 20.0f) return 3;
    if (kmh < 29.0f) return 4;
    if (kmh < 39.0f) return 5;
    if (kmh < 50.0f) return 6;
    if (kmh < 62.0f) return 7;
    if (kmh < 75.0f) return 8;
    if (kmh < 89.0f) return 9;
    if (kmh < 103.0f) return 10;
    return 11;
}

// V3.8.20: true Wind x Drop-Mass physics coupling (calm 0-1 Bft -> vertical rain!)
float AppClock::computeRainSlant(uint8_t rTier, uint8_t bft) {
    static const float BFT_CURVE[11] = {
        0.00f, 0.00f, 0.09f, 0.22f, 0.38f, 0.56f, 0.76f, 0.98f, 1.18f, 1.35f, 1.50f
    };
    const uint8_t idx = (bft > 10) ? 10 : bft;
    const float mass = (rTier == 1) ? 1.25f : ((rTier == 2) ? 1.12f : ((rTier == 3) ? 0.96f : 0.85f));
    return BFT_CURVE[idx] * mass;
}

static uint32_t xorshift32(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

static float rand01(uint32_t& s) {
    return static_cast<float>(xorshift32(s) & 0xFFFFu) / 65536.0f;
}

static uint32_t quickHash(uint32_t a, uint32_t b) {
    uint32_t h = (a * 2654435761UL) ^ (b * 2246822519UL);
    h ^= h >> 15;
    h *= 0x85EBCA6BUL;
    h ^= h >> 13;
    return h;
}

void AppClock::seedWeatherFx() {
    fxSeeded_ = true;
    for (int i = 0; i < MAX_DROPS; ++i) {
        drops_[i].x = rand01(rng_) * 255.0f;
        drops_[i].y = rand01(rng_) * 63.0f;
        drops_[i].len = 4;
        drops_[i].active = true;
    }
    for (int i = 0; i < MAX_SPLASH; ++i) splashes_[i].active = false;
    for (int i = 0; i < MAX_FLAKES; ++i) {
        flakes_[i].x = rand01(rng_) * 255.0f;
        flakes_[i].y = rand01(rng_) * 63.0f;
        flakes_[i].vy = 7.0f + rand01(rng_) * 6.5f;
        flakes_[i].phase = rand01(rng_) * 6.283f;
        flakes_[i].big = (i < 6);
    }
    for (int i = 0; i < MAX_WIND; ++i) {
        winds_[i].x = -20.0f;
        winds_[i].y = 12.0f + rand01(rng_) * 40.0f;
        winds_[i].vx = 30.0f;
        winds_[i].phase = rand01(rng_) * 6.283f;
        winds_[i].waitSec = 0.0f;
        winds_[i].kind = 0;
        winds_[i].active = false;
    }
}

void AppClock::onEnter(const SensorSnapshot&, const DeviceSettings& cfg) {
    digitsPrimed_ = false;
    rl01SlxPrimed_ = false;
    rl01TickPrimed_ = false;
    rl01TickLastActive_ = 255;
    fastFrameMs_ = 100;
    lastFxMs_ = 0;
    nextLightningMs_ = 0;
    boltStartMs_ = 0;
    cloudFlashStartMs_ = 0;
    empTarget_ = -1;
    lastFxWmo_ = 255;
    wxBlend_ = 1.0f;
    lastMinuteSeen_ = 0xFFFF;
    for (int i = 0; i < 4; ++i) {
        snowCap_[i] = 0.0f;
        snowSpanL_[i] = 0;
        snowSpanR_[i] = 0;
        snowEdgeY_[i] = 4;
        snowSupportValid_[i] = false;
        for (int c = 0; c < 32; ++c) snowTopY_[i][c] = -1;
    }
    snowTrackCap_ = 0.0f;
    for (int i = 0; i < MAX_SNOW_SLIDE; ++i) snowSlides_[i].active = false;
    snowSlideCursor_ = 0;
    dropSlideActive_ = false;
    agedBallast_.reset();
    agedBallast_.seed(0xC10C4B55UL ^ millis());
    lastSecSeen_ = 255;
    secAnchorMs_ = 0;
    dial1EnterMs_ = (cfg.clockStyle == 1) ? millis() : 0;
}

uint8_t AppClock::wxDemoIdFromKey(const char* key) {
    if (!key || !key[0] || strcmp(key, "off") == 0 || strcmp(key, "0") == 0) return 0;
    if (strcmp(key, "sunny") == 0)       return 2;
    if (strcmp(key, "clear_night") == 0) return 3;
    if (strcmp(key, "cloudy") == 0)      return 4;
    if (strcmp(key, "overcast") == 0)    return 5;
    if (strcmp(key, "fog") == 0)         return 6;
    if (strcmp(key, "light_rain") == 0)  return 8;
    if (strcmp(key, "storm") == 0)       return 13;
    if (strcmp(key, "light_snow") == 0)  return 15;
    if (strcmp(key, "heavy_snow") == 0)  return 17;
    return 0;
}

const char* AppClock::wxDemoKeyFromId(uint8_t id) {
    switch (id) {
        case 2:  return "sunny";
        case 3:  return "clear_night";
        case 4:  return "cloudy";
        case 5:  return "overcast";
        case 6:  return "fog";
        case 8:  return "light_rain";
        case 13: return "storm";
        case 15: return "light_snow";
        case 17: return "heavy_snow";
        default: return "off";
    }
}

bool AppClock::onWheel(WheelEvent ev, const SensorSnapshot&, DeviceSettings& cfg) {
    if (ev == WheelEvent::OK_SHORT) {
        // #FW-45: M3E has 4 dials (0..3), Rhine/Ark has 3 dials (0..2)
        const uint8_t count = (cfg.uiTheme == 1) ? 3u : 4u;
        cfg.clockStyle = static_cast<uint8_t>((cfg.clockStyle + 1u) % count);
        digitsPrimed_ = false;
        return true;
    }
    return false;
}

void AppClock::triggerTestLightning(uint32_t nowMs, int16_t forceX) {
    // FW-09: 0.25s in-cloud pre-flash before the main bolt + EMP window begins
    const uint32_t t0 = (nowMs == 0) ? 1UL : nowMs;
    cloudFlashStartMs_ = t0;
    boltStartMs_ = t0 + 250UL;
    if (forceX >= 12 && forceX <= 248) {
        boltX_ = forceX;
    } else {
        boltX_ = static_cast<int16_t>(18 + (xorshift32(rng_) % 227u));
    }
    // Hit detection against major clock regions (0..3=HHMM, 4..5=SS, 6=colon, 7=left column, -1=open air)
    if (boltX_ < 56)                            empTarget_ = 7;
    else if (boltX_ >= 65 && boltX_ <= 93)      empTarget_ = 0;
    else if (boltX_ >= 94 && boltX_ <= 122)     empTarget_ = 1;
    else if (boltX_ >= 123 && boltX_ <= 133)    empTarget_ = 6;
    else if (boltX_ >= 134 && boltX_ <= 162)    empTarget_ = 2;
    else if (boltX_ >= 163 && boltX_ <= 192)    empTarget_ = 3;
    else if (boltX_ >= 205 && boltX_ <= 223)    empTarget_ = 4;
    else if (boltX_ >= 224 && boltX_ <= 246)    empTarget_ = 5;
    else                                        empTarget_ = -1;
    // V3.8.30 P1-2: drop the clock to 30 FPS immediately so the bolt never misses a frame,
    // even before render() has had a chance to see empActive and re-pace fastFrameMs_.
    fastFrameMs_ = 33;
}

uint8_t AppClock::voltageSagPhase(uint32_t nowMs, bool tubeFxEnabled) const {
    if (!tubeFxEnabled || boltStartMs_ == 0) return 0;
    const int32_t signedEl = static_cast<int32_t>(nowMs - boltStartMs_);
    if (signedEl < 0) return 0;   // pre-flash lead window: no HV sag yet
    const uint32_t el = static_cast<uint32_t>(signedEl);
    if (el < 38UL) return 1;
    if (el < 95UL) return 2;
    return 0;
}

float AppClock::queryEmpSeverity(int idx, bool tubeFxEnabled, uint32_t boltElMs) const {
    if (boltStartMs_ == 0 || empTarget_ < 0 || idx < 0) return 0.0f;
    if (!tubeFxEnabled) {
        return (empTarget_ == idx && boltElMs < 420UL) ? 1.0f : 0.0f;
    }
    if (empTarget_ == idx) {
        return (boltElMs < 1850UL) ? 1.0f : 0.0f;
    }
    // V3.8.28: Secondary EMP propagation to immediate (+/-1, 950ms, 45%) & 2nd-neighbor (+/-2, 450ms, 20%) digits
    int dist = 99;
    if (idx <= 5 && empTarget_ <= 5) {
        dist = idx - empTarget_;
        if (dist < 0) dist = -dist;
    } else if (empTarget_ == 6 && idx <= 5) {
        // Colon sits between digit 1 (H1) and digit 2 (M10)
        if (idx == 1 || idx == 2) dist = 1;
        else if (idx == 0 || idx == 3) dist = 2;
    } else if (idx == 6 && (empTarget_ == 1 || empTarget_ == 2)) {
        dist = 1;
    } else if (empTarget_ == 7 && idx == 0) {
        dist = 2;
    }
    if (dist == 1) return (boltElMs < 950UL) ? 0.45f : 0.0f;
    if (dist == 2) return (boltElMs < 450UL) ? 0.20f : 0.0f;
    return 0.0f;
}

void AppClock::queryEmpTubeState(uint32_t boltElMs, float severity, bool& outDropOff, bool& outCoreOnly) const {
    outDropOff  = false;
    outCoreOnly = false;
    if (severity <= 0.0f) return;

    const uint32_t seed = quickHash(boltStartMs_, static_cast<uint32_t>(boltX_) + 37UL);

    if (severity >= 0.8f) {
        // Primary struck digit: 1.85 s physical VFD re-ionization recovery
        if (boltElMs >= 1850UL) return;
        const int32_t jit = static_cast<int32_t>(seed % 41u) - 20; // -20..+20 ms organic variation

        // 0..180 ms: violent direct strike shatter -> ionized blackout
        if (boltElMs < 35UL) {
            outCoreOnly = true;
            return;
        }
        if (boltElMs < 180UL) {
            outDropOff = true;
            return;
        }

        // 180..1850 ms: staggered 3..4 re-ionization attempts (OFF / thin-filament coreOnly / full)
        const int32_t t = static_cast<int32_t>(boltElMs);
        // Attempt 1 (~180..490 ms)
        if (t < 275 + jit) { outCoreOnly = true; return; }
        if (t < 390 + jit) { outDropOff  = true; return; }
        if (t < 490 + jit) { outCoreOnly = true; return; }

        // Attempt 2 (~490..940 ms)
        if (t < 630 + jit) { return; }
        if (t < 750 + jit) { outDropOff  = true; return; }
        if (t < 890 + jit) { outCoreOnly = true; return; }
        if (t < 940 + jit) { return; }

        // Attempt 3 (~940..1460 ms)
        if (t < 1045 + jit) { outDropOff  = true; return; }
        if (t < 1195 + jit) { outCoreOnly = true; return; }
        if (t < 1380 + jit) { return; }
        if ((seed & 1u) == 0 && t < 1465 + jit) { outCoreOnly = true; return; }

        // Final trailing filament flutter before full steady lock (~1540..1635 ms)
        if ((seed & 2u) == 0 && t >= 1535 + jit && t < 1630 + jit) {
            outCoreOnly = true;
            return;
        }
        return;
    }

    if (severity >= 0.35f) {
        // Immediate neighbor (+/-1): never drops completely dark; 1..2 brief thin-filament twitches in 0..420 ms
        if (boltElMs >= 420UL) return;
        const int32_t t = static_cast<int32_t>(boltElMs);
        const int32_t j2 = static_cast<int32_t>((seed >> 6) % 35u);
        if (t >= (45 + j2) && t < (135 + j2)) {
            outCoreOnly = true;
            return;
        }
        if (((seed & 4u) == 0) && t >= (250 + j2) && t < (340 + j2)) {
            outCoreOnly = true;
            return;
        }
    }
    // 2nd neighbor (+/-2, severity ~0.20f): no dropOff/coreOnly, subtle scanline/snow ripple only
}

void AppClock::evalDigitTubeFx(int idx, bool tubeFxEnabled, uint32_t boltElMs,
                               bool& outDropOff, bool& outCoreOnly) const {
    outDropOff  = false;
    outCoreOnly = false;
    if (!tubeFxEnabled) return;
    const float sev = queryEmpSeverity(idx, true, boltElMs);
    if (sev > 0.0f) {
        queryEmpTubeState(boltElMs, sev, outDropOff, outCoreOnly);
        return;
    }
    if (idx >= 0 && idx < 4 && agedBallast_.active() && agedBallast_.slot() == static_cast<uint8_t>(idx)) {
        outDropOff  = agedBallast_.dropOff();
        outCoreOnly = agedBallast_.coreOnly();
    }
}

void AppClock::tremorOffset(uint32_t frameTick, uint8_t elemId, int elemX, uint32_t boltElMs, int& dx, int& dy) const {
    dx = 0;
    dy = 0;
    if (boltStartMs_ == 0 || boltElMs >= 280UL) return;
    int dist = elemX - static_cast<int>(boltX_);
    if (dist < 0) dist = -dist;
    const int nearBoost = (dist < 48) ? 1 : 0;
    int amp = 1;
    if (boltElMs < 90UL)       amp = 2 + nearBoost; // +-2..3px right on strike!
    else if (boltElMs < 190UL) amp = 1 + nearBoost; // +-1..2px shockwave ring
    else                       amp = 1;             // +-1px settling tremor

    const uint32_t h = quickHash(frameTick * 131UL + static_cast<uint32_t>(boltStartMs_), static_cast<uint32_t>(elemId) + 17UL);
    dx = static_cast<int>(h % static_cast<uint32_t>(amp * 2 + 1)) - amp;
    dy = static_cast<int>((h >> 8) % static_cast<uint32_t>(amp * 2 + 1)) - amp;
    if (dx == 0 && dy == 0 && boltElMs < 150UL) dx = (h & 1u) ? 1 : -1;
}

void AppClock::applyEmpGlitch(GfxCanvas& gfx, int bx, int by, int bw, int bh, uint32_t elMs, uint32_t nowMs, bool tubeFxEnabled, float severity) {
    if (bw <= 0 || bh <= 0 || severity <= 0.0f) return;

    // Strictly clamp to valid canvas bounds so dirty spans stay tightly local
    int x0 = (bx < 0) ? 0 : bx;
    int y0 = (by < 0) ? 0 : by;
    int x1 = bx + bw; if (x1 > GfxCanvas::W) x1 = GfxCanvas::W;
    int y1 = by + bh; if (y1 > GfxCanvas::H) y1 = GfxCanvas::H;
    const int cw = x1 - x0;
    const int ch = y1 - y0;
    if (cw <= 0 || ch <= 0) return;

    if (!tubeFxEnabled) {
        // Legacy crisp 420 ms EMP glitch when VFD Tube FX master switch is off
        if (elMs >= 420UL) return;
        const uint32_t phaseTick = nowMs / 35UL;

        if (elMs < 95UL) {
            for (int s = 0; s < 3; ++s) {
                const uint32_t h = quickHash(phaseTick + s * 19UL, static_cast<uint32_t>(x0));
                const int sy0 = y0 + static_cast<int>(h % static_cast<uint32_t>(ch));
                const int sh = 3 + static_cast<int>((h >> 6) % 4u);
                const int shift = ((h & 8u) ? 1 : -1) * (2 + static_cast<int>((h >> 4) & 1u));
                const int rw = (cw < 64) ? cw : 64;
                for (int y = sy0; y < sy0 + sh && y < y1; ++y) {
                    uint8_t rowBuf[64]{};
                    for (int i = 0; i < rw; ++i) rowBuf[i] = gfx.getPixelGray(x0 + i, y);
                    for (int i = 0; i < rw; ++i) {
                        const int src = i - shift;
                        const uint8_t lv = (src >= 0 && src < rw) ? rowBuf[src] : 0;
                        gfx.setPixelGray(x0 + i, y, lv);
                    }
                }
            }
            for (int k = 0; k < 7; ++k) {
                const uint32_t h = quickHash(phaseTick * 7UL + k, 0xE31u);
                const int sx = x0 + static_cast<int>(h % static_cast<uint32_t>(cw));
                const int sy = y0 + static_cast<int>((h >> 8) % static_cast<uint32_t>(ch));
                gfx.setPixelGray(sx, sy, GfxCanvas::GRAY_3);
            }
        } else if (elMs < 260UL) {
            const bool sagFrame = ((phaseTick % 3UL) == 0);
            const int barY = y0 + static_cast<int>((elMs * static_cast<uint32_t>(ch)) / 260UL);
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    if (y == barY) {
                        if (((x + static_cast<int>(phaseTick)) & 3) != 0) gfx.setPixelGray(x, y, static_cast<uint8_t>(gfx.getPixelGray(x, y) ^ 3u));
                    } else if (gfx.getPixelGray(x, y) > 0) {
                        const uint32_t h = quickHash(static_cast<uint32_t>(x * 31 + y * 17), phaseTick);
                        if (sagFrame ? ((h & 7u) < 5u) : ((h & 7u) < 2u)) {
                            gfx.setPixelGray(x, y, 0);
                        }
                    }
                }
            }
        } else {
            for (int y = y0; y < y1; y += 2) {
                for (int x = x0; x < x1; x += 2) {
                    if (gfx.getPixelGray(x, y) > 0) {
                        const uint32_t h = quickHash(static_cast<uint32_t>(x * 13 + y * 29), phaseTick);
                        if ((h & 15u) == 0) gfx.setPixelGray(x, y, 0);
                    }
                }
            }
        }
        return;
    }

    // V3.8.28: 1.85 s Primary (tau=560ms) + 0.95 s Adjacent (45%) + 0.45 s Far (20%) EMP Interference
    const uint32_t maxDur = (severity >= 0.8f) ? 1850UL : ((severity >= 0.35f) ? 950UL : 450UL);
    if (elMs >= maxDur) return;
    const float tau = (severity >= 0.8f) ? 560.0f : ((severity >= 0.35f) ? 310.0f : 170.0f);
    const float empEnergy = expf(-static_cast<float>(elMs) / tau) * severity;
    const uint32_t phaseTick = nowMs / 33UL;
    const int rw = (cw < 64) ? cw : 64;

    if (severity >= 0.8f && elMs < 180UL) {
        // 0..180 ms (primary hit): violent horizontal scanline shear (+-2..3 px) + EMP ionization tear & sparks
        for (int s = 0; s < 3; ++s) {
            const uint32_t h = quickHash(phaseTick * 17UL + s * 31UL, static_cast<uint32_t>(x0 + y0));
            const int sy0 = y0 + static_cast<int>(h % static_cast<uint32_t>(ch));
            const int sh = 2 + static_cast<int>((h >> 6) % 3u);
            const int shift = ((h & 8u) ? 1 : -1) * (2 + static_cast<int>((h >> 4) & 1u));
            for (int y = sy0; y < sy0 + sh && y < y1; ++y) {
                uint8_t rowBuf[64]{};
                for (int i = 0; i < rw; ++i) rowBuf[i] = gfx.getPixelGray(x0 + i, y);
                for (int i = 0; i < rw; ++i) {
                    const int src = i - shift;
                    const uint8_t lv = (src >= 0 && src < rw) ? rowBuf[src] : 0;
                    gfx.setPixelGray(x0 + i, y, lv);
                }
            }
        }
        // Horizontal tear static filaments inside the struck bounding box
        for (int b = 0; b < 2; ++b) {
            const uint32_t h = quickHash(phaseTick * 23UL + b * 41UL, 0xB71u);
            const int ty = y0 + static_cast<int>(h % static_cast<uint32_t>(ch));
            const int tx = x0 + static_cast<int>((h >> 8) % static_cast<uint32_t>(cw));
            int tlen = 3 + static_cast<int>((h >> 16) % static_cast<uint32_t>((cw > 8) ? 8 : cw));
            if (tx + tlen > x1) tlen = x1 - tx;
            for (int i = 0; i < tlen; ++i) {
                if (((i + b) & 1) == 0) gfx.setPixelGray(tx + i, ty, GfxCanvas::GRAY_3);
            }
        }
        for (int k = 0; k < 6; ++k) {
            const uint32_t h = quickHash(phaseTick * 7UL + k, 0xE31u);
            const int sx = x0 + static_cast<int>(h % static_cast<uint32_t>(cw));
            const int sy = y0 + static_cast<int>((h >> 8) % static_cast<uint32_t>(ch));
            gfx.setPixelGray(sx, sy, GfxCanvas::GRAY_3);
        }
        return;
    }

    // Exponential re-ionization decay & secondary neighbor EMP shear
    int sliceCnt = 0;
    if (severity >= 0.8f) {
        sliceCnt = (empEnergy > 0.42f) ? 2 : ((empEnergy > 0.14f) ? 1 : (((phaseTick & 1u) == 0) ? 1 : 0));
    } else if (severity >= 0.35f) {
        sliceCnt = (empEnergy > 0.22f) ? 1 : (((phaseTick % 3u) == 0 && empEnergy > 0.06f) ? 1 : 0);
    } else {
        sliceCnt = (elMs < 240UL && (phaseTick & 1u) == 0) ? 1 : 0;
    }
    const int maxShift = (severity >= 0.8f && empEnergy > 0.38f) ? 2 : 1;
    for (int s = 0; s < sliceCnt; ++s) {
        const uint32_t h = quickHash(phaseTick * 19UL + s * 53UL, static_cast<uint32_t>(x0 * 7 + y0));
        const int sy0 = y0 + static_cast<int>(h % static_cast<uint32_t>(ch));
        const int sh = (severity >= 0.35f) ? (2 + static_cast<int>((h >> 6) & 1u)) : 1;
        const int mag = (maxShift > 1) ? (1 + static_cast<int>((h >> 4) & 1u)) : 1;
        const int shift = ((h & 8u) ? mag : -mag);
        for (int y = sy0; y < sy0 + sh && y < y1; ++y) {
            uint8_t rowBuf[64]{};
            for (int i = 0; i < rw; ++i) rowBuf[i] = gfx.getPixelGray(x0 + i, y);
            for (int i = 0; i < rw; ++i) {
                const int src = i - shift;
                const uint8_t lv = (src >= 0 && src < rw) ? rowBuf[src] : 0;
                gfx.setPixelGray(x0 + i, y, lv);
            }
        }
    }

    // Decaying ionization pixel drop-out on lit pixels (primary & immediate neighbor)
    if (severity >= 0.35f) {
        const uint32_t dropProb256 = static_cast<uint32_t>(empEnergy * 72.0f);
        if (dropProb256 >= 5u) {
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    if (gfx.getPixelGray(x, y) > 0) {
                        const uint32_t h = quickHash(static_cast<uint32_t>(x * 31 + y * 17), phaseTick);
                        if ((h & 0xFFu) < dropProb256) {
                            gfx.setPixelGray(x, y, 0);
                        }
                    }
                }
            }
        }
    }

    // Sparse stray phosphor snow dots strictly inside the element bounding box
    int snowDots = 0;
    if (severity >= 0.8f) {
        snowDots = static_cast<int>(empEnergy * 6.0f + 0.4f);
    } else if (severity >= 0.35f) {
        snowDots = static_cast<int>(empEnergy * 5.0f + 0.3f);
    } else {
        snowDots = (elMs < 140UL) ? 2 : ((elMs < 280UL) ? 1 : 0);
    }
    for (int k = 0; k < snowDots; ++k) {
        const uint32_t h = quickHash(phaseTick * 13UL + k * 29UL, static_cast<uint32_t>(x0 + 0xA17u));
        const int sx = x0 + static_cast<int>(h % static_cast<uint32_t>(cw));
        const int sy = y0 + static_cast<int>((h >> 8) % static_cast<uint32_t>(ch));
        gfx.setPixelGray(sx, sy, GfxCanvas::GRAY_3);
    }
}

void AppClock::stepWeatherFx(float dt, uint8_t wmo, uint8_t bft, bool demoThunder, uint32_t nowMs) {
    if (!fxSeeded_) seedWeatherFx();
    simSec_ += dt;
    if (simSec_ > 86400.0f) simSec_ -= 86400.0f;
    if (wxBlend_ < 1.0f) wxBlend_ = fminf(1.0f, wxBlend_ + dt);

    const float gust = 0.72f + 0.28f * sinf(simSec_ * 0.33f);   // slow gust breathing 18~20s
    // 0) Cloud drift strictly proportional to Beaufort wind
    const float cBase = 1.1f + static_cast<float>(bft) * 1.45f;
    cloudPhaseA_ = fmodf(cloudPhaseA_ + cBase * 0.65f * dt, 380.0f);
    cloudPhaseB_ = fmodf(cloudPhaseB_ + cBase * 1.00f * dt, 380.0f);
    cloudPhaseC_ = fmodf(cloudPhaseC_ + cBase * 1.35f * dt, 380.0f);

    // 1) Rain streaks: wind-coupled slant, storm gust modulation, top-edge splashes + slide bead
    const uint8_t rTier = wmoRainTier(wmo);
    const bool extremeRain = (wmo == 82) || (wmo == 65 && bft >= 7);
    if (rTier > 0) {
        int activeCount = (rTier == 1) ? 9 : ((rTier == 2) ? 10 : ((rTier == 3) ? 14 : 19));
        if (extremeRain) activeCount = MAX_DROPS;
        if (wmoIsShower(wmo) || wmo >= 95 || extremeRain) {
            activeCount = static_cast<int>(lroundf(static_cast<float>(activeCount) * (0.76f + 0.24f * gust)));
        }
        activeCount = static_cast<int>(lroundf(static_cast<float>(activeCount) * wxBlend_));
        if (activeCount < 1) activeCount = 1;
        if (activeCount > MAX_DROPS) activeCount = MAX_DROPS;
        const float windSlant = computeRainSlant(rTier, bft) * (0.90f + 0.10f * gust);
        const float baseSpd = extremeRain ? 185.0f : ((rTier == 1) ? 26.0f : ((rTier == 2) ? 58.0f : ((rTier == 3) ? 112.0f : 162.0f)));
        const uint8_t dLen = extremeRain ? 9 : ((rTier == 1) ? 2 : ((rTier == 2) ? 4 : ((rTier == 3) ? 6 : 8)));

        for (int i = 0; i < MAX_DROPS; ++i) {
            drops_[i].active = (i < activeCount);
            if (!drops_[i].active) continue;
            drops_[i].len = dLen;
            const float sp = baseSpd * (0.85f + 0.30f * ((i * 37) % 10) * 0.1f) * (0.90f + 0.10f * gust);
            const float prevY = drops_[i].y;
            drops_[i].y += sp * dt;
            drops_[i].x += sp * windSlant * dt;

            bool hit = false;
            int16_t sx = static_cast<int16_t>(drops_[i].x);
            int16_t sy = 62;
            // FW-09: moderate/heavy/extreme rain hits the 46px hero TOP edge (L.y = 4) and splashes
            if (rTier >= 3 && prevY < 4.0f && drops_[i].y >= 4.0f && sx >= 76 && sx <= 190 &&
                (xorshift32(rng_) & 3u) != 0u) {
                hit = true;
                sy = 4;
            } else if (drops_[i].y >= 63.0f) {
                if (rTier >= 2 && (rTier >= 3 || (xorshift32(rng_) & 1u) == 0)) {
                    hit = true;
                    sy = 62;
                }
                drops_[i].y = -static_cast<float>(dLen) - rand01(rng_) * 10.0f;
                drops_[i].x = rand01(rng_) * 255.0f;
            }
            if (drops_[i].x >= 256.0f) drops_[i].x -= 256.0f;
            if (drops_[i].x < 0.0f) drops_[i].x += 256.0f;

            if (hit) {
                Splash& spRef = splashes_[splashCursor_];
                splashCursor_ = static_cast<uint8_t>((splashCursor_ + 1) % MAX_SPLASH);
                spRef.x = sx;
                spRef.y = sy;
                spRef.age = 0;
                spRef.big = (rTier >= 4);
                spRef.active = true;
            }
        }
        // Extreme rain / storm: occasional bead sliding down a digit outer edge
        if (extremeRain && wxBlend_ > 0.55f) {
            if (!dropSlideActive_) {
                if (rand01(rng_) < dt * 0.55f) {
                    static const int16_t EDGES[10] = {78, 103, 109, 134, 140, 151, 156, 181, 188, 212};
                    dropSlideX_ = static_cast<float>(EDGES[xorshift32(rng_) % 10u]);
                    dropSlideY_ = 4.0f;
                    dropSlideActive_ = true;
                }
            } else {
                dropSlideY_ += 54.0f * dt;
                dropSlideX_ += sinf(simSec_ * 4.0f) * 4.0f * dt;
                if (dropSlideY_ >= 50.0f) dropSlideActive_ = false;
            }
        } else {
            dropSlideActive_ = false;
        }
    } else {
        dropSlideActive_ = false;
    }
    for (int i = 0; i < MAX_SPLASH; ++i) {
        if (!splashes_[i].active) continue;
        splashes_[i].age++;
        if (splashes_[i].age > 2) splashes_[i].active = false;
    }

    // 2) Snowflakes: wind-coupled drift, density ladder (sleet 6 -> mid 13 -> heavy 16 -> blizzard 20)
    if (wmoIsSnow(wmo)) {
        int snowCnt = (wmo == 68) ? 6 : ((wmo == 71) ? 9 : ((wmo == 73) ? 13 : ((wmo == 75) ? 16 : ((wmo == 86) ? MAX_FLAKES : 10))));
        snowCnt = static_cast<int>(lroundf(static_cast<float>(snowCnt) * wxBlend_));
        if (snowCnt < 1) snowCnt = 1;
        if (snowCnt > MAX_FLAKES) snowCnt = MAX_FLAKES;
        float windPush = (bft <= 2) ? (static_cast<float>(bft) * 1.5f)
                                    : (9.0f + static_cast<float>(bft - 3) * 12.0f);
        if (wmo == 75 || wmo == 86) windPush += 12.0f;
        windPush *= (0.82f + 0.18f * gust);
        const float swayAmp = (bft >= 6) ? 3.0f : 6.5f;
        const float vyBoost = (bft >= 6) ? 1.35f : 1.0f;
        for (int i = 0; i < snowCnt && i < MAX_FLAKES; ++i) {
            flakes_[i].y += flakes_[i].vy * vyBoost * dt;
            flakes_[i].x += (windPush + sinf(simSec_ * 1.45f + flakes_[i].phase) * swayAmp) * dt;
            if (flakes_[i].y >= 63.0f) {
                flakes_[i].y = -3.0f;
                flakes_[i].x = rand01(rng_) * 255.0f;
            }
            if (flakes_[i].x >= 256.0f) flakes_[i].x -= 256.0f;
            if (flakes_[i].x < 0.0f) flakes_[i].x += 256.0f;
        }
        if ((wmo == 75 || wmo == 86) && activeDial_ == 0) {
            const float rate = (wmo == 86) ? 0.55f : 0.35f;
            static const float MUL[4] = {1.00f, 0.86f, 0.94f, 0.78f};
            static const float THR[4] = {3.50f, 3.62f, 3.55f, 3.68f};
            for (int i = 0; i < 4; ++i) {
                snowCap_[i] = fminf(3.8f, snowCap_[i] + dt * rate * MUL[i]);
                if (snowCap_[i] >= THR[i]) {
                    // Pile reaches limit: chunk immediately slides off leeward edge, roof thins to 45%.
                    spawnSnowSlide(static_cast<uint8_t>(i));
                    snowCap_[i] *= 0.45f;
                }
            }
            snowTrackCap_ = fminf(1.4f, snowTrackCap_ + dt * 0.10f);
        }
    }
    // FW-11/13: advance loose snow slides only on dial 0 (no floating snow on Giant Minimal / Dual Climate)
    if (activeDial_ == 0) {
        for (int i = 0; i < MAX_SNOW_SLIDE; ++i) {
            SnowSlide& sl = snowSlides_[i];
            if (!sl.active) continue;
            sl.age += dt;
            sl.vy += 170.0f * dt;
            sl.x += sl.vx * dt;
            sl.y += sl.vy * dt;
            if (sl.y >= 57.0f || sl.age >= 1.35f) sl.active = false;
        }
    }

    // 3) Beaufort-tier wind objects: 0-2 NONE, 3 tiny leaves w/ slow gust, 4-5 medium, 6-7 many big, 8+ umbrella/plane/bonus
    int wantWind = 0;
    if (bft >= 3) {
        if (bft == 3) wantWind = 2;
        else if (bft == 4) wantWind = 3;
        else if (bft == 5) wantWind = 4;
        else if (bft == 6) wantWind = 5;
        else if (bft == 7) wantWind = 6;
        else wantWind = 9;
    }
    if (wmoIsSnow(wmo) && bft < 8) wantWind = 0;
    const uint32_t bonusTick = static_cast<uint32_t>(simSec_ / 6.0f);
    const bool bonusOn = (bft >= 8) && ((bonusTick % 9u) == 0u);   // ~1/9 rare easter egg window
    const uint8_t bonusKind = static_cast<uint8_t>(4u + (bonusTick % 2u));
    for (int i = 0; i < MAX_WIND; ++i) {
        if (i >= wantWind || (bft >= 8 && i == 2 && !bonusOn)) { winds_[i].active = false; continue; }
        uint8_t desiredKind = 0;
        if (bft >= 8) desiredKind = (i == 0) ? 2 : ((i == 1) ? 3 : ((i == 2) ? bonusKind : 1));
        else if (bft == 3) desiredKind = 0;
        else if (bft == 4) desiredKind = (i < 2) ? 0 : 1;
        else if (bft == 5) desiredKind = (i == 0) ? 0 : 1;
        else desiredKind = 1;

        if (!winds_[i].active || winds_[i].kind != desiredKind) {
            winds_[i].active = true;
            winds_[i].kind = desiredKind;
            winds_[i].x = -12.0f - rand01(rng_) * (40.0f + static_cast<float>(i) * 16.0f);
            winds_[i].y = 8.0f + rand01(rng_) * 40.0f;
            winds_[i].phase = rand01(rng_) * 6.283f;
            winds_[i].waitSec = (bft == 3) ? (3.0f + rand01(rng_) * 9.0f) : 0.0f;
            winds_[i].vx = (bft <= 3) ? (20.0f + rand01(rng_) * 8.0f)
                         : ((bft <= 5) ? (40.0f + rand01(rng_) * 14.0f + static_cast<float>(bft - 4) * 8.0f)
                         : ((bft <= 7) ? (68.0f + rand01(rng_) * 16.0f + static_cast<float>(bft - 6) * 12.0f)
                                       : (82.0f + rand01(rng_) * 24.0f)));
        }
        if (winds_[i].waitSec > 0.0f) {
            winds_[i].waitSec -= dt;
            continue;
        }
        winds_[i].x += winds_[i].vx * dt;
        winds_[i].y += sinf(simSec_ * (bft <= 3 ? 2.1f : 4.0f) + winds_[i].phase) * (bft <= 3 ? 5.5f : 13.0f) * dt;
        if (winds_[i].y < 7.0f) winds_[i].y = 7.0f;
        if (winds_[i].y > 54.0f) winds_[i].y = 54.0f;
        if (winds_[i].x > 268.0f) {
            winds_[i].x = -14.0f;
            winds_[i].y = 8.0f + rand01(rng_) * 40.0f;
            winds_[i].waitSec = (bft == 3) ? (12.0f + rand01(rng_) * 10.0f)
                              : ((bft <= 5) ? (1.0f + rand01(rng_) * 1.8f)
                                            : (0.3f + rand01(rng_) * 0.9f));
        }
    }

    // 4) Thunderstorm lightning scheduler (pre-flash + bolt/EMP handled in triggerTestLightning)
    (void)demoThunder;
    if (wmo >= 95) {
        if (nextLightningMs_ == 0) {
            nextLightningMs_ = nowMs + 15000UL + (xorshift32(rng_) % 45001UL);
            if (nextLightningMs_ == 0) nextLightningMs_ = 1UL;
        } else if (static_cast<int32_t>(nowMs - nextLightningMs_) >= 0) {
            triggerTestLightning(nowMs, -1);
            nextLightningMs_ = nowMs + 15000UL + (xorshift32(rng_) % 45001UL);
            if (nextLightningMs_ == 0) nextLightningMs_ = 1UL;
        }
    } else {
        nextLightningMs_ = 0;
    }
}

void AppClock::drawWeatherBackdrop(GfxCanvas& gfx, uint8_t wmo, bool isDay, uint8_t bft, uint32_t nowMs, int shiftX, int shiftY) {
    (void)bft;
    const int ox = shiftX;
    const int oy = shiftY;
    const int cxA = static_cast<int>(cloudPhaseA_) - 26;
    const int cxB = static_cast<int>(cloudPhaseB_) - 26;
    const int cxC = static_cast<int>(cloudPhaseC_) - 26;

    if (wmo == 0) {
        if (isDay) {
            // V3.8.20: Clear Day unified in TOP-RIGHT so left 4-row Chinese stays ultra-clean!
            gfx.drawHalftoneCircle(249 + ox, 7 + oy, 30, 2);
            gfx.drawHalftoneCircle(251 + ox, 5 + oy, 20, 4);
        } else {
            // Clear Night: Top-right crisp halftone crescent moon + slow twinkling stars
            gfx.drawHalftoneCrescent(236 + ox, 13 + oy, 10, 5, -3, 9, 10);
            static const int16_t STARS[10][2] = {
                {16,5},{44,6},{65,5},{96,7},{132,4},{168,6},{191,9},{212,5},{249,30},{62,43}
            };
            const uint32_t twStep = nowMs / 700UL;
            for (int i = 0; i < 10; ++i) {
                if (((twStep + static_cast<uint32_t>(i * 3)) % 5u) != 0) {
                    gfx.setPixel(STARS[i][0] + ox, STARS[i][1] + oy, true);
                }
            }
            if ((twStep & 1u) == 0) {
                gfx.setPixel(127 + ox, 7 + oy, true);
                gfx.setPixel(126 + ox, 7 + oy, true); gfx.setPixel(128 + ox, 7 + oy, true);
                gfx.setPixel(127 + ox, 6 + oy, true); gfx.setPixel(127 + ox, 8 + oy, true);
            }
        }
    } else if (wmo == 1 || wmo == 2) {
        // Partly Cloudy: Sun/Moon peeking in top-right while real drifting cloud occludes it!
        if (isDay) {
            gfx.drawHalftoneCircle(248 + ox, 8 + oy, 18, 3);
        } else {
            gfx.drawHalftoneCrescent(239 + ox, 12 + oy, 8, 4, -3, 7, 8);
        }
        // Dark knock-out silhouette + halftone drifting cloud so passing cloud truly occludes the sun!
        const int occX = 226 + static_cast<int>(roundf(sinf(simSec_ * 0.35f) * 14.0f));
        gfx.fillCircle(occX + ox, 10 + oy, 11, false);
        gfx.fillCircle(occX + 12 + ox, 12 + oy, 8, false);
        gfx.drawHalftoneCircle(occX + ox, 10 + oy, 12, 3);
        gfx.drawHalftoneCircle(occX + 12 + ox, 12 + oy, 9, 2);
        // Drifting secondary sky puff
        gfx.drawHalftoneCircle(cxB + ox, 7 + oy, 11, 2);
        gfx.drawHalftoneCircle(cxB + 11 + ox, 9 + oy, 8, 2);
    } else if (wmo == 45 || wmo == 48) {
        // Fog / Mist: No sun/moon; softly drifting horizontal mist bands
        const int fDrift = static_cast<int>(roundf(sinf(simSec_ * 0.35f) * 6.0f));
        gfx.drawHalftoneRect(4 + fDrift, 3, 52, 9, 2, true);
        gfx.drawHalftoneRect(60 - fDrift, 2, 134, 6, 1, true);
        gfx.drawHalftoneRect(198 + fDrift, 4, 54, 7, 2, true);
        gfx.drawHalftoneRect(62 + fDrift, 46, 130, 5, 1, true);
    } else {
        // V3.8.20: Overcast / Rain / Snow / Storm -> Sun & Moon 100% hidden!
        // Parallax drifting cloud banks at top of sky (intensity matches weather severity)
        const uint8_t rTier = wmoRainTier(wmo);
        const uint8_t lvlA = (rTier >= 4) ? 4 : ((rTier >= 2 || wmo == 3) ? 3 : 2);
        const uint8_t lvlB = (rTier >= 3) ? 3 : 2;
        // Slow deep cloud layer
        gfx.drawHalftoneCircle(cxA + ox, 7 + oy, 17, lvlA);
        gfx.drawHalftoneCircle(cxA + 16 + ox, 10 + oy, 12, lvlB);
        // Mid parallax cloud bank
        gfx.drawHalftoneCircle(cxB + ox, 6 + oy, 15, lvlA);
        gfx.drawHalftoneCircle(cxB + 14 + ox, 9 + oy, 11, lvlB);
        // Fast upper puff (extra layer for heavy rain/storm/overcast)
        if (rTier >= 3 || wmo == 3) {
            gfx.drawHalftoneCircle(cxC + ox, 5 + oy, 13, lvlB);
            gfx.drawHalftoneCircle(cxC + 11 + ox, 8 + oy, 9, 2);
        }
    }
}

void AppClock::drawSpriteWithRim(GfxCanvas& gfx, int cx, int cy, const int8_t* pts, int count) {
    // #FW-44B: non-destructive blend ONLY (NEVER carve L0/black holes into hero clock digits!)
    const bool g4 = gfx.grayEnabled();
    for (int i = 0; i < count; ++i) {
        const int px = cx + pts[i * 2];
        const int py = cy + pts[i * 2 + 1];
        if (g4) {
            if (GfxCanvas::GRAY_2 > gfx.getPixelGray(px, py)) {
                gfx.setPixelGray(px, py, GfxCanvas::GRAY_2);
            }
        } else {
            gfx.setPixel(px, py, true);
        }
    }
}

void AppClock::drawSubtleLeftHint(GfxCanvas& gfx, int x, int y) {
    // Ultra-delicate 3-pixel '<' affordance hinting Minus-One Screen is on the left!
    gfx.setPixel(x + 1, y,     true);
    gfx.setPixel(x,     y + 1, true);
    gfx.setPixel(x + 1, y + 2, true);
}

void AppClock::drawWeatherParticles(GfxCanvas& gfx, uint8_t wmo, uint8_t bft, uint32_t nowMs) {
    static const int8_t TINY_LEAF[8] = {-1,0, 0,0, 1,0, 0,-1};
    static const int8_t BIG_LEAF_0[20] = {-3,0,-2,0,-1,-1,0,-1,1,-1,2,0,0,0,1,0,-1,1,0,1};
    static const int8_t BIG_LEAF_1[18] = {-2,-2,-1,-1,0,-1,0,0,1,0,1,1,2,1,-1,0,0,1};
    static const int8_t BIG_LEAF_2[16] = {-2,1,-1,0,-1,-1,0,-2,1,-1,1,0,0,1,0,0};
    static const int8_t UMBRELLA[46] = {
        -5,-3,-4,-2,-3,-1,-2,-1,-1,-2,0,-2,1,-2,2,-1,3,-1,4,-2,5,-3,
        -4,-1,-2,0,0,-1,2,0,4,-1,
        0,0,0,1,0,2,0,3,1,4,2,4,2,3
    };
    static const int8_t PAPER_PLANE[36] = {
        -4,1,-3,0,-2,0,-1,-1,0,-1,1,-1,2,-2,3,-2,4,-2,
        -2,1,-1,1,0,0,1,0,2,-1,-1,2,0,2,1,1,0,1
    };
    static const int8_t PAPER_PLANE_FLIP[36] = {
        4,1,3,0,2,0,1,-1,0,-1,-1,-1,-2,-2,-3,-2,-4,-2,
        2,1,1,1,0,0,-1,0,-2,-1,1,2,0,2,-1,1,0,1
    };
    static const int8_t HAT[50] = {
        -3,2,-2,2,-1,2,0,2,1,2,2,2,3,2,
        -2,1,-1,1,0,1,1,1,2,1,
        -2,0,-1,0,0,0,1,0,2,0,
        -2,-1,-1,-1,0,-1,1,-1,2,-1,
        -2,-2,-1,-2,0,-2
    };
    static const int8_t BAG[30] = {
        -2,-4,0,-5,2,-3,3,-2,3,-1,3,1,2,3,1,4,
        -1,4,-3,3,-4,1,-4,-1,-3,-2,1,0,2,1
    };

    // 1) Fast rain streaks with true wind-coupled slant + splashes + extreme slide bead
    const uint8_t rTier = wmoRainTier(wmo);
    const bool g4 = gfx.grayEnabled();
    if (rTier > 0) {
        const float slant = computeRainSlant(rTier, bft);
        for (int i = 0; i < MAX_DROPS; ++i) {
            if (!drops_[i].active) continue;
            const int len = drops_[i].len;
            for (int k = 0; k < len; ++k) {
                const int rx = static_cast<int>(roundf(drops_[i].x - static_cast<float>(k) * slant));
                const int ry = static_cast<int>(roundf(drops_[i].y)) - k;
                if (g4) {
                    const uint8_t lv = (k == 0) ? GfxCanvas::GRAY_3
                                     : ((k * 2 < len) ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_1);
                    if (lv > gfx.getPixelGray(rx, ry)) gfx.setPixelGray(rx, ry, lv);
                } else {
                    gfx.setPixel(rx, ry, true);
                }
            }
        }
        for (int i = 0; i < MAX_SPLASH; ++i) {
            if (!splashes_[i].active) continue;
            const int sx = splashes_[i].x;
            const int sy = splashes_[i].y;
            const int spr = splashes_[i].age;
            if (g4) {
                const uint8_t lvC = (spr == 0) ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_1;
                gfx.setPixelGray(sx, sy, lvC);
                gfx.setPixelGray(sx - 1 - spr, sy - 1, GfxCanvas::GRAY_1);
                gfx.setPixelGray(sx + 1 + spr, sy - 1, GfxCanvas::GRAY_1);
                if (splashes_[i].big || spr >= 1) {
                    gfx.setPixelGray(sx - 2 - spr, sy - 2, GfxCanvas::GRAY_1);
                    gfx.setPixelGray(sx + 2 + spr, sy - 2, GfxCanvas::GRAY_1);
                }
            } else {
                gfx.setPixel(sx, sy, true);
                gfx.setPixel(sx - 1 - spr, sy - 1, true);
                gfx.setPixel(sx + 1 + spr, sy - 1, true);
                if (splashes_[i].big || spr >= 1) {
                    gfx.setPixel(sx - 2 - spr, sy - 2, true);
                    gfx.setPixel(sx + 2 + spr, sy - 2, true);
                }
            }
        }
        if (dropSlideActive_) {
            const int bx = static_cast<int>(roundf(dropSlideX_));
            const int by = static_cast<int>(roundf(dropSlideY_));
            if (g4) {
                gfx.fillRectGray(bx, by, 2, 2, GfxCanvas::GRAY_3);
                gfx.setPixelGray(bx, by + 2, GfxCanvas::GRAY_2);
            } else {
                gfx.fillRect(bx, by, 2, 2, true);
                gfx.setPixel(bx, by + 2, true);
            }
        }
    }

    // 2) Snowflakes (FW-38B: 3-depth-layer true gray — far=L1, mid=L2, foreground big=L3, non-destructive max blend!)
    if (wmoIsSnow(wmo)) {
        auto putMax = [&](int px, int py, uint8_t lv) {
            if (lv > gfx.getPixelGray(px, py)) gfx.setPixelGray(px, py, lv);
        };
        int snowCnt = (wmo == 68) ? 6 : ((wmo == 71) ? 9 : ((wmo == 73) ? 13 : ((wmo == 75) ? 16 : ((wmo == 86) ? MAX_FLAKES : 10))));
        snowCnt = static_cast<int>(lroundf(static_cast<float>(snowCnt) * wxBlend_));
        if (snowCnt < 1) snowCnt = 1;
        for (int i = 0; i < snowCnt && i < MAX_FLAKES; ++i) {
            const int cx = static_cast<int>(roundf(flakes_[i].x));
            const int cy = static_cast<int>(roundf(flakes_[i].y));
            if (flakes_[i].big || wmo == 86) {
                const uint8_t lv = g4 ? ((i % 3 == 0) ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_3) : GfxCanvas::GRAY_3;
                if (g4) {
                    putMax(cx, cy, GfxCanvas::GRAY_3);
                    putMax(cx - 2, cy, lv); putMax(cx + 2, cy, lv);
                    putMax(cx, cy - 2, lv); putMax(cx, cy + 2, lv);
                    putMax(cx - 1, cy - 1, GfxCanvas::GRAY_2); putMax(cx + 1, cy - 1, GfxCanvas::GRAY_2);
                    putMax(cx - 1, cy + 1, GfxCanvas::GRAY_2); putMax(cx + 1, cy + 1, GfxCanvas::GRAY_2);
                } else {
                    gfx.setPixel(cx, cy, true);
                    gfx.setPixel(cx - 2, cy, true); gfx.setPixel(cx + 2, cy, true);
                    gfx.setPixel(cx, cy - 2, true); gfx.setPixel(cx, cy + 2, true);
                    gfx.setPixel(cx - 1, cy - 1, true); gfx.setPixel(cx + 1, cy - 1, true);
                    gfx.setPixel(cx - 1, cy + 1, true); gfx.setPixel(cx + 1, cy + 1, true);
                }
            } else {
                const uint8_t lv = g4 ? (((i & 1) == 0) ? GfxCanvas::GRAY_1 : GfxCanvas::GRAY_2) : GfxCanvas::GRAY_3;
                if (g4) {
                    putMax(cx, cy, lv);
                    putMax(cx - 1, cy, lv); putMax(cx + 1, cy, lv);
                    putMax(cx, cy - 1, lv); putMax(cx, cy + 1, lv);
                } else {
                    gfx.setPixel(cx, cy, true);
                    gfx.setPixel(cx - 1, cy, true); gfx.setPixel(cx + 1, cy, true);
                    gfx.setPixel(cx, cy - 1, true); gfx.setPixel(cx, cy + 1, true);
                }
            }
        }
    }

    // 3) Beaufort wind tiers: 0-2 = ZERO items/streaks; 4-5 light streaks; 6-7 dense; 8+ high-speed + big objects
    if (!wmoIsSnow(wmo) && bft >= 3) {
        if (bft >= 4) {
            const int streakCnt = (bft <= 5) ? 1 : ((bft == 6) ? 3 : ((bft == 7) ? 5 : 8));
            const int streakLen = (bft <= 5) ? 10 : ((bft == 6) ? 14 : ((bft == 7) ? 18 : 22));
            const float streakSpd = (bft <= 5) ? 100.0f : ((bft == 6) ? 130.0f : ((bft == 7) ? 170.0f : 210.0f));
            static const uint8_t SY[8] = {6, 48, 21, 35, 13, 42, 29, 54};
            for (int i = 0; i < streakCnt && i < 8; ++i) {
                const int sx = static_cast<int>(fmodf(simSec_ * streakSpd + i * 73.0f, 310.0f)) - 25;
                gfx.drawHLine(sx, SY[i], streakLen, true);
                if (bft >= 6) gfx.drawHLine(sx + 5, SY[i] + 1, streakLen - 4, true);
            }
        }
        const uint8_t pose = static_cast<uint8_t>((nowMs / 160UL) % 3UL);
        for (int i = 0; i < MAX_WIND; ++i) {
            if (!winds_[i].active || winds_[i].waitSec > 0.0f) continue;
            const int wx = static_cast<int>(roundf(winds_[i].x));
            const int wy = static_cast<int>(roundf(winds_[i].y));
            if (winds_[i].kind == 0) {
                drawSpriteWithRim(gfx, wx, wy, TINY_LEAF, 4);
            } else if (winds_[i].kind == 1) {
                const uint8_t p = static_cast<uint8_t>((pose + i) % 3u);
                if (p == 0)      drawSpriteWithRim(gfx, wx, wy, BIG_LEAF_0, 10);
                else if (p == 1) drawSpriteWithRim(gfx, wx, wy, BIG_LEAF_1, 9);
                else             drawSpriteWithRim(gfx, wx, wy, BIG_LEAF_2, 8);
            } else if (winds_[i].kind == 2) {
                drawSpriteWithRim(gfx, wx, wy, UMBRELLA, 23);
            } else if (winds_[i].kind == 3) {
                if ((pose & 1u) == 0u) drawSpriteWithRim(gfx, wx, wy, PAPER_PLANE, 18);
                else                   drawSpriteWithRim(gfx, wx, wy, PAPER_PLANE_FLIP, 18);
            } else if (winds_[i].kind == 4) {
                drawSpriteWithRim(gfx, wx, wy, HAT, 25);
            } else {
                drawSpriteWithRim(gfx, wx, wy, BAG, 15);
            }
        }
    }

    // FW-11/13: loose snow chunks sliding down digit right outer edge — dial 0 only
    if (activeDial_ == 0) for (int i = 0; i < MAX_SNOW_SLIDE; ++i) {
        const SnowSlide& sl = snowSlides_[i];
        if (!sl.active) continue;
        const int sx = static_cast<int>(lroundf(sl.x));
        const int sy = static_cast<int>(lroundf(sl.y));
        if (sl.age < 0.22f) {
            gfx.fillRect(sx, sy, static_cast<int>(sl.size) + 1, 2, true);
            gfx.setPixel(sx + 1, sy + 2, true);
        } else if (sl.age < 0.65f) {
            gfx.fillRect(sx, sy, 2, 2, true);
            gfx.setPixel(sx + 2, sy - 1, true);
            gfx.setPixel(sx - 1, sy + 1, true);
        } else {
            const int spread = static_cast<int>((sl.age - 0.65f) * 12.0f);
            gfx.setPixel(sx + spread / 2, sy, true);
            gfx.setPixel(sx - 2 + spread, sy - 1, true);
            gfx.setPixel(sx + 3 + spread, sy + 2, true);
            if (sl.age > 1.0f) gfx.setPixel(sx + 1 + spread, sy + 4, true);
        }
    }
}

// ============================================================================
// V3.8.30 P1-2: Full-random jagged 2px-core lightning bolt + impact sparks.
//   Split out of the weather renderer so the bolt fires unconditionally when a
//   manual trigger arrives (weather demo off / weather cache not synced yet).
// ============================================================================
void AppClock::drawLightningBolt(GfxCanvas& gfx, uint32_t boltElMs) const {
    if (boltStartMs_ == 0 || boltElMs >= 190UL) return;

    const int bx = boltX_;
    const int endY = (empTarget_ >= 0 && empTarget_ <= 5) ? 46 : 62;
    const int pts[7][2] = {
        {bx + 3, 2}, {bx - 4, 13}, {bx + 5, 16},
        {bx - 5, 29}, {bx + 4, 32}, {bx - 4, (endY + 34) / 2}, {bx, endY}
    };
    const bool g4 = gfx.grayEnabled();
    if (g4) {
        // #FW-38B volumetric storm bolt: soft L1 glow halo + L1 forked branch + blazing L3 jagged core!
        for (int i = 0; i < 6; ++i) {
            gfx.drawLineGray(pts[i][0] - 1, pts[i][1], pts[i + 1][0] - 1, pts[i + 1][1], GfxCanvas::GRAY_1);
            gfx.drawLineGray(pts[i][0] + 2, pts[i][1], pts[i + 1][0] + 2, pts[i + 1][1], GfxCanvas::GRAY_1);
        }
        gfx.drawLineGray(pts[2][0], pts[2][1], pts[2][0] + 10, pts[2][1] + 9, GfxCanvas::GRAY_1);
        gfx.drawLineGray(pts[3][0], pts[3][1], pts[3][0] - 9,  pts[3][1] + 8, GfxCanvas::GRAY_1);
        for (int i = 0; i < 6; ++i) {
            gfx.drawLineGray(pts[i][0],     pts[i][1], pts[i + 1][0],     pts[i + 1][1], GfxCanvas::GRAY_3);
            gfx.drawLineGray(pts[i][0] + 1, pts[i][1], pts[i + 1][0] + 1, pts[i + 1][1], GfxCanvas::GRAY_3);
        }
        gfx.setPixelGray(bx - 7, endY - 2, GfxCanvas::GRAY_2); gfx.setPixelGray(bx - 4, endY - 4, GfxCanvas::GRAY_3);
        gfx.setPixelGray(bx + 5, endY - 3, GfxCanvas::GRAY_3); gfx.setPixelGray(bx + 8, endY - 1, GfxCanvas::GRAY_2);
        gfx.setPixelGray(bx - 2, endY + 1, GfxCanvas::GRAY_2); gfx.setPixelGray(bx + 2, endY + 1, GfxCanvas::GRAY_2);
        return;
    }
    for (int i = 0; i < 6; ++i) {
        gfx.drawLine(pts[i][0] - 1, pts[i][1], pts[i + 1][0] - 1, pts[i + 1][1], false);
        gfx.drawLine(pts[i][0] + 2, pts[i][1], pts[i + 1][0] + 2, pts[i + 1][1], false);
    }
    for (int i = 0; i < 6; ++i) {
        gfx.drawLine(pts[i][0],     pts[i][1], pts[i + 1][0],     pts[i + 1][1], true);
        gfx.drawLine(pts[i][0] + 1, pts[i][1], pts[i + 1][0] + 1, pts[i + 1][1], true);
    }
    gfx.setPixel(bx - 7, endY - 2, true); gfx.setPixel(bx - 4, endY - 4, true);
    gfx.setPixel(bx + 5, endY - 3, true); gfx.setPixel(bx + 8, endY - 1, true);
    gfx.setPixel(bx - 2, endY + 1, true); gfx.setPixel(bx + 2, endY + 1, true);
}

void AppClock::renderCarDeckStyle(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
                                  uint8_t effWmo, float effTemp, uint8_t effHum, uint8_t effBft,
                                  const uint8_t nextD[6], const char* ampm, bool colonOn,
                                  int shiftX, int shiftY, uint32_t tremorTick, uint32_t boltElMs, uint32_t nowMs) {
    char buf[24];
    const int ox = shiftX;
    const int oy = shiftY;

    // Subtle top-left '<' + Top car-deck header + Left tide/brightness panel
    drawSubtleLeftHint(gfx, 3 + ox, 5 + oy);

    // Top angled car-deck parallelogram tags
    gfx.drawLine(48 + ox, 2, 104 + ox, 2, true);
    gfx.drawLine(44 + ox, 11, 100 + ox, 11, true);
    gfx.drawLine(48 + ox, 2, 44 + ox, 11, true);
    gfx.drawLine(104 + ox, 2, 100 + ox, 11, true);
    gfx.drawText35(50 + ox, 4, "VFD DECK", true, 4);

    gfx.drawLine(110 + ox, 2, 162 + ox, 2, true);
    gfx.drawLine(106 + ox, 11, 158 + ox, 11, true);
    gfx.drawLine(110 + ox, 2, 106 + ox, 11, true);
    gfx.drawLine(162 + ox, 2, 158 + ox, 11, true);
    snprintf(buf, sizeof(buf), "%02u/%02u %s", snap.month, snap.day, WEEK_NAMES[snap.weekday % 7]);
    gfx.drawText35(114 + ox, 4, buf, true, 4);

    // FW-04: replace duplicated NTP badge with live indoor temp/humidity (e.g. 24.6C 41%)
    if (snap.ahtOk) {
        snprintf(buf, sizeof(buf), "%.1fC %.0f%%", snap.tempC, snap.humidityPct);
    } else {
        snprintf(buf, sizeof(buf), "--.-C --%%");
    }
    gfx.drawText35(163 + ox, 4, buf, true, 4);
    if (snap.weatherOk || cfg.weatherDemo >= 2) {
        snprintf(buf, sizeof(buf), "%s %.0fC", wmoCondEn(effWmo, snap.weatherIsDay), effTemp);
        gfx.drawText35(202 + ox, 4, buf, true, 4);
        snprintf(buf, sizeof(buf), "W%u", static_cast<unsigned>(effBft));
        gfx.drawText35(238 + ox, 4, buf, true, 4);
    }

    int tx = 0, ty = 0;
    tremorOffset(tremorTick, 10, 22, boltElMs, tx, ty);
    snprintf(buf, sizeof(buf), "TIDE %u%%", static_cast<unsigned>(snap.oceanTidePct));
    gfx.drawText35(5 + ox + tx, 21 + oy + ty, buf, true, 4);
    const int tideTilt = (static_cast<int>(snap.oceanTidePct) - 50) / 14;
    for (int ri = 0; ri < 4; ++ri) {
        const int yb = 31 + ri * 4 + oy + ty;
        const int dy = (ri - 1) * 2 - tideTilt;
        gfx.drawLine(5 + ox + tx, yb, 21 + ox + tx, yb, true);
        gfx.drawLine(21 + ox + tx, yb, 34 + ox + tx, yb - dy, true);
        gfx.drawLine(34 + ox + tx, yb - dy, 46 + ox + tx, yb - dy, true);
    }
    snprintf(buf, sizeof(buf), "BRIGHT %u", static_cast<unsigned>(snap.currentBrightness));
    gfx.drawText35(5 + ox + tx, 48 + oy + ty, buf, true, 4);
    gfx.fillRect(5 + ox + tx, 56 + oy + ty, 17, 7, true);
    gfx.drawText35(7 + ox + tx, 57 + oy + ty, "12H", false, 4);
    gfx.drawText35(26 + ox + tx, 57 + oy + ty, ampm[0] ? ampm : "24", true, 4);

    // Center-right slanted HH:MM + SS digits (per-digit tremor + EMP recovery)
    const bool tubeFxOn = (cfg.tubeFxEnabled != 0);
    const int dx0 = 64 + ox;
    const int dy0 = 17 + oy;
    const int xOffs[6] = {0, 25, 59, 84, 114, 131};
    const int yOffs[6] = {0, 0, 0, 0, 10, 10};
    const int dWs[6]   = {20, 20, 20, 20, 13, 13};
    const int dHs[6]   = {32, 32, 32, 32, 22, 22};
    const int sls[6]   = {5, 5, 5, 5, 3, 3};
    for (int i = 0; i < 6; ++i) {
        int jx = 0, jy = 0;
        tremorOffset(tremorTick, static_cast<uint8_t>(i), dx0 + xOffs[i] + dWs[i] / 2, boltElMs, jx, jy);
        const int px = dx0 + xOffs[i] + jx;
        const int py = dy0 + yOffs[i] + jy;
        bool dropOff = false, coreOnly = false;
        evalDigitTubeFx(i, tubeFxOn, boltElMs, dropOff, coreOnly);
        if (!dropOff) {
            gfx.drawSlantedDeckChar(px, py, dWs[i], dHs[i], static_cast<char>('0' + nextD[i]), sls[i], coreOnly);
        }
        const float sev = queryEmpSeverity(i, tubeFxOn, boltElMs);
        if (sev > 0.0f) {
            applyEmpGlitch(gfx, px, py, dWs[i] + sls[i], dHs[i], boltElMs, nowMs, tubeFxOn, sev);
        }
    }
    if (colonOn) {
        int cx = 0, cy = 0;
        tremorOffset(tremorTick, 6, dx0 + 51, boltElMs, cx, cy);
        bool colDrop = false, colCore = false;
        evalDigitTubeFx(6, tubeFxOn, boltElMs, colDrop, colCore);
        if (!colDrop) {
            const int csz = colCore ? 2 : 3;
            gfx.fillRect(dx0 + 51 + cx, dy0 + 9 + cy,  csz, csz, true);
            gfx.fillRect(dx0 + 49 + cx, dy0 + 21 + cy, csz, csz, true);
        }
        const float colSev = queryEmpSeverity(6, tubeFxOn, boltElMs);
        if (colSev > 0.0f) {
            applyEmpGlitch(gfx, dx0 + 48 + cx, dy0 + 8 + cy, 7, 17, boltElMs, nowMs, tubeFxOn, colSev);
        }
    }

    int rx = 0, ry = 0;
    tremorOffset(tremorTick, 11, 228, boltElMs, rx, ry);
    gfx.drawText35(216 + ox + rx, 17 + oy + ry, "SEC", true, 4);
    gfx.fillRect(236 + ox + rx, 17 + oy + ry, 15, 7, true);
    gfx.drawText35(238 + ox + rx, 18 + oy + ry, ampm[0] ? ampm : "24", false, 4);

    int bx = 0, by = 0;
    tremorOffset(tremorTick, 12, 140, boltElMs, bx, by);
    gfx.drawText35(58 + ox + bx, 57 + oy + by, "00", true, 4);
    const int litSegs = (static_cast<int>(snap.second) * 30) / 59;
    for (int s = 0; s < 30; ++s) {
        const int sx = 70 + ox + bx + s * 5;
        if (s < litSegs) gfx.fillRect(sx, 56 + oy + by, 3, 4, true);
        else             gfx.setPixel(sx + 1, 58 + oy + by, true);
    }
    gfx.drawText35(223 + ox + bx, 57 + oy + by, "60S", true, 4);
}


// ============================================================================
// FW-04 PS three-layer depth weather clock helpers (faces 0..3)
// ============================================================================
static uint8_t gClockFgMask[GfxCanvas::BANDS][GfxCanvas::W];

static void psCloudBlob(GfxCanvas& gfx, float cx, float cy, float r, bool dense, bool farLayer = false) {
    const int x0 = static_cast<int>(floorf(cx - r - 1.0f));
    const int x1 = static_cast<int>(ceilf(cx + r + 1.0f));
    const int y0 = static_cast<int>(floorf(cy - r - 1.0f));
    const int y1 = static_cast<int>(ceilf(cy + r + 1.0f));
    const float r2 = r * r;
    const bool g4 = gfx.grayEnabled();
    for (int y = y0; y <= y1; ++y) {
        if (y < 0 || y >= GfxCanvas::H) continue;
        for (int x = x0; x <= x1; ++x) {
            if (x < 0 || x >= GfxCanvas::W) continue;
            const float dx = x + 0.5f - cx;
            const float dy = y + 0.5f - cy;
            const float d2 = dx * dx + dy * dy;
            if (d2 > r2) continue;
            if (g4) {
                // #FW-38B volumetric solid cloud: far=L1, near=L1 base shadow / L2 body / L3 top sunlit rim
                uint8_t lv = GfxCanvas::GRAY_1;
                if (!farLayer) {
                    const float ny = dy / r; // -1 at top rim, +1 at base
                    const float nd = sqrtf(d2) / r;
                    if (ny < -0.58f && nd > 0.72f) lv = GfxCanvas::GRAY_3;
                    else if (ny < 0.30f)           lv = GfxCanvas::GRAY_2;
                    else                           lv = GfxCanvas::GRAY_1;
                }
                if (lv > gfx.getPixelGray(x, y)) gfx.setPixelGray(x, y, lv);
            } else {
                const bool on = dense ? (((x & 1) == 0) && ((y & 1) == 0))
                                      : (((x & 1) == 0) && ((y & 1) == 0) && ((((x >> 1) + (y >> 1)) & 1) == 0));
                if (on) gfx.setPixel(x, y, true);
            }
        }
    }
}

static void psCloudPuff(GfxCanvas& gfx, float cx, float cy, float r, bool dense, bool farLayer = false) {
    psCloudBlob(gfx, cx, cy, r, dense, farLayer);
    psCloudBlob(gfx, cx + r * 0.92f, cy + r * 0.24f, r * 0.78f, dense, farLayer);
    psCloudBlob(gfx, cx - r * 0.92f, cy + r * 0.28f, r * 0.72f, dense, farLayer);
    psCloudBlob(gfx, cx - r * 0.18f, cy - r * 0.36f, r * 0.68f, dense, farLayer);
    psCloudBlob(gfx, cx + r * 1.55f, cy + r * 0.42f, r * 0.52f, dense, farLayer);
}

// FW-09 / FW-38B: top-right QUARTER sun — 3-tier true circular halo (L1 outer / L2 inner / L3 core)
static void psQuarterSun(GfxCanvas& gfx, float cx, float cy, float r, float t) {
    const float r2 = r * r;
    const int x0 = static_cast<int>(floorf(cx - r));
    const int y1 = static_cast<int>(ceilf(cy + r));
    const bool g4 = gfx.grayEnabled();
    const float breathe = 0.5f + 0.5f * sinf(t * 1.6f);
    for (int y = 0; y <= y1 && y < GfxCanvas::H; ++y) {
        for (int x = x0; x <= 252 && x < GfxCanvas::W; ++x) {
            if (x < 0) continue;
            const float dx = x + 0.5f - cx;
            const float dy = y + 0.5f - cy;
            const float d2 = dx * dx + dy * dy;
            if (d2 > r2) continue;
            const float rr = sqrtf(d2);
            if (g4) {
                uint8_t lv = (rr < r * (0.46f + 0.04f * breathe)) ? GfxCanvas::GRAY_3
                           : ((rr < r * 0.72f) ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_1);
                if (lv > gfx.getPixelGray(x, y)) gfx.setPixelGray(x, y, lv);
            } else {
                const bool on = (rr < r * 0.62f) ? (((x & 1) == 0) && ((y & 1) == 0))
                                                 : (((x & 1) == 0) && ((y & 1) == 0) && ((((x >> 1) + (y >> 1)) & 1) == 0));
                if (on) gfx.setPixel(x, y, true);
            }
        }
    }
    // soft micro-shimmer diagonal rays from the corner
    for (int k = 0; k < 4; ++k) {
        const float ang = 2.65f - k * 0.28f + 0.03f * sinf(t * 0.9f + k);
        const int r0 = static_cast<int>(r * 1.04f);
        const int r1 = static_cast<int>(r * (1.26f + 0.16f * breathe));
        for (int rr = r0; rr <= r1; rr += (g4 ? 1 : 2)) {
            const int px = static_cast<int>(lroundf(cx + cosf(ang) * rr));
            const int py = static_cast<int>(lroundf(cy + sinf(ang) * rr));
            if (px >= 0 && px < GfxCanvas::W && py >= 0 && py < GfxCanvas::H) {
                if (g4) {
                    const uint8_t lv = (rr < (r0 + r1) / 2) ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_1;
                    if (lv > gfx.getPixelGray(px, py)) gfx.setPixelGray(px, py, lv);
                } else {
                    gfx.setPixel(px, py, true);
                }
            }
        }
    }
}

static void psDrawMoon(GfxCanvas& gfx, int cx, int cy, float r, bool blink) {
    const bool g4 = gfx.grayEnabled();
    for (int y = static_cast<int>(cy - r - 1); y <= static_cast<int>(cy + r + 1); ++y) {
        if (y < 0 || y >= GfxCanvas::H) continue;
        for (int x = static_cast<int>(cx - r - 1); x <= static_cast<int>(cx + r + 1); ++x) {
            if (x < 0 || x >= GfxCanvas::W) continue;
            const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            const float d2 = dx * dx + dy * dy;
            if (d2 > r * r) continue;
            const float cdx = x + 0.5f - (cx + r * 0.52f), cdy = y + 0.5f - (cy - r * 0.38f);
            const bool shadowed = (cdx * cdx + cdy * cdy < r * r * 0.86f);
            if (g4) {
                // #FW-38B solid L3 crescent with faint L1 earthshine on the dark disc
                const uint8_t lv = shadowed ? GfxCanvas::GRAY_1 : GfxCanvas::GRAY_3;
                if (lv > gfx.getPixelGray(x, y)) gfx.setPixelGray(x, y, lv);
            } else {
                if (!shadowed && ((x & 1) == 0) && ((y & 1) == 0)) gfx.setPixel(x, y, true);
            }
        }
    }
    if (blink) {
        const int bx = static_cast<int>(cx + r * 0.55f), by = static_cast<int>(cy - r * 0.4f);
        if (g4) {
            gfx.setPixelGray(bx, by, GfxCanvas::GRAY_3);
            gfx.setPixelGray(bx - 1, by, GfxCanvas::GRAY_2);
            gfx.setPixelGray(bx, by - 1, GfxCanvas::GRAY_2);
        } else {
            gfx.setPixel(bx, by, true); gfx.setPixel(bx - 1, by, true); gfx.setPixel(bx, by - 1, true);
        }
    }
}

// FW-11 / FW-38B: horizontal silky fog ribbons (solid L1 feathered bands in 4-gray mode, sparse wisps in 1-bit)
static void psFogWisp(GfxCanvas& gfx, float cx, float cy, float len, float t, uint8_t seed, bool clampBottom) {
    const float half = len * 0.5f;
    const int xStart = static_cast<int>(floorf(cx - half));
    const int xEnd = static_cast<int>(ceilf(cx + half));
    const float wavePhase = static_cast<float>(seed) * 1.37f + t * 0.35f;
    const bool g4 = gfx.grayEnabled();
    for (int x = xStart; x <= xEnd; ++x) {
        if (x < 0 || x >= GfxCanvas::W) continue;
        const float u = (static_cast<float>(x) - cx) / half;
        if (u <= -1.0f || u >= 1.0f) continue;
        const float env = sqrtf(fmaxf(0.0f, 1.0f - u * u));
        if (env < 0.08f) continue;
        if (g4) {
            const float wav = sinf((static_cast<float>(x) + static_cast<float>(seed) * 17.0f) * 0.09f + wavePhase) * 1.0f;
            const int midY = static_cast<int>(lroundf(cy + wav));
            const int thick = (env > 0.65f) ? 3 : ((env > 0.30f) ? 2 : 1);
            const int y0 = midY - (thick / 2);
            for (int k = 0; k < thick; ++k) {
                int y = y0 + k;
                if (y < 0 || y >= GfxCanvas::H) continue;
                if (clampBottom && y > 54) continue;
                if (GfxCanvas::GRAY_1 > gfx.getPixelGray(x, y)) gfx.setPixelGray(x, y, GfxCanvas::GRAY_1);
            }
            continue;
        }
        const int phase = (x + static_cast<int>(seed) * 13) % 5;
        bool dash = (phase == 0);
        if (phase == 1 && env > 0.55f && ((x + static_cast<int>(seed)) % 3 == 0)) dash = true;
        if (!dash) continue;
        const uint32_t hs = (static_cast<uint32_t>(x) * 2654435761u + static_cast<uint32_t>(seed) * 97u + 13u) >> 16;
        if (env < 0.38f && (hs % 3u) != 0u) continue;
        if (env < 0.20f && (hs % 2u) != 0u) continue;
        const float wav = sinf((static_cast<float>(x) + static_cast<float>(seed) * 17.0f) * 0.16f + wavePhase) * 1.15f;
        int rowOff = 0;
        if (env > 0.45f) {
            const uint32_t hr = (hs >> 8) % 5u;
            if (hr == 0u) rowOff = -1;
            else if (hr == 1u) rowOff = 1;
        }
        int y = static_cast<int>(lroundf(cy + wav + static_cast<float>(rowOff)));
        if (y < 0 || y >= GfxCanvas::H) continue;
        if (clampBottom && y > 54) y = 54;
        gfx.setPixel(x, y, true);
        if (phase == 0 && env > 0.68f && ((hs >> 12) % 4u) == 0u) {
            const int x2 = x + 1;
            if (x2 >= 0 && x2 < GfxCanvas::W && (!clampBottom || y <= 54)) gfx.setPixel(x2, y, true);
        }
    }
}

void AppClock::buildHeroLayout(const uint8_t digits[6], int shiftX, int shiftY, HeroLayout& out) const {
    out.height = 46;
    out.y = 7 + shiftY;
    const int gap = M3eKit::heroMetrics(46).gap;
    auto adv = [](uint8_t d) {
        return M3eKit::heroAdvance(static_cast<char>('0' + d), 46);
    };
    int x = 78 + shiftX;
    out.boxX[0] = x; out.boxW[0] = adv(digits[0]); x += out.boxW[0] + gap;
    out.boxX[1] = x; out.boxW[1] = adv(digits[1]); x += out.boxW[1] + gap;
    out.colonX = x;
    out.colonW = M3eKit::heroAdvance(':', 46);
    x += out.colonW + gap;
    out.boxX[2] = x; out.boxW[2] = adv(digits[2]); x += out.boxW[2] + gap;
    out.boxX[3] = x; out.boxW[3] = adv(digits[3]); x += out.boxW[3];
    out.timeEnd = x - 1;
    const int smGap = M3eKit::heroMetrics(20).gap;
    int sx = out.timeEnd + 8;
    out.secX = sx;
    out.secY = (tempBadgeDial_ ? 24 : 33) + shiftY;   // bottom-aligned with HH:MM (y=7..52)
    out.secW[0] = M3eKit::heroAdvance(static_cast<char>('0' + digits[4]), 20);
    sx += out.secW[0] + smGap;
    out.secW[1] = M3eKit::heroAdvance(static_cast<char>('0' + digits[5]), 20);
}

int AppClock::resolveHeroBoltTarget(const HeroLayout& L, int bx) {
    struct Cand { int t; int x0; int x1; float cx; };
    Cand c[8];
    int n = 0;
    for (int i = 0; i < 4; ++i) {
        c[n].t = i;
        c[n].x0 = L.boxX[i];
        c[n].x1 = L.boxX[i] + L.boxW[i] - 1;
        c[n].cx = L.boxX[i] + L.boxW[i] * 0.5f;
        ++n;
    }
    c[n].t = 6;
    c[n].x0 = L.colonX;
    c[n].x1 = L.colonX + L.colonW - 1;
    c[n].cx = L.colonX + L.colonW * 0.5f;
    ++n;
    int sx = L.secX;
    for (int i = 0; i < 2; ++i) {
        c[n].t = 4 + i;
        c[n].x0 = sx;
        c[n].x1 = sx + L.secW[i] - 1;
        c[n].cx = sx + L.secW[i] * 0.5f;
        ++n;
        sx += L.secW[i] + M3eKit::heroMetrics(20).gap;
    }
    if (bx <= 64) return 7;
    for (int i = 0; i < n; ++i) {
        if (bx >= c[i].x0 && bx <= c[i].x1) return c[i].t;
    }
    if (bx < 78) return 7;
    int best = -1;
    float bd = 1e9f;
    for (int i = 0; i < n; ++i) {
        const float d = fabsf(static_cast<float>(bx) - c[i].cx);
        if (d < bd) { bd = d; best = c[i].t; }
    }
    return best;
}

// FW-11: spawn a loose 2-3px snow chunk at the leeward (right) roof edge.
void AppClock::spawnSnowSlide(uint8_t idx) {
    if (idx >= 4 || !snowSupportValid_[idx]) return;
    SnowSlide& sl = snowSlides_[snowSlideCursor_];
    snowSlideCursor_ = static_cast<uint8_t>((snowSlideCursor_ + 1) % MAX_SNOW_SLIDE);
    sl.x = static_cast<float>(snowSpanR_[idx] + 1);
    const float roofY = (snowEdgeY_[idx] > 0) ? static_cast<float>(snowEdgeY_[idx] - 1) : 3.0f;
    sl.y = fmaxf(0.0f, roofY);
    sl.vx = 10.0f + rand01(rng_) * 8.0f;
    sl.vy = 12.0f + rand01(rng_) * 10.0f;
    sl.age = 0.0f;
    sl.size = static_cast<uint8_t>(2 + ((xorshift32(rng_) & 1u) ? 1 : 0));
    sl.active = true;
}

// FW-11: true pixel-level roof probe of the 4 real 46px glyphs (Layer 2 only, never backdrop dots).
// Scans each column y = L.y .. L.y+4, records topY per column and the supported span [spanL, spanR].
void AppClock::probeSnowRoof(const HeroLayout& L, const uint8_t digits[4]) {
    GfxCanvas tmp(gClockFgMask);
    tmp.clear(false);
    for (int i = 0; i < 4; ++i) {
        M3eKit::drawHeroGlyph(tmp, static_cast<char>('0' + digits[i]), L.boxX[i], L.y, L.height, true, false);
    }
    const int yLo = max(0, L.y);
    const int yHi = min(GfxCanvas::H - 1, L.y + 4);
    for (int i = 0; i < 4; ++i) {
        int bw = L.boxW[i];
        if (bw > 32) bw = 32;
        if (bw < 1) bw = 1;
        for (int c = 0; c < 32; ++c) snowTopY_[i][c] = -1;
        int first = -1, last = -1;
        for (int c = 0; c < bw; ++c) {
            int top = -1;
            for (int y = yLo; y <= yHi; ++y) {
                if (tmp.getPixel(L.boxX[i] + c, y)) { top = y; break; }
            }
            snowTopY_[i][c] = static_cast<int8_t>(top);
            if (top >= 0) {
                if (first < 0) first = c;
                last = c;
            }
        }
        if (first >= 0 && last >= first) {
            snowSpanL_[i] = static_cast<int16_t>(L.boxX[i] + first);
            snowSpanR_[i] = static_cast<int16_t>(L.boxX[i] + last);
            const int edgeCol = (last < 32) ? last : 31;
            int edgeY = snowTopY_[i][edgeCol];
            if (edgeY < 0) edgeY = L.y;
            snowEdgeY_[i] = static_cast<int16_t>(edgeY);
            snowSupportValid_[i] = true;
        } else {
            snowSupportValid_[i] = false;
            snowSpanL_[i] = static_cast<int16_t>(L.boxX[i]);
            snowSpanR_[i] = static_cast<int16_t>(L.boxX[i] + bw - 1);
            snowEdgeY_[i] = static_cast<int16_t>(L.y);
        }
    }
    tmp.clear(false); // get ready for Layer-1 foreground mask later this frame
}

void AppClock::compositeFgWithMoat(GfxCanvas& gfx, const uint8_t mask[GfxCanvas::BANDS][GfxCanvas::W]) {
    // #FW-44B: strictly NON-DESTRUCTIVE max/OR blend in BOTH 4-GRAY and 1-BIT modes!
    // Never carve 3x3 black moat holes into already-rendered HH:MM hero digits!
    if (gfx.grayEnabled()) {
        for (int band = 0; band < GfxCanvas::BANDS; ++band) {
            for (int x = 0; x < GfxCanvas::W; ++x) {
                const uint8_t v = mask[band][x];
                if (!v) continue;
                for (int b = 0; b < 8; ++b) {
                    if (!(v & (0x80u >> b))) continue;
                    const int y = band * 8 + b;
                    if (y < GfxCanvas::H && GfxCanvas::GRAY_3 > gfx.getPixelGray(x, y)) {
                        gfx.setPixelGray(x, y, GfxCanvas::GRAY_3);
                    }
                }
            }
        }
        return;
    }
    for (int band = 0; band < GfxCanvas::BANDS; ++band) {
        for (int x = 0; x < GfxCanvas::W; ++x) {
            const uint8_t v = mask[band][x];
            if (!v) continue;
            for (int b = 0; b < 8; ++b) {
                if (!(v & (0x80u >> b))) continue;
                const int y = band * 8 + b;
                if (y < GfxCanvas::H) gfx.setPixel(x, y, true);
            }
        }
    }
}

void AppClock::drawPsBackdrop(GfxCanvas& gfx, uint8_t effWmo, bool effDay, uint8_t effBft, uint32_t nowMs) {
    (void)effBft;
    const float t = nowMs * 0.001f;
    const float blend = constrain(wxBlend_, 0.08f, 1.0f);
    const bool clear = (effWmo == 0);
    const bool partly = (effWmo == 1 || effWmo == 2);
    const bool overcast = (effWmo == 3);
    const bool fog = (effWmo == 45 || effWmo == 48);

    // Layer 3 sun/moon only for clear / partly; overcast/rain/snow/storm/fog hide them 100%
    if (clear || partly) {
        if (effDay) psQuarterSun(gfx, 252.0f, 0.0f, clear ? 27.0f : 23.0f, t);
        else psDrawMoon(gfx, 238, 11, clear ? 11.0f : 9.0f, ((static_cast<int>(t * 4.0f) & 1) == 0));
    }

    if (partly) {
        // 2-3 bigger fluffy puffy clouds slowly drifting and lightly occluding the corner sun
        const int n = (blend > 0.55f) ? 3 : ((blend > 0.25f) ? 2 : 1);
        const float drift = fmodf(simSec_ * (1.4f + static_cast<float>(effBft) * 0.55f), 320.0f);
        static const float OFF[3] = {20.0f, 165.0f, 120.0f};
        static const float CY[3]  = {9.5f, 8.5f, 3.5f};
        static const float RR[3]  = {15.0f, 14.0f, 11.0f};
        for (int i = 0; i < n; ++i) {
            const float cx = fmodf(static_cast<float>(i) * 90.0f + drift + OFF[i], 300.0f) - 20.0f;
            psCloudPuff(gfx, cx, CY[i], RR[i], true, i == 0);
        }
    } else if (overcast) {
        const int total = 8;
        const int cnt = max(2, static_cast<int>(ceilf(static_cast<float>(total) * blend)));
        const float drift = fmodf(simSec_ * (1.4f + static_cast<float>(effBft) * 0.55f), 320.0f);
        for (int i = 0; i < cnt; ++i) {
            const float cx = fmodf(static_cast<float>(i) * 38.0f + drift + ((i & 1) ? 12.0f : 0.0f), 300.0f) - 20.0f;
            const float cy = 3.0f + static_cast<float>(i % 3) * 2.6f;
            const float rr = 12.5f + static_cast<float>(i % 4) * 2.0f;
            psCloudPuff(gfx, cx, cy, rr, true, (i & 1) == 0);
        }
    } else if (fog) {
        // FW-11: 3-4 horizontal silky fog wisps; ZERO cumulus, ZERO solid bands/blocks.
        // Upper y~4..13, middle y~24..34, bottom y~47..54 (strictly <=54, never touches Y=58 track).
        struct FogWispDef { float cy, len, speed, baseX; uint8_t seed; bool clampBottom; };
        static const FogWispDef WISPS[4] = {
            { 7.4f, 124.0f,  2.4f,  68.0f, 1, false },   // upper long wisp
            {10.6f,  74.0f, -1.7f, 196.0f, 2, false },   // upper short wisp (opposite drift)
            {28.8f, 108.0f,  3.1f,  46.0f, 3, false },   // middle wisp
            {49.8f, 136.0f, -2.6f, 164.0f, 4, true  }    // bottom wisp: clamped y <= 54
        };
        const int cnt = (blend > 0.62f) ? 4 : ((blend > 0.34f) ? 3 : 2);
        for (int i = 0; i < cnt; ++i) {
            const float raw = WISPS[i].baseX + simSec_ * WISPS[i].speed;
            const float cx = fmodf(fmodf(raw, 310.0f) + 310.0f, 310.0f) - 16.0f + WISPS[i].len * 0.5f - 60.0f;
            psFogWisp(gfx, cx, WISPS[i].cy, WISPS[i].len, simSec_, WISPS[i].seed, WISPS[i].clampBottom);
        }
    } else if (!clear) {
        // Rain / snow / sleet / thunder: 6-7 thick overlapping cloud layers, sun/moon hidden
        const int total = (effWmo >= 95) ? 7 : 6;
        const int cnt = max(2, static_cast<int>(ceilf(static_cast<float>(total) * blend)));
        const float drift = fmodf(simSec_ * (1.6f + static_cast<float>(effBft) * 0.60f), 320.0f);
        for (int i = 0; i < cnt; ++i) {
            const float cx = fmodf(static_cast<float>(i) * 42.0f + drift + ((i & 1) ? 10.0f : 0.0f), 310.0f) - 25.0f;
            const float cy = 3.2f + static_cast<float>(i % 3) * 2.4f;
            const float rr = 13.0f + static_cast<float>(i % 4) * 2.1f;
            psCloudPuff(gfx, cx, cy, rr, true);
        }
    }

    if (cloudFlashStartMs_ != 0 && effWmo >= 95) {
        const uint32_t fel = nowMs - cloudFlashStartMs_;
        if (fel < 250UL && (fel < 50UL || (fel >= 95UL && fel < 145UL))) {
            const bool g4 = gfx.grayEnabled();
            for (int k = 0; k < 2; ++k) {
                const int cx = ((k == 0 ? 92 : 176) + static_cast<int>(cloudPhaseA_ * 0.35f) + k * 37) % 210 + 18;
                if (g4) {
                    gfx.fillRoundRectGray(cx - 9, 7, 19, 7, 3, GfxCanvas::GRAY_1);
                    gfx.fillRoundRectGray(cx - 7, 8, 15, 5, 2, GfxCanvas::GRAY_2);
                } else {
                    gfx.fillRoundRect(cx - 9, 7, 19, 7, 3, false);
                    gfx.fillRoundRect(cx - 7, 8, 15, 5, 2, true);
                    gfx.setPixel(cx - 11, 9, true); gfx.setPixel(cx + 10, 8, true);
                    gfx.setPixel(cx - 10, 11, true); gfx.setPixel(cx + 11, 10, true);
                }
            }
        }
    }

    if (!effDay && (clear || partly)) {
        static const int STARS[10][2] = {
            {198, 17}, {210, 26}, {248, 5}, {216, 55}, {202, 57},
            {247, 54}, {228, 23}, {235, 56}, {168, 8}, {124, 6}
        };
        const bool g4 = gfx.grayEnabled();
        const int step = static_cast<int>(t * 2.5f);
        for (int i = 0; i < 10; ++i) {
            if (g4) {
                const int ph = (step + i * 2) % 4;
                const uint8_t lv = (ph == 0) ? GfxCanvas::GRAY_1 : ((ph == 2) ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_2);
                gfx.setPixelGray(STARS[i][0], STARS[i][1], lv);
            } else {
                if (((step + i * 3) % 5) == 0) continue;
                gfx.setPixel(STARS[i][0], STARS[i][1], true);
            }
        }
        if ((step & 1) == 0) {
            const int sx = 214, sy = 24;
            if (g4) {
                gfx.setPixelGray(sx, sy, GfxCanvas::GRAY_3);
                gfx.setPixelGray(sx - 1, sy, GfxCanvas::GRAY_1); gfx.setPixelGray(sx + 1, sy, GfxCanvas::GRAY_1);
                gfx.setPixelGray(sx, sy - 1, GfxCanvas::GRAY_1); gfx.setPixelGray(sx, sy + 1, GfxCanvas::GRAY_1);
            } else {
                gfx.setPixel(sx, sy, true); gfx.setPixel(sx - 1, sy, true); gfx.setPixel(sx + 1, sy, true);
                gfx.setPixel(sx, sy - 1, true); gfx.setPixel(sx, sy + 1, true);
            }
        }
        const float cyc = fmodf(t + 3.0f, 34.0f);
        if (cyc < 0.5f) {
            const float p = cyc / 0.5f;
            const int mx = 214 + static_cast<int>(p * 26.0f);
            const int my = 3 + static_cast<int>(p * 12.0f);
            for (int k = 0; k < 7; ++k) {
                const int px = mx - k * 2;
                const int py = my - (k * 2) / 2;
                if (px >= 0 && px < GfxCanvas::W && py >= 0 && py < GfxCanvas::H) {
                    if (g4) gfx.setPixelGray(px, py, (k == 0) ? GfxCanvas::GRAY_3 : ((k < 3) ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_1));
                    else    gfx.setPixel(px, py, true);
                }
            }
        }
    }
}

void AppClock::renderPsClock(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
                             uint8_t effWmo, bool effDay, float effTemp, uint8_t effHum, uint8_t effBft,
                             const uint8_t nextD[6], const float prog[6], bool colonOn, const char* ampm,
                             bool mode12h, bool hasWx, bool fxEnabled,
                             uint32_t tremorTick, uint32_t boltElMs, uint32_t nowMs,
                             int shiftX, int shiftY, bool tubeFxOn) {
    const bool zh = (cfg.language == 1);
    HeroLayout L;
    buildHeroLayout(nextD, shiftX, shiftY, L);
    if (boltStartMs_ != 0 && boltElMs < 1850UL) {
        empTarget_ = static_cast<int8_t>(resolveHeroBoltTarget(L, boltX_));
    }

    // ---- Layer 3 (background): slow sparse dot-matrix / silky fog wisps / sun/moon ----
    if (snap.minute != lastMinuteSeen_) {
        const bool firstSeen = (lastMinuteSeen_ == 0xFFFF);
        lastMinuteSeen_ = snap.minute;
        if (firstSeen) {
            for (int i = 0; i < 4; ++i) snowCap_[i] = 0.0f;
            snowTrackCap_ = 0.0f;
        } else {
            // FW-11: minute rollover: roof snow chunks immediately slide off, roof pile thins to 45%.
            for (int i = 0; i < 4; ++i) {
                if (snowCap_[i] > 0.25f) {
                    spawnSnowSlide(static_cast<uint8_t>(i));
                }
                snowCap_[i] *= 0.45f;
            }
            snowTrackCap_ *= 0.6f;
        }
    }
    if (fxEnabled) drawPsBackdrop(gfx, effWmo, effDay, effBft, nowMs);

    // ---- Layer 2 (subject): 46px hero HH:MM + 20px seconds + M3 gap 60s track ----
    for (int i = 0; i < 4; ++i) {
        int jx = 0, jy = 0;
        tremorOffset(tremorTick, static_cast<uint8_t>(i),
                     L.boxX[i] + L.boxW[i] / 2, boltElMs, jx, jy);
        const int bx = L.boxX[i] + jx;
        const int by = L.y + jy;
        const int w = L.boxW[i];
        const int h = L.height;
        if (i == 3) agingDigitRect_ = { static_cast<int16_t>(bx), static_cast<int16_t>(by), static_cast<int16_t>(bx + w - 1), static_cast<int16_t>(by + h - 1) };
        bool drop = false, core = false;
        evalDigitTubeFx(i, tubeFxOn, boltElMs, drop, core);
        if (drop) {
            // #FW-46: Skip drawing struck digit completely so clouds & rain behind stay 100% intact!
        } else if (core) {
            // #FW-46: Non-destructive isolated single-digit inner neon filament skeleton (ZERO L0 cloud carving!)
            GfxCanvas sg(gClockFgMask);
            sg.clear(false);
            M3eKit::drawHeroGlyph(sg, static_cast<char>('0' + curDigits_[i]), bx, by, h, true, false);
            const int x0 = (bx < 0) ? 0 : bx;
            const int y0 = (by < 0) ? 0 : by;
            const int x1 = (bx + w > GfxCanvas::W) ? GfxCanvas::W : (bx + w);
            const int y1 = (by + h > GfxCanvas::H) ? GfxCanvas::H : (by + h);
            const bool isArcFlash = (boltStartMs_ != 0 && boltElMs < 90UL && ((nowMs / 24UL) & 1UL));
            const int arcShift = (boltStartMs_ != 0 && boltElMs < 140UL) ? (((nowMs / 32UL) & 1UL) ? 1 : -1) : 0;
            for (int py = y0; py < y1; ++py) {
                for (int px = x0; px < x1; ++px) {
                    if (!sg.getPixel(px, py)) continue;
                    // Distance-to-background check (dist>=3 inner filament for 46px hero!)
                    bool inner3 = true;
                    for (int dy = -2; dy <= 2 && inner3; ++dy) {
                        for (int dx = -2; dx <= 2; ++dx) {
                            const int qx = px + dx, qy = py + dy;
                            if (qx < 0 || qx >= GfxCanvas::W || qy < 0 || qy >= GfxCanvas::H || !sg.getPixel(qx, qy)) {
                                inner3 = false;
                                break;
                            }
                        }
                    }
                    if (!inner3) continue;
                    const int dxOut = px + (isArcFlash ? arcShift : 0);
                    if (dxOut >= 0 && dxOut < GfxCanvas::W) {
                        if (gfx.grayEnabled()) gfx.setPixelGray(dxOut, py, isArcFlash ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_1);
                        else                   gfx.setPixel(dxOut, py, true);
                    }
                }
            }
        } else if (prog[i] < 1.0f && prevDigits_[i] != curDigits_[i]) {
            gfx.fillRect(bx, by, w, h, false);
            float p = prog[i];
            if (p < 0.0f) p = 0.0f;
            if (p > 1.0f) p = 1.0f;
            const float c1 = 1.70158f;          // spatial spring overshoot ease-out-back
            const float c3 = c1 + 1.0f;
            const float q = p - 1.0f;
            const float e = 1.0f + c3 * q * q * q + c1 * q * q;
            const int offPrev = static_cast<int>(lroundf(e * static_cast<float>(h)));
            const int offCur = offPrev - h;
            M3eKit::drawHeroGlyph(gfx, static_cast<char>('0' + prevDigits_[i]),
                                  bx, by + offPrev, h, true, false, by, by + h);
            M3eKit::drawHeroGlyph(gfx, static_cast<char>('0' + curDigits_[i]),
                                  bx, by + offCur, h, true, false, by, by + h);
        } else {
            M3eKit::drawHeroGlyph(gfx, static_cast<char>('0' + curDigits_[i]),
                                  bx, by, h, true, true);
        }
        if (!tubeFxOn) {
            const float sev = queryEmpSeverity(i, false, boltElMs);
            if (sev > 0.0f) applyEmpGlitch(gfx, bx, by, w, h, boltElMs, nowMs, false, sev);
        }
    }

    // FW-11: probe real 46px glyph roof support immediately after Layer-2 digits are drawn
    if (fxEnabled && hasWx && (effWmo == 75 || effWmo == 86)) {
        probeSnowRoof(L, nextD);
    }

    // Blinking colon (thick round dots with 1px black halo)
    {
        int jx = 0, jy = 0;
        tremorOffset(tremorTick, 6, L.colonX + L.colonW / 2, boltElMs, jx, jy);
        const int bx = L.colonX + jx;
        const int by = L.y + jy;
        const int w = L.colonW;
        const int h = L.height;
        bool drop = false, core = false;
        evalDigitTubeFx(6, tubeFxOn, boltElMs, drop, core);
        if (drop) {
            // #FW-46: Skip colon cleanly without carving a black hole into clouds behind!
        } else if (colonOn) {
            const float xc = bx + w * 0.5f;
            const float rc = core ? 2.0f : 4.4f;
            const float y1 = by + h * 0.32f;
            const float y2 = by + h * 0.70f;
            if (!core) {
                M3eKit::drawCircleFill(gfx, xc, y1, rc + 1.2f, false);
                M3eKit::drawCircleFill(gfx, xc, y2, rc + 1.2f, false);
            }
            M3eKit::drawCircleFill(gfx, xc, y1, rc, true);
            M3eKit::drawCircleFill(gfx, xc, y2, rc, true);
        }
        if (!tubeFxOn) {
            const float sev = queryEmpSeverity(6, false, boltElMs);
            if (sev > 0.0f) applyEmpGlitch(gfx, bx, by, w, h, boltElMs, nowMs, false, sev);
        }
    }

    // 20px spring seconds + per-digit EMP recovery
    {
        const int smGap = M3eKit::heroMetrics(20).gap;
        int sx = L.secX;                 // already includes burn-in shiftX
        for (int i = 0; i < 2; ++i) {
            const int idx = 4 + i;
            const int w = L.secW[i];
            const int h = 20;
            int jx = 0, jy = 0;
            tremorOffset(tremorTick, static_cast<uint8_t>(idx), sx + w / 2, boltElMs, jx, jy);
            const int bx = sx + jx;
            const int by = L.secY + jy;
            bool drop = false, core = false;
            evalDigitTubeFx(idx, tubeFxOn, boltElMs, drop, core);
            if (drop) {
                // #FW-46: Skip drawing seconds digit cleanly without black rectangle hole
            } else if (core) {
                GfxCanvas sg(gClockFgMask); sg.clear(false);
                M3eKit::drawHeroGlyph(sg, static_cast<char>('0' + curDigits_[idx]), bx, by, h, true, false);
                const int x0 = (bx < 0) ? 0 : bx;
                const int y0 = (by < 0) ? 0 : by;
                const int x1 = (bx + w > GfxCanvas::W) ? GfxCanvas::W : (bx + w);
                const int y1 = (by + h > GfxCanvas::H) ? GfxCanvas::H : (by + h);
                for (int py = y0; py < y1; ++py) {
                    for (int px = x0; px < x1; ++px) {
                        if (!sg.getPixel(px, py)) continue;
                        // Keep inner filament pixels (dist>=2 for 20px seconds)
                        bool inner2 = (px > 0 && px + 1 < GfxCanvas::W && py > 0 && py + 1 < GfxCanvas::H &&
                                       sg.getPixel(px - 1, py) && sg.getPixel(px + 1, py) &&
                                       sg.getPixel(px, py - 1) && sg.getPixel(px, py + 1));
                        if (!inner2) continue;
                        if (gfx.grayEnabled()) gfx.setPixelGray(px, py, GfxCanvas::GRAY_1);
                        else                   gfx.setPixel(px, py, true);
                    }
                }
            } else if (prog[idx] < 1.0f && prevDigits_[idx] != curDigits_[idx]) {
                gfx.fillRect(bx, by, w, h, false);
                float p = prog[idx];
                if (p < 0.0f) p = 0.0f;
                if (p > 1.0f) p = 1.0f;
                const float c1 = 1.70158f;          // spatial spring overshoot ease-out-back
            const float c3 = c1 + 1.0f;
            const float q = p - 1.0f;
            const float e = 1.0f + c3 * q * q * q + c1 * q * q;
                const int offPrev = static_cast<int>(lroundf(e * static_cast<float>(h)));
                const int offCur = offPrev - h;
                if (gfx.grayEnabled()) {
                    GfxCanvas sg(gClockFgMask); sg.clear(false);
                    M3eKit::drawHeroGlyph(sg, static_cast<char>('0' + prevDigits_[idx]),
                                          bx, by + offPrev, h, true, false, by, by + h);
                    M3eKit::drawHeroGlyph(sg, static_cast<char>('0' + curDigits_[idx]),
                                          bx, by + offCur, h, true, false, by, by + h);
                    for (int sy = by; sy < by + h; ++sy)
                        for (int px = bx; px < bx + w; ++px)
                            if (sg.getPixel(px, sy)) gfx.setPixelGray(px, sy, GfxCanvas::GRAY_2);
                } else {
                    M3eKit::drawHeroGlyph(gfx, static_cast<char>('0' + prevDigits_[idx]),
                                          bx, by + offPrev, h, true, false, by, by + h);
                    M3eKit::drawHeroGlyph(gfx, static_cast<char>('0' + curDigits_[idx]),
                                          bx, by + offCur, h, true, false, by, by + h);
                }
            } else {
                if (gfx.grayEnabled()) {
                    GfxCanvas sg(gClockFgMask); sg.clear(false);
                    M3eKit::drawHeroGlyph(sg, static_cast<char>('0' + curDigits_[idx]),
                                          bx, by, h, true, false);
                    for (int sy = by - 1; sy <= by + h; ++sy)
                        for (int px = bx - 1; px <= bx + w; ++px)
                            if (sg.getPixel(px, sy)) gfx.setPixelGray(px, sy, GfxCanvas::GRAY_2);
                } else {
                    M3eKit::drawHeroGlyph(gfx, static_cast<char>('0' + curDigits_[idx]),
                                          bx, by, h, true, true);
                }
            }
            if (!tubeFxOn) {
                const float sev = queryEmpSeverity(idx, false, boltElMs);
                if (sev > 0.0f) applyEmpGlitch(gfx, bx, by, w, h, boltElMs, nowMs, false, sev);
            }
            sx += w + smGap;
        }
    }

    // FW-13 P1: 12H AM/PM moved above the 20px seconds (y=17), never touches seconds bottom-right
    if (mode12h && ampm && ampm[0]) {
        if (gfx.grayEnabled()) {
            const int aw = gfx.measureText35Width(ampm, 4);
            gfx.drawText35Gray(249 + shiftX - aw, 17 + shiftY, ampm, GfxCanvas::GRAY_2, 4);
        } else {
            M3eKit::drawText35RightHalo(gfx, ampm, 249 + shiftX, 17 + shiftY, true, 4);
        }
    }

    // Small DND mute mark near the 20px seconds (top-right of stage)
    if (cfg.dnd_mute) {
        const int mx = 247 + shiftX;
        const int my = 34 + shiftY;
        for (int k = 0; k < 5; ++k) {
            gfx.setPixel(mx + k, my + k, true);
            gfx.setPixel(mx + 4 - k, my + k, true);
        }
    }

    // #FW-40 M3E 1/3: bottom gap track removed so full 253x63 sky showcases 4-level volumetric weather!

    // FW-11: pixel-supported asymmetric wind-blown snow pile (only above real glyph roof columns)
    if (fxEnabled && hasWx && (effWmo == 75 || effWmo == 86)) {
        const float windNorm = (effBft <= 1) ? 0.0f : fminf(1.0f, (static_cast<float>(effBft) - 1.0f) / 6.0f);
        for (int i = 0; i < 4; ++i) {
            const float cap = snowCap_[i];
            if (cap < 0.35f || !snowSupportValid_[i]) continue;
            const int sL = snowSpanL_[i];
            const int sR = snowSpanR_[i];
            const int spanW = sR - sL + 1;
            if (spanW < 2) continue;
            // No wind: symmetric rounded mound. Wind L->R: peak leans right (gentle windward / higher lee dome).
            const float peakT = 0.5f + 0.26f * windNorm;
            for (int x = sL; x <= sR; ++x) {
                const int col = x - L.boxX[i];
                if (col < 0 || col >= 32) continue;
                const int topY = snowTopY_[i][col];
                if (topY < 0) continue; // no real glyph roof support here -> never float air snow
                const float t = static_cast<float>(x - sL) / static_cast<float>(spanW - 1);
                float shape;
                if (t <= peakT) {
                    const float f = t / peakT;
                    shape = f * (2.0f - f);          // gentle windward slope
                } else {
                    const float f = (1.0f - t) / max(0.05f, 1.0f - peakT);
                    shape = sqrtf(fmaxf(0.0f, 2.0f * f - f * f)); // rounded lee dome
                }
                const uint32_t hs = (static_cast<uint32_t>(x) * 2654435761u + static_cast<uint32_t>(i) * 40503u + 17u) >> 12;
                const float jitter = (static_cast<float>(hs & 15u) / 15.0f - 0.5f) * 0.35f;
                int hpx = static_cast<int>(lroundf(cap * shape + ((cap > 1.1f) ? jitter : 0.0f)));
                if (hpx < 1 && cap >= 0.45f && shape > 0.24f) hpx = 1;
                if (hpx > 4) hpx = 4;
                if (hpx < 1) continue;
                for (int k = 1; k <= hpx; ++k) {
                    const int py = topY - k;
                    if (py < 0) break;
                    if (gfx.grayEnabled()) gfx.setPixelGray(x, py, (k == hpx) ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_2);
                    else                   gfx.setPixel(x, py, true);
                }
            }
        }
        if (snowTrackCap_ >= 0.35f) {
            const int mh = (snowTrackCap_ >= 0.95f) ? 2 : 1;
            static const int16_t MOUND_C[3] = {52, 128, 198};
            static const int16_t MOUND_W[3] = {18, 12, 22};
            for (int m = 0; m < 3; ++m) {
                const int cx = MOUND_C[m] + static_cast<int>(lroundf(2.0f * sinf(simSec_ * 0.35f + m * 1.7f)));
                const int w = MOUND_W[m];
                const int x0 = cx - w / 2;
                const int x1 = cx + w / 2;
                for (int x = x0; x <= x1; ++x) {
                    const int xx = x + shiftX;
                    if (xx < 4 || xx > 248) continue;
                    const float u = static_cast<float>(x - cx) / (static_cast<float>(w) * 0.5f);
                    if (fabsf(u) > 1.0f) continue;
                    const float prof = sqrtf(fmaxf(0.0f, 1.0f - u * u));
                    const int hh = (mh >= 2 && prof > 0.62f) ? 2 : ((prof > 0.12f) ? 1 : 0);
                    for (int k = 0; k < hh; ++k) {
                        const int yy = 61 - k + shiftY;
                        if (yy >= 0 && yy < 63) {
                            if (gfx.grayEnabled()) gfx.setPixelGray(xx, yy, (k == hh - 1) ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_2);
                            else                   gfx.setPixel(xx, yy, true);
                        }
                    }
                }
            }
        }
    }

    // FW-09: minimal temp micro-badge dial (right of 46px digits, under shifted 20px seconds, 1px black halo)
    if (tempBadgeDial_ && hasWx) {
        char tb[32];
        if (zh) snprintf(tb, sizeof(tb), "%d°%s", static_cast<int>(lroundf(effTemp)), wmoCondCn(effWmo));
        else    snprintf(tb, sizeof(tb), "%d°%s", static_cast<int>(lroundf(effTemp)), wmoCondEn(effWmo, effDay));
        int bw = gfx.measureTextMix(tb);
        if (bw > 36) {
            snprintf(tb, sizeof(tb), "%d°", static_cast<int>(lroundf(effTemp)));
            bw = gfx.measureTextMix(tb);
        }
        int tx = 250 - bw;
        if (tx < 214) tx = 214;
        gfx.drawTextMixHalo(tx, 47, tb);
    }

    // ---- Layer 1 (foreground): dynamic rain/snow/wind particles (strictly non-destructive max blend!) ----
    if (fxEnabled && hasWx) {
        drawWeatherParticles(gfx, effWmo, effBft, nowMs);
    }

    // ---- Layer 2b: left light info column stays razor-sharp above foreground ----
    // #UI-05 frames 01-04: "<" + filled weather pill -> "41% · 2级" -> "12/14 周一"
    // -> outlined status pill (NTP/RTC · radar dot · DND) + unread 8-lobe badge.
    // Indoor temp/hum is not squeezed into this column (lives in Briefing/Dashboard).
    {
        const int lx = shiftX;
        const int ly = shiftY;
        // '<' minus-one hint
        gfx.fillRect(1 + lx, 4 + ly, 6, 9, false);
        gfx.setPixel(4 + lx, 6 + ly, true);
        gfx.setPixel(3 + lx, 7 + ly, true);
        gfx.setPixel(2 + lx, 8 + ly, true);
        gfx.setPixel(3 + lx, 9 + ly, true);
        gfx.setPixel(4 + lx, 10 + ly, true);

        // Outdoor weather filled inverse capsule: [晴 24°] / [CLR 8°] / [SUN 24°]
        char pillTxt[28];
        if (hasWx) {
            if (zh) snprintf(pillTxt, sizeof(pillTxt), "%s %.0f°", wmoCondCn(effWmo), effTemp);
            else    snprintf(pillTxt, sizeof(pillTxt), "%s %.0f°", wmoCondEn(effWmo, effDay), effTemp);
        } else {
            snprintf(pillTxt, sizeof(pillTxt), "--");
        }
        int tw = gfx.measureTextMix(pillTxt);
        int pillW = tw + 8;
        if (pillW < 24) pillW = 24;
        if (pillW > 66) pillW = 66;
        const int pillX = 8 + lx;
        const int pillY = 4 + ly;
        M3eKit::drawPillFilled(gfx, pillX, pillY, pillW, 14, true, true);
        // FW-13 P1: clip over-wide weather capsule text (wmoCondEn(82)=HVY, 3 chars) inside pill
        if (tw <= pillW - 8) gfx.drawTextMix(pillX + (pillW - tw) / 2, pillY + 2, pillTxt, false);
        else gfx.drawTextMixClipped(pillX + 4, pillY + 2, pillW - 8, pillTxt, false);

        // #FW-40: Crisp L2 mid text with subtle L0 dark moat in 4-GRAY mode (1-BIT keeps white halo)
        auto drawMidText = [&](int tx, int ty, const char* txt) {
            if (gfx.grayEnabled()) {
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        if (dx || dy) gfx.drawTextMixGray(tx + dx, ty + dy, txt, GfxCanvas::GRAY_0);
                gfx.drawTextMixGray(tx, ty, txt, GfxCanvas::GRAY_2);
            } else {
                gfx.drawTextMixHalo(tx, ty, txt);
            }
        };

        // Row 2: outdoor humidity · Beaufort wind (mixed font; no CJK into ASCII API)
        if (hasWx) {
            char wxBuf[28];
            if (zh) snprintf(wxBuf, sizeof(wxBuf), "%u%% · %u级", static_cast<unsigned>(effHum), static_cast<unsigned>(effBft));
            else    snprintf(wxBuf, sizeof(wxBuf), "%u%% · BFT%u", static_cast<unsigned>(effHum), static_cast<unsigned>(effBft));
            drawMidText(4 + lx, 20 + ly, wxBuf);
        } else {
            if (gfx.grayEnabled()) drawMidText(4 + lx, 20 + ly, "--%  --");
            else M3eKit::drawTextHalo(gfx, "--%  --", 4 + lx, 21 + ly, 1, true);
        }

        // Row 3: date / weekday
        char dateBuf[28];
        if (zh) {
            snprintf(dateBuf, sizeof(dateBuf), "%02u/%02u %s", snap.month, snap.day, WEEK_NAMES_CN[snap.weekday % 7]);
        } else {
            snprintf(dateBuf, sizeof(dateBuf), "%02u/%02u %s", snap.month, snap.day, WEEK_NAMES[snap.weekday % 7]);
        }
        drawMidText(4 + lx, 31 + ly, dateBuf);

        // #FW-40 M3E 1/3 bottom status capsule: L1 solid rounded capsule in 4-GRAY, outlined squircle in 1-BIT
        const int spX = 3 + lx;
        const int spY = 45 + ly;
        if (gfx.grayEnabled()) {
            gfx.fillRoundRectGray(spX, spY, 46, 13, 6, GfxCanvas::GRAY_1);
            gfx.drawTextGray(spX + 6, spY + 3, snap.ntpSynced ? "NTP" : "RTC", 1, GfxCanvas::GRAY_3);
            const int dotCx = spX + 30;
            const int dotCy = spY + 6;
            if (snap.radarUartAlive || snap.radarPinPresent) {
                for (int dy = -2; dy <= 2; ++dy)
                    for (int dx = -2; dx <= 2; ++dx)
                        if (dx * dx + dy * dy <= 4) gfx.setPixelGray(dotCx + dx, dotCy + dy, GfxCanvas::GRAY_3);
            } else {
                gfx.drawCircleGray(dotCx, dotCy, 2, GfxCanvas::GRAY_2);
            }
            if (cfg.dnd_mute) {
                for (int k = 0; k < 5; ++k) {
                    gfx.setPixelGray(spX + 36 + k, spY + 4 + k, GfxCanvas::GRAY_3);
                    gfx.setPixelGray(spX + 40 - k, spY + 4 + k, GfxCanvas::GRAY_3);
                }
            }
        } else {
            M3eKit::drawSquircleOutlined(gfx, spX, spY, 46, 11, 5, true, true);
            gfx.drawText(spX + 5, spY + 2, snap.ntpSynced ? "NTP" : "RTC", 1, true);
            const int dotCx = spX + 28;
            const int dotCy = spY + 5;
            if (snap.radarUartAlive || snap.radarPinPresent) gfx.fillCircle(dotCx, dotCy, 2, true);
            else gfx.drawCircle(dotCx, dotCy, 2, true);
            if (cfg.dnd_mute) {
                for (int k = 0; k < 5; ++k) {
                    gfx.setPixel(spX + 34 + k, spY + 3 + k, true);
                    gfx.setPixel(spX + 38 - k, spY + 3 + k, true);
                }
            }
        }
        // FW-05 / FW-46: exact odd-symmetric solid 8-lobe flower badge wrapping centered 3x5 digit
        if (snap.unreadNotifCount > 0) {
            const int bx = 57 + lx;
            const int by = 51 + ly;
            M3eKit::drawCircleFill(gfx, bx + 0.5f, by + 0.5f, 7.1f, false);
            M3eKit::drawScallop8(gfx, bx, by, 6, 0.0f, true);
            char nb[4];
            snprintf(nb, sizeof(nb), "%u", static_cast<unsigned>(snap.unreadNotifCount > 9 ? 9 : snap.unreadNotifCount));
            gfx.drawText35(bx - 1, by - 2, nb, false, 4);
        }

        // #FW-46: Never wipe out left info column with a black box during thunderstorm lightning!
        if (!tubeFxOn) {
            const float leftSev = queryEmpSeverity(7, false, boltElMs);
            if (leftSev > 0.0f) {
                applyEmpGlitch(gfx, 2 + lx, 1 + ly, 64, 55, boltElMs, nowMs, false, leftSev);
            }
        }
    }

    // ---- Lightning bolt over everything (4-gray soft glow, 1-bit black moat) ----
    if (boltStartMs_ != 0 && boltElMs < 190UL) {
        if (gfx.grayEnabled()) {
            drawLightningBolt(gfx, boltElMs);
        } else {
            GfxCanvas fg(gClockFgMask);
            fg.clear(false);
            drawLightningBolt(fg, boltElMs);
            compositeFgWithMoat(gfx, gClockFgMask);
        }
    }
}


// ============================================================================
// FW-07 canonical weatherDemo table (ids 0..16). FW-08 WebUI MUST mirror these
// exact ids/names 1:1; 0 = live online weather, 1 = live weather with FX off.
// ============================================================================
struct WxDemoPreset {
    uint8_t wmo;
    bool day;
    float tempC;
    uint8_t hum;
    float windKmh;
    const char* cn;
    const char* en;
};
static const WxDemoPreset kWxDemoTable[22] = {
    { 0,  true, 24.0f, 50,  8.0f, "实时联网天气",      "LIVE WEATHER" },
    { 0,  true, 24.0f, 50,  8.0f, "实时天气·关闭特效", "LIVE · FX OFF" },
    { 0,  true, 26.0f, 52,  4.0f, "晴（白天）",        "SUNNY DAY" },
    { 0,  false, 8.0f, 68,  3.0f, "晴夜星月",          "CLEAR NIGHT" },
    { 2,  true, 18.0f, 64, 14.0f, "多云",              "CLOUDY" },
    { 3,  true, 12.0f, 82, 16.0f, "阴",                "OVERCAST" },
    { 45, true,  6.0f, 96,  2.0f, "大雾",              "HEAVY FOG" },
    { 53, true,  9.0f, 80,  4.0f, "毛毛雨",            "DRIZZLE" },
    { 61, true,  9.0f, 84, 15.0f, "小雨",              "LIGHT RAIN" },
    { 63, true, 10.0f, 86, 20.0f, "中雨",              "MID RAIN" },
    { 80, true, 11.0f, 88, 22.0f, "阵雨",              "SHOWER" },
    { 65, true, 11.0f, 94,  4.0f, "大雨",              "HEAVY RAIN" },
    { 82, true, 12.0f, 96, 28.0f, "暴雨",              "DOWNPOUR" },
    { 95, true, 14.0f, 96, 36.0f, "雷阵雨+闪电",       "THUNDER+EMP" },
    { 68, true,  1.0f, 90, 18.0f, "雨夹雪",            "SLEET" },
    { 71, true, -1.0f, 80, 10.0f, "小雪",              "LIGHT SNOW" },
    { 73, true, -2.0f, 85, 14.0f, "中雪",              "MID SNOW" },
    { 75, true, -5.0f, 88, 24.0f, "大雪",              "HEAVY SNOW" },
    { 86, true, -8.0f, 92, 55.0f, "暴雪",              "BLIZZARD" },
    { 0,  true, 19.0f, 55, 15.0f, "晴朗微风(3级·15km/h)", "CLEAR BREEZE" },
    { 3,  true, 14.0f, 66, 44.0f, "阴天大风(6级·44km/h)", "OVERCAST WIND" },
    { 82, true, 12.0f, 96, 68.0f, "暴雨狂风(8级·68km/h)", "STORM WIND" }
};

// ============================================================================
// FW-12 Dial 1 — GIANT MINIMAL: centered HH:MM:SS (46px HH:MM + 20px SS)
// + sparse far weather layer + bottom M3 gap 60s track. No left info column.
// ============================================================================
static void drawRollHero(GfxCanvas& gfx, uint8_t idx, int bx, int by, int w, int h,
                         const uint8_t prevDigits[6], const uint8_t curDigits[6], const float prog[6]) {
    if (prog[idx] < 1.0f && prevDigits[idx] != curDigits[idx]) {
        gfx.fillRect(bx, by, w, h, false);
        float p = prog[idx];
        if (p < 0.0f) p = 0.0f;
        if (p > 1.0f) p = 1.0f;
        const float c1 = 1.70158f;
        const float c3 = c1 + 1.0f;
        const float q = p - 1.0f;
        const float e = 1.0f + c3 * q * q * q + c1 * q * q;
        const int offPrev = static_cast<int>(lroundf(e * static_cast<float>(h)));
        const int offCur = offPrev - h;
        M3eKit::drawHeroGlyph(gfx, static_cast<char>('0' + prevDigits[idx]),
                              bx, by + offPrev, h, true, false, by, by + h);
        M3eKit::drawHeroGlyph(gfx, static_cast<char>('0' + curDigits[idx]),
                              bx, by + offCur, h, true, false, by, by + h);
    } else {
        M3eKit::drawHeroGlyph(gfx, static_cast<char>('0' + curDigits[idx]), bx, by, h, true, true);
    }
}

void AppClock::buildGiantLayout(const uint8_t digits[6], int shiftX, int shiftY, GiantLayout& out) const {
    out.height = 46;
    out.y = 5 + shiftY;
    const int gap = M3eKit::heroMetrics(46).gap;
    auto adv = [](uint8_t d) { return M3eKit::heroAdvance(static_cast<char>('0' + d), 46); };
    int w[4] = { adv(digits[0]), adv(digits[1]), adv(digits[2]), adv(digits[3]) };
    const int colonW = M3eKit::heroAdvance(':', 46);
    const int timeW = w[0] + w[1] + w[2] + w[3] + colonW + gap * 4;
    const int smGap = M3eKit::heroMetrics(20).gap;
    const int sw0 = M3eKit::heroAdvance(static_cast<char>('0' + digits[4]), 20);
    const int sw1 = M3eKit::heroAdvance(static_cast<char>('0' + digits[5]), 20);
    const int secW = sw0 + smGap + sw1;
    const int secGap = 10;
    const int total = timeW + secGap + secW;
    int start = (253 - total) / 2 + shiftX;
    if (start < 2) start = 2;
    if (start + total > 251) start = (total <= 249) ? (251 - total) : 2;
    int x = start;
    out.boxX[0] = x; out.boxW[0] = w[0]; x += w[0] + gap;
    out.boxX[1] = x; out.boxW[1] = w[1]; x += w[1] + gap;
    out.colonX = x; out.colonW = colonW; x += colonW + gap;
    out.boxX[2] = x; out.boxW[2] = w[2]; x += w[2] + gap;
    out.boxX[3] = x; out.boxW[3] = w[3]; x += w[3];
    out.timeEnd = x - 1;
    out.secX = out.timeEnd + secGap;
    out.secY = out.y + (46 - 20) / 2;   // SS vertically centered to HH:MM
    out.secW[0] = sw0;
    out.boxX[4] = out.secX; out.boxW[4] = sw0;
    out.boxX[5] = out.secX + sw0 + smGap; out.boxW[5] = sw1;
    out.secW[1] = sw1;
}

void AppClock::renderGiantMinimal(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
                                  uint8_t effWmo, bool effDay, float effTemp, uint8_t effHum, uint8_t effBft,
                                  const uint8_t nextD[6], const float prog[6], bool colonOn, const char* ampm,
                                  bool mode12h, bool hasWx, bool fxEnabled, uint32_t nowMs,
                                  int shiftX, int shiftY) {
    (void)effWmo; (void)effDay; (void)effTemp; (void)effHum; (void)effBft; (void)hasWx; (void)fxEnabled;
    const bool g4 = gfx.grayEnabled();
    const bool zh = (cfg.language == 1);

    // #FW-40 M3E 2/3 — Approved Scheme 1 (3-column full-height golden composition):
    //   LEFT:  full-height h=56 bold HH:MM (x=4..150) + pulsing L3/L1 colon
    //   MID:   centered vertical L2 date / L1 divider / L2 weekday (/ L2 AM-PM in 12H)
    //   RIGHT: full-height r=25 60s ring (cx=223, cy=31) with 280ms elastic expand on dial enter
    if (lastSecSeen_ != snap.second) {
        lastSecSeen_ = snap.second;
        secAnchorMs_ = nowMs;
    }
    float subSec = (secAnchorMs_ != 0 && nowMs >= secAnchorMs_)
                 ? (static_cast<float>(nowMs - secAnchorMs_) * 0.001f)
                 : 0.0f;
    if (subSec > 0.999f) subSec = 0.999f;
    const float secSmooth = static_cast<float>(snap.second) + subSec;
    const float targetFrac60 = constrain(secSmooth / 60.0f, 0.0f, 1.0f);

    float expand01 = 1.0f;
    if (dial1EnterMs_ != 0 && nowMs >= dial1EnterMs_) {
        const uint32_t el = nowMs - dial1EnterMs_;
        if (el < 280UL) {
            const float t = static_cast<float>(el) / 280.0f;
            const float q = 1.0f - t;
            expand01 = 1.0f - q * q * q; // smooth ease-out cubic ring sweep
        }
    }
    const float frac60 = targetFrac60 * expand01;

    // Capsule thick-line helper matching M3eKit hero geometry (condensed width for 3-col golden balance)
    auto thickCapLine = [&](float x0, float y0, float x1, float y1, float width, int clipY0, int clipY1) {
        const float dx = x1 - x0;
        const float dy = y1 - y0;
        const float len2 = dx * dx + dy * dy;
        const float r = width * 0.5f;
        const int xa = max(0, static_cast<int>(floorf(fminf(x0, x1) - r - 1.0f)));
        const int xb = min(GfxCanvas::W - 1, static_cast<int>(ceilf(fmaxf(x0, x1) + r + 1.0f)));
        const int ya = max(clipY0, max(0, static_cast<int>(floorf(fminf(y0, y1) - r - 1.0f))));
        const int yb = min(clipY1 - 1, min(GfxCanvas::H - 1, static_cast<int>(ceilf(fmaxf(y0, y1) + r + 1.0f))));
        const float r2 = r * r;
        for (int py = ya; py <= yb; ++py) {
            const float fy = py + 0.5f;
            for (int px = xa; px <= xb; ++px) {
                const float fx = px + 0.5f;
                float t = (len2 > 0.0001f) ? (((fx - x0) * dx + (fy - y0) * dy) / len2) : 0.0f;
                if (t < 0.0f) t = 0.0f;
                else if (t > 1.0f) t = 1.0f;
                const float ddx = fx - (x0 + t * dx);
                const float ddy = fy - (y0 + t * dy);
                if (ddx * ddx + ddy * ddy <= r2) {
                    if (g4) gfx.setPixelGray(px, py, GfxCanvas::GRAY_3);
                    else    gfx.setPixel(px, py, true);
                }
            }
        }
    };
    auto drawHeroW = [&](uint8_t d, int bx, int by, int bw, int bh, float sw, int cy0, int cy1) {
        static const char* const SEGS[10] = {
            "ABCDEF", "BC", "ABGED", "ABGCD", "FGBC",
            "AFGCD", "AFGECD", "ABC", "ABCDEFG", "ABCDFG"
        };
        const char* s = SEGS[d % 10];
        const float ht = sw * 0.5f;
        const float L = static_cast<float>(bx) + ht;
        const float R = static_cast<float>(bx + bw) - ht;
        const float T = static_cast<float>(by) + ht;
        const float B = static_cast<float>(by + bh) - ht;
        const float M = (T + B) * 0.5f;
        for (const char* p = s; *p; ++p) {
            switch (*p) {
                case 'A': thickCapLine(L, T, R, T, sw, cy0, cy1); break;
                case 'B': thickCapLine(R, T, R, M, sw, cy0, cy1); break;
                case 'C': thickCapLine(R, M, R, B, sw, cy0, cy1); break;
                case 'D': thickCapLine(L, B, R, B, sw, cy0, cy1); break;
                case 'E': thickCapLine(L, M, L, B, sw, cy0, cy1); break;
                case 'F': thickCapLine(L, T, L, M, sw, cy0, cy1); break;
                case 'G': thickCapLine(L, M, R, M, sw, cy0, cy1); break;
            }
        }
    };

    const int heroH = 56;
    const int ty = 3 + shiftY;
    const int dW = 28;
    const int dOneW = 18;
    const int colonW = 10;
    const int gap = 5;
    const float strokeW = 9.0f;
    auto adv = [&](uint8_t d) { return (d == 1) ? dOneW : dW; };
    const int totalW = adv(nextD[0]) + adv(nextD[1]) + colonW + adv(nextD[2]) + adv(nextD[3]) + gap * 4;
    const int leftZoneX = 4 + shiftX;
    const int leftZoneW = 146; // x=4..150
    int x = leftZoneX + (leftZoneW - totalW) / 2;
    if (x < 2) x = 2;
    for (int i = 0; i < 4; ++i) {
        if (i == 2) {
            // #FW-46: exact integer-symmetric 6x6 circular dots (rows 2,4,6,6,4,2) for lit & dimmed states
            const int icx = x + (colonW / 2);
            const int iyTop = ty + 16;
            const int iyBot = ty + heroH - 1 - 16;
            const uint8_t lv = colonOn ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_1;
            if (colonOn || g4) {
                static constexpr uint8_t W6[6] = {2, 4, 6, 6, 4, 2};
                const int ys[2] = { iyTop, iyBot };
                for (int ci = 0; ci < 2; ++ci) {
                    const int dcy = ys[ci];
                    for (int dy = 0; dy < 6; ++dy) {
                        const int wRow = W6[dy];
                        const int rx0 = icx - (wRow / 2);
                        for (int dx = 0; dx < wRow; ++dx) {
                            const int px = rx0 + dx;
                            const int py = dcy - 3 + dy;
                            if (px >= 0 && px < GfxCanvas::W && py >= 0 && py < GfxCanvas::H) {
                                if (g4) gfx.setPixelGray(px, py, lv);
                                else    gfx.setPixel(px, py, true);
                            }
                        }
                    }
                }
            }
            x += colonW + gap;
        }
        const int cw = adv(nextD[i]);
        if (i == 3) agingDigitRect_ = { static_cast<int16_t>(x), static_cast<int16_t>(ty), static_cast<int16_t>(x + cw - 1), static_cast<int16_t>(ty + heroH - 1) };
        if (prog[i] < 1.0f && prevDigits_[i] != curDigits_[i]) {
            gfx.fillRect(x, ty, cw, heroH, false);
            float p = constrain(prog[i], 0.0f, 1.0f);
            const float c1 = 1.70158f;
            const float c3 = c1 + 1.0f;
            const float q = p - 1.0f;
            const float e = 1.0f + c3 * q * q * q + c1 * q * q;
            const int offPrev = static_cast<int>(lroundf(e * static_cast<float>(heroH)));
            const int offCur = offPrev - heroH;
            drawHeroW(prevDigits_[i], x, ty + offPrev, cw, heroH, strokeW, ty, ty + heroH);
            drawHeroW(curDigits_[i], x, ty + offCur, cw, heroH, strokeW, ty, ty + heroH);
        } else {
            drawHeroW(curDigits_[i], x, ty, cw, heroH, strokeW, 0, GfxCanvas::H);
        }
        x += cw + gap;
    }

    // Middle vertical column (x=155..192, center=173): L2 date / L1 short divider / L2 weekday (/ PM)
    const int mcx = 173 + shiftX;
    char dateBuf[16];
    snprintf(dateBuf, sizeof(dateBuf), "%02u/%02u", static_cast<unsigned>(snap.month), static_cast<unsigned>(snap.day));
    const char* weekStr = zh ? WEEK_NAMES_CN[snap.weekday % 7] : WEEK_NAMES[snap.weekday % 7];
    const int wDate = gfx.measureTextMix(dateBuf);
    const int wWeek = gfx.measureTextMix(weekStr);
    auto drawVertText = [&](int tx, int tyLine, const char* txt) {
        if (g4) gfx.drawTextMixGray(tx, tyLine, txt, GfxCanvas::GRAY_2);
        else    gfx.drawTextMix(tx, tyLine, txt, true);
    };
    if (mode12h && ampm && ampm[0]) {
        const char* ap = (ampm[0] == 'P') ? "PM" : "AM";
        const int wAm = gfx.measureTextMix(ap);
        drawVertText(mcx - wDate / 2, 11 + shiftY, dateBuf);
        if (g4) gfx.drawHLineGray(mcx - 8, 25 + shiftY, 16, GfxCanvas::GRAY_1);
        else    gfx.drawHLine(mcx - 8, 25 + shiftY, 16, true);
        drawVertText(mcx - wWeek / 2, 29 + shiftY, weekStr);
        drawVertText(mcx - wAm / 2, 42 + shiftY, ap);
    } else {
        drawVertText(mcx - wDate / 2, 17 + shiftY, dateBuf);
        if (g4) gfx.drawHLineGray(mcx - 8, 31 + shiftY, 16, GfxCanvas::GRAY_1);
        else    gfx.drawHLine(mcx - 8, 31 + shiftY, 16, true);
        drawVertText(mcx - wWeek / 2, 36 + shiftY, weekStr);
    }

    // Right full-height 60s ring: r=25, cx=223, cy=31, width=3px (1-BIT dashed track fallback)
    const int rcx = 223 + shiftX;
    const int rcy = 31 + shiftY;
    constexpr float R = 25.0f;
    constexpr float HALF_W = 1.5f;
    constexpr float kTwoPi = 6.2831853f;
    constexpr float START_A = -1.5707963f;
    const float sweep = frac60 * kTwoPi;
    const int xa = rcx - 28;
    const int xb = rcx + 28;
    const int ya = rcy - 28;
    const int yb = rcy + 28;
    for (int py = ya; py <= yb; ++py) {
        if (py < 0 || py >= GfxCanvas::H) continue;
        const float dy = static_cast<float>(py) + 0.5f - static_cast<float>(rcy);
        for (int px = xa; px <= xb; ++px) {
            if (px < 0 || px >= GfxCanvas::W) continue;
            const float dx = static_cast<float>(px) + 0.5f - static_cast<float>(rcx);
            const float d = sqrtf(dx * dx + dy * dy);
            if (fabsf(d - R) > HALF_W) continue;
            float a = atan2f(dy, dx) - START_A;
            if (a < 0.0f) a += kTwoPi;
            const bool inArc = (a <= sweep && frac60 > 0.001f);
            if (g4) {
                if (inArc) {
                    const uint8_t lv = (sweep - a < 0.30f) ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_2;
                    gfx.setPixelGray(px, py, lv);
                } else {
                    gfx.setPixelGray(px, py, GfxCanvas::GRAY_1);
                }
            } else {
                if (inArc) {
                    gfx.setPixel(px, py, true);
                } else if (fabsf(d - R) <= 0.65f && (((px + py) & 1) == 0)) {
                    gfx.setPixel(px, py, true);
                }
            }
        }
    }
    const float endA = START_A + sweep;
    const float dotX = static_cast<float>(rcx) + cosf(endA) * R;
    const float dotY = static_cast<float>(rcy) + sinf(endA) * R;
    M3eKit::drawCircleFill(gfx, dotX, dotY, 2.2f, true);

    char secStr[4];
    snprintf(secStr, sizeof(secStr), "%02u", static_cast<unsigned>(snap.second));
    const int secH = 16;
    const int secW = M3eKit::heroMeasure(secStr, secH);
    M3eKit::drawHeroText(gfx, secStr, rcx - secW / 2, rcy - 11, secH, true, false);
    const int slw = gfx.measureText35Width("SEC", 4);
    if (g4) gfx.drawText35Gray(rcx - slw / 2, rcy + 8, "SEC", GfxCanvas::GRAY_2, 4);
    else    gfx.drawText35(rcx - slw / 2, rcy + 8, "SEC", true, 4);
}

// ============================================================================
// #FW-43 M3E 3/3 — SOFT-GLOW ROUNDED BENTO ALL-IN-ONE DESK DASHBOARD
//   Left L0 breathing space: HH:MM + SS + date + compact wx icon
//   Right-top L1 rounded pill: live song marquee + progress OR [IN] room env
//   Right-bottom L1 rounded pills: CPU/GPU 4-gray waveforms OR merged [OUT] card
// ============================================================================
void AppClock::renderDualClimate(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
                                 uint8_t effWmo, bool effDay, float effTemp, uint8_t effHum, uint8_t effBft,
                                 const uint8_t nextD[6], const float prog[6], bool colonOn, const char* ampm,
                                 bool mode12h, bool hasWx, bool fxEnabled, uint32_t nowMs,
                                 int shiftX, int shiftY) {
    (void)effBft; (void)nextD; (void)prog; (void)fxEnabled;
    const bool g4 = gfx.grayEnabled();
    const bool zh = (cfg.language == 1);

    bool pcConn = false;
    uint8_t cpuPct = 0, gpuPct = 0, gpuTempC = 0, sparkN = 0;
    uint8_t cpuSpark[32]{}, gpuSpark[32]{};
    if (pcDashGetter_) pcDashGetter_(nowMs, pcConn, cpuPct, gpuPct, gpuTempC, cpuSpark, gpuSpark, sparkN);

    const bool hasMedia = snap.mediaValid && snap.mediaTitle[0] != '\0';
    uint8_t dispH = snap.hour;
    if (mode12h) { dispH %= 12; if (dispH == 0) dispH = 12; }
    char hm[8], ss[4], dateBuf[20], wxTag[20];
    snprintf(hm, sizeof(hm), "%02u:%02u", static_cast<unsigned>(dispH), static_cast<unsigned>(snap.minute));
    snprintf(ss, sizeof(ss), "%02u", static_cast<unsigned>(snap.second));
    if (zh) snprintf(dateBuf, sizeof(dateBuf), "%02u/%02u %s", snap.month, snap.day, WEEK_NAMES_CN[snap.weekday % 7]);
    else    snprintf(dateBuf, sizeof(dateBuf), "%02u/%02u %s", snap.month, snap.day, WEEK_NAMES[snap.weekday % 7]);
    if (effTemp > -0.5f && effTemp < 0.0f) effTemp = 0.0f;
    snprintf(wxTag, sizeof(wxTag), "%.0fC %s", static_cast<double>(effTemp), hasWx ? wmoCondEn(effWmo, effDay) : "--");

    auto drawTile = [&](int tx, int ty, int tw, int th, int r) {
        if (g4) gfx.fillRoundRectGray(tx, ty, tw, th, r, GfxCanvas::GRAY_1);
        else    gfx.drawRoundRect(tx, ty, tw, th, r, true);
    };
    auto drawBadge = [&](int px, int py, int pw, int ph, int pr, const char* txt) {
        if (g4) {
            gfx.fillRoundRectGray(px, py, pw, ph, pr, GfxCanvas::GRAY_3);
            const int tw = gfx.measureText35Width(txt, 4);
            gfx.drawText35Gray(px + (pw - tw) / 2, py + (ph - 5) / 2, txt, GfxCanvas::GRAY_0, 4);
        } else {
            gfx.fillRoundRect(px, py, pw, ph, pr, true);
            const int tw = gfx.measureText35Width(txt, 4);
            gfx.drawText35(px + (pw - tw) / 2, py + (ph - 5) / 2, txt, false, 4);
        }
    };
    auto drawTempL3 = [&](int tx, int ty, float val, bool ok) {
        char num[12];
        if (ok) {
            if (val > -0.05f && val < 0.0f) val = 0.0f;
            snprintf(num, sizeof(num), "%.1f", static_cast<double>(val));
        } else snprintf(num, sizeof(num), "--.-");
        const int nw = gfx.measureTextWidth(num, 2);
        if (g4) gfx.drawTextGray(tx, ty, num, 2, GfxCanvas::GRAY_3);
        else    gfx.drawText(tx, ty, num, 2, true);
        const int dx = tx + nw + 1, dy = ty + 1;
        if (g4) {
            gfx.setPixelGray(dx + 1, dy, GfxCanvas::GRAY_3); gfx.setPixelGray(dx, dy + 1, GfxCanvas::GRAY_3);
            gfx.setPixelGray(dx + 2, dy + 1, GfxCanvas::GRAY_3); gfx.setPixelGray(dx + 1, dy + 2, GfxCanvas::GRAY_3);
        } else {
            gfx.setPixel(dx + 1, dy, true); gfx.setPixel(dx, dy + 1, true);
            gfx.setPixel(dx + 2, dy + 1, true); gfx.setPixel(dx + 1, dy + 2, true);
        }
    };

    // ---- LEFT pure L0 breathing space: FIXED-SLOT HH : MM (ZERO colon-blink jitter!) ----
    const int lx = 4 + shiftX;
    const int ly = 12 + shiftY;
    char hhStr[4], mmStr[4];
    snprintf(hhStr, sizeof(hhStr), "%02u", static_cast<unsigned>(dispH));
    snprintf(mmStr, sizeof(mmStr), "%02u", static_cast<unsigned>(snap.minute));
    const int hGap = M3eKit::heroMetrics(22).gap;
    const int hhW = M3eKit::heroMeasure(hhStr, 22);
    const int cSlotW = M3eKit::heroAdvance(':', 22);
    const int colonX = lx + hhW + hGap;
    const int mmX = colonX + cSlotW + hGap;
    const int mmW = M3eKit::heroMeasure(mmStr, 22);
    const int m2W = M3eKit::heroAdvance(mmStr[1], 22);
    M3eKit::drawHeroText(gfx, hhStr, lx, ly, 22, true, false);
    if (colonOn) {
        M3eKit::drawHeroGlyph(gfx, ':', colonX, ly, 22, true, false);
    } else if (g4) {
        uint8_t ctmp[GfxCanvas::BANDS][GfxCanvas::W]{};
        GfxCanvas csg(ctmp);
        M3eKit::drawHeroGlyph(csg, ':', colonX, ly, 22, true, false);
        for (int py = max(0, ly); py < min(GfxCanvas::H, ly + 23); ++py)
            for (int px = max(0, colonX); px < min(GfxCanvas::W, colonX + cSlotW + 1); ++px)
                if (csg.getPixel(px, py)) gfx.setPixelGray(px, py, GfxCanvas::GRAY_1);
    }
    M3eKit::drawHeroText(gfx, mmStr, mmX, ly, 22, true, false);
    // Register exact single minute-ones digit rect for isolated ballast aging!
    agingDigitRect_ = { static_cast<int16_t>(mmX + mmW - m2W), static_cast<int16_t>(ly),
                        static_cast<int16_t>(mmX + mmW), static_cast<int16_t>(ly + 22) };
    const int hmEnd = mmX + mmW + 4;
    if (g4) {
        uint8_t tmp[GfxCanvas::BANDS][GfxCanvas::W]{};
        GfxCanvas sg(tmp);
        M3eKit::drawHeroText(sg, ss, min(hmEnd, 82 + shiftX), ly + 2, 11, true, false);
        for (int py = max(0, ly); py < min(GfxCanvas::H, ly + 17); ++py)
            for (int px = max(0, hmEnd - 2); px < min(GfxCanvas::W, 104 + shiftX); ++px)
                if (sg.getPixel(px, py)) gfx.setPixelGray(px, py, GfxCanvas::GRAY_2);
    } else {
        M3eKit::drawHeroText(gfx, ss, min(hmEnd, 82 + shiftX), ly + 2, 11, true, false);
    }
    if (mode12h && ampm && ampm[0]) {
        if (g4) gfx.drawText35Gray(min(hmEnd, 82 + shiftX), ly + 16, ampm, GfxCanvas::GRAY_2, 4);
        else    gfx.drawText35(min(hmEnd, 82 + shiftX), ly + 16, ampm, true, 4);
    }
    if (g4) gfx.drawTextMixClippedGray(lx + 1, 38 + shiftY, 96, dateBuf, GfxCanvas::GRAY_2);
    else    gfx.drawTextMixClipped(lx + 1, 38 + shiftY, 96, dateBuf, true);
    drawCompactWxIcon(gfx, lx + 1, 50 + shiftY, effWmo, effDay);
    if (g4) gfx.drawText35Gray(lx + 16, 51 + shiftY, wxTag, GfxCanvas::GRAY_2, 4);
    else    gfx.drawText35(lx + 16, 51 + shiftY, wxTag, true, 4);

    // ---- RIGHT-TOP L1 rounded wide card: Media Marquee OR Indoor Comfort ----
    const int rx = 107 + shiftX, ry = 4 + shiftY, rw = 143, rh = 25;
    drawTile(rx, ry, rw, rh, 6);
    if (hasMedia) {
        // L3 circular music/play icon: r=5 spans [rx+6..rx+16] (11x11 odd-symmetric)
        const int icx = rx + 11, icy = ry + 10;
        if (g4) {
            gfx.fillCircle(icx, icy, 5, true);
            if (snap.mediaPlaying) {
                // Playing -> show centered pause bars || (matches NetEase / standard player action)
                gfx.fillRectGray(icx - 1, icy - 2, 1, 5, GfxCanvas::GRAY_0);
                gfx.fillRectGray(icx + 1, icy - 2, 1, 5, GfxCanvas::GRAY_0);
            } else {
                // Paused -> show centered play triangle ▶
                gfx.fillRectGray(icx - 1, icy - 2, 1, 5, GfxCanvas::GRAY_0);
                gfx.fillRectGray(icx,     icy - 1, 1, 3, GfxCanvas::GRAY_0);
                gfx.setPixelGray(icx + 1, icy,           GfxCanvas::GRAY_0);
            }
        } else {
            gfx.fillCircle(icx, icy, 5, true);
            if (snap.mediaPlaying) {
                gfx.fillRect(icx - 1, icy - 2, 1, 5, false);
                gfx.fillRect(icx + 1, icy - 2, 1, 5, false);
            } else {
                gfx.fillRect(icx - 1, icy - 2, 1, 5, false);
                gfx.fillRect(icx,     icy - 1, 1, 3, false);
                gfx.setPixel(icx + 1, icy,           false);
            }
        }
        drawClockMarqueeMix(gfx, rx + 20, ry + 5, rw - 26, snap.mediaTitle, nowMs, GfxCanvas::GRAY_3);
        const float pf = (snap.mediaDurSec > 0) ? constrain(static_cast<float>(snap.mediaPosSec) / static_cast<float>(snap.mediaDurSec), 0.0f, 1.0f) : 0.35f;
        const int bx = rx + 6, by = ry + 19, bw = rw - 12;
        if (g4) {
            gfx.fillRectGray(bx, by, bw, 3, GfxCanvas::GRAY_2);
            const int fw = max(2, static_cast<int>(lroundf(bw * pf)));
            gfx.fillRectGray(bx, by, fw, 3, GfxCanvas::GRAY_3);
        } else {
            gfx.drawRect(bx, by, bw, 3, true);
            gfx.fillRect(bx, by, max(1, static_cast<int>(lroundf(bw * pf))), 3, true);
        }
    } else {
        drawBadge(rx + 6, ry + 7, 17, 11, 4, "IN");
        drawTempL3(rx + 28, ry + 6, snap.tempC, snap.ahtOk);
        char rhBuf[12];
        const char* comfort = "LOCAL";
        if (snap.ahtOk) {
            snprintf(rhBuf, sizeof(rhBuf), "%u%%", static_cast<unsigned>(lroundf(snap.humidityPct)));
            if (snap.humidityPct < 35.0f) comfort = "DRY";
            else if (snap.humidityPct > 68.0f) comfort = "HUMID";
            else comfort = "COMFORT";
        } else snprintf(rhBuf, sizeof(rhBuf), "--%%");
        if (g4) {
            gfx.drawText35Gray(rx + 96, ry + 6, rhBuf, GfxCanvas::GRAY_2, 4);
            gfx.drawText35Gray(rx + 96, ry + 14, comfort, GfxCanvas::GRAY_2, 4);
        } else {
            gfx.drawText35(rx + 96, ry + 6, rhBuf, true, 4);
            gfx.drawText35(rx + 96, ry + 14, comfort, true, 4);
        }
    }

    // ---- RIGHT-BOTTOM: dual CPU/GPU L1 waveform cards OR merged OUT pill ----
    const int by = 33 + shiftY, bh = 26;
    if (pcConn) {
        const int cw = 69;
        drawTile(rx, by, cw, bh, 6);
        drawTile(rx + 74, by, cw, bh, 6);
        char cBuf[16], gBuf[16];
        snprintf(cBuf, sizeof(cBuf), "%u%%", static_cast<unsigned>(cpuPct));
        snprintf(gBuf, sizeof(gBuf), "%u%%", static_cast<unsigned>(gpuPct));
        const int cVw = gfx.measureTextWidth(cBuf, 1);
        const int gVw = gfx.measureTextWidth(gBuf, 1);
        if (g4) {
            gfx.drawText35Gray(rx + 6, by + 5, "CPU", GfxCanvas::GRAY_2, 4);
            gfx.drawTextGray(rx + cw - 5 - cVw, by + 4, cBuf, 1, GfxCanvas::GRAY_3);
            gfx.drawText35Gray(rx + 80, by + 5, "GPU", GfxCanvas::GRAY_2, 4);
            gfx.drawTextGray(rx + 74 + cw - 5 - gVw, by + 4, gBuf, 1, GfxCanvas::GRAY_3);
        } else {
            gfx.drawText35(rx + 6, by + 5, "CPU", true, 4);
            gfx.drawText(rx + cw - 5 - cVw, by + 4, cBuf, 1, true);
            gfx.drawText35(rx + 80, by + 5, "GPU", true, 4);
            gfx.drawText(rx + 74 + cw - 5 - gVw, by + 4, gBuf, 1, true);
        }
        drawDashAreaWave(gfx, rx + 5, by + 23, cw - 10, 10, cpuSpark, sparkN > 1 ? sparkN : 0, true);
        drawDashAreaWave(gfx, rx + 79, by + 23, cw - 10, 10, gpuSpark, sparkN > 1 ? sparkN : 0, true);
    } else {
        drawTile(rx, by, rw, bh, 6);
        drawBadge(rx + 6, by + 7, 22, 11, 4, "OUT");
        drawTempL3(rx + 33, by + 6, effTemp, hasWx);
        char outSub[24];
        if (hasWx) snprintf(outSub, sizeof(outSub), "%s %u%%", wmoCondEn(effWmo, effDay), static_cast<unsigned>(effHum));
        else snprintf(outSub, sizeof(outSub), "LOCAL");
        const int ow = gfx.measureText35Width(outSub, 4);
        if (g4) gfx.drawText35Gray(rx + rw - 8 - ow, by + 10, outSub, GfxCanvas::GRAY_2, 4);
        else    gfx.drawText35(rx + rw - 8 - ow, by + 10, outSub, true, 4);
    }
}

void AppClock::renderM3eEarth(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
                              uint8_t effWmo, bool effDay, float effTemp, uint8_t effHum, uint8_t effBft,
                              const uint8_t nextD[6], const float prog[6], bool colonOn, const char* ampm,
                              bool mode12h, bool hasWx, bool fxEnabled, uint32_t nowMs,
                              int shiftX, int shiftY) {
    (void)effHum; (void)effBft; (void)fxEnabled; (void)nextD; (void)prog; (void)ampm; (void)mode12h;
    const bool g4 = (cfg.grayMode != 0) && gfx.grayEnabled();
    const bool zh = (cfg.language == 1);
    const float hour24 = static_cast<float>(snap.hour) + static_cast<float>(snap.minute) / 60.0f +
                         static_cast<float>(snap.second) / 3600.0f;
    const float viewLon = EarthHorizonRenderer::lonForTzOffsetSec(cfg.tzOffsetSec);

    // 1) Shared geostationary satellite Earth (live clouds when synced, seamless NASA fallback)
    gEarthHorizon.renderBackdrop(gfx, hour24, nowMs, g4, viewLon);

    // 2) Gliding orbital satellite dot high in right deep space (clear of Earth & clock)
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

    // 3) Top-right 4-dot Worm liquid indicator aligned at y=5
    if (wormPrevDial_ == 255) {
        wormPrevDial_ = wormFromDial_ = 3;
        wormDialStartMs_ = 0;
    } else if (wormPrevDial_ != 3) {
        wormFromDial_ = wormPrevDial_;
        wormPrevDial_ = 3;
        wormDialStartMs_ = nowMs;
    }
    const float dialWormP = (wormDialStartMs_ != 0 && (nowMs - wormDialStartMs_) < 260UL)
        ? (static_cast<float>(nowMs - wormDialStartMs_) / 260.0f) : 1.0f;
    LoneTrailKit::drawWormDots(gfx, 248, 5, 4, static_cast<int>(wormFromDial_ % 4), 3, dialWormP, 9, 1, 3, true);

    // 4) Top-left pure-black deep space: M3E rounded bold HH:MM (fixed slots -> ZERO colon jitter!)
    constexpr int heroH = 22;
    const int heroGap = M3eKit::heroMetrics(heroH).gap;
    const int slotW = M3eKit::heroAdvance('8', heroH);
    const int colonW = M3eKit::heroAdvance(':', heroH);
    const int tx0 = 4 + shiftX;
    const int ty0 = 3 + shiftY;
    int cx = tx0;
    int m2x0 = 0, m2x1 = 0;
    for (int i = 0; i < 4; ++i) {
        if (i == 2) {
            if (colonOn) {
                M3eKit::drawHeroGlyph(gfx, ':', cx, ty0, heroH, true, false);
            } else if (g4) {
                uint8_t ctmp[GfxCanvas::BANDS][GfxCanvas::W]{};
                GfxCanvas cg(ctmp);
                M3eKit::drawHeroGlyph(cg, ':', cx, ty0, heroH, true, false);
                for (int py = ty0; py < ty0 + heroH; ++py)
                    for (int px = cx; px < cx + colonW; ++px)
                        if (px >= 0 && px < GfxCanvas::W && py >= 0 && py < GfxCanvas::H && cg.getPixel(px, py))
                            gfx.setPixelGray(px, py, GfxCanvas::GRAY_1);
            }
            cx += colonW + heroGap;
        }
        const char ch = static_cast<char>('0' + curDigits_[i]);
        const int dw = M3eKit::heroAdvance(ch, heroH);
        const int dx = cx + (slotW - dw) / 2;
        M3eKit::drawHeroGlyph(gfx, ch, dx, ty0, heroH, true, false);
        if (i == 3) { m2x0 = cx; m2x1 = cx + slotW; }
        cx += slotW + heroGap;
    }
    agingDigitRect_ = { static_cast<int16_t>(m2x0), static_cast<int16_t>(ty0),
                        static_cast<int16_t>(m2x1), static_cast<int16_t>(ty0 + heroH) };

    // Soft L2 seconds right next to HH:MM (fixed slot, rounded M3E glyph)
    constexpr int secH = 11;
    const int secGap = M3eKit::heroMetrics(secH).gap;
    const int secSlot = M3eKit::heroAdvance('8', secH);
    const int sx0 = cx + 2;
    const int sy0 = ty0 + heroH - secH - 1;
    uint8_t stmp[GfxCanvas::BANDS][GfxCanvas::W]{};
    GfxCanvas sg(stmp);
    for (int i = 0; i < 2; ++i) {
        const char sch = static_cast<char>('0' + curDigits_[4 + i]);
        const int sw = M3eKit::heroAdvance(sch, secH);
        M3eKit::drawHeroGlyph(sg, sch, sx0 + i * (secSlot + secGap) + (secSlot - sw) / 2, sy0, secH, true, false);
    }
    const uint8_t secLv = g4 ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_3;
    for (int py = sy0; py <= sy0 + secH; ++py) {
        for (int px = sx0; px <= sx0 + 2 * secSlot + secGap + 1; ++px) {
            if (px >= 0 && px < GfxCanvas::W && py >= 0 && py < GfxCanvas::H && sg.getPixel(px, py)) {
                if (g4) gfx.setPixelGray(px, py, secLv);
                else    gfx.setPixel(px, py, true);
            }
        }
    }

    // 5) Sleek M3E L1 tonal rounded capsule below HH:MM — #V12-A EXACT ink-bbox horizontal & vertical centering!
    char pillTxt[36];
    if (effTemp > -0.5f && effTemp < 0.0f) effTemp = 0.0f;
    if (hasWx) {
        if (zh) snprintf(pillTxt, sizeof(pillTxt), "%s · %s %.0f°",
                         EarthHorizonRenderer::phaseTagCnForHour(hour24), wmoCondCn(effWmo), static_cast<double>(effTemp));
        else    snprintf(pillTxt, sizeof(pillTxt), "%s · %s %.0fC",
                         EarthHorizonRenderer::phaseTagForHour(hour24), wmoCondEn(effWmo, effDay), static_cast<double>(effTemp));
    } else {
        if (zh) snprintf(pillTxt, sizeof(pillTxt), "%s · --°", EarthHorizonRenderer::phaseTagCnForHour(hour24));
        else    snprintf(pillTxt, sizeof(pillTxt), "%s · --C", EarthHorizonRenderer::phaseTagForHour(hour24));
    }
    // Render into scratch buffer starting at (4, 2) and measure ACTUAL lit pixel bbox
    // (eliminates advance mismatch for '·', '°', mixed CJK/ASCII glyphs!)
    uint8_t ptmp[GfxCanvas::BANDS][GfxCanvas::W]{};
    GfxCanvas pg(ptmp);
    pg.drawTextMix(4, 2, pillTxt, true);
    int minX = 999, maxX = -1, minY = 999, maxY = -1;
    for (int y = 0; y < 18; ++y) {
        for (int x = 0; x < 120; ++x) {
            if (pg.getPixel(x, y)) {
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }
    const int inkW = (maxX >= minX) ? (maxX - minX + 1) : 20;
    const int inkH = (maxY >= minY) ? (maxY - minY + 1) : 9;
    int pillW = inkW + 12;
    if (pillW < 38) pillW = 38;
    if (pillW > 86) pillW = 86;
    const int px = 4 + shiftX;
    const int py = 28 + shiftY;
    const int ph = 13;
    if (g4) gfx.fillRoundRectGray(px, py, pillW, ph, 6, GfxCanvas::GRAY_1);
    else {
        gfx.fillRoundRect(px, py, pillW, ph, 6, false);
        gfx.drawRoundRect(px, py, pillW, ph, 6, true);
    }
    if (maxX >= minX) {
        const int drawW = (inkW <= pillW - 6) ? inkW : (pillW - 6);
        const int dstX0 = px + (pillW - drawW) / 2;
        const int dstY0 = py + (ph - inkH) / 2;
        for (int dy = 0; dy < inkH; ++dy) {
            for (int dx = 0; dx < drawW; ++dx) {
                if (pg.getPixel(minX + dx, minY + dy)) {
                    const int tx = dstX0 + dx;
                    const int ty = dstY0 + dy;
                    if (g4) gfx.setPixelGray(tx, ty, GfxCanvas::GRAY_3);
                    else    gfx.setPixel(tx, ty, true);
                }
            }
        }
    }
}


// ============================================================================
// FW-17A Lone Trail v3 LONE THEME clock: 3 dials matching lone_trail_ui_sheet_v3
//   Dial 0 LT3-01 sky-dome horizon, Dial 1 LT3-02 vertical stamp/fuel bar,
//   Dial 2 LT3-03 dual-domain star climate dossier. Follows cfg.clock24h.
// ============================================================================

// FW-17B: Lone theme rolling number renderer (260ms upward mechanical digit scroll)
static void drawLoneTimeRoll(GfxCanvas& gfx, const char* str, const uint8_t cur[6],
                             const uint8_t prev[6], const uint32_t rollStart[6],
                             int digitBase, uint32_t nowMs, int x, int y, int h, bool clearHalo) {
    if (!str) return;
    if (clearHalo) {
        const int tw = LoneTrailKit::measureGeoText(str, h);
        gfx.fillRect(x - 2, y - 2, tw + 4, h + 4, false);
    }
    const int gap = (static_cast<int>(lroundf(h * 0.11f)) < 2) ? 2 : static_cast<int>(lroundf(h * 0.11f));
    char one[2] = {0, 0};
    int cx = x;
    int di = 0;
    for (const char* p = str; *p; ++p) {
        one[0] = *p;
        const int adv = LoneTrailKit::measureGeoText(one, h);
        if (*p >= '0' && *p <= '9') {
            const int idx = digitBase + di;
            const float prog = constrain((nowMs - rollStart[idx]) / 260.0f, 0.0f, 1.0f);
            if (prog < 1.0f && prev[idx] != cur[idx]) {
                LoneTrailKit::drawGeoDigitScroll(gfx, prev[idx], cur[idx], prog, cx, y, h, true);
            } else {
                LoneTrailKit::drawGeoText(gfx, one, cx, y, h, true, false);
            }
            ++di;
        } else {
            LoneTrailKit::drawGeoText(gfx, one, cx, y, h, true, false);
        }
        cx += adv;
        if (p[1]) cx += (*p == ':') ? (gap > 1 ? gap - 1 : 1) : gap;
    }
}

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
    bool anyDigitAnim = false;
    for (int i = 0; i < 6; ++i) {
        if (animStartMs_[i] != 0 && static_cast<int32_t>(nowMs - animStartMs_[i]) < 225) {
            anyDigitAnim = true;
        }
    }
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
void AppClock::render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    gfx.clear(false);
    // #FW-46: PC monitor connect no longer hijacks/overrides user's remembered clock dial!
    if (pcDashGetter_) {
        bool pConn = false; uint8_t dc = 0, dg = 0, dtg = 0, sn = 0; uint8_t cs[32]{}, gs[32]{};
        pcDashGetter_(nowMs, pConn, dc, dg, dtg, cs, gs, sn);
        pcWasConnected_ = pConn;
    }
    agingDigitRect_ = { -1, -1, -1, -1 };
    if (cfg.uiTheme == 1) {
        renderLoneTrail(gfx, snap, cfg, nowMs);
        if (cfg.tubeFxEnabled && cfg.ballastAgingEn && cfg.tubeAgedBallast >= 1 && gfx.grayEnabled() &&
            agingDigitRect_.x0 >= 0) {
            VfdTubeFx::applyGrayBallastTwitch(gfx, nowMs, cfg.tubeAgedBallast, -1, nullptr, cfg.ballastAgingFreq,
                                              agingDigitRect_.x0, agingDigitRect_.y0,
                                              agingDigitRect_.x1, agingDigitRect_.y1);
        }
        return;
    }

    const uint8_t demoId = (runtimeWxDemo_ >= 2) ? runtimeWxDemo_ : ((cfg.weatherDemo <= 21) ? cfg.weatherDemo : 0);
    const bool fxEnabled = (demoId != 1);
    uint8_t effWmo = snap.weatherCode;
    bool effDay = snap.weatherIsDay;
    float effWind = snap.weatherWindKmh;
    float effTemp = snap.weatherTempC;
    uint8_t effHum = snap.weatherHum;
    bool hasWx = snap.weatherOk;

    if (demoId >= 2) {
        const WxDemoPreset& d = kWxDemoTable[demoId];
        hasWx = true;
        effWmo = d.wmo;
        effDay = d.day;
        effTemp = d.tempC;
        effHum = d.hum;
        effWind = d.windKmh;
    } else if (!snap.weatherOk) {
        effDay = (snap.hour >= 6 && snap.hour < 19);
    }

    const uint8_t effBft = kmhToBeaufort(effWind);

    float dt = (lastFxMs_ == 0) ? 0.08f : ((nowMs - lastFxMs_) * 0.001f);
    lastFxMs_ = nowMs;
    if (dt < 0.0f || dt > 0.25f) dt = 0.08f;

    // FW-09: ~1s smooth weather transition (cloud/fog/particle intensity ramps in, no flash-cut)
    if (lastFxWmo_ != effWmo) {
        if (lastFxWmo_ != 255) wxBlend_ = 0.0f;
        lastFxWmo_ = effWmo;
    }
    if (fxEnabled && hasWx) {
        stepWeatherFx(dt, effWmo, effBft, demoId == 13, nowMs);
    } else {
        wxBlend_ = 1.0f;
    }

    const bool tubeFxOn = (cfg.tubeFxEnabled != 0);
    const uint32_t empWinMs = tubeFxOn ? 1850UL : 420UL;
    const uint32_t empExpireMs = tubeFxOn ? 1880UL : 450UL;

    uint32_t boltElMs = 9999UL;
    if (boltStartMs_ != 0) {
        const int32_t signedEl = static_cast<int32_t>(nowMs - boltStartMs_);
        if (signedEl >= 0) {
            boltElMs = static_cast<uint32_t>(signedEl);
            // #FW-44: trigger ONE restrained short EMP (0.45f) right when real thunderstorm bolt strikes!
            if (boltElMs < 190UL && lastEmpBoltMs_ != boltStartMs_) {
                lastEmpBoltMs_ = boltStartMs_;
                if (shortEmpFn_) shortEmpFn_(0.45f);
            }
            if (boltElMs >= empExpireMs) {
                boltStartMs_ = 0;
                empTarget_ = -1;
                boltElMs = 9999UL;
            }
        }
    }
    if (cloudFlashStartMs_ != 0 && static_cast<uint32_t>(nowMs - cloudFlashStartMs_) >= 260UL) {
        cloudFlashStartMs_ = 0;
    }
    const bool empActive = (boltStartMs_ != 0 && boltElMs < empWinMs);
    const uint32_t tremorTick = nowMs / 36UL;

    const uint8_t dial = (cfg.clockStyle <= 3) ? cfg.clockStyle : 0; // #FW-45: M3E 4 dials (0..3)
    if (dial == 1 && activeDial_ != 1) dial1EnterMs_ = nowMs;
    activeDial_ = dial;
    if (dial != 0) {
        // FW-13 P1: switching to dial 1/2/3 clears any loose roof snow chunks from dial 0
        for (int i = 0; i < MAX_SNOW_SLIDE; ++i) snowSlides_[i].active = false;
    }
    const bool mode12h = !cfg.clock24h; // FW-12 unified 12H/24H switch for all 3 dials

    int shiftX = 0;
    int shiftY = 0;
    if (cfg.burnInShiftEnabled) {
        static constexpr int8_t DX[4] = {0, 1, 0, -1};
        static constexpr int8_t DY[4] = {0, 0, 1, 0};
        const uint8_t idx = (snap.minute) & 0x03;
        shiftX = DX[idx];
        shiftY = DY[idx];
    }

    uint8_t dispHour = snap.hour;
    const char* ampm = "";
    if (mode12h) {
        ampm = (dispHour >= 12) ? "PM" : "AM";
        dispHour = dispHour % 12;
        if (dispHour == 0) dispHour = 12;
    }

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
        for (int i = 0; i < 6; ++i) {
            if (nextD[i] != curDigits_[i]) {
                prevDigits_[i] = curDigits_[i];
                curDigits_[i] = nextD[i];
                animStartMs_[i] = nowMs;
            }
        }
    }

    bool anyAnim = false;
    float prog[6];
    for (int i = 0; i < 6; ++i) {
        if (animStartMs_[i] == 0) {
            prog[i] = 1.0f;
        } else {
            const uint32_t el = nowMs - animStartMs_[i];
            if (el >= SCROLL_MS) {
                prog[i] = 1.0f;
                prevDigits_[i] = curDigits_[i];
                animStartMs_[i] = 0;
            } else {
                prog[i] = static_cast<float>(el) / static_cast<float>(SCROLL_MS);
                anyAnim = true;
            }
        }
    }

    const bool suppressBallast = empActive || anyAnim || !tubeFxOn || (cfg.tubeAgedBallast == 0);
    agedBallast_.update(nowMs, tubeFxOn ? cfg.tubeAgedBallast : 0, 4, suppressBallast);

    const bool colonOn = (((nowMs / 500) % 2) == 0);

    if (dial == 1) {
        renderGiantMinimal(gfx, snap, cfg, effWmo, effDay, effTemp, effHum, effBft,
                           nextD, prog, colonOn, ampm, mode12h, hasWx, fxEnabled,
                           nowMs, shiftX, shiftY);
    } else if (dial == 2) {
        renderDualClimate(gfx, snap, cfg, effWmo, effDay, effTemp, effHum, effBft,
                          nextD, prog, colonOn, ampm, mode12h, hasWx, fxEnabled,
                          nowMs, shiftX, shiftY);
    } else if (dial == 3) {
        renderM3eEarth(gfx, snap, cfg, effWmo, effDay, effTemp, effHum, effBft,
                       nextD, prog, colonOn, ampm, mode12h, hasWx, fxEnabled,
                       nowMs, shiftX, shiftY);
    } else {
        renderPsClock(gfx, snap, cfg, effWmo, effDay, effTemp, effHum, effBft,
                      nextD, prog, colonOn, ampm, mode12h, hasWx, fxEnabled,
                      tremorTick, boltElMs, nowMs, shiftX, shiftY, tubeFxOn);
    }

    // FW-17B background sync mini dual-orbit indicator (10px) top-right when fetching
    if (snap.netSyncing) {
        const float ip = fmodf(nowMs * 0.0012f, 1.0f);
        if (dial == 0) {
            gfx.fillRect(230, 10, 17, 13, false);
            LoneTrailKit::drawDualOrbitScan(gfx, 238, 16, ip, 0.16f);
        } else if (dial == 1) {
            gfx.fillRect(222, 9, 17, 13, false);
            LoneTrailKit::drawDualOrbitScan(gfx, 230, 15, ip, 0.16f);
        } else if (dial == 3) {
            gfx.fillRect(231, 10, 16, 13, false);
            LoneTrailKit::drawDualOrbitScan(gfx, 239, 16, ip, 0.13f);
        } else {
            gfx.fillRect(231, 11, 16, 13, false);
            LoneTrailKit::drawDualOrbitScan(gfx, 239, 17, ip, 0.13f);
        }
    }

    // #FW-41 / #FW-43 / #FW-44: Steady-state isolated single-digit aging twitch (OUTSIDE digitRect = 0 px diff!)
    if (tubeFxOn && cfg.ballastAgingEn && cfg.tubeAgedBallast >= 1 && gfx.grayEnabled() && !empActive &&
        agingDigitRect_.x0 >= 0) {
        VfdTubeFx::applyGrayBallastTwitch(gfx, nowMs, cfg.tubeAgedBallast, -1, nullptr, cfg.ballastAgingFreq,
                                          agingDigitRect_.x0, agingDigitRect_.y0,
                                          agingDigitRect_.x1, agingDigitRect_.y1);
    }
}

// ============================================================================
// V3.8.30-R2: Spatial choreography for the physical VFD micro-arc engine.
//   Styles 0..3 (dot-matrix / 7-segment) -> 43 independent zones:
//     2 vertical dividers (fastest) + 4 left weather rows + halftone cloud strip
//     + top-right weather block + 4 big digits split into 7 real stroke clusters
//     each (28) + colon + bottom seconds bar + 5 right-wing components.
//   Style 4 (80s car-deck) -> 20 zones:
//     3 slanted header plaques + 3 left tide/brightness blocks + 4 big digits as
//     upper/lower half blocks (8) + colon + S1 + S2 (stubborn) + SEC/AM badge
//     + bottom 30-segment seconds bar split into two wave halves.
//   All boxes derive from the real drawing coordinates inside render(); the
//   burn-in micro-shift (shiftX/shiftY) is reproduced so boxes track elements.
// ============================================================================
uint8_t AppClock::getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                               WakeZone* outZones, uint8_t maxZones) const {
    if (outZones == nullptr || maxZones == 0) return 0;

    // Exactly the same burn-in micro-shift as render(): DX/DY indexed by snap.minute & 3
    int shiftX = 0;
    int shiftY = 0;
    if (cfg.burnInShiftEnabled) {
        static constexpr int8_t DX[4] = {0, 1, 0, -1};
        static constexpr int8_t DY[4] = {0, 0, 1, 0};
        const uint8_t idx = (snap.minute) & 0x03;
        shiftX = DX[idx];
        shiftY = DY[idx];
    }

    uint8_t n = 0;
    // Every box is clamped into the real 256x64 panel (x 0..255, y 0..63,
    // x + w <= 256, y + h <= 64); a negative origin eats into w/h first.
    auto add = [&](int x, int y, int w, int h, uint8_t startPct, uint8_t lockPct,
                   uint8_t flags, uint8_t group) {
        if (n >= maxZones) return;
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x > 252) x = 252;               // FW-05: real 253x63 panel bounds
        if (y > 62) y = 62;
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        if (w > 253 - x) w = 253 - x;
        if (h > 63 - y) h = 63 - y;
        outZones[n].x = static_cast<uint16_t>(x);
        outZones[n].y = static_cast<uint8_t>(y);
        outZones[n].w = static_cast<uint16_t>(w);
        outZones[n].h = static_cast<uint8_t>(h);
        outZones[n].startPct = startPct;
        outZones[n].lockPct = lockPct;
        outZones[n].flags = flags;
        outZones[n].group = group;
        ++n;
    };

    const uint8_t dial = (cfg.clockStyle <= 3) ? cfg.clockStyle : 0; // #FW-45: M3E 0..3, Rhine clamps below
    if (cfg.uiTheme == 1) {
        const uint8_t rDial = (dial <= 2) ? dial : 0;
        if (rDial == 0) {
            add(2, 1, 80, 12, 5, 24, WZ_FAST, 0);      // weather stamp
            add(198, 2, 50, 9, 10, 32, WZ_NO_JITTER, 0); // RA text
            add(46, 17, 112, 34, 16, 48, 0, 1);        // hero
            add(190, 17, 34, 28, 28, 62, 0, 2);        // seconds
            add(2, 53, 58, 10, 56, 82, 0, 3);          // date
            add(74, 52, 116, 11, 64, 90, WZ_NO_JITTER, 3); // vernier rail
            add(204, 53, 44, 10, 72, 96, 0, 3);        // env
        } else if (rDial == 1) {
            add(3, 3, 18, 42, 6, 30, 0, 0);            // vertical stamp bar
            add(8, 49, 10, 9, 12, 36, 0, 0);           // star
            add(94, 1, 66, 6, 12, 32, WZ_NO_JITTER, 1); // AD ASTRA
            add(58, 10, 132, 44, 18, 52, 0, 1);        // hero 44
            add(238, 6, 14, 51, 34, 74, WZ_NO_JITTER, 2); // fuel bar
        } else {
            add(4, 1, 24, 11, 5, 24, WZ_FAST, 0);      // moon icon
            add(4, 14, 104, 36, 14, 46, 0, 1);         // hero 36
            add(108, 14, 16, 12, 24, 56, WZ_NO_JITTER, 1); // seconds
            add(4, 52, 62, 10, 52, 80, 0, 2);          // date
            add(132, 3, 119, 27, 26, 58, 0, 3);        // card 1
            add(132, 34, 119, 27, 42, 78, 0, 3);       // card 2
        }
        return n;
    }
    const bool mode12h = !cfg.clock24h;
    uint8_t dispHour = snap.hour;
    if (mode12h) {
        dispHour = dispHour % 12;
        if (dispHour == 0) dispHour = 12;
    }
    const uint8_t wkD[6] = {
        static_cast<uint8_t>(dispHour / 10), static_cast<uint8_t>(dispHour % 10),
        static_cast<uint8_t>(snap.minute / 10), static_cast<uint8_t>(snap.minute % 10),
        static_cast<uint8_t>(snap.second / 10), static_cast<uint8_t>(snap.second % 10)
    };

    // ------------------------------------------------------------------
    // #FW-40 Dial 1: Scheme 1 (left h=56 HH:MM + mid vertical date + right r=25 ring)
    // ------------------------------------------------------------------
    if (dial == 1) {
        add(4 + shiftX, 3 + shiftY, 146, 56, 12, 48, 0, 1);
        add(154 + shiftX, 10 + shiftY, 39, 42, 26, 62, WZ_NO_JITTER, 2);
        add(195 + shiftX, 3 + shiftY, 56, 56, 38, 86, 0, 3);
        return n;
    }

    // ------------------------------------------------------------------
    // #FW-45 Dial 3: M3E 4/4 Live Geostationary Earth
    // ------------------------------------------------------------------
    if (dial == 3) {
        add(4 + shiftX, 3 + shiftY, 92, 23, 8, 42, 0, 1);
        add(4 + shiftX, 28 + shiftY, 86, 13, 18, 54, WZ_NO_JITTER, 2);
        add(100 + shiftX, 18 + shiftY, 152, 44, 24, 88, 0, 3);
        return n;
    }

    // ------------------------------------------------------------------
    // #FW-40 Dial 2: 3-tile M3E Bento (left main card + right IN/OUT cards)
    // ------------------------------------------------------------------
    if (dial == 2) {
        add(2 + shiftX, 2 + shiftY, 125, 59, 10, 48, 0, 1);
        add(131 + shiftX, 2 + shiftY, 120, 28, 24, 64, 0, 2);
        add(131 + shiftX, 33 + shiftY, 120, 28, 38, 82, 0, 3);
        return n;
    }

    // ------------------------------------------------------------------
    // FW-12 Dial 0: 3-LAYER WEATHER (former PS 46px weather clock + left column)
    // ------------------------------------------------------------------
    // Layer 3 background far clouds (sparse, slow)
    add(72 + shiftX, 2 + shiftY, 118, 54, 4, 28, WZ_SPARSE_SPARK, 2);
    // FW-13 P1: left info column expanded to w=72; exact hero boxes from buildHeroLayout()
    add(1 + shiftX, 1 + shiftY, 72, 15, 7, 30, 0, 1);
    add(1 + shiftX, 16 + shiftY, 72, 15, 12, 38, 0, 1);
    add(1 + shiftX, 31 + shiftY, 72, 26, 18, 48, 0, 1);

    HeroLayout L;
    buildHeroLayout(wkD, shiftX, shiftY, L);
    for (int d = 0; d < 4; ++d) {
        const uint8_t grp = static_cast<uint8_t>(3 + d);
        add(L.boxX[d], L.y, L.boxW[d], 23, static_cast<uint8_t>(18 + d * 7),
            static_cast<uint8_t>(48 + d * 10), 0, grp);
        add(L.boxX[d], L.y + 23, L.boxW[d], 23, static_cast<uint8_t>(22 + d * 7),
            static_cast<uint8_t>(54 + d * 10), 0, grp);
    }
    // Colon + 20px seconds from exact layout (tracks narrow digit '1' offsets too)
    add(L.colonX, L.y, L.colonW, 46, 34, 64, WZ_NO_JITTER, 7);
    add(L.secX - 2, L.secY, L.secW[0] + M3eKit::heroMetrics(20).gap + L.secW[1] + 4, 20, 46, 82, 0, 7);
    // Bottom M3 gap 60s track = stubborn tail
    add(4 + shiftX, 56 + shiftY, 245, 6, 56, 96, WZ_STUBBORN | WZ_NO_JITTER, 8);
    return n;
}
