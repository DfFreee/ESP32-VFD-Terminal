#include "ui/m3e_kit.h"
#include <math.h>
#include <string.h>

namespace {
constexpr float PI_F = 3.14159265358979f;

static bool containsSeg(const char* segs, char s) {
    if (!segs || !*segs) return false;
    for (const char* p = segs; *p; ++p) {
        if (*p == s) return true;
    }
    return false;
}

const char* heroSegs(char ch) {
    switch (ch) {
        case '0': return "ABCDEF";
        case '1': return "BC";
        case '2': return "ABGED";
        case '3': return "ABGCD";
        case '4': return "FGBC";
        case '5': return "AFGCD";
        case '6': return "AFGECD";
        case '7': return "ABC";
        case '8': return "ABCDEFG";
        case '9': return "ABCDFG";
        case '-': return "G";
        case ' ': return "";
        case 'C': return "AFED";
        case 'F': return "AFGE";
        case 'H': return "FEGBC";
        case 'P': return "ABFGE";
        case 'O': return "ABCDEF";
        default: return "";
    }
}

static constexpr int8_t N8[8][2] = {
    {-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}
};
} // namespace

float M3eKit::Spring::step(float dt) {
    if (!isfinite(val) || !isfinite(vel)) {
        val = target;
        vel = 0.0f;
        return val;
    }
    if (dt <= 0.0f || !isfinite(dt)) return val;
    if (dt > 0.12f) dt = 0.12f;
    float rem = dt;
    while (rem > 0.0001f) {
        const float h = (rem > 0.02f) ? 0.02f : rem;   // same <=20 ms robust sub-step kernel
        const float accel = (target - val) * (omega * omega) - vel * (2.0f * zeta * omega);
        vel += accel * h;
        val += vel * h;
        rem -= h;
    }
    if (!isfinite(val) || !isfinite(vel) ||
        (fabsf(target - val) < 0.15f && fabsf(vel) < 0.5f)) {
        val = target;
        vel = 0.0f;
    }
    return val;
}

M3eKit::HeroMetrics M3eKit::heroMetrics(int h) {
    HeroMetrics m{};
    const float fh = static_cast<float>(h);
    m.t = static_cast<int>(lroundf(fh * 0.185f));
    if (m.t < 2) m.t = 2;
    m.w = static_cast<int>(lroundf(fh * 0.56f));
    m.wOne = static_cast<int>(lroundf(fh * 0.56f * 0.62f));
    m.wColon = static_cast<int>(lroundf(fh * 0.26f));
    m.wDot = static_cast<int>(lroundf(fh * 0.20f));
    m.wDash = static_cast<int>(lroundf(fh * 0.44f));
    m.wSpace = static_cast<int>(lroundf(fh * 0.22f));
    m.gap = static_cast<int>(lroundf(fh * 0.10f));
    if (m.gap < 2) m.gap = 2;
    return m;
}

int M3eKit::heroAdvance(char ch, int h) {
    const HeroMetrics m = heroMetrics(h);
    if (ch == ':') return m.wColon;
    if (ch == '.') return m.wDot;
    if (ch == '-') return m.wDash;
    if (ch == ' ') return m.wSpace;
    if (ch == '1') return m.wOne;
    return m.w;
}

int M3eKit::heroMeasure(const char* str, int h) {
    if (!str || !*str) return 0;
    const HeroMetrics m = heroMetrics(h);
    int w = 0;
    int n = 0;
    for (const char* p = str; *p; ++p) {
        w += heroAdvance(*p, h);
        n++;
        if (n > 1) w += m.gap;
    }
    return w;
}

void M3eKit::setPxClip(GfxCanvas& gfx, int x, int y, bool on, int clipY0, int clipY1) {
    if (x < 0 || x >= GfxCanvas::W || y < 0 || y >= GfxCanvas::H) return;
    if (y < clipY0 || y >= clipY1) return;
    gfx.setPixel(x, y, on);
}

