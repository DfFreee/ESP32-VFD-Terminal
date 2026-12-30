#include "apps/app_clock_internal.h"
#include "ui/m3e_kit.h"
#include "ui/vfd_tube_fx.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

using namespace clock_internal;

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
