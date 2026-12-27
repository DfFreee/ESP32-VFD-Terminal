#include "apps/app_clock.h"
#include "ui/m3e_kit.h"
#include "ui/lone_trail_kit.h"
#include <math.h>
#include <stdio.h>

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

static const char* wmoCondEn(uint8_t code) {
    if (code == 0) return "SUN";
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

void AppClock::onEnter(const SensorSnapshot&, const DeviceSettings&) {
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
}

bool AppClock::onWheel(WheelEvent ev, const SensorSnapshot&, DeviceSettings& cfg) {
    if (ev == WheelEvent::OK_SHORT) {
        // FW-12: short-press OK cycles the 3 curated M3E dials (3-Layer Weather / Giant Minimal / Dual Climate)
        cfg.clockStyle = static_cast<uint8_t>((cfg.clockStyle + 1u) % 3u);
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
                    for (int i = 0; i < rw; ++i) rowBuf[i] = gfx.getPixel(x0 + i, y) ? 1 : 0;
                    for (int i = 0; i < rw; ++i) {
                        const int src = i - shift;
                        const bool on = (src >= 0 && src < rw) ? (rowBuf[src] != 0) : false;
                        gfx.setPixel(x0 + i, y, on);
                    }
                }
            }
            for (int k = 0; k < 7; ++k) {
                const uint32_t h = quickHash(phaseTick * 7UL + k, 0xE31u);
                const int sx = x0 + static_cast<int>(h % static_cast<uint32_t>(cw));
                const int sy = y0 + static_cast<int>((h >> 8) % static_cast<uint32_t>(ch));
                gfx.setPixel(sx, sy, true);
            }
        } else if (elMs < 260UL) {
            const bool sagFrame = ((phaseTick % 3UL) == 0);
            const int barY = y0 + static_cast<int>((elMs * static_cast<uint32_t>(ch)) / 260UL);
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    if (y == barY) {
                        if (((x + static_cast<int>(phaseTick)) & 3) != 0) gfx.xorPixel(x, y);
                    } else if (gfx.getPixel(x, y)) {
                        const uint32_t h = quickHash(static_cast<uint32_t>(x * 31 + y * 17), phaseTick);
                        if (sagFrame ? ((h & 7u) < 5u) : ((h & 7u) < 2u)) {
                            gfx.setPixel(x, y, false);
                        }
                    }
                }
            }
        } else {
            for (int y = y0; y < y1; y += 2) {
                for (int x = x0; x < x1; x += 2) {
                    if (gfx.getPixel(x, y)) {
                        const uint32_t h = quickHash(static_cast<uint32_t>(x * 13 + y * 29), phaseTick);
                        if ((h & 15u) == 0) gfx.setPixel(x, y, false);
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
                for (int i = 0; i < rw; ++i) rowBuf[i] = gfx.getPixel(x0 + i, y) ? 1 : 0;
                for (int i = 0; i < rw; ++i) {
                    const int src = i - shift;
                    const bool on = (src >= 0 && src < rw) ? (rowBuf[src] != 0) : false;
                    gfx.setPixel(x0 + i, y, on);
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
                if (((i + b) & 1) == 0) gfx.setPixel(tx + i, ty, true);
            }
        }
        for (int k = 0; k < 6; ++k) {
            const uint32_t h = quickHash(phaseTick * 7UL + k, 0xE31u);
            const int sx = x0 + static_cast<int>(h % static_cast<uint32_t>(cw));
            const int sy = y0 + static_cast<int>((h >> 8) % static_cast<uint32_t>(ch));
            gfx.setPixel(sx, sy, true);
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
            for (int i = 0; i < rw; ++i) rowBuf[i] = gfx.getPixel(x0 + i, y) ? 1 : 0;
            for (int i = 0; i < rw; ++i) {
                const int src = i - shift;
                const bool on = (src >= 0 && src < rw) ? (rowBuf[src] != 0) : false;
                gfx.setPixel(x0 + i, y, on);
            }
        }
    }

    // Decaying ionization pixel drop-out on lit pixels (primary & immediate neighbor)
    if (severity >= 0.35f) {
        const uint32_t dropProb256 = static_cast<uint32_t>(empEnergy * 72.0f);
        if (dropProb256 >= 5u) {
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    if (gfx.getPixel(x, y)) {
                        const uint32_t h = quickHash(static_cast<uint32_t>(x * 31 + y * 17), phaseTick);
                        if ((h & 0xFFu) < dropProb256) {
                            gfx.setPixel(x, y, false);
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
        gfx.setPixel(sx, sy, true);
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
    for (int i = 0; i < count; ++i) {
        const int px = cx + pts[i * 2];
        const int py = cy + pts[i * 2 + 1];
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                gfx.setPixel(px + dx, py + dy, false);
    }
    for (int i = 0; i < count; ++i) {
        gfx.setPixel(cx + pts[i * 2], cy + pts[i * 2 + 1], true);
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
    if (rTier > 0) {
        const float slant = computeRainSlant(rTier, bft);
        for (int i = 0; i < MAX_DROPS; ++i) {
            if (!drops_[i].active) continue;
            const int len = drops_[i].len;
            for (int k = 0; k < len; ++k) {
                const int rx = static_cast<int>(roundf(drops_[i].x - static_cast<float>(k) * slant));
                const int ry = static_cast<int>(roundf(drops_[i].y)) - k;
                gfx.setPixel(rx, ry, true);
            }
        }
        for (int i = 0; i < MAX_SPLASH; ++i) {
            if (!splashes_[i].active) continue;
            const int sx = splashes_[i].x;
            const int sy = splashes_[i].y;
            const int spr = splashes_[i].age;
            gfx.setPixel(sx, sy, true);
            gfx.setPixel(sx - 1 - spr, sy - 1, true);
            gfx.setPixel(sx + 1 + spr, sy - 1, true);
            if (splashes_[i].big || spr >= 1) {
                gfx.setPixel(sx - 2 - spr, sy - 2, true);
                gfx.setPixel(sx + 2 + spr, sy - 2, true);
            }
        }
        if (dropSlideActive_) {
            const int bx = static_cast<int>(roundf(dropSlideX_));
            const int by = static_cast<int>(roundf(dropSlideY_));
            gfx.fillRect(bx, by, 2, 2, true);
            gfx.setPixel(bx, by + 2, true);
        }
    }

    // 2) Snowflakes (density ladder + wind-coupled horizontal blizzard on heavy/blizzard)
    if (wmoIsSnow(wmo)) {
        int snowCnt = (wmo == 68) ? 6 : ((wmo == 71) ? 9 : ((wmo == 73) ? 13 : ((wmo == 75) ? 16 : ((wmo == 86) ? MAX_FLAKES : 10))));
        snowCnt = static_cast<int>(lroundf(static_cast<float>(snowCnt) * wxBlend_));
        if (snowCnt < 1) snowCnt = 1;
        for (int i = 0; i < snowCnt && i < MAX_FLAKES; ++i) {
            const int cx = static_cast<int>(roundf(flakes_[i].x));
            const int cy = static_cast<int>(roundf(flakes_[i].y));
            if (flakes_[i].big || wmo == 86) {
                gfx.setPixel(cx, cy, true);
                gfx.setPixel(cx - 2, cy, true); gfx.setPixel(cx + 2, cy, true);
                gfx.setPixel(cx, cy - 2, true); gfx.setPixel(cx, cy + 2, true);
                gfx.setPixel(cx - 1, cy - 1, true); gfx.setPixel(cx + 1, cy - 1, true);
                gfx.setPixel(cx - 1, cy + 1, true); gfx.setPixel(cx + 1, cy + 1, true);
            } else {
                gfx.setPixel(cx, cy, true);
                gfx.setPixel(cx - 1, cy, true); gfx.setPixel(cx + 1, cy, true);
                gfx.setPixel(cx, cy - 1, true); gfx.setPixel(cx, cy + 1, true);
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
    // 2px dark halo first, then the solid 2px ionised core on top
    for (int i = 0; i < 6; ++i) {
        gfx.drawLine(pts[i][0] - 1, pts[i][1], pts[i + 1][0] - 1, pts[i + 1][1], false);
        gfx.drawLine(pts[i][0] + 2, pts[i][1], pts[i + 1][0] + 2, pts[i + 1][1], false);
    }
    for (int i = 0; i < 6; ++i) {
        gfx.drawLine(pts[i][0],     pts[i][1], pts[i + 1][0],     pts[i + 1][1], true);
        gfx.drawLine(pts[i][0] + 1, pts[i][1], pts[i + 1][0] + 1, pts[i + 1][1], true);
    }
    // Ground-impact spark cluster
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
        snprintf(buf, sizeof(buf), "%s %.0fC", wmoCondEn(effWmo), effTemp);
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

static void psCloudBlob(GfxCanvas& gfx, float cx, float cy, float r, bool dense) {
    const int x0 = static_cast<int>(floorf(cx - r - 1.0f));
    const int x1 = static_cast<int>(ceilf(cx + r + 1.0f));
    const int y0 = static_cast<int>(floorf(cy - r - 1.0f));
    const int y1 = static_cast<int>(ceilf(cy + r + 1.0f));
    const float r2 = r * r;
    for (int y = y0; y <= y1; ++y) {
        if (y < 0 || y >= GfxCanvas::H) continue;
        for (int x = x0; x <= x1; ++x) {
            if (x < 0 || x >= GfxCanvas::W) continue;
            const float dx = x + 0.5f - cx;
            const float dy = y + 0.5f - cy;
            if (dx * dx + dy * dy > r2) continue;
            const bool on = dense ? (((x & 1) == 0) && ((y & 1) == 0))
                                  : (((x & 1) == 0) && ((y & 1) == 0) && ((((x >> 1) + (y >> 1)) & 1) == 0));
            if (on) gfx.setPixel(x, y, true);
        }
    }
}

static void psCloudPuff(GfxCanvas& gfx, float cx, float cy, float r, bool dense) {
    psCloudBlob(gfx, cx, cy, r, dense);
    psCloudBlob(gfx, cx + r * 0.92f, cy + r * 0.24f, r * 0.78f, dense);
    psCloudBlob(gfx, cx - r * 0.92f, cy + r * 0.28f, r * 0.72f, dense);
    psCloudBlob(gfx, cx - r * 0.18f, cy - r * 0.36f, r * 0.68f, dense);
    psCloudBlob(gfx, cx + r * 1.55f, cy + r * 0.42f, r * 0.52f, dense);
}

// FW-09: top-right QUARTER sun centered near (252, 0) -- sparse ordered halftone (12.5/25%) + soft shimmer rays
static void psQuarterSun(GfxCanvas& gfx, float cx, float cy, float r, float t) {
    const float r2 = r * r;
    const int x0 = static_cast<int>(floorf(cx - r));
    const int y1 = static_cast<int>(ceilf(cy + r));
    for (int y = 0; y <= y1 && y < GfxCanvas::H; ++y) {
        for (int x = x0; x <= 252 && x < GfxCanvas::W; ++x) {
            if (x < 0) continue;
            const float dx = x + 0.5f - cx;
            const float dy = y + 0.5f - cy;
            const float d2 = dx * dx + dy * dy;
            if (d2 > r2) continue;
            const float rr = sqrtf(d2);
            const bool on = (rr < r * 0.62f) ? (((x & 1) == 0) && ((y & 1) == 0))
                                             : (((x & 1) == 0) && ((y & 1) == 0) && ((((x >> 1) + (y >> 1)) & 1) == 0));
            if (on) gfx.setPixel(x, y, true);
        }
    }
    // soft micro-shimmer diagonal rays from the corner
    const float breathe = 0.5f + 0.5f * sinf(t * 1.6f);
    for (int k = 0; k < 3; ++k) {
        const float ang = 2.42f - k * 0.17f + 0.03f * sinf(t * 0.9f + k);
        const int r0 = static_cast<int>(r * 1.06f);
        const int r1 = static_cast<int>(r * (1.25f + 0.14f * breathe));
        for (int rr = r0; rr <= r1; rr += 2) {
            const int px = static_cast<int>(lroundf(cx + cosf(ang) * rr));
            const int py = static_cast<int>(lroundf(cy + sinf(ang) * rr));
            if (px >= 0 && px < GfxCanvas::W && py >= 0 && py < GfxCanvas::H) gfx.setPixel(px, py, true);
        }
    }
}

static void psDrawMoon(GfxCanvas& gfx, int cx, int cy, float r, bool blink) {
    // sparse ordered halftone crescent (Layer 3 discipline)
    for (int y = static_cast<int>(cy - r - 1); y <= static_cast<int>(cy + r + 1); ++y) {
        if (y < 0 || y >= GfxCanvas::H) continue;
        for (int x = static_cast<int>(cx - r - 1); x <= static_cast<int>(cx + r + 1); ++x) {
            if (x < 0 || x >= GfxCanvas::W) continue;
            const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            const float d2 = dx * dx + dy * dy;
            if (d2 > r * r) continue;
            const float cdx = x + 0.5f - (cx + r * 0.52f), cdy = y + 0.5f - (cy - r * 0.38f);
            if (cdx * cdx + cdy * cdy < r * r * 0.86f) continue;
            if (((x & 1) == 0) && ((y & 1) == 0)) gfx.setPixel(x, y, true);
        }
    }
    if (blink) {
        const int bx = static_cast<int>(cx + r * 0.55f), by = static_cast<int>(cy - r * 0.4f);
        gfx.setPixel(bx, by, true); gfx.setPixel(bx - 1, by, true); gfx.setPixel(bx, by - 1, true);
    }
}

// FW-11: horizontal silky wisp of thin fog (no checkerboard, no solid slab).
// Round/tapered ends, sin(x) undulating centerline, sparse horizontal dashes (~8-12% duty),
// 1.5-3.5 px/s slow drift; bottom wisps are strictly clamped to y <= 54 (Y=58 track untouched).
static void psFogWisp(GfxCanvas& gfx, float cx, float cy, float len, float t, uint8_t seed, bool clampBottom) {
    const float half = len * 0.5f;
    const int xStart = static_cast<int>(floorf(cx - half));
    const int xEnd = static_cast<int>(ceilf(cx + half));
    const float wavePhase = static_cast<float>(seed) * 1.37f + t * 0.35f;
    for (int x = xStart; x <= xEnd; ++x) {
        if (x < 0 || x >= GfxCanvas::W) continue;
        const float u = (static_cast<float>(x) - cx) / half;
        if (u <= -1.0f || u >= 1.0f) continue;
        const float env = sqrtf(fmaxf(0.0f, 1.0f - u * u));
        if (env < 0.08f) continue;
        // Horizontal short-thread dash pattern: ~1 px every 5 px, occasional 2px dash in body.
        const int phase = (x + static_cast<int>(seed) * 13) % 5;
        bool dash = (phase == 0);
        if (phase == 1 && env > 0.55f && ((x + static_cast<int>(seed)) % 3 == 0)) dash = true;
        if (!dash) continue;
        const uint32_t hs = (static_cast<uint32_t>(x) * 2654435761u + static_cast<uint32_t>(seed) * 97u + 13u) >> 16;
        // Taper: tips thin out into sparse single dots (no solid rounded blobs).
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
        // Occasional 2px short horizontal dash on the same row (never vertical checker).
        if (phase == 0 && env > 0.68f && ((hs >> 12) % 4u) == 0u) {
            const int x2 = x + 1;
            if (x2 >= 0 && x2 < GfxCanvas::W && (!clampBottom || y <= 54)) gfx.setPixel(x2, y, true);
        }
    }
}

void AppClock::buildHeroLayout(const uint8_t digits[6], int shiftX, int shiftY, HeroLayout& out) const {
    out.height = 46;
    out.y = 4 + shiftY;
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
    out.secY = (tempBadgeDial_ ? 22 : 30) + shiftY;   // badge dial shifts 20px seconds up to free right-bottom zone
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
    // Pass 1: pure-black 1px moat around every foreground pixel
    for (int band = 0; band < GfxCanvas::BANDS; ++band) {
        for (int x = 0; x < GfxCanvas::W; ++x) {
            const uint8_t v = mask[band][x];
            if (!v) continue;
            for (int b = 0; b < 8; ++b) {
                if (!(v & (0x80u >> b))) continue;
                const int y = band * 8 + b;
                if (y >= GfxCanvas::H) continue;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        gfx.setPixel(x + dx, y + dy, false);
                    }
                }
            }
        }
    }
    // Pass 2: foreground bright pixels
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
            psCloudPuff(gfx, cx, CY[i], RR[i], true);
        }
    } else if (overcast) {
        // 6-8 thick multi-layer large clouds filling the upper sky, NO sun/moon
        const int total = 8;
        const int cnt = max(2, static_cast<int>(ceilf(static_cast<float>(total) * blend)));
        const float drift = fmodf(simSec_ * (1.4f + static_cast<float>(effBft) * 0.55f), 320.0f);
        for (int i = 0; i < cnt; ++i) {
            const float cx = fmodf(static_cast<float>(i) * 38.0f + drift + ((i & 1) ? 12.0f : 0.0f), 300.0f) - 20.0f;
            const float cy = 3.0f + static_cast<float>(i % 3) * 2.6f;
            const float rr = 12.5f + static_cast<float>(i % 4) * 2.0f;
            psCloudPuff(gfx, cx, cy, rr, true);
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

    // FW-09: 1-2 frame cloud-internal flash ~0.25s BEFORE the main bolt/EMP
    if (cloudFlashStartMs_ != 0 && effWmo >= 95) {
        const uint32_t fel = nowMs - cloudFlashStartMs_;
        if (fel < 250UL && (fel < 50UL || (fel >= 95UL && fel < 145UL))) {
            for (int k = 0; k < 2; ++k) {
                const int cx = ((k == 0 ? 92 : 176) + static_cast<int>(cloudPhaseA_ * 0.35f) + k * 37) % 210 + 18;
                gfx.fillRoundRect(cx - 9, 7, 19, 7, 3, false);
                gfx.fillRoundRect(cx - 7, 8, 15, 5, 2, true);
                gfx.setPixel(cx - 11, 9, true); gfx.setPixel(cx + 10, 8, true);
                gfx.setPixel(cx - 10, 11, true); gfx.setPixel(cx + 11, 10, true);
            }
        }
    }

    // Clear / partly night: stars + slow twinkle + rare 0.5s meteor every 25~45s near top-right sky
    if (!effDay && (clear || partly)) {
        static const int STARS[10][2] = {
            {198, 17}, {210, 26}, {248, 5}, {216, 55}, {202, 57},
            {247, 54}, {228, 23}, {235, 56}, {168, 8}, {124, 6}
        };
        const int step = static_cast<int>(t * 2.5f);
        for (int i = 0; i < 10; ++i) {
            if (((step + i * 3) % 5) == 0) continue;
            gfx.setPixel(STARS[i][0], STARS[i][1], true);
        }
        if ((step & 1) == 0) {
            const int sx = 214, sy = 24;
            gfx.setPixel(sx, sy, true); gfx.setPixel(sx - 1, sy, true); gfx.setPixel(sx + 1, sy, true);
            gfx.setPixel(sx, sy - 1, true); gfx.setPixel(sx, sy + 1, true);
        }
        const float cyc = fmodf(t + 3.0f, 34.0f);   // deterministic 25~45s window, 0.5s meteor
        if (cyc < 0.5f) {
            const float p = cyc / 0.5f;
            const int mx = 214 + static_cast<int>(p * 26.0f);
            const int my = 3 + static_cast<int>(p * 12.0f);
            for (int k = 0; k < 7; ++k) {
                const int px = mx - k * 2;
                const int py = my - (k * 2) / 2;
                if (px >= 0 && px < GfxCanvas::W && py >= 0 && py < GfxCanvas::H) gfx.setPixel(px, py, true);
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
        bool drop = false, core = false;
        evalDigitTubeFx(i, tubeFxOn, boltElMs, drop, core);
        if (drop) {
            gfx.fillRect(bx, by, w, h, false);
        } else if (core) {
            gfx.fillRect(bx, by, w, h, false);
            gfx.drawRect(bx + 1, by + 1, w - 2, h - 2, true);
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
        const float sev = queryEmpSeverity(i, tubeFxOn, boltElMs);
        if (sev > 0.0f) {
            applyEmpGlitch(gfx, bx, by, w, h, boltElMs, nowMs, tubeFxOn, sev);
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
            gfx.fillRect(bx, by, w, h, false);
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
        const float sev = queryEmpSeverity(6, tubeFxOn, boltElMs);
        if (sev > 0.0f) {
            applyEmpGlitch(gfx, bx, by, w, h, boltElMs, nowMs, tubeFxOn, sev);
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
                gfx.fillRect(bx, by, w, h, false);
            } else if (core) {
                gfx.fillRect(bx, by, w, h, false);
                gfx.drawRect(bx, by, w, h, true);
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
                M3eKit::drawHeroGlyph(gfx, static_cast<char>('0' + prevDigits_[idx]),
                                      bx, by + offPrev, h, true, false, by, by + h);
                M3eKit::drawHeroGlyph(gfx, static_cast<char>('0' + curDigits_[idx]),
                                      bx, by + offCur, h, true, false, by, by + h);
            } else {
                M3eKit::drawHeroGlyph(gfx, static_cast<char>('0' + curDigits_[idx]),
                                      bx, by, h, true, true);
            }
            const float sev = queryEmpSeverity(idx, tubeFxOn, boltElMs);
            if (sev > 0.0f) {
                applyEmpGlitch(gfx, bx, by, w, h, boltElMs, nowMs, tubeFxOn, sev);
            }
            sx += w + smGap;
        }
    }

    // FW-13 P1: 12H AM/PM moved above the 20px seconds (y=14), never touches seconds bottom-right
    if (mode12h && ampm && ampm[0]) {
        M3eKit::drawText35RightHalo(gfx, ampm, 249 + shiftX, 14 + shiftY, true, 4);
    }

    // Small DND mute mark near the 20px seconds (top-right of stage)
    if (cfg.dnd_mute) {
        const int mx = 247 + shiftX;
        const int my = 31 + shiftY;
        for (int k = 0; k < 5; ++k) {
            gfx.setPixel(mx + k, my + k, true);
            gfx.setPixel(mx + 4 - k, my + k, true);
        }
    }

    // Bottom M3 gap linear 60-second track (Y=58)
    M3eKit::drawM3LinearGapTrack(gfx, 6 + shiftX, 242 + shiftX, 58 + shiftY,
                                 static_cast<float>(snap.second) / 60.0f, true);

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
                    if (py < 0) break; // strictly clamped y >= 0
                    gfx.setPixel(x, py, true);
                }
            }
        }
        // Bottom Y=58 track: 2-3 soft rounded low snow ridges (1-2px high, 10-22px wide), no x+=2 sawtooth.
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
                        const int yy = 57 - k + shiftY; // 56/57 only: track at Y=58 untouched
                        if (yy >= 0 && yy < 58) gfx.setPixel(xx, yy, true);
                    }
                }
            }
        }
    }

    // FW-09: minimal temp micro-badge dial (right of 46px digits, under shifted 20px seconds, 1px black halo)
    if (tempBadgeDial_ && hasWx) {
        char tb[32];
        if (zh) snprintf(tb, sizeof(tb), "%d°%s", static_cast<int>(lroundf(effTemp)), wmoCondCn(effWmo));
        else    snprintf(tb, sizeof(tb), "%d°%s", static_cast<int>(lroundf(effTemp)), wmoCondEn(effWmo));
        int bw = gfx.measureTextMix(tb);
        if (bw > 36) {
            snprintf(tb, sizeof(tb), "%d°", static_cast<int>(lroundf(effTemp)));
            bw = gfx.measureTextMix(tb);
        }
        int tx = 250 - bw;
        if (tx < 214) tx = 214;
        gfx.drawTextMixHalo(tx, 47, tb);
    }

    // ---- Layer 1 (foreground): dynamic rain/snow/wind particles with 1px black moat ----
    if (fxEnabled && hasWx) {
        GfxCanvas fg(gClockFgMask);
        fg.clear(false);
        drawWeatherParticles(fg, effWmo, effBft, nowMs);
        compositeFgWithMoat(gfx, gClockFgMask);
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

        // Outdoor weather filled inverse capsule: [晴 24°] / [SUN 24°]
        char pillTxt[28];
        if (hasWx) {
            if (zh) snprintf(pillTxt, sizeof(pillTxt), "%s %.0f°", wmoCondCn(effWmo), effTemp);
            else    snprintf(pillTxt, sizeof(pillTxt), "%s %.0f°", wmoCondEn(effWmo), effTemp);
        } else {
            snprintf(pillTxt, sizeof(pillTxt), "--");
        }
        int tw = gfx.measureTextMix(pillTxt);
        int pillW = tw + 8;
        if (pillW < 24) pillW = 24;
        if (pillW > 66) pillW = 66;
        const int pillX = 8 + lx;
        const int pillY = 2 + ly;
        M3eKit::drawPillFilled(gfx, pillX, pillY, pillW, 14, true, true);
        // FW-13 P1: clip over-wide weather capsule text (wmoCondEn(82)=HVY, 3 chars) inside pill
        if (tw <= pillW - 8) gfx.drawTextMix(pillX + (pillW - tw) / 2, pillY + 2, pillTxt, false);
        else gfx.drawTextMixClipped(pillX + 4, pillY + 2, pillW - 8, pillTxt, false);

        // Row 2: outdoor humidity · Beaufort wind (mixed font; no CJK into ASCII API)
        if (hasWx) {
            char wxBuf[28];
            if (zh) snprintf(wxBuf, sizeof(wxBuf), "%u%% · %u级", static_cast<unsigned>(effHum), static_cast<unsigned>(effBft));
            else    snprintf(wxBuf, sizeof(wxBuf), "%u%% · BFT%u", static_cast<unsigned>(effHum), static_cast<unsigned>(effBft));
            gfx.drawTextMixHalo(4 + lx, 17 + ly, wxBuf);
        } else {
            M3eKit::drawTextHalo(gfx, "--%  --", 4 + lx, 19 + ly, 1, true);
        }

        // Row 3: date / weekday
        char dateBuf[28];
        if (zh) {
            snprintf(dateBuf, sizeof(dateBuf), "%02u/%02u %s", snap.month, snap.day, WEEK_NAMES_CN[snap.weekday % 7]);
        } else {
            snprintf(dateBuf, sizeof(dateBuf), "%02u/%02u %s", snap.month, snap.day, WEEK_NAMES[snap.weekday % 7]);
        }
        gfx.drawTextMixHalo(4 + lx, 27 + ly, dateBuf);

        // Outlined status pill: NTP/RTC + radar presence dot + DND mark + unread badge
        const int spX = 3 + lx;
        const int spY = 42 + ly;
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
        // FW-05: real NotificationInbox unread 8-lobe flower badge
        if (snap.unreadNotifCount > 0) {
            const int bx = 57 + lx;
            const int by = 48 + ly;
            M3eKit::drawCircleFill(gfx, bx, by, 6.4f, false);
            M3eKit::drawScallop8(gfx, bx, by, 5, nowMs * 0.0016f, true);
            char nb[4];
            snprintf(nb, sizeof(nb), "%u", static_cast<unsigned>(snap.unreadNotifCount > 9 ? 9 : snap.unreadNotifCount));
            gfx.drawText35(bx - 1, by - 2, nb, false, 4);
        }

        // EMP glitch on left column
        const float leftSev = queryEmpSeverity(7, tubeFxOn, boltElMs);
        if (leftSev > 0.0f) {
            bool leftDrop = false, leftCore = false;
            if (tubeFxOn) queryEmpTubeState(boltElMs, leftSev, leftDrop, leftCore);
            if (leftDrop) {
                gfx.fillRect(2 + lx, 1 + ly, 64, 55, false);
            } else if (leftCore) {
                for (int yy = 2 + ly; yy < 56 + ly; yy += 2) gfx.drawHLine(2 + lx, yy, 64, false);
            }
            applyEmpGlitch(gfx, 2 + lx, 1 + ly, 64, 55, boltElMs, nowMs, tubeFxOn, leftSev);
        }
    }

    // ---- Lightning bolt with 1px black moat over everything ----
    if (boltStartMs_ != 0 && boltElMs < 190UL) {
        GfxCanvas fg(gClockFgMask);
        fg.clear(false);
        drawLightningBolt(fg, boltElMs);
        compositeFgWithMoat(gfx, gClockFgMask);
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
    (void)snap; (void)cfg; (void)effTemp; (void)effHum; (void)hasWx;
    // Sparse far weather layer only (no left column / no foreground clutter): 2m readability.
    if (fxEnabled) drawPsBackdrop(gfx, effWmo, effDay, effBft, nowMs);
    GiantLayout L;
    buildGiantLayout(nextD, shiftX, shiftY, L);
    // 46px giant HH:MM centered
    for (int i = 0; i < 4; ++i) {
        drawRollHero(gfx, static_cast<uint8_t>(i), L.boxX[i], L.y, L.boxW[i], 46, prevDigits_, curDigits_, prog);
    }
    if (colonOn) {
        M3eKit::drawHeroGlyph(gfx, ':', L.colonX, L.y, 46, true, true);
    }
    // Right-side clear 20px SS centered vertically against HH:MM
    for (int i = 0; i < 2; ++i) {
        const uint8_t idx = static_cast<uint8_t>(4 + i);
        drawRollHero(gfx, idx, L.boxX[idx], L.secY, L.boxW[idx], 20, prevDigits_, curDigits_, prog);
    }
    if (mode12h && ampm && ampm[0]) {
        M3eKit::drawText35RightHalo(gfx, ampm, 249 + shiftX, 51 + shiftY, true, 4);
    }
    // Bottom full-width 60s M3 gap track
    M3eKit::drawM3LinearGapTrack(gfx, 6 + shiftX, 242 + shiftX, 58 + shiftY,
                                 static_cast<float>(snap.second) / 60.0f, true);
    // FW-13 P1: lightning bolt also renders on Giant Minimal
    if (fxEnabled && boltStartMs_ != 0) {
        const uint32_t boltElMs = static_cast<uint32_t>(nowMs - boltStartMs_);
        if (boltElMs < 190UL) drawLightningBolt(gfx, boltElMs);
    }
}

// ============================================================================
// FW-12 Dial 2 — DUAL CLIMATE: left 36px HH:MM + capsule SS + short date line;
// right two compact M3E rounded cards: outdoor weather + hi/lo, indoor AHT20.
// ============================================================================
void AppClock::renderDualClimate(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg,
                                 uint8_t effWmo, bool effDay, float effTemp, uint8_t effHum, uint8_t effBft,
                                 const uint8_t nextD[6], const float prog[6], bool colonOn, const char* ampm,
                                 bool mode12h, bool hasWx, bool fxEnabled, uint32_t nowMs,
                                 int shiftX, int shiftY) {
    const bool zh = (cfg.language == 1);
    (void)effHum;
    if (fxEnabled) {
        drawPsBackdrop(gfx, effWmo, effDay, effBft, nowMs);
        drawWeatherParticles(gfx, effWmo, effBft, nowMs);
    }
    // ---- Left half: 36px HH:MM ----
    const int h36 = 36;
    const int gap36 = M3eKit::heroMetrics(h36).gap;
    const int ty = 2 + shiftY;
    int x = 4 + shiftX;
    for (int i = 0; i < 4; ++i) {
        if (i == 2) {
            const int cw = M3eKit::heroAdvance(':', h36);
            if (colonOn) M3eKit::drawHeroGlyph(gfx, ':', x, ty, h36, true, true);
            x += cw + gap36;
        }
        const int w = M3eKit::heroAdvance(static_cast<char>('0' + nextD[i]), h36);
        drawRollHero(gfx, static_cast<uint8_t>(i), x, ty, w, h36, prevDigits_, curDigits_, prog);
        x += w + gap36;
    }
    // Capsule seconds (inverse filled M3 pill) + short date line (AM/PM appended in 12H mode)
    char secStr[4];
    snprintf(secStr, sizeof(secStr), "%02u", static_cast<unsigned>(snap.second));
    const int pillW = M3eKit::drawPillText(gfx, 4 + shiftX, 40 + shiftY, 13, secStr, true, true, 5);
    char dateBuf[32];
    if (zh) snprintf(dateBuf, sizeof(dateBuf), "%02u/%02u %s%s", snap.month, snap.day,
                     WEEK_NAMES_CN[snap.weekday % 7], (mode12h && ampm && ampm[0]) ? (ampm[0] == 'P' ? " PM" : " AM") : "");
    else    snprintf(dateBuf, sizeof(dateBuf), "%02u/%02u %s%s", snap.month, snap.day,
                     WEEK_NAMES[snap.weekday % 7], (mode12h && ampm && ampm[0]) ? (ampm[0] == 'P' ? " PM" : " AM") : "");
    gfx.drawTextMix(4 + shiftX + pillW + 6, 42 + shiftY, dateBuf, true);

    // ---- Right half: two compact M3E rounded climate cards ----
    auto drawMiniCard = [&](int cx, int cy, int cw, int ch, const char* txt) {
        gfx.fillRoundRect(cx - 1, cy - 1, cw + 2, ch + 2, 6, false);
        gfx.fillRoundRect(cx, cy, cw, ch, 5, false);
        gfx.drawRoundRect(cx, cy, cw, ch, 5, true);
        int tw = gfx.measureTextMix(txt);
        int tx = cx + (cw - tw) / 2;
        if (tx < cx + 3) { tx = cx + 3; gfx.drawTextMixClipped(tx, cy + 7, cw - 6, txt, true); }
        else gfx.drawTextMix(tx, cy + 7, txt, true);
    };
    char outTxt[48];
    const char* cond = zh ? wmoCondCn(effWmo) : wmoCondEn(effWmo);
    if (zh) {
        if (hasWx && snap.hasWeatherMinMax)
            snprintf(outTxt, sizeof(outTxt), "室外 %s %.0f° / %.0f~%.0f°", cond, static_cast<double>(effTemp),
                     static_cast<double>(snap.weatherTempMinC), static_cast<double>(snap.weatherTempMaxC));
        else if (hasWx)
            snprintf(outTxt, sizeof(outTxt), "室外 %s %.0f°", cond, static_cast<double>(effTemp));
        else snprintf(outTxt, sizeof(outTxt), "室外 --");
    } else {
        if (hasWx && snap.hasWeatherMinMax)
            snprintf(outTxt, sizeof(outTxt), "OUT %s %.0f° / %.0f~%.0f°", cond, static_cast<double>(effTemp),
                     static_cast<double>(snap.weatherTempMinC), static_cast<double>(snap.weatherTempMaxC));
        else if (hasWx)
            snprintf(outTxt, sizeof(outTxt), "OUT %s %.0f°", cond, static_cast<double>(effTemp));
        else snprintf(outTxt, sizeof(outTxt), "OUT --");
    }
    drawMiniCard(124 + shiftX, 2 + shiftY, 126, 25, outTxt);

    char inTxt[48];
    if (snap.ahtOk) {
        if (zh) snprintf(inTxt, sizeof(inTxt), "室内 %.1f° %.0f%%", static_cast<double>(snap.tempC), static_cast<double>(snap.humidityPct));
        else    snprintf(inTxt, sizeof(inTxt), "IN %.1f° %.0f%%", static_cast<double>(snap.tempC), static_cast<double>(snap.humidityPct));
    } else {
        snprintf(inTxt, sizeof(inTxt), "%s", zh ? "室内 --" : "IN --");
    }
    drawMiniCard(124 + shiftX, 30 + shiftY, 126, 25, inTxt);

    // Bottom 60s M3 gap track
    M3eKit::drawM3LinearGapTrack(gfx, 6 + shiftX, 242 + shiftX, 58 + shiftY,
                                 static_cast<float>(snap.second) / 60.0f, true);
    if (boltStartMs_ != 0 && fxEnabled) {
        const uint32_t boltElMs = static_cast<uint32_t>(nowMs - boltStartMs_);
        if (boltElMs < 190UL) drawLightningBolt(gfx, boltElMs);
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
    const uint8_t demoId = (cfg.weatherDemo <= 21) ? cfg.weatherDemo : 0;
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
        snprintf(wxLine, sizeof(wxLine), "%s %.0fC", wmoCondEn(effWmo), effTemp);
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
        // #FW-29 / #FW-31 Direction A1: Swiss Brutalist Split Poster (100% Montserrat family + rolling seconds!)
        LoneTrailKit::drawSwissPosterRail(gfx, 0, 0, 64, 63, "01", "CHRONO", true);
        // Punched black bottom weather/status card inside poster rail
        gfx.fillRect(4, 43, 56, 16, false);
        char cardTemp[16];
        if (hasWx || demoId >= 2) {
            // Crisp mini sun/cloud icon on left + real temperature/condition
            const int icx = 12, icy = 51;
            gfx.fillCircle(icx, icy, 3, true);
            gfx.drawLine(icx - 5, icy, icx + 5, icy, true);
            gfx.drawLine(icx, icy - 5, icx, icy + 5, true);
            snprintf(cardTemp, sizeof(cardTemp), "%.0fC", static_cast<double>(effTemp));
            gfx.drawText(20, 47, cardTemp, 1, true);
            gfx.drawText35(43, 48, (effWmo <= 2) ? "SUN" : (effWmo <= 48 ? "CLD" : "WET"), true, 4);
        } else {
            const char* st = snap.ntpSynced ? "NTP OK" : (snap.wifiConnected ? "SYNC.." : "LOCAL");
            const int sw = gfx.measureTextWidth(st, 1);
            gfx.drawText(4 + (56 - sw) / 2, 47, st, 1, true);
        }

        // Right dark canvas: gigantic HH:MM telemetry roll (RH_M48, Montserrat-SemiBold@48)
        const int cw0 = LoneTrailKit::measureOflChar(RH_M48, static_cast<char>('0' + curDigits_[0]));
        const int cw1 = LoneTrailKit::measureOflChar(RH_M48, static_cast<char>('0' + curDigits_[1]));
        const int cw2 = LoneTrailKit::measureOflChar(RH_M48, static_cast<char>('0' + curDigits_[2]));
        const int cwColon = LoneTrailKit::measureOflChar(RH_M48, ':');
        int rx = 68;
        drawRollDigit(RH_M48, 0, rx, 2, +1, true); rx += cw0;
        drawRollDigit(RH_M48, 1, rx, 2, +1, true); rx += cw1;
        LoneTrailKit::drawOflText(gfx, RH_M48, ":", rx, 2, true); rx += cwColon;
        drawRollDigit(RH_M48, 2, rx, 2, +1, true); rx += cw2;
        drawRollDigit(RH_M48, 3, rx, 2, +1, true);

        // #FW-33B: unify 3-dot Worm indicator at y=5 across RL-01/RL-02/RL-03 (zero vertical hop!)
        LoneTrailKit::drawWormDots(gfx, 248, 5, 3, static_cast<int>(wormFromDial_), static_cast<int>(dial), dialWormP, 9, 1, 3, true);

        // #FW-31 / #FW-33B: solid inverse seconds badge using SAME-FAMILY Montserrat RH_M28
        // shifted down to y=10..32 (3px black moat below y=4..6 Worm dots!), rolling clipped to y=11..31.
        // Max 2-digit RH_M28 width: "00" = 38px (ink 35px), "48" = 37px -> centered in 42x23 badge at x=210..251.
        constexpr int secBx = 210, secBy = 10, secBw = 42, secBh = 23;
        gfx.fillRect(secBx, secBy, secBw, secBh, true);
        const int sAdv0 = LoneTrailKit::measureOflChar(RH_M28, static_cast<char>('0' + curDigits_[4]));
        const int sAdv1 = LoneTrailKit::measureOflChar(RH_M28, static_cast<char>('0' + curDigits_[5]));
        const int secTotW = sAdv0 + sAdv1;
        const int sx0 = secBx + (secBw - secTotW) / 2;
        const int sy = secBy + (secBh - static_cast<int>(RH_M28.asc)) / 2;
        drawRollDigit(RH_M28, 4, sx0, sy, +1, false, false, secBy + 1, secBy + secBh - 2);
        drawRollDigit(RH_M28, 5, sx0 + sAdv0, sy, +1, false, false, secBy + 1, secBy + secBh - 2);
        // 2px black moat below badge (y=33..34), label at y=35..39, 2px black moat above bar (y=40..41).
        LoneTrailKit::drawMicro35Centered(gfx, secBx + secBw / 2, 35, mode12h ? ampm : "SEC", true);

        // Brutalist minute progress bar (25% Bayer dither + solid bar + 2px cursor)
        const float secFrac = static_cast<float>(snap.second) / 60.0f;
        LoneTrailKit::drawSwissProgressBar(gfx, 69, 42, 182, 6, secFrac, true);

        // Unboxed bottom telemetry footer (real AHT20 + RTC + live status square / netSyncing orbit)
        char footL[40];
        if (snap.ahtOk) {
            snprintf(footL, sizeof(footL), "IN %.1fC  RH %u%%", static_cast<double>(roomT), static_cast<unsigned>(roomH));
        } else {
            snprintf(footL, sizeof(footL), "IN --.-C  RH --%%");
        }
        gfx.drawText35(69, 54, footL, true, 4);
        char dateShort[20];
        snprintf(dateShort, sizeof(dateShort), "%s %02u/%02u", WEEK_NAMES[snap.weekday % 7],
                 static_cast<unsigned>(snap.month), static_cast<unsigned>(snap.day));
        const int dw = gfx.measureText35Width(dateShort, 4);
        gfx.drawText35(239 - dw, 54, dateShort, true, 4);
        if (snap.netSyncing) {
            LoneTrailKit::drawDualOrbitScan(gfx, 246, 56, fmodf(nowMs * 0.0012f, 1.0f), 0.11f);
        } else if (snap.wifiConnected) {
            gfx.fillRect(243, 53, 6, 6, true);
        } else {
            gfx.drawRect(243, 53, 6, 6, true);
        }
    } else if (dial == 1) {
        // #FW-29 Direction A RL-02: compact Swiss poster rail + RH_M48 + day Bayer progress
        LoneTrailKit::drawSwissPosterRail(gfx, 0, 0, 62, 63, "01", "RL-02", true);
        gfx.fillRect(4, 44, 54, 15, false);
        LoneTrailKit::drawRhineInfinityLogo(gfx, 31, 51, 0.34f, 1.0f, true, false, true);
        LoneTrailKit::drawInvertedBadge(gfx, 70, 2, 108, 9, "CHRONO / INTERNAL", nullptr, false);
        LoneTrailKit::drawWormDots(gfx, 248, 5, 3, static_cast<int>(wormFromDial_), static_cast<int>(dial), dialWormP, 9, 1, 3, true);
        const int cw0 = LoneTrailKit::measureOflChar(RH_M48, static_cast<char>('0' + curDigits_[0]));
        const int cw1 = LoneTrailKit::measureOflChar(RH_M48, static_cast<char>('0' + curDigits_[1]));
        const int cw2 = LoneTrailKit::measureOflChar(RH_M48, static_cast<char>('0' + curDigits_[2]));
        const int cw3 = LoneTrailKit::measureOflChar(RH_M48, static_cast<char>('0' + curDigits_[3]));
        const int cwColon = LoneTrailKit::measureOflChar(RH_M48, ':');
        const int mw = cw0 + cw1 + cwColon + cw2 + cw3;
        int rx = 70;
        drawRollDigit(RH_M48, 0, rx, 13, +1, true); rx += cw0;
        drawRollDigit(RH_M48, 1, rx, 13, +1, true); rx += cw1;
        LoneTrailKit::drawOflText(gfx, RH_M48, ":", rx, 13, true); rx += cwColon;
        drawRollDigit(RH_M48, 2, rx, 13, +1, true); rx += cw2;
        drawRollDigit(RH_M48, 3, rx, 13, +1, true);
        int slx = 70 + mw + 5;
        if (slx > 218) slx = 218;
        const int sw0 = LoneTrailKit::measureOflChar(RH_JB22, static_cast<char>('0' + curDigits_[4]));
        drawRollDigit(RH_JB22, 4, slx + 4, 28, +1, true);
        drawRollDigit(RH_JB22, 5, slx + 4 + sw0, 28, +1, true);
        if (mode12h) {
            const int pw = gfx.measureTextWidth(ampm, 1);
            gfx.drawText(249 - pw, 15, ampm, 1, true);
        }
        const float dayFrac = static_cast<float>(snap.hour * 60u + snap.minute) / 1440.0f;
        LoneTrailKit::drawSwissProgressBar(gfx, 70, 48, 179, 4, dayFrac, true);
        gfx.drawTextMixClipped(70, 53, 108, dateBuf, true);
        const char* brand = "RHINE LAB";
        const int bw = gfx.measureTextWidth(brand, 1);
        gfx.drawText(249 - bw, 54, brand, 1, true);
    } else {
        // #FW-29 Direction A RL-03: dual climate dossier with Swiss inverse chips + Bayer bars
        LoneTrailKit::drawInvertedBadge(gfx, 0, 0, 68, 11, "CLIMATE 03", nullptr, true);
        // #FW-30 [修-05] / #FW-31 [修-02]: 3 clock dials -> count=3 (left outer edge 246-20-3=223; hatch ends 206 -> 17px gap!)
        LoneTrailKit::drawDiagHatch45(gfx, 70, 0, 136, 11, 6, 2, true);
        LoneTrailKit::drawWormDots(gfx, 248, 5, 3, static_cast<int>(wormFromDial_), static_cast<int>(dial), dialWormP, 9, 1, 3, true);
        const int cw0 = LoneTrailKit::measureOflChar(RH_M30, static_cast<char>('0' + curDigits_[0]));
        const int cw1 = LoneTrailKit::measureOflChar(RH_M30, static_cast<char>('0' + curDigits_[1]));
        const int cw2 = LoneTrailKit::measureOflChar(RH_M30, static_cast<char>('0' + curDigits_[2]));
        const int cwColon = LoneTrailKit::measureOflChar(RH_M30, ':');
        int rx = 4;
        drawRollDigit(RH_M30, 0, rx, 16, +1, true); rx += cw0;
        drawRollDigit(RH_M30, 1, rx, 16, +1, true); rx += cw1;
        LoneTrailKit::drawOflText(gfx, RH_M30, ":", rx, 16, true); rx += cwColon;
        drawRollDigit(RH_M30, 2, rx, 16, +1, true); rx += cw2;
        drawRollDigit(RH_M30, 3, rx, 16, +1, true);
        gfx.drawTextMixClipped(4, 49, 98, dateBuf, true);
        gfx.fillRect(106, 15, 2, 46, true);
        char buf[32];
        LoneTrailKit::drawInvertedBadge(gfx, 114, 16, 26, 10, "EXT", nullptr, true);
        gfx.drawTextMixClipped(145, 16, 54, wxLine, true);
        snprintf(buf, sizeof(buf), "%u%%", static_cast<unsigned>(effHum));
        gfx.drawText(224, 18, buf, 1, true);
        LoneTrailKit::drawSwissProgressBar(gfx, 114, 28, 135, 3, static_cast<float>(effHum) / 100.0f, false);
        LoneTrailKit::drawInvertedBadge(gfx, 114, 34, 26, 10, "INT", nullptr, true);
        if (zh) snprintf(buf, sizeof(buf), "%.1f°", roomT);
        else snprintf(buf, sizeof(buf), "%.1fC", roomT);
        gfx.drawTextMixClipped(145, 34, 54, buf, true);
        snprintf(buf, sizeof(buf), "%u%%", static_cast<unsigned>(roomH));
        gfx.drawText(224, 36, buf, 1, true);
        LoneTrailKit::drawSwissProgressBar(gfx, 114, 46, 135, 3, static_cast<float>(roomH) / 100.0f, false);
        LoneTrailKit::drawInvertedBadgeMix(gfx, 114, 52, 135, 10, "+ ARCHIVE · SYNC", true);
    }
}
void AppClock::render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    gfx.clear(false);
    if (cfg.uiTheme == 1) { renderLoneTrail(gfx, snap, cfg, nowMs); return; }

    const uint8_t demoId = (cfg.weatherDemo <= 21) ? cfg.weatherDemo : 0;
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
        stepWeatherFx(dt, effWmo, effBft, cfg.weatherDemo == 13, nowMs);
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

    const uint8_t dial = (cfg.clockStyle <= 2) ? cfg.clockStyle : 0; // legacy NVS >2 -> dial 0
    activeDial_ = dial;
    if (dial != 0) {
        // FW-13 P1: switching to dial 1/2 clears any loose roof snow chunks from dial 0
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
        } else {
            gfx.fillRect(231, 11, 16, 13, false);
            LoneTrailKit::drawDualOrbitScan(gfx, 239, 17, ip, 0.13f);
        }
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

    const uint8_t dial = (cfg.clockStyle <= 2) ? cfg.clockStyle : 0; // legacy NVS >2 -> dial 0
    if (cfg.uiTheme == 1) {
        if (dial == 0) {
            add(2, 1, 80, 12, 5, 24, WZ_FAST, 0);      // weather stamp
            add(198, 2, 50, 9, 10, 32, WZ_NO_JITTER, 0); // RA text
            add(46, 17, 112, 34, 16, 48, 0, 1);        // hero
            add(190, 17, 34, 28, 28, 62, 0, 2);        // seconds
            add(2, 53, 58, 10, 56, 82, 0, 3);          // date
            add(74, 52, 116, 11, 64, 90, WZ_NO_JITTER, 3); // vernier rail
            add(204, 53, 44, 10, 72, 96, 0, 3);        // env
        } else if (dial == 1) {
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
    // FW-12 Dial 1: GIANT MINIMAL centered HH:MM:SS (centered layout boxes)
    // ------------------------------------------------------------------
    if (dial == 1) {
        GiantLayout G;
        buildGiantLayout(wkD, shiftX, shiftY, G);
        add(6 + shiftX, 2 + shiftY, 240, 52, 4, 26, WZ_SPARSE_SPARK, 2); // sparse far weather layer
        for (int d = 0; d < 4; ++d) {
            const uint8_t grp = static_cast<uint8_t>(3 + d);
            add(G.boxX[d], G.y, G.boxW[d], 23, static_cast<uint8_t>(18 + d * 7),
                static_cast<uint8_t>(48 + d * 10), 0, grp);
            add(G.boxX[d], G.y + 23, G.boxW[d], 23, static_cast<uint8_t>(22 + d * 7),
                static_cast<uint8_t>(54 + d * 10), 0, grp);
        }
        add(G.colonX, G.y, G.colonW, 46, 34, 64, WZ_NO_JITTER, 7);
        add(G.secX - 2, G.secY, G.timeEnd + 10 + G.secW[0] + M3eKit::heroMetrics(20).gap + G.secW[1] - G.secX + 4, 20,
            46, 82, 0, 7);
        add(4 + shiftX, 56 + shiftY, 245, 6, 56, 96, WZ_STUBBORN | WZ_NO_JITTER, 8);
        return n;
    }

    // ------------------------------------------------------------------
    // FW-12 Dial 2: DUAL CLIMATE (left 36px time + SS pill + date; right 2 cards)
    // ------------------------------------------------------------------
    if (dial == 2) {
        const int h36 = 36;
        const int gap36 = M3eKit::heroMetrics(h36).gap;
        const int ty = 2 + shiftY;
        int x = 4 + shiftX;
        int colonX = 0;
        add(2 + shiftX, 1 + shiftY, 120, 56, 4, 24, WZ_SPARSE_SPARK, 1); // gentle weather layer / left block
        for (int d = 0; d < 4; ++d) {
            if (d == 2) { colonX = x; x += M3eKit::heroAdvance(':', h36) + gap36; }
            const int w = M3eKit::heroAdvance(static_cast<char>('0' + wkD[d]), h36);
            add(x, ty, w, h36, static_cast<uint8_t>(14 + d * 7), static_cast<uint8_t>(44 + d * 9), 0, static_cast<uint8_t>(2 + d));
            x += w + gap36;
        }
        add(colonX, ty, M3eKit::heroAdvance(':', h36), h36, 34, 64, WZ_NO_JITTER, 6); // colon (between d1 and d2)
        add(4 + shiftX, 40 + shiftY, 30, 14, 40, 74, 0, 7);       // SS capsule
        add(34 + shiftX, 40 + shiftY, 86, 14, 46, 80, 0, 7);      // date line
        add(123 + shiftX, 1 + shiftY, 128, 27, 26, 56, 0, 8);     // outdoor card
        add(123 + shiftX, 29 + shiftY, 128, 27, 42, 82, 0, 8);    // indoor card
        add(4 + shiftX, 56 + shiftY, 245, 6, 56, 96, WZ_STUBBORN | WZ_NO_JITTER, 9);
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