void M3eKit::thickLine(GfxCanvas& gfx, float x0, float y0, float x1, float y1, float width,
                       bool on, int clipY0, int clipY1) {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len2 = dx * dx + dy * dy;
    const float r = width * 0.5f;
    int xa = static_cast<int>(floorf(fminf(x0, x1) - r - 1.0f));
    int xb = static_cast<int>(ceilf(fmaxf(x0, x1) + r + 1.0f));
    int ya = static_cast<int>(floorf(fminf(y0, y1) - r - 1.0f));
    int yb = static_cast<int>(ceilf(fmaxf(y0, y1) + r + 1.0f));
    if (xa < 0) xa = 0;
    if (xb >= GfxCanvas::W) xb = GfxCanvas::W - 1;
    if (ya < 0) ya = 0;
    if (yb >= GfxCanvas::H) yb = GfxCanvas::H - 1;
    if (ya < clipY0) ya = clipY0;
    if (yb >= clipY1) yb = clipY1 - 1;
    const float r2 = r * r;
    for (int y = ya; y <= yb; ++y) {
        const float py = y + 0.5f;
        for (int x = xa; x <= xb; ++x) {
            const float px = x + 0.5f;
            float t = (len2 > 0.0001f) ? (((px - x0) * dx + (py - y0) * dy) / len2) : 0.0f;
            if (t < 0.0f) t = 0.0f;
            else if (t > 1.0f) t = 1.0f;
            const float qx = x0 + t * dx;
            const float qy = y0 + t * dy;
            const float ddx = px - qx;
            const float ddy = py - qy;
            if (ddx * ddx + ddy * ddy <= r2) {
                gfx.setPixel(x, y, on);
            }
        }
    }
}

void M3eKit::drawCircleFill(GfxCanvas& gfx, float cx, float cy, float r, bool on) {
    const int xa = static_cast<int>(floorf(cx - r - 1.0f));
    const int xb = static_cast<int>(ceilf(cx + r + 1.0f));
    const int ya = static_cast<int>(floorf(cy - r - 1.0f));
    const int yb = static_cast<int>(ceilf(cy + r + 1.0f));
    const float rr = r * r;
    for (int y = ya; y <= yb; ++y) {
        if (y < 0 || y >= GfxCanvas::H) continue;
        const float dy = y + 0.5f - cy;
        for (int x = xa; x <= xb; ++x) {
            if (x < 0 || x >= GfxCanvas::W) continue;
            const float dx = x + 0.5f - cx;
            if (dx * dx + dy * dy <= rr) gfx.setPixel(x, y, on);
        }
    }
}

void M3eKit::heroPass(GfxCanvas& gfx, char ch, int x, int y, int h, int width,
                      float strokeW, bool on, int clipY0, int clipY1) {
    const HeroMetrics m = heroMetrics(h);
    const float t = strokeW;
    const float radius = t * 0.5f;
    const float fh = static_cast<float>(h);
    if (ch == ':') {
        // #FW-46: exact integer-symmetric circular dots (topDot == bottomDot, H+V symmetric!)
        const int icx = x + (width / 2);
        const int iyTop = y + static_cast<int>(lroundf(fh * 0.30f));
        const int iyBot = y + h - 1 - (iyTop - y);
        auto drawSymDot = [&](int dcx, int dcy, bool small) {
            if (small) {
                // 4x4 strictly symmetric circle: rows 2,4,4,2 centered around [dcx-2..dcx+1, dcy-2..dcy+1]
                for (int dy = 0; dy < 4; ++dy) {
                    const int wRow = (dy == 0 || dy == 3) ? 2 : 4;
                    const int rx0 = dcx - (wRow / 2);
                    for (int dx = 0; dx < wRow; ++dx) {
                        const int px = rx0 + dx;
                        const int py = dcy - 2 + dy;
                        if (px >= 0 && px < GfxCanvas::W && py >= 0 && py < GfxCanvas::H) gfx.setPixel(px, py, on);
                    }
                }
            } else {
                // 6x6 strictly symmetric circle: rows 2,4,6,6,4,2
                static constexpr uint8_t W6[6] = {2, 4, 6, 6, 4, 2};
                for (int dy = 0; dy < 6; ++dy) {
                    const int wRow = W6[dy];
                    const int rx0 = dcx - (wRow / 2);
                    for (int dx = 0; dx < wRow; ++dx) {
                        const int px = rx0 + dx;
                        const int py = dcy - 3 + dy;
                        if (px >= 0 && px < GfxCanvas::W && py >= 0 && py < GfxCanvas::H) gfx.setPixel(px, py, on);
                    }
                }
            }
        };
        const bool isSmall = (h <= 32);
        drawSymDot(icx, iyTop, isSmall);
        drawSymDot(icx, iyBot, isSmall);
        return;
    }
    if (ch == '.') {
        M3eKit::drawCircleFill(gfx, x + width * 0.5f, y + fh - t * 0.55f,
                               fmaxf(1.5f, t * 0.50f), on);
        return;
    }
    if (ch == ' ') return;
    const char* segs = heroSegs(ch);
    if (!segs || !*segs) return;
    const float left = x + radius;
    const float right = x + width - radius;
    const float top = y + radius;
    const float bottom = y + h - radius;
    const float mid = y + fh * 0.5f;
    auto seg = [&](char id, float x0, float y0, float x1, float y1) {
        if (!containsSeg(segs, id)) return;
        thickLine(gfx, x0, y0, x1, y1, t, on, clipY0, clipY1);
    };
    if (ch == '-') {
        seg('G', left, mid, right, mid);
        return;
    }
    seg('A', left, top, right, top);
    seg('B', right, top, right, mid);
    seg('C', right, mid, right, bottom);
    seg('D', left, bottom, right, bottom);
    seg('E', left, mid, left, bottom);
    seg('F', left, top, left, mid);
    seg('G', left, mid, right, mid);
    (void)m;
}

