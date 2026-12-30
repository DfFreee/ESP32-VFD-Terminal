#include "apps/app_clock_internal.h"
#include "ui/m3e_kit.h"
#include "ui/vfd_tube_fx.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

using namespace clock_internal;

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
