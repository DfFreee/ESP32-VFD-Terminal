#include "ui/ui_transition.h"
#include "ui/lone_trail_kit.h"
#include "rhine_boot_tracks.h"
#include <math.h>
#include <string.h>
#include <stdio.h>

// ============================================================================
// FW-17B UiTransitionEngine — zero-heap static double-buffer motion compositor
// ============================================================================

static inline float clamp01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }

static float bezierAxis(float t, float p1, float p2) {
    const float u = 1.0f - t;
    return 3.0f * u * u * t * p1 + 3.0f * u * t * t * p2 + t * t * t;
}

static float bezierSolveT(float x, float x1, float x2) {
    float t = x;
    for (int i = 0; i < 5; ++i) {
        const float u = 1.0f - t;
        const float xt = 3.0f * u * u * t * x1 + 3.0f * u * t * t * x2 + t * t * t;
        const float dx = 3.0f * u * u * x1 + 6.0f * u * t * (x2 - x1) + 3.0f * t * t * (1.0f - x2);
        if (fabsf(dx) < 1e-4f) break;
        t -= (xt - x) / dx;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
    }
    return t;
}

float UiTransitionEngine::easeOutExpo(float x) {
    x = clamp01(x);
    if (x >= 1.0f) return 1.0f;
    return 1.0f - powf(2.0f, -10.0f * x);
}

float UiTransitionEngine::easeOutCubic(float x) {
    x = clamp01(x);
    const float q = 1.0f - x;
    return 1.0f - q * q * q;
}

float UiTransitionEngine::easeOutCubicBezier(float x) {
    x = clamp01(x);
    // handoff curve cubic-bezier(0.22, 1, 0.36, 1) (crisp damped ease-out)
    const float t = bezierSolveT(x, 0.22f, 0.36f);
    return clamp01(bezierAxis(t, 1.0f, 1.0f));
}

uint8_t UiTransitionEngine::bayer4x4(int x, int y) {
    static const uint8_t kBayer[16] = {
        0, 8, 2, 10,
        12, 4, 14, 6,
        3, 11, 1, 9,
        15, 7, 13, 5
    };
    return static_cast<uint8_t>(kBayer[(y & 3) * 4 + (x & 3)] * 16 + 8);
}

bool UiTransitionEngine::checkerFrost(int x, int y) {
    return ((((x >> 1) + (y >> 1)) & 1) != 0);
}

bool UiTransitionEngine::getPix(const uint8_t* buf, int x, int y) {
    if (!buf || x < 0 || x >= GfxCanvas::W || y < 0 || y >= GfxCanvas::H) return false;
    return (buf[(y >> 3) * GfxCanvas::W + x] & static_cast<uint8_t>(0x80u >> (y & 7))) != 0;
}

static inline bool frostSample(const uint8_t* buf, int x, int y) {
    const bool src = UiTransitionEngine::getPix(buf, x, y);
    const uint8_t b = UiTransitionEngine::bayer4x4(x, y);
    if (UiTransitionEngine::checkerFrost(x, y)) return (b < 128) ? !src : src;
    return (b < 32) ? !src : src;
}

// ---------------------------------------------------------------------------
// capture / control
// ---------------------------------------------------------------------------
void UiTransitionEngine::captureFrom(const uint8_t* fb) {
    if (fb) { memcpy(fbFrom_, fb, FRAME_BYTES); memcpy(fbFromLsb_, fb, FRAME_BYTES); }
}
void UiTransitionEngine::captureTo(const uint8_t* fb) {
    if (fb) { memcpy(fbTo_, fb, FRAME_BYTES); memcpy(fbToLsb_, fb, FRAME_BYTES); }
}
void UiTransitionEngine::captureFromCanvas(GfxCanvas& g) {
    memcpy(fbFrom_, &g.raw()[0][0], FRAME_BYTES);
    if (g.rawLsb()) memcpy(fbFromLsb_, &(*g.rawLsb())[0][0], FRAME_BYTES);
    else            memcpy(fbFromLsb_, &g.raw()[0][0], FRAME_BYTES);
}
void UiTransitionEngine::captureToCanvas(GfxCanvas& g) {
    memcpy(fbTo_, &g.raw()[0][0], FRAME_BYTES);
    if (g.rawLsb()) memcpy(fbToLsb_, &(*g.rawLsb())[0][0], FRAME_BYTES);
    else            memcpy(fbToLsb_, &g.raw()[0][0], FRAME_BYTES);
}
void UiTransitionEngine::copyToCanvas(GfxCanvas& gfx) {
    memcpy(&gfx.raw()[0][0], fbTo_, FRAME_BYTES);
    if (gfx.rawLsb()) memcpy(&(*gfx.rawLsb())[0][0], gfx.grayEnabled() ? fbToLsb_ : fbTo_, FRAME_BYTES);
}

void UiTransitionEngine::clear() {
    mode_ = Mode::NONE;
    durationMs_ = 0;
    startMs_ = 0;
    lastTypeChars_ = 0;
    typeTickStep_ = 0;
    confirmFired_ = false;
    decryptFired_ = false;
    dropFired_ = false;
    pageTickFired_ = false;
    skeletonBuilt_ = false;
}

void UiTransitionEngine::cancel() {
    mode_ = Mode::NONE;
    durationMs_ = 0;
}

uint32_t UiTransitionEngine::elapsedMs(uint32_t nowMs) const {
    const int32_t d = static_cast<int32_t>(nowMs - startMs_);
    return d < 0 ? 0UL : static_cast<uint32_t>(d);
}

void UiTransitionEngine::beginBootIntro(uint32_t nowMs, const Hooks& hooks) {
    clear();
    mode_ = Mode::BOOT_RHINE;
    startMs_ = nowMs;
    durationMs_ = 11178; // 20.12s original film at 1.8x = ~11.18s
    hooks_ = hooks;
}
void UiTransitionEngine::beginThemeToLone(uint32_t nowMs, const Hooks& hooks) {
    clear();
    mode_ = Mode::THEME_TO_LONE;
    startMs_ = nowMs;
    durationMs_ = 420; // #FW-37: 60FPS (~25 frames) pure-integer 4-level phosphor scan curtain
    hooks_ = hooks;
}
void UiTransitionEngine::beginThemeToM3e(uint32_t nowMs, const Hooks& hooks) {
    clear();
    mode_ = Mode::THEME_TO_M3E;
    startMs_ = nowMs;
    durationMs_ = 420; // #FW-37: 60FPS (~25 frames) pure-integer 4-level phosphor scan curtain
    hooks_ = hooks;
}
void UiTransitionEngine::beginPageSwitch(uint8_t targetApp, int8_t dir, uint8_t pageAnimMode,
                                         bool loneTheme, uint32_t nowMs, const Hooks& hooks,
                                         bool keepFromBuffer) {
    (void)keepFromBuffer; // caller has already captured current composited gCanvas into fbFrom_
    clear();
    mode_ = Mode::PAGE_SWITCH;
    targetApp_ = targetApp;
    dir_ = (dir == 0) ? 1 : dir;
    pageAnimMode_ = (pageAnimMode > 2) ? 2 : pageAnimMode;
    loneTheme_ = loneTheme;
    startMs_ = nowMs;
    if (!loneTheme_) durationMs_ = 250;
    else durationMs_ = 320; // FW-18 inspiration-B architecture beats (both lite/full)
    hooks_ = hooks;
}

// ---------------------------------------------------------------------------
// shared motion helpers
// ---------------------------------------------------------------------------
static void drawMotionStars(GfxCanvas& gfx, float lit01, uint32_t nowMs) {
    static const int16_t sx[10] = {30, 58, 86, 188, 216, 240, 44, 206, 74, 178};
    static const int16_t sy[10] = {10, 44, 14, 12, 46, 30, 24, 26, 8, 52};
    static const uint8_t need[10] = {10, 16, 22, 28, 34, 40, 46, 52, 60, 66};
    for (int i = 0; i < 10; ++i) {
        if (lit01 * 100.0f < static_cast<float>(need[i])) continue;
        const bool twinkle = ((nowMs / 220UL + static_cast<uint32_t>(i)) & 1UL) == 0UL;
        if ((i % 3) == 0) LoneTrailKit::drawStar4(gfx, sx[i], sy[i], 2, true);
        else if (twinkle) LoneTrailKit::drawStarCross(gfx, sx[i], sy[i], true);
        else gfx.setPixel(sx[i], sy[i], true);
    }
}

static void drawRhineWordmark(GfxCanvas& gfx, int y) {
    // "RHINE . LAB" with hand-drawn diamond midpoint (ASCII only)
    const int w1 = gfx.measureTextWidth("RHINE", 1);
    const int w2 = gfx.measureTextWidth("LAB", 1);
    const int dotW = 5;
    const int gap = 6;
    const int total = w1 + gap + dotW + gap + w2;
    const int x = (GfxCanvas::W - total) / 2;
    gfx.drawText(x, y, "RHINE", 1, true);
    const int dcx = x + w1 + gap + 2;
    LoneTrailKit::drawDiamond(gfx, dcx, y + 3, 2, true, true);
    gfx.drawText(x + w1 + gap + dotW + gap, y, "LAB", 1, true);
}