void M3eKit::drawHeroGlyph(GfxCanvas& gfx, char ch, int x, int y, int h,
                           bool on, bool halo, int clipY0, int clipY1) {
    const int width = heroAdvance(ch, h);
    if (width <= 0) return;
    const HeroMetrics m = heroMetrics(h);
    // #FW-38A: suppress black moat punch in 4-gray mode so hero digits on L1 cards have ZERO dark shadow!
    if (halo && !gfx.grayEnabled()) {
        // 1px black moat implemented as a wider black stroke pass (no 9x redraw cost)
        const float haloW = static_cast<float>(m.t) + 2.0f;
        // Clip slightly expanded so halo remains visible inside clip box edges
        heroPass(gfx, ch, x, y, h, width, haloW, false, clipY0, clipY1);
    }
    heroPass(gfx, ch, x, y, h, width, static_cast<float>(m.t), on, clipY0, clipY1);
}

int M3eKit::drawHeroText(GfxCanvas& gfx, const char* str, int x, int y, int h,
                         bool on, bool halo, int clipY0, int clipY1) {
    if (!str) return 0;
    const HeroMetrics m = heroMetrics(h);
    int cx = x;
    for (const char* p = str; *p; ++p) {
        const int w = heroAdvance(*p, h);
        if (*p != ' ') {
            drawHeroGlyph(gfx, *p, cx, y, h, on, halo, clipY0, clipY1);
        }
        cx += w + m.gap;
    }
    return cx - x - m.gap;
}

void M3eKit::drawPillFilled(GfxCanvas& gfx, int x, int y, int w, int h, bool on, bool halo) {
    const int r = h / 2;
    // #FW-38A: disable black halo punches in 4-gray mode so pills inside L1 cards have ZERO dark holes!
    if (halo && !gfx.grayEnabled()) gfx.fillRoundRect(x - 1, y - 1, w + 2, h + 2, r + 1, false);
    gfx.fillRoundRect(x, y, w, h, r, on);
}

void M3eKit::drawSquircleOutlined(GfxCanvas& gfx, int x, int y, int w, int h, int r,
                                  bool on, bool haloOuter) {
    if (r <= 0) r = (h < w) ? (h / 2) : (w / 2);
    if (haloOuter && !gfx.grayEnabled()) gfx.fillRoundRect(x - 1, y - 1, w + 2, h + 2, r + 1, false);
    if (gfx.grayEnabled() && on) {
        // #FW-37: Material 3 Tonal Elevation — silky solid L1 (33%) rounded card surface!
        gfx.fillRoundRectGray(x, y, w, h, r, GfxCanvas::GRAY_1);
        return;
    }
    gfx.fillRoundRect(x, y, w, h, r, false);
    gfx.drawRoundRect(x, y, w, h, r, on);
}

