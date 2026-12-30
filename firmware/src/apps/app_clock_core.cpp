#include "apps/app_clock_internal.h"
#include "ui/m3e_kit.h"
#include "ui/vfd_tube_fx.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

AppClock::PcDashGetter AppClock::pcDashGetter_ = nullptr;
AppClock::ShortEmpFn AppClock::shortEmpFn_ = nullptr;

namespace clock_internal {

EarthHorizonRenderer gEarthHorizon;

const char* const WEEK_NAMES[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
const char* const WEEK_NAMES_CN[7] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};

void drawOflGrayClock(GfxCanvas& gfx, const RhineOflFont& font, const char* txt, int x, int y, uint8_t lv) {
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
void drawClockMarqueeMix(GfxCanvas& gfx, int x, int y, int maxW, const char* txt, uint32_t nowMs, uint8_t lv) {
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

void drawDashAreaWave(GfxCanvas& gfx, int x0, int yBot, int w, int maxH,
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

void drawCompactWxIcon(GfxCanvas& gfx, int x, int y, uint8_t wmo, bool isDay) {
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

const char* wmoCondCn(uint8_t code) {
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

const char* wmoCondEn(uint8_t code, bool isDay) {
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
uint8_t wmoRainTier(uint8_t code) {
    if (code >= 51 && code <= 55) return 1;
    if (code == 56 || code == 57 || code == 61 || code == 66 || code == 68) return 2;
    if (code == 63 || code == 67 || code == 80 || code == 81) return 3;
    if (code == 65 || code == 82 || code >= 95) return 4;
    return 0;
}

bool wmoIsSnow(uint8_t code) {
    return code == 68 || (code >= 71 && code <= 77) || code == 85 || code == 86;
}

bool wmoIsShower(uint8_t code) {
    return code >= 80 && code <= 82;
}


uint32_t xorshift32(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

float rand01(uint32_t& s) {
    return static_cast<float>(xorshift32(s) & 0xFFFFu) / 65536.0f;
}

uint32_t quickHash(uint32_t a, uint32_t b) {
    uint32_t h = (a * 2654435761UL) ^ (b * 2246822519UL);
    h ^= h >> 15;
    h *= 0x85EBCA6BUL;
    h ^= h >> 13;
    return h;
}

const WxDemoPreset kWxDemoTable[22] = {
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

} // namespace clock_internal

using namespace clock_internal;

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

void AppClock::onEnter(const SensorSnapshot&, const DeviceSettings& cfg) {
    digitsPrimed_ = false;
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

void AppClock::render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    gfx.clear(false);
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