static void drawDecryptBars(GfxCanvas& gfx, float r, int8_t dirSign) {
    struct Bar { int x, y, w, h; };
    static const Bar bars[4] = {
        {4, 5, 245, 10}, {8, 18, 237, 12}, {8, 34, 237, 12}, {4, 49, 245, 11}
    };
    for (int k = 0; k < 4; ++k) {
        const float start = 0.04f + static_cast<float>(k) * 0.10f;
        const float q = clamp01((r - start) / 0.52f);
        if (q >= 1.0f) continue;
        const Bar& b = bars[k];
        int rx = b.x, rw = b.w;
        if (dirSign >= 0) {
            // press/decrypt reveal: bar retreats left -> right (remaining part on the right)
            const int cut = static_cast<int>(lroundf(static_cast<float>(b.w) * q));
            rx = b.x + cut;
            rw = b.w - cut;
        } else {
            // directional page switch dir=-1: bar retreats right -> left
            rw = b.w - static_cast<int>(lroundf(static_cast<float>(b.w) * q));
        }
        if (rw < 3) continue;
        LoneTrailKit::fillChamferBox(gfx, rx, b.y, rw, b.h, 3, true, 0x0A);
        // black redaction noise / hatch inside inverse white bar
        for (int yy = 1; yy < b.h - 1; ++yy) {
            for (int xx = 1; xx < rw - 1; ++xx) {
                if (((xx + yy) % 6) == 0) gfx.setPixel(rx + xx, b.y + yy, false);
            }
        }
    }
}

// diagonal reveal composite: target fbTo revealed from diagonal Front; optional old fallback; bars; stars
static void composeDiagonalReveal(GfxCanvas& gfx, const uint8_t* target, const uint8_t* fallback,
                                  float frontPx, bool diagFromRight, bool useBars, float barR,
                                  int8_t barDir, bool useStars, float starR, bool gridBg,
                                  uint32_t nowMs) {
    const float maxC = static_cast<float>(GfxCanvas::W - 1) + static_cast<float>(GfxCanvas::H - 1) * 0.55f;
    for (int y = 0; y < GfxCanvas::H; ++y) {
        for (int x = 0; x < GfxCanvas::W; ++x) {
            const float c = (diagFromRight ? static_cast<float>(GfxCanvas::W - 1 - x) : static_cast<float>(x))
                          + static_cast<float>(y) * 0.55f;
            bool on = false;
            if (c <= frontPx) {
                on = UiTransitionEngine::getPix(target, x, y);
            } else if (fallback) {
                on = UiTransitionEngine::getPix(fallback, x, y);
            } else if (gridBg) {
                if ((x % 12 == 6) && (y % 8 == 4)) on = true;
            }
            if (fabsf(c - frontPx) <= 1.6f && frontPx < maxC + 4.0f) on = true;
            gfx.setPixel(x, y, on);
        }
    }
    if (useStars) drawMotionStars(gfx, starR, nowMs);
    if (useBars) drawDecryptBars(gfx, barR, barDir);
}

// three-band parallax slide; dir=+1 right dial (target enters from right, old exits left)
// #FW-38A: full dual-plane 2-bit parallax (preserves 4-level gray during mid-slide!)
static void composeParallax(GfxCanvas& gfx, const uint8_t* from, const uint8_t* fromLsb,
                            const uint8_t* to, const uint8_t* toLsb,
                            float p, int8_t dir, bool frostOld) {
    const int d = (dir >= 0) ? 1 : -1;
    const float e = UiTransitionEngine::easeOutCubic(p);
    const bool g4 = gfx.grayEnabled();
    for (int y = 0; y < GfxCanvas::H; ++y) {
        const float speed = (y <= 15) ? 1.15f : ((y <= 48) ? 1.0f : 0.85f);
        const int moveOld = static_cast<int>(lroundf(static_cast<float>(GfxCanvas::W) * speed * e));
        const int moveNew = static_cast<int>(lroundf(static_cast<float>(GfxCanvas::W) * speed * (1.0f - e)));
        for (int x = 0; x < GfxCanvas::W; ++x) {
            const int sxNew = x - d * moveNew;
            const int sxOld = x + d * moveOld;
            uint8_t lv = 0;
            if (sxNew >= 0 && sxNew < GfxCanvas::W) {
                lv = static_cast<uint8_t>((UiTransitionEngine::getPix(to, sxNew, y) ? 2u : 0u) |
                                          ((g4 && toLsb && UiTransitionEngine::getPix(toLsb, sxNew, y)) ? 1u : 0u));
            } else if (sxOld >= 0 && sxOld < GfxCanvas::W) {
                lv = static_cast<uint8_t>((UiTransitionEngine::getPix(from, sxOld, y) ? 2u : 0u) |
                                          ((g4 && fromLsb && UiTransitionEngine::getPix(fromLsb, sxOld, y)) ? 1u : 0u));
                if (frostOld) lv = UiTransitionEngine::checkerFrost(x, y) ? static_cast<uint8_t>(lv ^ 3u) : lv;
            }
            gfx.setPixelGray(x, y, lv);
        }
    }
}