void M3eKit::drawM3LinearGapTrack(GfxCanvas& gfx, int x0, int x1, int y, float frac01, bool on) {
    if (x1 <= x0) return;
    if (frac01 < 0.0f) frac01 = 0.0f;
    if (frac01 > 1.0f) frac01 = 1.0f;
    // Clear the track lane only in 1-bit mode (avoid punching L0 trenches inside L1 tonal cards!)
    if (!gfx.grayEnabled()) gfx.fillRect(x0 - 2, y - 2, (x1 - x0) + 10, 6, false);
    const int ex = x0 + static_cast<int>(lroundf(frac01 * static_cast<float>(x1 - x0)));
    const int ew = ex - x0;
    const bool g4 = gfx.grayEnabled() && on;
    if (g4) {
        // #FW-38B Snowflake-style clean full-capsule progress track:
        // soft full-width L1 rounded rail + crisp L2/L3 rounded-head progress fill, NO harsh end stop dot!
        const int totalW = x1 - x0;
        gfx.fillRoundRectGray(x0, y, totalW, 3, 1, GfxCanvas::GRAY_1);
        if (ew >= 3) {
            gfx.fillRoundRectGray(x0, y, ew, 3, 1, GfxCanvas::GRAY_2);
            gfx.fillRoundRectGray(ex - 3, y, 3, 3, 1, GfxCanvas::GRAY_3);
        } else if (ew > 0) {
            gfx.fillRectGray(x0, y, ew, 3, GfxCanvas::GRAY_3);
        }
        return;
    }
    if (ew >= 2) gfx.fillRoundRect(x0, y, ew, 3, 1, on);
    else if (ew == 1) gfx.fillRect(x0, y, 1, 3, on);
    // 3px gap then 1px thin rail
    for (int x = ex + 3; x <= x1; ++x) gfx.setPixel(x, y + 1, on);
    // Right-end solid stop dot
    gfx.fillRect(x1 + 2, y, 3, 3, on);
}

void M3eKit::drawM3CircularArc(GfxCanvas& gfx, int cx, int cy, int radius, int thickness,
                               float frac01, bool on) {
    if (radius <= 0 || thickness <= 0) return;
    if (frac01 < 0.0f) frac01 = 0.0f;
    if (frac01 > 1.0f) frac01 = 1.0f;
    const bool g4 = gfx.grayEnabled() && on;
    // Thin 1px background track (L1 in 4-gray mode!)
    if (g4) gfx.drawCircleGray(cx, cy, radius, GfxCanvas::GRAY_1);
    else    gfx.drawCircle(cx, cy, radius, on);
    if (frac01 <= 0.001f) return;
    const float r = static_cast<float>(radius);
    const float half = static_cast<float>(thickness) * 0.5f;
    const float a0 = -PI_F * 0.5f;            // 12 o'clock
    const float sweep = frac01 * 2.0f * PI_F;
    const int xa = (cx - radius - thickness - 1 < 0) ? 0 : (cx - radius - thickness - 1);
    const int xb = (cx + radius + thickness + 1 >= GfxCanvas::W) ? (GfxCanvas::W - 1) : (cx + radius + thickness + 1);
    const int ya = (cy - radius - thickness - 1 < 0) ? 0 : (cy - radius - thickness - 1);
    const int yb = (cy + radius + thickness + 1 >= GfxCanvas::H) ? (GfxCanvas::H - 1) : (cy + radius + thickness + 1);
    if (frac01 >= 0.999f) {
        for (int y = ya; y <= yb; ++y) {
            const float dy = y + 0.5f - cy;
            for (int x = xa; x <= xb; ++x) {
                const float dx = x + 0.5f - cx;
                const float d = sqrtf(dx * dx + dy * dy);
                if (fabsf(d - r) <= half) {
                    if (g4) gfx.setPixelGray(x, y, GfxCanvas::GRAY_2);
                    else    gfx.setPixel(x, y, on);
                }
            }
        }
        return;
    }
    for (int y = ya; y <= yb; ++y) {
        const float dy = y + 0.5f - cy;
        for (int x = xa; x <= xb; ++x) {
            const float dx = x + 0.5f - cx;
            const float d = sqrtf(dx * dx + dy * dy);
            if (fabsf(d - r) > half) continue;
            float da = atan2f(dy, dx) - a0;
            const float twoPi = 2.0f * PI_F;
            while (da < 0.0f) da += twoPi;
            while (da >= twoPi) da -= twoPi;
            if (da <= sweep) {
                if (g4) gfx.setPixelGray(x, y, GfxCanvas::GRAY_2);
                else    gfx.setPixel(x, y, on);
            }
        }
    }
    // Rounded caps at both ends (L3 bright leading cap in 4-gray mode!)
    const float a1 = a0 + sweep;
    drawCircleFill(gfx, cx + cosf(a0) * r, cy + sinf(a0) * r, half, on);
    drawCircleFill(gfx, cx + cosf(a1) * r, cy + sinf(a1) * r, half, on);
}

void M3eKit::drawM3WavyProgress(GfxCanvas& gfx, int x, int y, int w, int h, float frac01,
                                float phaseRad, float ampPx, float flatten01, bool on) {
    if (w <= 0 || h <= 0) return;
    if (frac01 < 0.0f) frac01 = 0.0f;
    if (frac01 > 1.0f) frac01 = 1.0f;
    if (flatten01 < 0.0f) flatten01 = 0.0f;
    if (flatten01 > 1.0f) flatten01 = 1.0f;
    const int filled = static_cast<int>(lroundf(frac01 * static_cast<float>(w)));
    const float amp = ampPx * (1.0f - flatten01);
    const float cy = y + h * 0.5f;
    const bool g4 = gfx.grayEnabled() && on;
    for (int dx = 0; dx < w; ++dx) {
        const int px = x + dx;
        if (px < 0 || px >= GfxCanvas::W) continue;
        if (dx <= filled) {
            const float yo = sinf(static_cast<float>(dx) * 0.16f + phaseRad) * amp;
            const int py = static_cast<int>(lroundf(cy + yo - 0.5f));
            if (g4) {
                if (py >= 0 && py < GfxCanvas::H) gfx.setPixelGray(px, py, GfxCanvas::GRAY_2);
                if (py + 1 >= 0 && py + 1 < GfxCanvas::H) gfx.setPixelGray(px, py + 1, GfxCanvas::GRAY_2);
            } else {
                if (py >= 0 && py < GfxCanvas::H) gfx.setPixel(px, py, on);
                if (py + 1 >= 0 && py + 1 < GfxCanvas::H) gfx.setPixel(px, py + 1, on);
            }
        } else if (g4) {
            const int py = static_cast<int>(cy);
            if (py >= 0 && py < GfxCanvas::H) gfx.setPixelGray(px, py, GfxCanvas::GRAY_1);
        } else if ((dx & 3) == 0) {
            const int py = static_cast<int>(cy);
            if (py >= 0 && py < GfxCanvas::H) gfx.setPixel(px, py, on);
        }
    }
    const int endX = x + filled;
    if (endX >= 0 && endX + 1 < GfxCanvas::W) {
        const int py = static_cast<int>(lroundf(cy - 1.0f));
        for (int yy = 0; yy < 3; ++yy) {
            for (int xx = 0; xx < 3; ++xx) {
                const int qy = py + yy;
                if (qy >= 0 && qy < GfxCanvas::H) gfx.setPixel(endX + xx, qy, on);
            }
        }
    }
}

void M3eKit::drawScallop8(GfxCanvas& gfx, int cx, int cy, int radius, float rotationRad, bool on) {
    if (radius <= 0) return;
    const float fr = static_cast<float>(radius);
    const int xa = (cx - radius - 2 < 0) ? 0 : (cx - radius - 2);
    const int xb = (cx + radius + 2 >= GfxCanvas::W) ? (GfxCanvas::W - 1) : (cx + radius + 2);
    const int ya = (cy - radius - 2 < 0) ? 0 : (cy - radius - 2);
    const int yb = (cy + radius + 2 >= GfxCanvas::H) ? (GfxCanvas::H - 1) : (cy + radius + 2);
    for (int y = ya; y <= yb; ++y) {
        const float dy = static_cast<float>(y - cy);
        for (int x = xa; x <= xb; ++x) {
            const float dx = static_cast<float>(x - cx);
            const float d = sqrtf(dx * dx + dy * dy);
            const float ang = atan2f(dy, dx);
            const float lobe = fr * (0.87f + 0.13f * cosf(8.0f * (ang - rotationRad)));
            if (d <= lobe) gfx.setPixel(x, y, on);
        }
    }
}