void UiTransitionEngine::renderLandingSign(GfxCanvas& gfx, uint8_t appId, float p3, uint32_t nowMs) {
    (void)nowMs;
    const float e = easeOutCubic(p3);
    switch (appId) {
        case static_cast<uint8_t>(AppId::CLOCK): {
            // top sky-dome star-track arc drawn left -> right + 4-point star flick
            const int xEnd = 4 + static_cast<int>(lroundf(244.0f * e));
            for (int x = 4; x <= xEnd; ++x) {
                const float u = (static_cast<float>(x) - 126.0f) / 122.0f;
                const int y = 13 - static_cast<int>(lroundf(9.0f * (1.0f - u * u)));
                gfx.setPixel(x, y, true);
                gfx.setPixel(x, y - 1 <= 2 ? 2 : y - 1, true);
            }
            const float ue = (static_cast<float>(xEnd) - 126.0f) / 122.0f;
            const int ye = 13 - static_cast<int>(lroundf(9.0f * (1.0f - ue * ue)));
            LoneTrailKit::drawStar4(gfx, xEnd, ye, 2, true);
            break;
        }
        case static_cast<uint8_t>(AppId::POMODORO): {
            // left S1..S4 stage column self-test bottom -> top
            for (int j = 0; j < 4; ++j) {
                if (e < static_cast<float>(j) * 0.22f + 0.05f) continue;
                const int stage = 3 - j;
                const int sy = 4 + stage * 14;
                LoneTrailKit::fillChamferBox(gfx, 4, sy, 34, 12, 2, true, 0x02);
                char sb[4];
                snprintf(sb, sizeof(sb), "S%d", stage + 1);
                gfx.drawText(15, sy + 2, sb, 1, false);
            }
            break;
        }
        case static_cast<uint8_t>(AppId::PCMON): {
            // right crosshair lock + scan baseline sweep
            LoneTrailKit::drawCrosshair(gfx, 234, 8, 3, true);
            const int sy = 14 + static_cast<int>(lroundf(40.0f * e));
            for (int x = 150; x <= 248; x += 2) gfx.setPixel(x, sy, true);
            gfx.setPixel(234, sy, true);
            break;
        }
        case static_cast<uint8_t>(AppId::AUDIO): {
            // 35mm top/bottom sprockets fast pull 2 frames + center-out pulsar wave
            const int off = static_cast<int>(lroundf(e * 24.0f)) % 12;
            for (int x = -12 + off; x < GfxCanvas::W; x += 12) {
                if (x >= 2 && x + 6 < GfxCanvas::W - 2) {
                    LoneTrailKit::drawChamferBox(gfx, x, 0, 7, 4, 1, true, 0x02);
                    LoneTrailKit::drawChamferBox(gfx, x, 59, 7, 4, 1, true, 0x02);
                }
            }
            const int half = static_cast<int>(lroundf(58.0f * e));
            for (int dx = 1; dx <= half; ++dx) {
                const int dy = static_cast<int>(lroundf(4.0f * sinf(static_cast<float>(dx) * 0.24f - e * 6.0f) * (0.4f + 0.6f * static_cast<float>(dx) / 58.0f)));
                const int yy = 47 + dy;
                if (yy >= 40 && yy <= 56) {
                    gfx.setPixel(126 - dx, yy, true);
                    gfx.setPixel(126 + dx, yy, true);
                }
            }
            break;
        }
        case static_cast<uint8_t>(AppId::BRIEFING): {
            // top 01..06 index ears sequential flash + TERRA breach parabola one-stroke
            for (int i = 0; i < 6; ++i) {
                if (e < static_cast<float>(i) * 0.12f + 0.05f) continue;
                const int ex = (i == 0) ? 2 : (49 + (i - 1) * 18);
                const int ew = (i == 0) ? 45 : 16;
                LoneTrailKit::fillChamferBox(gfx, ex, 0, ew, 6, 2, true, 0x02);
            }
            const int xEnd = 10 + static_cast<int>(lroundf(120.0f * e));
            for (int x = 10; x <= xEnd; x += 2) {
                const float u = static_cast<float>(x - 10) / 120.0f;
                const int y = 42 - static_cast<int>(lroundf(22.0f * powf(u, 0.75f)));
                gfx.drawLine(x - 2 < 10 ? 10 : x - 2, (x - 2 < 10) ? 42 : (42 - static_cast<int>(lroundf(22.0f * powf(static_cast<float>(x - 12) / 120.0f, 0.75f)))), x, y, true);
            }
            const float ue = static_cast<float>(xEnd - 10) / 120.0f;
            const int ye = 42 - static_cast<int>(lroundf(22.0f * powf(ue, 0.75f)));
            LoneTrailKit::drawStar4(gfx, xEnd, ye, 2, true);
            break;
        }
        default: {
            // generic pages: four Rhine '+' crosshairs bite-lock flicker
            if (e > 0.15f) {
                LoneTrailKit::drawCrosshair(gfx, 8, 8, 3, true);
                LoneTrailKit::drawCrosshair(gfx, 244, 8, 3, true);
                LoneTrailKit::drawCrosshair(gfx, 8, 54, 3, true);
                LoneTrailKit::drawCrosshair(gfx, 244, 54, 3, true);
            }
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// FW-18 Mode 1: BOOT_RHINE — 100% RhineLabUI original 5-act boot (PCHIP)
//   Original 1920x1080 @25fps frame axis f=170..673 (20.12s); device runs 1.8x
//   (~11178ms). Zero heap; static PROGMEM key tables in rhine_boot_tracks.h.
// ---------------------------------------------------------------------------
static float rbtTrack(const RhineBootKey* keys, int n, float f) {
    if (n <= 1) return n == 1 ? keys[0].v : 0.0f;
    if (f <= static_cast<float>(keys[0].f)) return keys[0].v;
    if (f >= static_cast<float>(keys[n - 1].f)) return keys[n - 1].v;
    auto slope = [&](int i) -> float {
        const float dx = static_cast<float>(keys[i + 1].f - keys[i].f);
        return dx == 0.0f ? 0.0f : (keys[i + 1].v - keys[i].v) / dx;
    };
    auto tangent = [&](int i) -> float {
        if (i == 0) return slope(0);
        if (i == n - 1) return slope(n - 2);
        const float a = slope(i - 1), b = slope(i);
        if (a * b <= 0.0f) return 0.0f;
        const float h0 = static_cast<float>(keys[i].f - keys[i - 1].f);
        const float h1 = static_cast<float>(keys[i + 1].f - keys[i].f);
        const float w0 = 2.0f * h1 + h0;
        const float w1 = h1 + 2.0f * h0;
        return (w0 + w1) / (w0 / a + w1 / b);
    };
    int i = 0;
    while (i < n - 2 && f > static_cast<float>(keys[i + 1].f)) ++i;
    const float h = static_cast<float>(keys[i + 1].f - keys[i].f);
    const float p = h == 0.0f ? 0.0f : (f - static_cast<float>(keys[i].f)) / h;
    const float p2 = p * p, p3 = p2 * p;
    return (2.0f * p3 - 3.0f * p2 + 1.0f) * keys[i].v
         + (p3 - 2.0f * p2 + p) * h * tangent(i)
         + (-2.0f * p3 + 3.0f * p2) * keys[i + 1].v
         + (p3 - p2) * h * tangent(i + 1);
}

static int rbtTypedCount(int len, int f, int start, int end) {
    if (f < start || len <= 1) return f < start ? 0 : 1;
    const int c = 1 + ((f - start) * (len - 1)) / (end - start);
    return c > len ? len : c;
}

static const RhineOflGlyph* bootOflGlyph(const RhineOflFont& font, char ch) {
    for (uint8_t i = 0; i < font.glyphCount; ++i) {
        RhineOflGlyph g;
        memcpy(&g, &font.glyphs[i], sizeof(g));
        if (g.ch == ch) return &font.glyphs[i];
    }
    return nullptr;
}

static float bootOflWidth(const RhineOflFont& font, const char* txt, float tracking = 0.0f) {
    float w = 0.0f;
    if (!txt) return 0.0f;
    for (const char* p = txt; *p; ++p) {
        const RhineOflGlyph* gp = bootOflGlyph(font, *p);
        if (!gp) { w += 4.0f; continue; }
        RhineOflGlyph g;
        memcpy(&g, gp, sizeof(g));
        w += static_cast<float>(g.adv) + tracking;
    }
    return w;
}

static void bootOflDraw(GfxCanvas& gfx, const RhineOflFont& font, const char* txt,
                        int x, int y, bool on = true, float tracking = 0.0f,
                        int clipX0 = -1000, int clipX1 = 2000,
                        bool sparse = false, int sparseMod = 4, int frame = 0,
                        bool holes = false, int holeMod = 5) {
    if (!txt) return;
    float cursor = static_cast<float>(x);
    for (const char* p = txt; *p; ++p) {
        const RhineOflGlyph* gp = bootOflGlyph(font, *p);
        if (!gp) { cursor += 4.0f + tracking; continue; }
        RhineOflGlyph g;
        memcpy(&g, gp, sizeof(g));
        if (g.w && g.h) {
            const int rowBytes = (g.w + 7) / 8;
            const int gx0 = static_cast<int>(lroundf(cursor)) + g.xoff;
            const int gy0 = y + font.asc + g.yoff;
            for (int row = 0; row < g.h; ++row) {
                const int sy = gy0 + row;
                if (sy < 0 || sy >= GfxCanvas::H) continue;
                for (int col = 0; col < g.w; ++col) {
                    const int sx = gx0 + col;
                    if (sx < 0 || sx >= GfxCanvas::W) continue;
                    if (sx < clipX0 || sx > clipX1) continue;
                    if (sparse && (((sx * 3 + sy * 5) % sparseMod) != 0)) continue;
                    if (holes && (((sx + sy + frame) % holeMod) == 0)) continue;
                    const uint8_t b = font.bits[g.off + row * rowBytes + (col >> 3)];
                    if (b & (0x80u >> (col & 7))) gfx.setPixel(sx, sy, on);
                }
            }
        }
        cursor += static_cast<float>(g.adv) + tracking;
    }
}

static void bootRawSet(uint8_t* buf, int x, int y, bool on) {
    if (x < 0 || x >= GfxCanvas::W || y < 0 || y >= GfxCanvas::H) return;
    const int idx = (y >> 3) * GfxCanvas::W + x;
    const uint8_t mask = static_cast<uint8_t>(0x80u >> (y & 7));
    if (on) buf[idx] |= mask; else buf[idx] &= static_cast<uint8_t>(~mask);
}

static void bootDisc(GfxCanvas& gfx, float cx, float cy, float r, bool on = true) {
    if (r <= 0.0f) return;
    const int x0 = static_cast<int>(floorf(cx - r - 1.0f));
    const int x1 = static_cast<int>(ceilf(cx + r + 1.0f));
    const int y0 = static_cast<int>(floorf(cy - r - 1.0f));
    const int y1 = static_cast<int>(ceilf(cy + r + 1.0f));
    for (int y = y0; y <= y1; ++y) {
        if (y < 0 || y >= GfxCanvas::H) continue;
        for (int x = x0; x <= x1; ++x) {
            if (x < 0 || x >= GfxCanvas::W) continue;
            const float dx = static_cast<float>(x) + 0.5f - cx;
            const float dy = static_cast<float>(y) + 0.5f - cy;
            if (dx * dx + dy * dy <= r * r) gfx.setPixel(x, y, on);
        }
    }
}

static void bootArc(GfxCanvas& gfx, float cx, float cy, float r, float start, float sweep,
                    bool on = true, bool glitch = false, int frame = 0, int jx = 0, int jy = 0) {
    if (r <= 0.0f || sweep <= 0.0f) return;
    int steps = static_cast<int>(ceilf(fabsf(sweep) * r * 1.3f)) + 2;
    if (steps < 4) steps = 4;
    if (steps > 2600) steps = 2600;
    for (int i = 0; i <= steps; ++i) {
        const float a = start + sweep * static_cast<float>(i) / static_cast<float>(steps);
        const int px = static_cast<int>(lroundf(cx + cosf(a) * r)) + jx;
        const int py = static_cast<int>(lroundf(cy + sinf(a) * r)) + jy;
        if (px < 0 || px >= GfxCanvas::W || py < 0 || py >= GfxCanvas::H) continue;
        if (glitch && (((px * 5 + py * 7 + frame) % 10) >= 3)) continue;
        gfx.setPixel(px, py, on);
    }
}

static float rbtSideValue(int col, float frame) {
    RhineBootKey keys[RBT_ORBIT_SIDES_N];
    for (int i = 0; i < RBT_ORBIT_SIDES_N; ++i) {
        RhineBootRow row;
        memcpy(&row, &RBT_ORBIT_SIDES[i], sizeof(row));
        keys[i].f = row.f;
        keys[i].v = row.v[col];
    }
    return rbtTrack(keys, RBT_ORBIT_SIDES_N, frame);
}

static void rbtOrbitAt(float frame, int col, float& outAngle, float& outRadius) {
    RhineBootKey ak[RBT_ORBIT_KEYS_N], rk[RBT_ORBIT_KEYS_N];
    for (int i = 0; i < RBT_ORBIT_KEYS_N; ++i) {
        RhineBootOrbit o;
        memcpy(&o, &RBT_ORBIT_KEYS[i], sizeof(o));
        ak[i].f = o.f; ak[i].v = atan2f(o.y - 539.5f, o.x - 959.5f);
        rk[i].f = o.f; rk[i].v = hypotf(o.x - 959.5f, o.y - 539.5f);
    }
    if (col == 0) outAngle = rbtTrack(ak, RBT_ORBIT_KEYS_N, frame);
    else outRadius = rbtTrack(rk, RBT_ORBIT_KEYS_N, frame);
}

static const RhineBootKey kBrandOpKeys[5] = {
    {-1, 0.0f}, {0, 0.40f}, {1, 0.65f}, {2, 0.88f}, {3, 1.0f}
};
static const RhineBootKey kCoreFlashKeys[2] = {{546, 42.93f}, {550, 42.43f}};
static const RhineBootKey kCoreKeys[8] = {
    {545, 0.0f}, {548, 7.96f}, {551, 9.89f}, {553, 10.63f}, {555, 11.08f},
    {559, 11.45f}, {564, 11.45f}, {568, 11.27f}
};
static const RhineBootKey kRingOpKeys[4] = {{487, 0.0f}, {488, 0.18f}, {490, 0.60f}, {493, 1.0f}};

void UiTransitionEngine::renderBootRhine(GfxCanvas& gfx, float t, uint32_t nowMs) {
    (void)nowMs;
    gfx.clear(false);
    // 1.8x playback: frame = 170 + elapsedMs * 0.001 * 25 * 1.8
    const float frame = 170.0f + t * 0.045f;
    const int f = static_cast<int>(floorf(frame + 0.00001f));
    const float secT = frame / 25.0f;

    if (frame < 228.0f) {
        // ---- Act 1 ACCESS f170..227 ----
        if (f >= 227) return; // clean clear
        // faint sparse double-helix DNA grain at edges (slow vertical drift, boot.ts bg transform homage)
        const float dx = sinf(secT * 0.16f) * 2.5f;
        const float dy = -(secT - 6.0f) * 2.2f;
        for (int y = 0; y < GfxCanvas::H; y += 2) {
            const float ph = static_cast<float>(y) * 0.24f + dy * 0.5f;
            const int x1 = static_cast<int>(lroundf(10.0f + dx + 3.0f * sinf(ph)));
            const int x2 = static_cast<int>(lroundf(243.0f - dx - 3.0f * sinf(ph * 1.07f + 0.8f)));
            if ((y % 4) == 0 || ((y + static_cast<int>(secT * 10.0f)) % 3) == 0) {
                gfx.setPixel(x1, y, true); gfx.setPixel(x2, y, true);
            }
        }
        int chars = 0;
        if (f >= 170) {
            int idx = f - 170;
            if (idx >= RBT_ACCESS_COUNTS_N) idx = RBT_ACCESS_COUNTS_N - 1;
            chars = static_cast<int>(RBT_ACCESS_COUNTS[idx]);
        }
        const char* full = "ACCESS PERMISSION REQUIRED";
        char buf[32];
        const int len = static_cast<int>(strlen(full));
        if (chars > len) chars = len;
        for (int i = 0; i < chars; ++i) buf[i] = full[i];
        buf[chars] = '\0';
        const float fullW = bootOflWidth(RH_MB12, full);
        const int penX = static_cast<int>(lroundf((253.0f - fullW) * 0.5f));
        if (f == 226) {
            bootOflDraw(gfx, RH_MB12, buf, penX, 21, true, 0.0f, -1000, 2000, true, 4, f);
        } else {
            bootOflDraw(gfx, RH_MB12, buf, penX, 21, true);
            if (chars > 0) {
                const int cw = gfx.measureTextMix("请求访问许可");
                gfx.drawTextMix((GfxCanvas::W - cw) / 2, 40, "请求访问许可", true);
            }
        }
        if (chars / 2 > lastTypeChars_) {
            const uint8_t step = static_cast<uint8_t>(chars / 2);
            lastTypeChars_ = step;
            if (hooks_.typeTick) hooks_.typeTick(typeTickStep_++);
        }
        return;
    }

    if (frame < 278.0f) {
        // ---- Act 2 LOGO f229..281 ----
        if (!(frame >= 229.0f)) return;
        const float offsetX = rbtTrack(RBT_LEFT_EDGE, RBT_LEFT_EDGE_N, frame) - 520.0f;
        const float u = clamp01((294.0f - offsetX) / 296.0f);
        const float scale = 0.84f + (0.50f - 0.84f) * u;
        const float cx = 126.0f + (56.0f - 126.0f) * u;
        const float cy = 24.0f + (34.0f - 24.0f) * u;
        const float cut = rbtTrack(RBT_MOVING_CUT, RBT_MOVING_CUT_N, frame);
        const float start = frame < 420.0f ? rbtTrack(RBT_LOGO_START, RBT_LOGO_DRAW_N, frame) : cut + 0.0275f;
        const float end = frame < 420.0f ? rbtTrack(RBT_LOGO_END, RBT_LOGO_DRAW_N, frame) : cut + 1.0f;
        float len = end - start;
        if (len < 0.0f) len = 0.0f;
        if (len > 1.0f) len = 1.0f;
        const float sw = rbtTrack(RBT_STROKE_WIDTH, RBT_STROKE_WIDTH_N, frame) / 26.0f;
        LoneTrailKit::drawRhineLogoSlice(gfx, static_cast<int>(lroundf(cx)), static_cast<int>(lroundf(cy)), scale, start, len, sw, true);
        // symbols pop + rotate + minus widen
        const float ss = rbtTrack(RBT_SYMBOL_SCALE, RBT_SYMBOL_SCALE_N, frame);
        if (ss > 0.001f) {
            const float plusX = rbtTrack(RBT_PLUS_X, RBT_PLUS_X_N, frame);
            const float minusX = rbtTrack(RBT_MINUS_X, RBT_MINUS_X_N, frame);
            const float minusW = rbtTrack(RBT_MINUS_WIDTH, RBT_MINUS_WIDTH_N, frame);
            // FW-18C: keep the left symbol an upright "+" (the old mid-spin -70°
            // read as "×" at f260); right stays "-", matching the original ∞ logo.
            const float plusA = 0.0f;
            auto mapSX = [&](float sx) { return cx + (sx - 155.0f) * 0.32f * scale; };
            auto mapSY = [&](float sy) { return cy + (sy - 71.5f) * 0.32f * scale; };
            const float halfW = 7.5f * 0.32f * scale * ss * 0.85f;
            // minus
            LoneTrailKit::drawThickLine(gfx, mapSX(minusX - minusW * 0.5f), mapSY(70.0f), mapSX(minusX + minusW * 0.5f), mapSY(70.0f), halfW, true);
            // plus: local segments around (69,70) -> rotate -> scale -> translate(plusX,70)
            const float ca = cosf(plusA), sa = sinf(plusA);
            const float segs[2][4] = {{-25.0f, 0.0f, 25.0f, 0.0f}, {0.0f, -25.0f, 0.0f, 25.0f}};
            for (int s = 0; s < 2; ++s) {
                const float ax = segs[s][0] * ss, ay = segs[s][1] * ss;
                const float bx = segs[s][2] * ss, by = segs[s][3] * ss;
                const float rax = plusX + ax * ca - ay * sa, ray = 70.0f + ax * sa + ay * ca;
                const float rbx = plusX + bx * ca - by * sa, rby = 70.0f + bx * sa + by * ca;
                LoneTrailKit::drawThickLine(gfx, mapSX(rax), mapSY(ray), mapSX(rbx), mapSY(rby), halfW, true);
            }
        }
        // logo letters (3x5 micro) reveal f232..255
        const int nLet = rbtTypedCount(9, f, 232, 255);
        if (nLet > 0) {
            const char* fullLet = "RHINE*LAB";
            char lbuf[12];
            for (int i = 0; i < nLet && i < 9; ++i) lbuf[i] = fullLet[i];
            lbuf[nLet < 9 ? nLet : 9] = '\0';
            const int fullW = LoneTrailKit::measureMicro35(fullLet);
            const int lx = static_cast<int>(lroundf(cx)) - fullW / 2;
            const int ly = static_cast<int>(lroundf(cy + 18.1f * scale + 4.0f));
            LoneTrailKit::drawMicro35(gfx, lx, ly, lbuf, true);
        }
        return;
    }

    if (frame < 487.0f) {
        // ---- Act 3 AUTH + Logo parked + brand + powered f278..486 ----
        if (frame >= 229.0f) {
            const float offsetX = rbtTrack(RBT_LEFT_EDGE, RBT_LEFT_EDGE_N, frame) - 520.0f;
            const float u = clamp01((294.0f - offsetX) / 296.0f);
            const float scale = 0.84f + (0.50f - 0.84f) * u;
            const float cx = 126.0f + (56.0f - 126.0f) * u;
            const float cy = 24.0f + (34.0f - 24.0f) * u;
            const float cut = rbtTrack(RBT_MOVING_CUT, RBT_MOVING_CUT_N, frame);
            const float start = frame < 420.0f ? rbtTrack(RBT_LOGO_START, RBT_LOGO_DRAW_N, frame) : cut + 0.0275f;
            const float end = frame < 420.0f ? rbtTrack(RBT_LOGO_END, RBT_LOGO_DRAW_N, frame) : cut + 1.0f;
            float len = end - start;
            if (len < 0.0f) len = 0.0f;
            if (len > 1.0f) len = 1.0f;
            const float sw = rbtTrack(RBT_STROKE_WIDTH, RBT_STROKE_WIDTH_N, frame) / 26.0f;
            LoneTrailKit::drawRhineLogoSlice(gfx, static_cast<int>(lroundf(cx)), static_cast<int>(lroundf(cy)), scale, start, len, sw, true);
            // Parked ∞ in Act3 keeps the authentic "+" (left) / "-" (right) signs.
            LoneTrailKit::drawRhinePlusMinus(gfx, static_cast<int>(lroundf(cx)),
                                             static_cast<int>(lroundf(cy)), scale, true);
            const int nLet = rbtTypedCount(9, f, 232, 255);
            if (nLet > 0) {
                const char* fullLet = "RHINE*LAB";
                char lbuf[12];
                for (int i = 0; i < nLet && i < 9; ++i) lbuf[i] = fullLet[i];
                lbuf[nLet < 9 ? nLet : 9] = '\0';
                const int fullW = LoneTrailKit::measureMicro35(fullLet);
                const int lx = static_cast<int>(lroundf(cx)) - fullW / 2;
                const int ly = static_cast<int>(lroundf(cy + 18.1f * scale + 4.0f));
                LoneTrailKit::drawMicro35(gfx, lx, ly, lbuf, true);
            }
        }
        // top-left three-line brand: line1 5x7 y1..7, line2 3x5 y10..14, line3 3x5 y17..21 (gaps y8..9 & y15..16 black)
        if (f >= 278) {
            const char* bl[3] = {"RHINE LAB", "SYNTHESIZE INFORMATION", "ANALYSIS OS"};
            for (int line = 0; line < 3; ++line) {
                const float local = static_cast<float>(f - 278 - line * 2);
                float bxv = 0.0f;
                if (local <= 0.0f) bxv = RBT_BRAND_X[0];
                else if (local >= 23.0f) bxv = RBT_BRAND_X[23];
                else {
                    RhineBootKey k[24];
                    for (int i = 0; i < 24; ++i) { k[i].f = static_cast<int16_t>(i); k[i].v = RBT_BRAND_X[i]; }
                    bxv = rbtTrack(k, 24, local);
                }
                const float op = rbtTrack(kBrandOpKeys, 5, local);
                if (op > 0.34f) {
                    const int off = static_cast<int>(lroundf(bxv / 234.0f * 38.0f));
                    const int bx = 4 + off;
                    if (line == 0) gfx.drawText(bx, 1, bl[0], 1, true);
                    else if (line == 1) {
                        if (gfx.grayEnabled()) gfx.drawText35Gray(bx, 10, bl[1], GfxCanvas::GRAY_2, 4);
                        else LoneTrailKit::drawMicro35(gfx, bx, 10, bl[1], true);
                    } else {
                        if (gfx.grayEnabled()) gfx.drawText35Gray(bx, 17, bl[2], GfxCanvas::GRAY_1, 4);
                        else LoneTrailKit::drawMicro35(gfx, bx, 17, bl[2], true);
                    }
                }
            }
        }
        // bottom-right POWERED BY RHINE LAB + bar f279..295 (3x5 right aligned, x155..248, y56..60)
        if (f >= 279) {
            const int nP = rbtTypedCount(20, f, 279, 295);
            if (nP > 0) {
                const char* pfull = "POWERED BY RHINE LAB";
                char pbuf[22];
                for (int i = 0; i < nP && i < 20; ++i) pbuf[i] = pfull[i];
                pbuf[nP < 20 ? nP : 20] = '\0';
                if (gfx.grayEnabled()) gfx.drawText35Gray(155, 56, pbuf, GfxCanvas::GRAY_2, 4);
                else LoneTrailKit::drawMicro35(gfx, 155, 56, pbuf, true);
                if (nP >= 20) gfx.fillRect(243, 58, 6, 2, true);
            }
        }
        // auth 5x7 text f281..486 (two lines for ID CONFIRMED : JOYCE MOORE, film frame tables)
        const int authOp = (f >= 281 && f < 487) ? 1 : 0;
        if (authOp) {
            char auth[48];
            auth[0] = '\0';
            if (f < 421) {
                const char* full = (f <= 364) ? "ID CONFIRMED : JOYCE MOORE" : "REQUEST RECEIVED";
                int count = 0;
                if (f <= 364) {
                    for (int i = 0; i < RBT_IDENTITY_N; ++i) if (static_cast<int>(RBT_IDENTITY_FRAMES[i]) <= f) ++count;
                } else {
                    for (int i = 0; i < RBT_REQUEST_N; ++i) if (static_cast<int>(RBT_REQUEST_FRAMES[i]) <= f) ++count;
                }
                const int fl = static_cast<int>(strlen(full));
                if (count > fl) count = fl;
                for (int i = 0; i < count; ++i) auth[i] = full[i];
                auth[count] = '\0';
            } else {
                const char* full = "START PROCESSING";
                const int count = rbtTypedCount(static_cast<int>(strlen(full)), f, 423, 440);
                for (int i = 0; i < count; ++i) auth[i] = full[i];
                int p = count;
                if (f >= 449) {
                    int dots = 1 + (f - 449) / 4;
                    if (dots > 3) dots = 3;
                    for (int i = 0; i < dots; ++i) auth[p++] = '.';
                }
                auth[p] = '\0';
                if (f == 479 || f == 485 || f == 486) snprintf(auth, sizeof(auth), "SING...");
            }
            if (auth[0]) {
                // FW-27: strictly horizontally centered on right auth axis cx=192 (zone x=132..252)
                constexpr int AUTH_CX = 192;
                if (f <= 364 || strncmp(auth, "ID", 2) == 0) {
                    // Act 3a: "ID CONFIRMED" (y=8) + "JOYCE MOORE" (strip leading ": ", y=18) + CN (y=31)
                    char l1[16], l2[28];
                    int n1 = 0;
                    while (n1 < 12 && auth[n1]) { l1[n1] = auth[n1]; ++n1; }
                    l1[n1] = '\0';
                    int s2 = n1;
                    while (auth[s2] == ' ' || auth[s2] == ':') ++s2;
                    int n2 = 0;
                    while (auth[s2 + n2] && n2 < 27) { l2[n2] = auth[s2 + n2]; ++n2; }
                    l2[n2] = '\0';
                    const int w1Full = gfx.measureTextWidth("ID CONFIRMED", 1);
                    const int w2Full = gfx.measureTextWidth("JOYCE MOORE", 1);
                    if (n1 > 0) gfx.drawText(AUTH_CX - w1Full / 2, 8, l1, 1, true);
                    if (n2 > 0) gfx.drawText(AUTH_CX - w2Full / 2, 18, l2, 1, true);
                } else if (f >= 365 && f < 421) {
                    // Act 3b: "REQUEST RECEIVED" centered by full string width at y=14
                    const int wf = gfx.measureTextWidth("REQUEST RECEIVED", 1);
                    gfx.drawText(AUTH_CX - wf / 2, 14, auth, 1, true);
                } else if (strcmp(auth, "SING...") == 0) {
                    // Tail glitch "SING..." flush-right with "START PROCESSING..." (<=250)
                    const int wp = gfx.measureTextWidth("START PROCESSING...", 1);
                    const int ws = gfx.measureTextWidth("SING...", 1);
                    const int pxEnd = (AUTH_CX - wp / 2) + wp;
                    gfx.drawText(pxEnd - ws, 14, auth, 1, true);
                } else {
                    // Act 3c: "START PROCESSING..." anchored centered by full target width at y=14
                    const int wp = gfx.measureTextWidth("START PROCESSING...", 1);
                    gfx.drawText(AUTH_CX - wp / 2, 14, auth, 1, true);
                }
                const char* cn = "开始处理信息";
                int cnY = 29;
                if (f <= 364 || strstr(auth, "ID") != nullptr) { cn = "身份信息确认"; cnY = 31; }
                else if ((f >= 365 && f < 421) || strstr(auth, "REQUEST") != nullptr) { cn = "已接收请求"; cnY = 29; }
                const int cnW = gfx.measureTextMix(cn);
                gfx.drawTextMix(AUTH_CX - cnW / 2, cnY, cn, true); // FW-27: >=14px pure black gap above y=56 POWERED
            }
            if (!confirmFired_ && f >= 282) {
                confirmFired_ = true;
                if (hooks_.confirm) hooks_.confirm();
            }
        }
        return;
    }

    if (frame < 569.0f) {
        // ---- Act 4 SCAN f487..568 ----
        const float rad = 3.14159265f / 180.0f;
        auto sv = [&](const RhineBootKey* k, int n) { return rbtTrack(k, n, frame); };
        const float orbit = sv(RBT_SCAN_ORBIT, RBT_SCAN_ORBIT_N) * rad;
        const float orbitR = sv(RBT_SCAN_ORBIT_R, RBT_SCAN_ORBIT_R_N);
        const float dotR = sv(RBT_SCAN_DOT_R, RBT_SCAN_DOT_R_N);
        const float blackCap = sv(RBT_SCAN_BLACK_CAP, RBT_SCAN_BLACK_CAP_N);
        const float whiteCap = sv(RBT_SCAN_WHITE_CAP, RBT_SCAN_WHITE_CAP_N);
        const bool glitch = (f == 525 || f == 526 || f == 528 || f == 529);
        const float ringScale = glitch ? 1.94f : 1.0f;
        const float ringOpacity = glitch ? 0.32f : rbtTrack(kRingOpKeys, 4, frame);
        const int jx = glitch ? ((f % 3) - 1) : 0;
        const int jy = glitch ? (((f * 2) % 3) - 1) : 0;
        const float cxs = 126.0f, cys = 31.0f;
        const float sc = 0.11f * ringScale;
        if (ringOpacity >= 0.45f || glitch) {
            const float ro = sv(RBT_SCAN_RADIUS, RBT_SCAN_RADIUS_N) * sc;
            const float oStart = sv(RBT_SCAN_OUTER_START, RBT_SCAN_OUTER_START_N) * rad;
            const float oSweep = sv(RBT_SCAN_OUTER_SWEEP, RBT_SCAN_OUTER_SWEEP_N) * rad;
            bootArc(gfx, cxs, cys, ro, oStart, oSweep, true, glitch, f, jx, jy);
            const float capR = blackCap * 0.10f * ringScale;
            if (capR > 0.3f) bootDisc(gfx, cxs + cosf(oStart + oSweep) * ro, cys + sinf(oStart + oSweep) * ro, capR, false);
            const float rw = sv(RBT_SCAN_WHITE_R, RBT_SCAN_WHITE_R_N) * sc;
            const float wStart = sv(RBT_SCAN_WHITE_START, RBT_SCAN_WHITE_START_N) * rad;
            const float wSweep = sv(RBT_SCAN_WHITE_SWEEP, RBT_SCAN_WHITE_SWEEP_N) * rad;
            bootArc(gfx, cxs, cys, rw, wStart, wSweep, true, glitch, f, jx, jy);
            const float wcapR = whiteCap * 0.10f * ringScale;
            if (wcapR > 0.3f) bootDisc(gfx, cxs + cosf(wStart) * rw, cys + sinf(wStart) * rw, wcapR, true);
            const float ri = sv(RBT_SCAN_INNER_R, RBT_SCAN_INNER_R_N) * sc;
            const float iStart = sv(RBT_SCAN_INNER_START, RBT_SCAN_INNER_START_N) * rad;
            const float iSweep = sv(RBT_SCAN_INNER_SWEEP, RBT_SCAN_INNER_SWEEP_N) * rad;
            bootArc(gfx, cxs, cys, ri, iStart, iSweep, true, glitch, f, jx, jy);
            bootArc(gfx, cxs, cys, ri, iStart + 3.14159265f, iSweep, true, glitch, f, jx, jy);
            const float dotPx = dotR * 0.24f * ringScale;
            if (dotPx > 0.15f) {
                for (int i = 0; i < 2; ++i) {
                    const float a = orbit + i * 3.14159265f;
                    const float rr = orbitR * sc;
                    bootDisc(gfx, cxs + cosf(a) * rr, cys + sinf(a) * rr, dotPx, true);
                }
            }
        }
        // permission text with tracking 40->0 mapped 10px->0 and fade f545..551
        float pOp;
        if (secT < 21.8f) pOp = clamp01((secT - 19.48f) / 0.40f);
        else pOp = rbtTrack(RBT_PERMISSION_OUT, RBT_PERMISSION_OUT_N, frame);
        if (pOp > 0.18f) {
            const float trackingPx = sv(RBT_SCAN_TRACKING, RBT_SCAN_TRACKING_N) * 0.25f;
            const char* ptxt = "PERMISSION AUTHORIZED";
            const float tw = bootOflWidth(RH_MB12, ptxt, trackingPx) - trackingPx;
            const int penX = static_cast<int>(lroundf((253.0f - tw) * 0.5f));
            if (pOp >= 0.6f) {
                bootOflDraw(gfx, RH_MB12, ptxt, penX, 26, true, trackingPx);
            } else {
                bootOflDraw(gfx, RH_MB12, ptxt, penX, 26, true, trackingPx, -1000, 2000, true, 4, f);
            }
        }
        // scanOrbitTrack: side arcs f>=544, core/satellites ornament f>=546
        if (frame >= 544.0f) {
            for (int side = 0; side < 2; ++side) {
                const int colX = (side == 0) ? 0 : 2;
                const int colY = (side == 0) ? 1 : 3;
                const int colR = 4;
                const int colStart = (side == 0) ? 5 : 6;
                const int colSweep = (side == 0) ? 7 : 8;
                const float sx = 126.0f + (rbtSideValue(colX, frame) - 960.0f) * 0.13f;
                const float sy = 31.0f + (rbtSideValue(colY, frame) - 540.0f) * 0.13f;
                const float sr = rbtSideValue(colR, frame) * 0.13f;
                const float sa = rbtSideValue(colStart, frame) * rad;
                const float ss = rbtSideValue(colSweep, frame) * rad;
                bootArc(gfx, sx, sy, sr, sa, ss, true, false, 0, 0, 0);
            }
        }
        if (secT >= 21.84f) {
            float oa = 0.0f, orad = 0.0f;
            rbtOrbitAt(frame, 0, oa, orad);
            rbtOrbitAt(frame, 1, oa, orad);
            for (int i = 0; i < 6; ++i) {
                const float phase = oa + static_cast<float>(i) * 3.14159265f / 3.0f;
                const float sx = 126.0f + (959.5f + cosf(phase) * orad - 959.5f) * 0.11f;
                const float sy = 31.0f + (539.5f + sinf(phase) * orad - 539.5f) * 0.11f;
                const float lg = frame - 548.0f - i * 3.0f;
                const float gr = rbtTrack(RBT_DOT_GROWTH, RBT_DOT_GROWTH_N, lg);
                if (gr > 0.0f) bootDisc(gfx, sx, sy, gr * 0.35f > 0.55f ? gr * 0.35f : 0.55f, true);
            }
            const bool flash = (f == 546 || f == 547 || f == 549 || f == 550);
            const float coreR = flash ? rbtTrack(kCoreFlashKeys, 2, frame) : rbtTrack(kCoreKeys, 8, frame);
            if (coreR > 0.0f) bootDisc(gfx, 126.0f, 31.0f, coreR * 0.23f, true);
        }
        if (!decryptFired_ && f >= 490) {
            decryptFired_ = true;
            if (hooks_.decrypt) hooks_.decrypt();
        }
        return;
    }

    // ---- Act 5 WELCOME f569..672 (1.8x) ----
    const int flashIdx = f - 569;
    const float panel = (flashIdx >= 0 && flashIdx < 7) ? RBT_WELCOME_INTRO[flashIdx] : 0.0f;
    const bool inverted = panel > 0.9f;
    const bool semi = (panel > 0.2f && panel <= 0.9f);
    if (inverted) {
        gfx.clear(true);
    } else if (semi) {
        for (int y = 0; y < GfxCanvas::H; ++y)
            for (int x = 0; x < GfxCanvas::W; ++x)
                if (((x * 3 + y * 5 + flashIdx) % 10) < 3) gfx.setPixel(x, y, true);
    }
    // FW-27: Act 5 strictly centered cx=126 with >=2px pure black gap between INTERNAL DATABASE & mini infinity
    const bool headingOn = inverted ? false : (semi ? false : true);
    const float ww = bootOflWidth(RH_MB12, "WELCOME TO");
    bootOflDraw(gfx, RH_MB12, "WELCOME TO", static_cast<int>(lroundf(126.0f - ww * 0.5f)), 2, headingOn);
    if (f >= 588 && f != 590 && f != 591) {
        const float h = clamp01(rbtTrack(RBT_HIGHLIGHT, RBT_HIGHLIGHT_N, frame) / 410.0f);
        const int bwVis = static_cast<int>(lroundf(129.0f * h));
        if (bwVis > 0) gfx.fillRect(62, 18, bwVis, 13, true);
        const float cw = bootOflWidth(RH_MB12, "RHINE LAB.LLC.");
        const int cpx = static_cast<int>(lroundf(126.0f - cw * 0.5f));
        const bool mask = (f == 594 || f == 595);
        // RH_MB12 ink is y+2..y+10; bar is y=18..30 -> text ink rows 20..28 (exact 2px top + 2px bottom pad)
        if (bwVis > 0) bootOflDraw(gfx, RH_MB12, "RHINE LAB.LLC.", cpx, 18, false, 0.0f, 62, 62 + bwVis - 1, false, 4, f, mask, 5);
    }
    if (f >= 626 && f != 628 && f != 629 && f != 631 && f != 634) {
        const float dw = bootOflWidth(RH_MB12, "INTERNAL DATABASE");
        bootOflDraw(gfx, RH_MB12, "INTERNAL DATABASE", static_cast<int>(lroundf(126.0f - dw * 0.5f)), 32, true);
    }
    if (f >= 588) {
        // Ink of INTERNAL DATABASE ends at y=42; mini logo (scale 0.34) at cy=54 starts at y~47 -> >=4px black gap!
        LoneTrailKit::drawRhineInfinityLogo(gfx, 126, 54, 0.34f, 1.0f, true, false, true);
    }
    const uint32_t flashA = (f == 569 || f == 573) ? 1UL : 0UL;
    (void)flashA;
    if (f == 569 || f == 573 || f == 590 || f == 591 || f == 594 || f == 595 || f == 628 || f == 629 || f == 631 || f == 634) {
        // fine editorial flashes already applied above
    }
    if (!dropFired_ && f >= 569) {
        dropFired_ = true;
        if (hooks_.drop) hooks_.drop();
    }
    // f664..673 exit: welcomeScale = 1 - 0.46 * smooth(progress(t,26.56,26.92))
    float exitP = clamp01((secT - 26.56f) / (26.92f - 26.56f));
    exitP = exitP * exitP * (3.0f - 2.0f * exitP);
    if (exitP > 0.0f) {
        memset(fbFrom_, 0, FRAME_BYTES);
        for (int y = 0; y < GfxCanvas::H; ++y)
            for (int x = 0; x < GfxCanvas::W; ++x)
                if (gfx.getPixel(x, y)) bootRawSet(fbFrom_, x, y, true);
        const float scale = 1.0f - 0.46f * exitP;
        gfx.clear(false);
        for (int y = 0; y < GfxCanvas::H; ++y) {
            for (int x = 0; x < GfxCanvas::W; ++x) {
                const int sx = static_cast<int>(lroundf(126.0f + (static_cast<float>(x) - 126.0f) / scale));
                const int sy = static_cast<int>(lroundf(31.0f + (static_cast<float>(y) - 31.0f) / scale));
                if (sx >= 0 && sx < GfxCanvas::W && sy >= 0 && sy < GfxCanvas::H && getPix(fbFrom_, sx, sy)) {
                    gfx.setPixel(x, y, true);
                }
            }
        }
    }
}


// ---------------------------------------------------------------------------
// Mode 2A/2B (#FW-37): 60FPS (~25 frames, 420ms) pure-integer bidirectional
// 4-level phosphor scan curtain transition (ZERO sqrtf/atan2f/sinf per pixel!).
//   - L3 sharp 2px leading scan bar
//   - L2 -> L1 glowing phosphor trail
//   - Old frame decays L3->L2->L1->L0 ahead of curtain; new frame reveals L0->L1->L2->L3
//   - 1-BIT mode (grayMode==0): equally silky 60FPS scan bar + ordered Bayer feather
// ---------------------------------------------------------------------------
static inline uint8_t getPixGray(const uint8_t* msb, const uint8_t* lsb, int x, int y) {
    const int idx = (y >> 3) * GfxCanvas::W + x;
    const uint8_t mask = static_cast<uint8_t>(0x80u >> (y & 7));
    return static_cast<uint8_t>(((msb[idx] & mask) ? 2u : 0u) | ((lsb[idx] & mask) ? 1u : 0u));
}

void UiTransitionEngine::renderScanCurtain(GfxCanvas& gfx, float p, bool leftToRight) {
    const float ease = easeOutCubic(clamp01(p));
    const int span = GfxCanvas::W + 24;
    const int headX = leftToRight
        ? (-12 + static_cast<int>(lroundf(ease * static_cast<float>(span))))
        : (GfxCanvas::W + 11 - static_cast<int>(lroundf(ease * static_cast<float>(span))));
    const bool g4 = gfx.grayEnabled() && (gfx.rawLsb() != nullptr);

    gfx.clear(false);
    for (int y = 0; y < GfxCanvas::H; ++y) {
        const uint8_t bRow = static_cast<uint8_t>((y & 3) * 4);
        (void)bRow;
        for (int x = 0; x < GfxCanvas::W; ++x) {
            // signed distance behind the moving curtain front (>0 = new side, <0 = old side)
            const int d = leftToRight ? (headX - x) : (x - headX);
            const int ad = (d >= 0) ? d : -d;
            if (g4) {
                uint8_t lv = 0;
                if (ad <= 1) {
                    lv = 3; // sharp 2px L3 phosphor scan bar
                } else if (d > 1) {
                    // Revealed NEW theme: soft phosphor trail settling into exact target level
                    const uint8_t tgt = getPixGray(fbTo_, fbToLsb_, x, y);
                    if (d <= 5)      lv = (tgt < 2) ? 2 : tgt;
                    else if (d <= 10) lv = (tgt < 1) ? 1 : tgt;
                    else if (d <= 14) lv = (tgt > 1 && d <= 12) ? static_cast<uint8_t>(tgt - 1) : tgt;
                    else             lv = tgt;
                } else {
                    // Decaying OLD theme ahead of curtain: L3->L2->L1->L0
                    const uint8_t oldLv = getPixGray(fbFrom_, fbFromLsb_, x, y);
                    if (ad <= 4)       lv = (oldLv > 0) ? 1 : 0;
                    else if (ad <= 9)  lv = (oldLv > 1) ? static_cast<uint8_t>(oldLv - 1) : oldLv;
                    else               lv = oldLv;
                }
                if (lv) gfx.setPixelGray(x, y, lv);
            } else {
                bool on = false;
                if (ad <= 1) {
                    on = true; // crisp 2px 1-bit scan bar
                } else if (d > 1) {
                    on = getPix(fbTo_, x, y);
                    if (d <= 6 && !on && (((x + y) & 3) == 0)) on = true;
                } else {
                    on = getPix(fbFrom_, x, y);
                    if (ad <= 5 && on && (((x ^ y) & 1) == 0)) on = false;
                }
                if (on) gfx.setPixel(x, y, true);
            }
        }
    }
}

void UiTransitionEngine::renderThemeToLone(GfxCanvas& gfx, float t, uint32_t) {
    if (!decryptFired_ && t >= 120.0f) {
        decryptFired_ = true;
        if (hooks_.decrypt) hooks_.decrypt();
    }
    renderScanCurtain(gfx, t / static_cast<float>(durationMs_ ? durationMs_ : 420UL), true);
}

void UiTransitionEngine::renderThemeToM3e(GfxCanvas& gfx, float t, uint32_t) {
    if (!dropFired_ && t >= 120.0f) {
        dropFired_ = true;
        if (hooks_.drop) hooks_.drop();
    }
    renderScanCurtain(gfx, t / static_cast<float>(durationMs_ ? durationMs_ : 420UL), false);
}

// ---------------------------------------------------------------------------
// Mode 3: PAGE_SWITCH (M3E 250ms / Lone lite 210ms / Lone full 340ms + landing)
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// FW-18 inspiration-B page transition helpers (320ms, zero heap, pure bit ops)
// ---------------------------------------------------------------------------
static bool bootThinV(const uint8_t* src, int x, int y) {
    // vertical thickness of the on-run at (x,y) <= 2 (so it is a 1px thin horizontal structural line)
    int up = 0;
    while (up < 2 && y - up - 1 >= 0 && UiTransitionEngine::getPix(src, x, y - up - 1)) ++up;
    int dn = 0;
    while (dn < 2 && y + dn + 1 < GfxCanvas::H && UiTransitionEngine::getPix(src, x, y + dn + 1)) ++dn;
    return (up + dn + 1) <= 2;
}

static bool bootThinH(const uint8_t* src, int x, int y) {
    int lf = 0;
    while (lf < 2 && x - lf - 1 >= 0 && UiTransitionEngine::getPix(src, x - lf - 1, y)) ++lf;
    int rt = 0;
    while (rt < 2 && x + rt + 1 < GfxCanvas::W && UiTransitionEngine::getPix(src, x + rt + 1, y)) ++rt;
    return (lf + rt + 1) <= 2;
}

static void bootSetRaw(uint8_t* dst, int x, int y, bool on) {
    if (x < 0 || x >= GfxCanvas::W || y < 0 || y >= GfxCanvas::H) return;
    const int idx = (y >> 3) * GfxCanvas::W + x;
    const uint8_t mask = static_cast<uint8_t>(0x80u >> (y & 7));
    if (on) dst[idx] |= mask; else dst[idx] &= static_cast<uint8_t>(~mask);
}

static int bootBuildSkeleton(const uint8_t* src, uint8_t* dst) {
    memset(dst, 0, UiTransitionEngine::FRAME_BYTES);
    int count = 0;
    // horizontal thin runs >= 18: long horizontal run + vertical thickness <= 2
    for (int y = 0; y < GfxCanvas::H; ++y) {
        int x = 0;
        while (x < GfxCanvas::W) {
            if (!UiTransitionEngine::getPix(src, x, y)) { ++x; continue; }
            int x2 = x;
            while (x2 < GfxCanvas::W && UiTransitionEngine::getPix(src, x2, y)) ++x2;
            const int len = x2 - x;
            if (len >= 18) {
                for (int xx = x; xx < x2; ++xx) {
                    if (bootThinV(src, xx, y)) { bootSetRaw(dst, xx, y, true); ++count; }
                }
            }
            x = x2;
        }
    }
    // vertical thin runs >= 18: long vertical run + horizontal thickness <= 2
    for (int x = 0; x < GfxCanvas::W; ++x) {
        int y = 0;
        while (y < GfxCanvas::H) {
            if (!UiTransitionEngine::getPix(src, x, y)) { ++y; continue; }
            int y2 = y;
            while (y2 < GfxCanvas::H && UiTransitionEngine::getPix(src, x, y2)) ++y2;
            const int len = y2 - y;
            if (len >= 18) {
                for (int yy = y; yy < y2; ++yy) {
                    if (bootThinH(src, x, yy)) { bootSetRaw(dst, x, yy, true); ++count; }
                }
            }
            y = y2;
        }
    }
    if (count < 50) {
        // blueprint scaffold rails for sparse target frames
        for (int x = 4; x < 250; ++x) {
            bootSetRaw(dst, x, 1, true); bootSetRaw(dst, x, 61, true); ++count; count++;
        }
        for (int y = 1; y <= 61; ++y) {
            bootSetRaw(dst, 4, y, true); bootSetRaw(dst, 249, y, true); count += 2;
        }
    }
    return count;
}

void UiTransitionEngine::renderPageSwitch(GfxCanvas& gfx, float t, uint32_t nowMs,
                                          const DeviceSettings& cfg) {
    (void)cfg; (void)nowMs;
    gfx.clear(false);
    const bool g4 = gfx.grayEnabled();
    auto toGray = [&](int x, int y) -> uint8_t {
        return static_cast<uint8_t>((getPix(fbTo_, x, y) ? 2u : 0u) |
                                    ((g4 && getPix(fbToLsb_, x, y)) ? 1u : 0u));
    };
    if (!loneTheme_) {
        // M3E ~250ms soft Q-bounce three-layer dual-plane 2-bit parallax slide (#FW-38A)
        const float p = clamp01(t / 250.0f);
        composeParallax(gfx, fbFrom_, fbFromLsb_, fbTo_, fbToLsb_, p, dir_, false);
        return;
    }
    // ---- 灵感 B · 建筑分拍自建 · 320ms 4 beats (full 2-bit grayscale preserved!) ----
    const float p = clamp01(t / 320.0f);
    const int d = (dir_ >= 0) ? 1 : -1;
    auto uOf = [&](int x) -> float {
        return d > 0 ? (static_cast<float>(x) / static_cast<float>(GfxCanvas::W - 1))
                     : (1.0f - static_cast<float>(x) / static_cast<float>(GfxCanvas::W - 1));
    };
    if (p < 0.16f) {
        // Beat 0 (0..50ms): invert two thin horizontal bands y=14..18 & y=45..48 on old dual-plane page
        if (p < 0.10f) {
            memcpy(&gfx.raw()[0][0], fbFrom_, FRAME_BYTES);
            if (g4 && gfx.rawLsb()) memcpy(&(*gfx.rawLsb())[0][0], fbFromLsb_, FRAME_BYTES);
            for (int y = 14; y <= 18; ++y)
                for (int x = 0; x < GfxCanvas::W; ++x)
                    gfx.setPixelGray(x, y, static_cast<uint8_t>(gfx.getPixelGray(x, y) ^ (g4 ? 3u : 2u)));
            for (int y = 45; y <= 48; ++y)
                for (int x = 0; x < GfxCanvas::W; ++x)
                    gfx.setPixelGray(x, y, static_cast<uint8_t>(gfx.getPixelGray(x, y) ^ (g4 ? 3u : 2u)));
        }
        return;
    }
    if (!skeletonBuilt_) {
        // Real-time scan target frame buffer fbTo_ for thin 1px structural lines (>=18px), cached in fbFrom_
        bootBuildSkeleton(fbTo_, fbFrom_);
        skeletonBuilt_ = true;
    }
    const uint8_t skelLv = g4 ? GfxCanvas::GRAY_1 : GfxCanvas::GRAY_3;
    if (p < 0.45f) {
        // Beat 1 (50..145ms): skeleton self-build from cached thin 1px lines + 1px vertical guide sweeping along dir
        const float q = easeOutCubic((p - 0.16f) / 0.29f);
        const int front = d > 0 ? static_cast<int>(lroundf(q * (GfxCanvas::W - 1)))
                                : static_cast<int>(lroundf((1.0f - q) * (GfxCanvas::W - 1)));
        for (int y = 0; y < GfxCanvas::H; ++y) {
            for (int x = 0; x < GfxCanvas::W; ++x) {
                if (getPix(fbFrom_, x, y) && uOf(x) <= q + 0.012f) gfx.setPixelGray(x, y, skelLv);
            }
        }
        gfx.drawVLineGray(front, 0, GfxCanvas::H, GfxCanvas::GRAY_3);
        return;
    }
    if (p < 0.76f) {
        // Beat 2 (145..245ms): core y=12..49 unlocked by 4px solid decryption front sweeping along dir
        const float q = easeOutCubic(clamp01((p - 0.45f) / 0.31f));
        const float qi = q;
        const float q2 = qi <= 0.0f ? 0.0f : (qi >= 1.0f ? 1.0f : (qi < 0.5f ? 4.0f * qi * qi * qi : 1.0f - powf(-2.0f * qi + 2.0f, 3.0f) * 0.5f));
        const int raw = static_cast<int>(lroundf(q2 * static_cast<float>(GfxCanvas::W + 3))) - 2;
        int fx = d > 0 ? raw : (GfxCanvas::W - 1 - raw);
        if (fx < 1) fx = 1;
        if (fx > GfxCanvas::W - 3) fx = GfxCanvas::W - 3;
        for (int y = 0; y < GfxCanvas::H; ++y) {
            for (int x = 0; x < GfxCanvas::W; ++x) {
                uint8_t lv = 0;
                if (y >= 12 && y <= 49) {
                    if (uOf(x) <= q2 + 0.002f) lv = toGray(x, y);
                    else if (getPix(fbFrom_, x, y)) lv = skelLv;
                } else if (getPix(fbFrom_, x, y)) {
                    lv = skelLv;
                }
                gfx.setPixelGray(x, y, lv);
            }
        }
        for (int y = 0; y < GfxCanvas::H; ++y) {
            for (int k = -1; k <= 2; ++k) {
                const int xx = fx + k;
                if (xx >= 0 && xx < GfxCanvas::W) gfx.setPixelGray(xx, y, GfxCanvas::GRAY_3);
            }
        }
        return;
    }
    // Beat 3 (245..320ms): top/bottom details & precision ticks settle; engine copies fbTo_/fbToLsb_ at 320ms
    const float q = clamp01((p - 0.76f) / 0.24f);
    const float qTop = easeOutCubic(clamp01(q * 1.15f));
    const float qBot = easeOutCubic(clamp01((q - 0.12f) / 0.88f));
    for (int y = 0; y < GfxCanvas::H; ++y) {
        for (int x = 0; x < GfxCanvas::W; ++x) {
            uint8_t lv = 0;
            if (y >= 12 && y <= 49) {
                lv = toGray(x, y);
            } else if (y <= 11) {
                if (uOf(x) <= qTop + 0.002f) lv = toGray(x, y);
                else if (getPix(fbFrom_, x, y)) lv = skelLv;
            } else {
                if (uOf(x) <= qBot + 0.002f) lv = toGray(x, y);
                else if (getPix(fbFrom_, x, y)) lv = skelLv;
            }
            gfx.setPixelGray(x, y, lv);
        }
    }
}


// ---------------------------------------------------------------------------
// main render dispatcher
// ---------------------------------------------------------------------------
void UiTransitionEngine::render(GfxCanvas& out, uint32_t nowMs, const DeviceSettings& cfg) {
    if (mode_ == Mode::NONE) return;
    const uint32_t el = elapsedMs(nowMs);
    if (el >= durationMs_) {
        copyToCanvas(out);
        mode_ = Mode::NONE;
        return;
    }
    const float t = static_cast<float>(el);
    switch (mode_) {
        case Mode::BOOT_RHINE:     renderBootRhine(out, t, nowMs); break;
        case Mode::THEME_TO_LONE:  renderThemeToLone(out, t, nowMs); break;
        case Mode::THEME_TO_M3E:   renderThemeToM3e(out, t, nowMs); break;
        case Mode::PAGE_SWITCH:    renderPageSwitch(out, t, nowMs, cfg); break;
        default: break;
    }
}