void M3eKit::drawTextHalo(GfxCanvas& gfx, const char* str, int x, int y, uint8_t scale, bool on) {
    if (!str || !*str) return;
    for (int k = 0; k < 8; ++k) {
        gfx.drawText(x + N8[k][0], y + N8[k][1], str, scale, false);
    }
    gfx.drawText(x, y, str, scale, on);
}

void M3eKit::drawTextRightHalo(GfxCanvas& gfx, const char* str, int xRight, int y, uint8_t scale, bool on) {
    if (!str || !*str) return;
    const int w = gfx.measureTextWidth(str, scale);
    drawTextHalo(gfx, str, xRight - w, y, scale, on);
}

void M3eKit::drawText35Halo(GfxCanvas& gfx, const char* str, int x, int y, bool on, int step) {
    if (!str || !*str) return;
    for (int k = 0; k < 8; ++k) {
        gfx.drawText35(x + N8[k][0], y + N8[k][1], str, false, step);
    }
    gfx.drawText35(x, y, str, on, step);
}

void M3eKit::drawText35RightHalo(GfxCanvas& gfx, const char* str, int xRight, int y, bool on, int step) {
    if (!str || !*str) return;
    const int w = gfx.measureText35Width(str, step);
    drawText35Halo(gfx, str, xRight - w, y, on, step);
}

// ============================================================================
// FW-07 unified M3E pill / badge text helpers (mixed UTF-8 aware).
//   10px CJK glyphs sit at y + (h-10)/2 so a 14px pill keeps 2px breathing
//   margin top & bottom; ASCII 5x7 glyphs are vertically centered by drawTextMix.
// ============================================================================
int M3eKit::drawPillText(GfxCanvas& gfx, int x, int y, int h, const char* text,
                         bool filled, bool halo, int padX) {
    const char* t = text ? text : "";
    int tw = gfx.measureTextMix(t);
    int w = tw + padX * 2;
    if (w < 12) w = 12;
    const int ty = y + ((h > 10) ? ((h - 10) / 2) : 0);
    if (filled) {
        drawPillFilled(gfx, x, y, w, h, true, halo);
        gfx.drawTextMix(x + padX, ty, t, false); // crisp L0 black text on L3 solid capsule
    } else if (gfx.grayEnabled()) {
        // #FW-38A: secondary badge inside L1 tonal card -> crisp L2 outline + transparent L3 text (no L1-on-L1!)
        const int r = h / 2;
        const int maxR = (w < h ? w : h) / 2;
        const int er = (r > maxR) ? maxR : r;
        for (int row = 0; row < h; ++row) {
            float dy = 0.0f;
            if (row < er) dy = static_cast<float>(er) - (static_cast<float>(row) + 0.5f);
            else if (row >= h - er) dy = (static_cast<float>(row) + 0.5f) - static_cast<float>(h - er);
            int ins = 0;
            if (dy > 0.0f) {
                const float in2 = static_cast<float>(er * er) - dy * dy;
                ins = (in2 <= 0.0f) ? er : static_cast<int>(ceilf(static_cast<float>(er) - sqrtf(in2) - 0.5f));
                if (ins < 0) ins = 0;
                if (ins > er) ins = er;
            }
            if (row == 0 || row == h - 1) gfx.drawHLineGray(x + ins, y + row, w - 2 * ins, GfxCanvas::GRAY_2);
            else {
                gfx.setPixelGray(x + ins, y + row, GfxCanvas::GRAY_2);
                gfx.setPixelGray(x + w - 1 - ins, y + row, GfxCanvas::GRAY_2);
            }
        }
        gfx.drawTextMixGray(x + padX, ty, t, GfxCanvas::GRAY_3);
    } else {
        drawSquircleOutlined(gfx, x, y, w, h, h / 2, true, halo);
        gfx.drawTextMix(x + padX, ty, t, true);
    }
    return w;
}

int M3eKit::drawBadgeText(GfxCanvas& gfx, int xRight, int y, int h, const char* text,
                          bool filled, bool halo, int padX) {
    const char* t = text ? text : "";
    int w = gfx.measureTextMix(t) + padX * 2;
    if (w < 12) w = 12;
    return drawPillText(gfx, xRight - w, y, h, t, filled, halo, padX);
}
