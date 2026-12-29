#include "drivers/gfx_canvas.h"
#include "fonts_5x7.h"
#include "fonts_cn_10x10.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static constexpr uint8_t CANVAS_BAYER_4X4[4][4] = {
    {  8, 136,  40, 168},
    {200,  72, 232, 104},
    { 56, 184,  24, 152},
    {248, 120, 216,  88}
};

static constexpr float DEG2RAD = 0.0174532925f;

void GfxCanvas::clear(bool fill) {
    memset(fb_, fill ? 0xFF : 0x00, BANDS * W);
    if (fbLsb_) memset(*fbLsb_, fill ? 0xFF : 0x00, BANDS * W);
}

void GfxCanvas::drawHLine(int x, int y, int len, bool on) {
    if (y < 0 || y >= H || len <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int x1 = x + len;
    if (x1 > W) x1 = W;
    const uint8_t mask = static_cast<uint8_t>(0x80u >> (y & 7));
    uint8_t* row = fb_[y >> 3];
    if (on) {
        for (int cx = x0; cx < x1; ++cx) {
            row[cx] |= mask;
            if (fbLsb_) (*fbLsb_)[y >> 3][cx] |= mask;
        }
    } else {
        const uint8_t inv = static_cast<uint8_t>(~mask);
        for (int cx = x0; cx < x1; ++cx) {
            row[cx] &= inv;
            if (fbLsb_) (*fbLsb_)[y >> 3][cx] &= inv;
        }
    }
}

void GfxCanvas::drawVLine(int x, int y, int len, bool on) {
    if (static_cast<unsigned>(x) >= W || len <= 0) return;
    int y0 = y < 0 ? 0 : y;
    int y1 = y + len - 1;
    if (y1 >= H) y1 = H - 1;
    if (y0 > y1) return;
    // FW-25: band-aligned bitmask writes (up to 8x fewer memory writes than setPixel loop)
    const int b0 = y0 >> 3;
    const int b1 = y1 >> 3;
    const uint8_t topMask = static_cast<uint8_t>(0xFFu >> (y0 & 7));
    const uint8_t botMask = static_cast<uint8_t>(0xFFu << (7 - (y1 & 7)));
    if (b0 == b1) {
        const uint8_t m = static_cast<uint8_t>(topMask & botMask);
        if (on) {
            fb_[b0][x] |= m;
            if (fbLsb_) (*fbLsb_)[b0][x] |= m;
        } else {
            const uint8_t inv = static_cast<uint8_t>(~m);
            fb_[b0][x] &= inv;
            if (fbLsb_) (*fbLsb_)[b0][x] &= inv;
        }
        return;
    }
    if (on) {
        fb_[b0][x] |= topMask;
        if (fbLsb_) (*fbLsb_)[b0][x] |= topMask;
        for (int b = b0 + 1; b < b1; ++b) {
            fb_[b][x] = 0xFFu;
            if (fbLsb_) (*fbLsb_)[b][x] = 0xFFu;
        }
        fb_[b1][x] |= botMask;
        if (fbLsb_) (*fbLsb_)[b1][x] |= botMask;
    } else {
        const uint8_t invTop = static_cast<uint8_t>(~topMask);
        const uint8_t invBot = static_cast<uint8_t>(~botMask);
        fb_[b0][x] &= invTop;
        if (fbLsb_) (*fbLsb_)[b0][x] &= invTop;
        for (int b = b0 + 1; b < b1; ++b) {
            fb_[b][x] = 0x00u;
            if (fbLsb_) (*fbLsb_)[b][x] = 0x00u;
        }
        fb_[b1][x] &= invBot;
        if (fbLsb_) (*fbLsb_)[b1][x] &= invBot;
    }
}

void GfxCanvas::drawLine(int x0, int y0, int x1, int y1, bool on) {
    int dx = abs(x1 - x0);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -abs(y1 - y0);
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    while (true) {
        setPixel(x0, y0, on);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void GfxCanvas::drawRect(int x, int y, int w, int h, bool on) {
    if (w <= 0 || h <= 0) return;
    drawHLine(x, y, w, on);
    drawHLine(x, y + h - 1, w, on);
    drawVLine(x, y, h, on);
    drawVLine(x + w - 1, y, h, on);
}

void GfxCanvas::fillRect(int x, int y, int w, int h, bool on) {
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w; if (x1 > W) x1 = W;
    int y1 = y + h; if (y1 > H) y1 = H;
    if (x0 >= x1 || y0 >= y1) return;
    // FW-25: band-aligned fast path with memset for full interior 8-row bands
    const int span = x1 - x0;
    const int ye = y1 - 1;
    const int b0 = y0 >> 3;
    const int b1 = ye >> 3;
    const uint8_t topMask = static_cast<uint8_t>(0xFFu >> (y0 & 7));
    const uint8_t botMask = static_cast<uint8_t>(0xFFu << (7 - (ye & 7)));
    if (b0 == b1) {
        const uint8_t m = static_cast<uint8_t>(topMask & botMask);
        uint8_t* row = fb_[b0] + x0;
        if (on) {
            for (int i = 0; i < span; ++i) { row[i] |= m; if (fbLsb_) (*fbLsb_)[b0][x0 + i] |= m; }
        } else {
            const uint8_t inv = static_cast<uint8_t>(~m);
            for (int i = 0; i < span; ++i) { row[i] &= inv; if (fbLsb_) (*fbLsb_)[b0][x0 + i] &= inv; }
        }
        return;
    }
    if (on) {
        uint8_t* rtop = fb_[b0] + x0;
        for (int i = 0; i < span; ++i) { rtop[i] |= topMask; if (fbLsb_) (*fbLsb_)[b0][x0 + i] |= topMask; }
        for (int b = b0 + 1; b < b1; ++b) {
            memset(fb_[b] + x0, 0xFF, static_cast<size_t>(span));
            if (fbLsb_) memset((*fbLsb_)[b] + x0, 0xFF, static_cast<size_t>(span));
        }
        uint8_t* rbot = fb_[b1] + x0;
        for (int i = 0; i < span; ++i) { rbot[i] |= botMask; if (fbLsb_) (*fbLsb_)[b1][x0 + i] |= botMask; }
    } else {
        const uint8_t invTop = static_cast<uint8_t>(~topMask);
        const uint8_t invBot = static_cast<uint8_t>(~botMask);
        uint8_t* rtop = fb_[b0] + x0;
        for (int i = 0; i < span; ++i) { rtop[i] &= invTop; if (fbLsb_) (*fbLsb_)[b0][x0 + i] &= invTop; }
        for (int b = b0 + 1; b < b1; ++b) {
            memset(fb_[b] + x0, 0x00, static_cast<size_t>(span));
            if (fbLsb_) memset((*fbLsb_)[b] + x0, 0x00, static_cast<size_t>(span));
        }
        uint8_t* rbot = fb_[b1] + x0;
        for (int i = 0; i < span; ++i) { rbot[i] &= invBot; if (fbLsb_) (*fbLsb_)[b1][x0 + i] &= invBot; }
    }
}

void GfxCanvas::invertRect(int x, int y, int w, int h) {
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w; if (x1 > W) x1 = W;
    int y1 = y + h; if (y1 > H) y1 = H;
    if (x0 >= x1 || y0 >= y1) return;
    // FW-25: band-aligned XOR fast path (dual-plane aware for FW-35)
    const int span = x1 - x0;
    const int ye = y1 - 1;
    const int b0 = y0 >> 3;
    const int b1 = ye >> 3;
    const uint8_t topMask = static_cast<uint8_t>(0xFFu >> (y0 & 7));
    const uint8_t botMask = static_cast<uint8_t>(0xFFu << (7 - (ye & 7)));
    if (b0 == b1) {
        const uint8_t m = static_cast<uint8_t>(topMask & botMask);
        uint8_t* row = fb_[b0] + x0;
        for (int i = 0; i < span; ++i) { row[i] ^= m; if (fbLsb_) (*fbLsb_)[b0][x0 + i] ^= m; }
        return;
    }
    uint8_t* rtop = fb_[b0] + x0;
    for (int i = 0; i < span; ++i) { rtop[i] ^= topMask; if (fbLsb_) (*fbLsb_)[b0][x0 + i] ^= topMask; }
    for (int b = b0 + 1; b < b1; ++b) {
        uint8_t* row = fb_[b] + x0;
        for (int i = 0; i < span; ++i) { row[i] ^= 0xFFu; if (fbLsb_) (*fbLsb_)[b][x0 + i] ^= 0xFFu; }
    }
    uint8_t* rbot = fb_[b1] + x0;
    for (int i = 0; i < span; ++i) { rbot[i] ^= botMask; if (fbLsb_) (*fbLsb_)[b1][x0 + i] ^= botMask; }
}

static inline int trueRoundInset(int row, int h, int r) {
    if (r <= 0) return 0;
    float dy = 0.0f;
    if (row < r) dy = static_cast<float>(r) - (static_cast<float>(row) + 0.5f);
    else if (row >= h - r) dy = (static_cast<float>(row) + 0.5f) - static_cast<float>(h - r);
    else return 0;
    if (dy <= 0.0f) return 0;
    const float rr = static_cast<float>(r);
    const float inner2 = rr * rr - dy * dy;
    if (inner2 <= 0.0f) return r;
    const float dx = sqrtf(inner2);
    int inset = static_cast<int>(ceilf(rr - dx - 0.5f));
    if (inset < 0) inset = 0;
    if (inset > r) inset = r;
    return inset;
}

void GfxCanvas::drawRoundRect(int x, int y, int w, int h, int r, bool on) {
    if (w <= 0 || h <= 0) return;
    if (r <= 0 || w < 3 || h < 3) { drawRect(x, y, w, h, on); return; }
    const int maxR = (w < h ? w : h) / 2;
    if (r > maxR) r = maxR;
    // Exact pixel-center circular arc outline (unclamped true radius!)
    int prevIn = -1;
    for (int row = 0; row < h; ++row) {
        const int ins = trueRoundInset(row, h, r);
        const int xl = x + ins;
        const int xr = x + w - 1 - ins;
        if (row == 0 || row == h - 1) {
            if (xr >= xl) drawHLine(xl, y + row, xr - xl + 1, on);
        } else if (prevIn >= 0 && ins != prevIn) {
            const int xlo = (ins < prevIn) ? ins : prevIn;
            const int xhi = (ins < prevIn) ? prevIn : ins;
            drawHLine(x + xlo, y + row, xhi - xlo + 1, on);
            drawHLine(x + w - 1 - xhi, y + row, xhi - xlo + 1, on);
        } else {
            setPixel(xl, y + row, on);
            setPixel(xr, y + row, on);
        }
        prevIn = ins;
    }
}

void GfxCanvas::fillRoundRect(int x, int y, int w, int h, int r, bool on) {
    if (w <= 0 || h <= 0) return;
    if (r <= 0 || w < 3 || h < 3) { fillRect(x, y, w, h, on); return; }
    const int maxR = (w < h ? w : h) / 2;
    if (r > maxR) r = maxR;
    for (int row = 0; row < h; ++row) {
        const int inset = trueRoundInset(row, h, r);
        const int spanW = w - 2 * inset;
        if (spanW > 0) drawHLine(x + inset, y + row, spanW, on);
    }
}

void GfxCanvas::invertRoundRect(int x, int y, int w, int h, int r) {
    if (w <= 0 || h <= 0) return;
    if (r <= 0 || w < 3 || h < 3) { invertRect(x, y, w, h); return; }
    const int maxR = (w < h ? w : h) / 2;
    if (r > maxR) r = maxR;
    for (int row = 0; row < h; ++row) {
        const int py = y + row;
        if (py < 0 || py >= H) continue;
        const int inset = trueRoundInset(row, h, r);
        int x0 = x + inset;
        int x1 = x + w - inset;
        if (x0 < 0) x0 = 0;
        if (x1 > W) x1 = W;
        const uint8_t mask = static_cast<uint8_t>(0x80u >> (py & 7));
        uint8_t* dst = fb_[py >> 3];
        uint8_t* dstL = fbLsb_ ? (*fbLsb_)[py >> 3] : nullptr;
        for (int cx = x0; cx < x1; ++cx) {
            dst[cx] ^= mask;
            if (dstL) dstL[cx] ^= mask; // #FW-38A: sync XOR both planes (L0<->L3, L1<->L2)!
        }
    }
}

void GfxCanvas::drawCircle(int cx, int cy, int r, bool on) {
    int x = r, y = 0, err = 1 - x;
    while (x >= y) {
        setPixel(cx + x, cy + y, on);
        setPixel(cx + y, cy + x, on);
        setPixel(cx - y, cy + x, on);
        setPixel(cx - x, cy + y, on);
        setPixel(cx - x, cy - y, on);
        setPixel(cx - y, cy - x, on);
        setPixel(cx + y, cy - x, on);
        setPixel(cx + x, cy - y, on);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x + 1); }
    }
}

void GfxCanvas::fillCircle(int cx, int cy, int r, bool on) {
    for (int dy = -r; dy <= r; ++dy) {
        int dx = 0;
        while ((dx + 1) * (dx + 1) + dy * dy <= r * r) dx++;
        drawHLine(cx - dx, cy + dy, dx * 2 + 1, on);
    }
}

void GfxCanvas::drawArc(int cx, int cy, int r, float startDeg, float endDeg, bool on) {
    if (r <= 0 || endDeg <= startDeg) return;
    const float span = endDeg - startDeg;
    int steps = static_cast<int>(span * r * 0.035f) + 8;
    if (steps < 12) steps = 12;
    if (steps > 180) steps = 180;
    for (int i = 0; i <= steps; ++i) {
        const float deg = startDeg + (span * i) / steps;
        const float rad = deg * DEG2RAD;
        const int px = cx + static_cast<int>(roundf(cosf(rad) * r));
        const int py = cy + static_cast<int>(roundf(sinf(rad) * r));
        setPixel(px, py, on);
    }
}

void GfxCanvas::fillBayerSector(int cx, int cy, int rInner, int rOuter, float startDeg, float sweepDeg, float density01) {
    if (rOuter <= rInner || sweepDeg <= 0.5f) return;
    const int rIn2 = rInner * rInner;
    const int rOut2 = rOuter * rOuter;
    const uint8_t thresh = static_cast<uint8_t>((density01 < 0.0f ? 0.0f : (density01 > 1.0f ? 1.0f : density01)) * 255.0f);

    const int x0 = (cx - rOuter < 0) ? 0 : (cx - rOuter);
    const int x1 = (cx + rOuter >= W) ? (W - 1) : (cx + rOuter);
    const int y0 = (cy - rOuter < 0) ? 0 : (cy - rOuter);
    const int y1 = (cy + rOuter >= H) ? (H - 1) : (cy + rOuter);

    for (int py = y0; py <= y1; ++py) {
        const int dy = py - cy;
        for (int px = x0; px <= x1; ++px) {
            const int dx = px - cx;
            const int d2 = dx * dx + dy * dy;
            if (d2 < rIn2 || d2 > rOut2) continue;
            float deg = atan2f(static_cast<float>(dy), static_cast<float>(dx)) * 57.2957795f;
            float rel = fmodf(deg - startDeg, 360.0f);
            if (rel < 0.0f) rel += 360.0f;
            if (rel <= sweepDeg) {
                // Crisp outer rim + Bayer halftone fill inside
                if (d2 >= (rOuter - 1) * (rOuter - 1) || thresh > CANVAS_BAYER_4X4[py & 3][px & 3]) {
                    setPixel(px, py, true);
                }
            }
        }
    }
}

void GfxCanvas::fillBayerCircleLiquid(int cx, int cy, int r, float frac01, float density01) {
    if (r <= 1 || frac01 <= 0.01f) return;
    if (frac01 > 1.0f) frac01 = 1.0f;
    const int r2 = (r - 1) * (r - 1);
    const int topFillY = cy + r - static_cast<int>(roundf(frac01 * (2 * r)));
    const uint8_t thresh = static_cast<uint8_t>((density01 < 0.0f ? 0.0f : (density01 > 1.0f ? 1.0f : density01)) * 255.0f);

    for (int py = topFillY; py <= cy + r; ++py) {
        if (py < 0 || py >= H) continue;
        const int dy = py - cy;
        for (int px = cx - r; px <= cx + r; ++px) {
            if (px < 0 || px >= W) continue;
            const int dx = px - cx;
            if (dx * dx + dy * dy > r2) continue;
            // Solid bright liquid meniscus line at top surface + Bayer halftone body
            if (py == topFillY || thresh > CANVAS_BAYER_4X4[py & 3][px & 3]) {
                setPixel(px, py, true);
            }
        }
    }
}

void GfxCanvas::drawAsciiSprite(const char* const* rows, int w, int h, int cx, int cy, bool flipX, bool on) {
    const int x0 = cx - w / 2;
    const int y0 = cy - h / 2;
    for (int r = 0; r < h; ++r) {
        const char* line = rows[r];
        for (int c = 0; c < w; ++c) {
            const char ch = flipX ? line[w - 1 - c] : line[c];
            if (ch == '1' || ch == '#') {
                setPixel(x0 + c, y0 + r, on);
            } else if (ch == '.') {
                setPixel(x0 + c, y0 + r, false);
            }
        }
    }
}

void GfxCanvas::drawIcon16x16(int x, int y, const uint16_t rows[16], bool on) {
    for (int r = 0; r < 16; ++r) {
        const uint16_t bits = rows[r];
        for (int c = 0; c < 16; ++c) {
            if (bits & (0x8000u >> c)) {
                setPixel(x + c, y + r, on);
            }
        }
    }
}

void GfxCanvas::drawChar(int x, int y, char c, uint8_t scale, bool on) {
    if (c < 0x20 || c > 0x7E) c = '?';
    const uint8_t* glyph = VfdFonts::FONT_5X7[c - 0x20];
    if (scale <= 1) {
        for (int col = 0; col < 5; ++col) {
            uint8_t bits = glyph[col];
            for (int row = 0; row < 7; ++row) {
                if (bits & (1u << row)) {
                    setPixel(x + col, y + row, on);
                }
            }
        }
    } else {
        for (int col = 0; col < 5; ++col) {
            uint8_t bits = glyph[col];
            for (int row = 0; row < 7; ++row) {
                if (bits & (1u << row)) {
                    fillRect(x + col * scale, y + row * scale, scale, scale, on);
                }
            }
        }
    }
}

void GfxCanvas::drawText(int x, int y, const char* str, uint8_t scale, bool on) {
    if (!str) return;
    const int adv = 6 * (scale < 1 ? 1 : scale);
    int cx = x;
    while (*str) {
        drawChar(cx, y, *str, scale, on);
        cx += adv;
        ++str;
    }
}

int GfxCanvas::measureTextWidth(const char* str, uint8_t scale) const {
    if (!str || !*str) return 0;
    const int n = static_cast<int>(strlen(str));
    const int s = (scale < 1 ? 1 : scale);
    return n * 6 * s - s;
}

void GfxCanvas::drawTextInverse(int x, int y, const char* str, int padX, int padY) {
    const int tw = measureTextWidth(str, 1);
    fillRect(x - padX, y - padY, tw + padX * 2, 7 + padY * 2, true);
    drawText(x, y, str, 1, false);
}

static inline uint16_t decodeUtf8Next(const uint8_t*& p) {
    const uint8_t b0 = *p++;
    if (b0 < 0x80u) return b0;
    if ((b0 & 0xE0u) == 0xC0u && p[0]) {
        const uint8_t b1 = *p++;
        return static_cast<uint16_t>(((b0 & 0x1Fu) << 6) | (b1 & 0x3Fu));
    }
    if ((b0 & 0xF0u) == 0xE0u && p[0] && p[1]) {
        const uint8_t b1 = *p++;
        const uint8_t b2 = *p++;
        return static_cast<uint16_t>(((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu));
    }
    // Consume 4-byte UTF-8 sequences (e.g. Emoji) cleanly as a single '?' instead of "????"
    if ((b0 & 0xF8u) == 0xF0u) {
        for (int k = 0; k < 3 && (*p & 0xC0u) == 0x80u; ++k) ++p;
        return '?';
    }
    return '?';
}

static GfxCanvas::ExtCn10LookupFn gExtCn10Fn = nullptr;

void GfxCanvas::setExtCn10Lookup(ExtCn10LookupFn fn) {
    gExtCn10Fn = fn;
}

static inline bool lookupCn10Any(uint16_t cp, uint16_t outRows[10]) {
    const VfdFontsCn::Glyph10* g = VfdFontsCn::findGlyph(cp);
    if (g) {
        memcpy(outRows, g->rows, sizeof(uint16_t) * 10);
        return true;
    }
    if (gExtCn10Fn && gExtCn10Fn(cp, outRows)) {
        return true;
    }
    return false;
}

void GfxCanvas::drawTextMix(int x, int y, const char* utf8, bool on) {
    if (!utf8) return;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(utf8);
    int cx = x;
    uint16_t rows[10];
    while (*p) {
        const uint16_t cp = decodeUtf8Next(p);
        if (cp < 0x80u) {
            drawChar(cx, y + 1, static_cast<char>(cp), 1, on);
            cx += 6;
        } else if (lookupCn10Any(cp, rows)) {
            for (int r = 0; r < 10; ++r) {
                const uint16_t bits = rows[r];
                if (!bits) continue;
                for (int c = 0; c < 10; ++c) {
                    if (bits & (1u << (9 - c))) {
                        setPixel(cx + c, y + r, on);
                    }
                }
            }
            cx += 10;
        } else {
            drawChar(cx, y + 1, '?', 1, on);
            cx += 6;
        }
    }
}

void GfxCanvas::drawTextMixClipped(int x, int y, int maxW, const char* utf8, bool on) {
    if (!utf8 || maxW <= 0) return;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(utf8);
    int cx = x;
    const int xLim = x + maxW;
    uint16_t rows[10];
    while (*p) {
        const uint16_t cp = decodeUtf8Next(p);
        const int gw = (cp < 0x80u) ? 6 : 10;
        if (cx + gw - 1 > xLim) {
            // Subtle 2-dot ellipsis if truncated and room remains
            if (cx + 3 <= xLim) {
                setPixel(cx, y + 7, on);
                setPixel(cx + 2, y + 7, on);
            }
            break;
        }
        if (cp < 0x80u) {
            drawChar(cx, y + 1, static_cast<char>(cp), 1, on);
        } else if (lookupCn10Any(cp, rows)) {
            for (int r = 0; r < 10; ++r) {
                const uint16_t bits = rows[r];
                if (!bits) continue;
                for (int c = 0; c < 10; ++c) {
                    if (bits & (1u << (9 - c))) {
                        setPixel(cx + c, y + r, on);
                    }
                }
            }
        } else {
            drawChar(cx, y + 1, '?', 1, on);
            cx += 6;
            continue;
        }
        cx += gw;
    }
}

int GfxCanvas::measureTextMix(const char* utf8) const {
    if (!utf8 || !*utf8) return 0;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(utf8);
    int w = 0;
    while (*p) {
        const uint16_t cp = decodeUtf8Next(p);
        w += (cp < 0x80u) ? 6 : 10;
    }
    return (w > 0) ? (w - 1) : 0;
}

void GfxCanvas::drawTextMixEllipsis(int x, int y, int maxW, const char* utf8, bool on) {
    if (!utf8 || !*utf8 || maxW <= 0) return;
    if (measureTextMix(utf8) <= maxW) {
        drawTextMix(x, y, utf8, on);
        return;
    }
    static constexpr const char* ELL = "...";
    static constexpr int ELL_ADV = 18; // 3 ASCII cells * 6 px
    if (maxW < ELL_ADV - 1) {
        drawTextMixClipped(x, y, maxW, ELL, on);
        return;
    }
    const uint8_t* start = reinterpret_cast<const uint8_t*>(utf8);
    const uint8_t* p = start;
    const uint8_t* cut = start;
    int prefixAdv = 0;
    while (*p) {
        const uint8_t* before = p;
        const uint16_t cp = decodeUtf8Next(p);
        const int adv = (cp < 0x80u) ? 6 : 10;
        // Final width = prefixAdv + ELL_ADV - 1 (measureTextMix omits trailing pixel gap)
        if (prefixAdv + adv + ELL_ADV - 1 > maxW) break;
        prefixAdv += adv;
        cut = p;
        if (before == p) break;
    }
    const int n = static_cast<int>(cut - start);
    if (n <= 0) {
        drawTextMixClipped(x, y, maxW, ELL, on);
        return;
    }
    char buf[220];
    const int copyN = (n > static_cast<int>(sizeof(buf)) - 4) ? static_cast<int>(sizeof(buf)) - 4 : n;
    memcpy(buf, utf8, static_cast<size_t>(copyN));
    buf[copyN] = '.'; buf[copyN + 1] = '.'; buf[copyN + 2] = '.'; buf[copyN + 3] = '\0';
    drawTextMix(x, y, buf, on);
}

void GfxCanvas::drawTextMix2LinesEllipsis(int x, int y, int maxW, int lineH,
                                          const char* utf8, bool on) {
    if (!utf8 || !*utf8 || maxW <= 0) return;
    if (measureTextMix(utf8) <= maxW) {
        drawTextMix(x, y, utf8, on);
        return;
    }
    const char* s = utf8;
    const char* end = utf8 + strlen(utf8);
    auto widthRange = [&](const char* a, const char* b) -> int {
        if (!a || a >= b) return 0;
        const uint8_t* p = reinterpret_cast<const uint8_t*>(a);
        const uint8_t* lim = reinterpret_cast<const uint8_t*>(b);
        int w = 0;
        while (p < lim && *p) {
            const uint16_t cp = decodeUtf8Next(p);
            w += (cp < 0x80u) ? 6 : 10;
        }
        return (w > 0) ? (w - 1) : 0;
    };
    // 1) Prefer a balanced 2-line split where BOTH lines fit without overflow.
    const char* best = nullptr;
    int bestDiff = 0x7FFFFFFF;
    const char* bestSpace = nullptr;
    int bestSpaceDiff = 0x7FFFFFFF;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(s);
    const uint8_t* lim = reinterpret_cast<const uint8_t*>(end);
    while (p < lim && *p) {
        const uint8_t* before = p;
        decodeUtf8Next(p);
        if (before <= reinterpret_cast<const uint8_t*>(s) || p >= lim) continue;
        const bool atSpace = (*before == ' ');
        const char* q1 = reinterpret_cast<const char*>(before);
        while (*q1 == ' ' && q1 < end) ++q1;
        if (q1 >= end) continue;
        const int w1 = widthRange(s, reinterpret_cast<const char*>(before));
        const int w2 = widthRange(q1, end);
        if (w1 <= maxW && w2 <= maxW) {
            const int diff = (w1 > w2) ? (w1 - w2) : (w2 - w1);
            if (atSpace) {
                if (diff < bestSpaceDiff) {
                    bestSpaceDiff = diff;
                    bestSpace = reinterpret_cast<const char*>(before);
                }
            } else if (diff < bestDiff) {
                bestDiff = diff;
                best = reinterpret_cast<const char*>(before);
            }
        }
    }
    if (bestSpace != nullptr) best = bestSpace; // keep English words intact; CJK falls back to char split
    char line1[200];
    char line2[200];
    auto copyTrim = [](char* dst, size_t cap, const char* a, const char* b) {
        if (!dst || cap == 0) return;
        const size_t n = (a && b && b > a) ? static_cast<size_t>(b - a) : 0;
        size_t m = (n >= cap) ? cap - 1 : n;
        if (m) memcpy(dst, a, m);
        dst[m] = '\0';
        while (m > 0 && dst[m - 1] == ' ') dst[--m] = '\0';
    };
    if (best != nullptr) {
        copyTrim(line1, sizeof(line1), s, best);
        const char* q2 = best;
        while (*q2 == ' ' && q2 < end) ++q2;
        copyTrim(line2, sizeof(line2), q2, end);
        drawTextMix(x, y, line1, on);
        drawTextMixEllipsis(x, y + lineH, maxW, line2, on);
        return;
    }
    // 2) Otherwise fit the longest first line, then ellipsize the remaining second line.
    const uint8_t* cut = reinterpret_cast<const uint8_t*>(s);
    p = reinterpret_cast<const uint8_t*>(s);
    int wAcc = 0;
    while (p < lim && *p) {
        const uint8_t* before = p;
        const uint16_t cp = decodeUtf8Next(p);
        const int adv = (cp < 0x80u) ? 6 : 10;
        if (wAcc + adv - 1 > maxW) break;
        wAcc += adv;
        cut = p;
        if (before == p) break;
    }
    copyTrim(line1, sizeof(line1), s, reinterpret_cast<const char*>(cut));
    const char* q2 = reinterpret_cast<const char*>(cut);
    while (*q2 == ' ' && q2 < end) ++q2;
    if (line1[0]) drawTextMix(x, y, line1, on);
    if (q2 < end) drawTextMixEllipsis(x, y + (line1[0] ? lineH : 0), maxW, q2, on);
}

bool GfxCanvas::drawTextMixMarquee(int clipX, int y, int clipW, const char* utf8, uint32_t elapsedMs, bool on) {
    if (!utf8 || !*utf8 || clipW <= 0) return false;
    const int xLim = clipX + clipW;

    auto drawClippedRun = [&](int startX) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(utf8);
        int cx = startX;
        uint16_t rows[10];
        while (*p && cx < xLim) {
            const uint16_t cp = decodeUtf8Next(p);
            if (cp < 0x80u) {
                if (cx + 5 > clipX) {
                    char ch = static_cast<char>(cp);
                    if (ch < 0x20 || ch > 0x7E) ch = '?';
                    const uint8_t* glyph = VfdFonts::FONT_5X7[ch - 0x20];
                    for (int col = 0; col < 5; ++col) {
                        const int px = cx + col;
                        if (px < clipX || px >= xLim) continue;
                        const uint8_t bits = glyph[col];
                        for (int row = 0; row < 7; ++row) {
                            if (bits & (1u << row)) setPixel(px, y + 1 + row, on);
                        }
                    }
                }
                cx += 6;
            } else if (lookupCn10Any(cp, rows)) {
                if (cx + 10 > clipX) {
                    for (int r = 0; r < 10; ++r) {
                        const uint16_t bits = rows[r];
                        if (!bits) continue;
                        for (int c = 0; c < 10; ++c) {
                            const int px = cx + c;
                            if (px < clipX || px >= xLim) continue;
                            if (bits & (1u << (9 - c))) setPixel(px, y + r, on);
                        }
                    }
                }
                cx += 10;
            } else {
                if (cx + 5 > clipX) {
                    const uint8_t* glyph = VfdFonts::FONT_5X7['?' - 0x20];
                    for (int col = 0; col < 5; ++col) {
                        const int px = cx + col;
                        if (px < clipX || px >= xLim) continue;
                        const uint8_t bits = glyph[col];
                        for (int row = 0; row < 7; ++row) {
                            if (bits & (1u << row)) setPixel(px, y + 1 + row, on);
                        }
                    }
                }
                cx += 6;
            }
        }
    };

    const int tw = measureTextMix(utf8);
    if (tw <= clipW) {
        drawClippedRun(clipX);
        return false;
    }

    // Seamless marquee: 1.5 s head pause -> smooth 22 px/s scroll -> 28 px wrap gap -> repeat
    static constexpr uint32_t PAUSE_MS  = 1500UL;
    static constexpr int      GAP_PX    = 28;
    static constexpr uint32_t SPEED_PPS = 22UL;
    const uint32_t spanPx   = static_cast<uint32_t>(tw + GAP_PX);
    const uint32_t scrollMs = (spanPx * 1000UL) / SPEED_PPS;
    const uint32_t cycleMs  = PAUSE_MS + (scrollMs > 0 ? scrollMs : 1UL);
    const uint32_t t        = elapsedMs % cycleMs;
    const int off = (t < PAUSE_MS) ? 0 : static_cast<int>(((t - PAUSE_MS) * SPEED_PPS) / 1000UL);

    drawClippedRun(clipX - off);
    const int secondX = clipX - off + tw + GAP_PX;
    if (secondX < xLim) {
        drawClippedRun(secondX);
    }
    return true;
}

void GfxCanvas::drawSeg7Digit(int x, int y, int w, int h, int thick, uint8_t digit, bool coreOnly) {
    if (digit > 9) return;
    const uint8_t mask = VfdFonts::SEG7_DIGITS[digit];
    const int halfH = h / 2;
    const int gap = 1;
    const int effThick = coreOnly ? ((thick > 2) ? 2 : 1) : thick;
    const int shift = coreOnly ? ((thick - effThick) / 2) : 0;
    const int endInset = coreOnly ? 1 : 0;

    auto drawHorizSeg = [&](int sx, int sy, int sw) {
        const int lx = sx + endInset;
        const int lw = sw - endInset * 2;
        if (lw <= 0) return;
        for (int r = 0; r < effThick; ++r) {
            int inset = (!coreOnly && effThick > 2 && (r == 0 || r == effThick - 1)) ? 1 : 0;
            drawHLine(lx + inset, sy + shift + r, lw - inset * 2, true);
        }
    };
    auto drawVertSeg = [&](int sx, int sy, int sh) {
        const int ly = sy + endInset;
        const int lh = sh - endInset * 2;
        if (lh <= 0) return;
        for (int c = 0; c < effThick; ++c) {
            int inset = (!coreOnly && effThick > 2 && (c == 0 || c == effThick - 1)) ? 1 : 0;
            drawVLine(sx + shift + c, ly + inset, lh - inset * 2, true);
        }
    };

    const int hLen = w - thick * 2;
    const int vLenTop = halfH - thick - gap;
    const int vLenBot = h - halfH - thick - gap;

    if (mask & 0x01) drawHorizSeg(x + thick, y, hLen);
    if (mask & 0x02) drawVertSeg(x + w - thick, y + thick + gap, vLenTop);
    if (mask & 0x04) drawVertSeg(x + w - thick, y + halfH + gap, vLenBot);
    if (mask & 0x08) drawHorizSeg(x + thick, y + h - thick, hLen);
    if (mask & 0x10) drawVertSeg(x, y + halfH + gap, vLenBot);
    if (mask & 0x20) drawVertSeg(x, y + thick + gap, vLenTop);
    if (mask & 0x40) drawHorizSeg(x + thick, y + halfH - thick / 2, hLen);
}

void GfxCanvas::drawSeg7Colon(int x, int y, int h, int thick, bool on) {
    if (!on) return;
    fillRect(x, y + h / 3 - thick / 2, thick, thick, true);
    fillRect(x, y + (2 * h) / 3 - thick / 2, thick, thick, true);
}

// Reboot93 Futaba Dot-Matrix Tube Digit (cellSize x cellSize lit squares + gap dark seam)
// V3.8.25: coreOnly shrinks each cell to its inner filament core ((cellSize-2)^2 for >=3, 1x1 for 2)
void GfxCanvas::drawDotMatrixDigit(int x, int y, uint8_t digit, int cellSize, int gap, int clipTop, int clipBot, bool coreOnly) {
    if (digit > 9 || cellSize <= 0) return;
    const uint8_t* glyph = VfdFonts::FONT_5X7['0' + digit - 0x20];
    const int step = cellSize + gap;
    if (clipTop < 0) clipTop = 0;
    if (clipBot > H) clipBot = H;

    const int coreSz = coreOnly ? ((cellSize >= 3) ? (cellSize - 2) : 1) : cellSize;
    const int coreOff = coreOnly ? ((cellSize - coreSz) / 2) : 0;

    for (int col = 0; col < 5; ++col) {
        const uint8_t bits = glyph[col];
        const int bx = x + col * step + coreOff;
        for (int row = 0; row < 7; ++row) {
            if (!(bits & (1u << row))) continue;
            const int by0 = y + row * step + coreOff;
            const int by1 = by0 + coreSz;
            const int cy0 = (by0 < clipTop) ? clipTop : by0;
            const int cy1 = (by1 > clipBot) ? clipBot : by1;
            if (cy1 > cy0) {
                fillRect(bx, cy0, coreSz, cy1 - cy0, true);
            }
        }
    }
}

void GfxCanvas::drawDotMatrixDigitScroll(int x, int y, uint8_t prevDigit, uint8_t nextDigit,
                                         float progress01, int cellSize, int gap, bool coreOnly) {
    const int step = cellSize + gap;
    const int totalH = 7 * step - gap;
    if (progress01 >= 0.99f || prevDigit == nextDigit) {
        drawDotMatrixDigit(x, y, nextDigit, cellSize, gap, y, y + totalH, coreOnly);
        return;
    }
    if (progress01 < 0.0f) progress01 = 0.0f;
    // Cubic ease-out for crisp mechanical tube flip feel
    const float inv = 1.0f - progress01;
    const float eased = 1.0f - inv * inv * inv;
    const int travel = totalH + step;
    const int dy = static_cast<int>(roundf(eased * travel));

    drawDotMatrixDigit(x, y - dy, prevDigit, cellSize, gap, y, y + totalH, false);
    drawDotMatrixDigit(x, y + travel - dy, nextDigit, cellSize, gap, y, y + totalH, false);
}

void GfxCanvas::drawDotMatrixColon(int x, int y, int cellSize, int gap, bool on) {
    if (!on) return;
    const int step = cellSize + gap;
    fillRect(x, y + 2 * step, cellSize, cellSize, true);
    fillRect(x, y + 4 * step, cellSize, cellSize, true);
}

void GfxCanvas::drawProgressBar(int x, int y, int w, int h, float frac) {
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    drawRect(x, y, w, h, true);
    const int innerW = static_cast<int>((w - 4) * frac + 0.5f);
    if (innerW > 0 && h > 4) {
        fillRect(x + 2, y + 2, innerW, h - 4, true);
    }
}

// ============================================================================
// V3.8.19 Primitives: 3x5 Micro Font, Halo Mixed Text, Spatial Bayer Halftone,
//                     Material-You Segmented Donut Ring & 80s Car-Deck Digits
// ============================================================================
static const uint8_t BAYER4_16[4][4] = {
    { 0,  8,  2, 10},
    {12,  4, 14,  6},
    { 3, 11,  1,  9},
    {15,  7, 13,  5}
};

// Packed 3x5 micro glyph lookup (5 rows x 3 bits -> bit2=left, bit0=right in low 15 bits)
static uint16_t lookupGlyph35(char ch) {
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    switch (ch) {
        case '0': return 0b111101101101111;
        case '1': return 0b010110010010111;
        case '2': return 0b111001111100111;
        case '3': return 0b111001111001111;
        case '4': return 0b101101111001001;
        case '5': return 0b111100111001111;
        case '6': return 0b111100111101111;
        case '7': return 0b111001001010010;
        case '8': return 0b111101111101111;
        case '9': return 0b111101111001111;
        case 'A': return 0b010101111101101;
        case 'B': return 0b110101110101110;
        case 'C': return 0b111100100100111;
        case 'D': return 0b110101101101110;
        case 'E': return 0b111100110100111;
        case 'F': return 0b111100110100100;
        case 'G': return 0b111100101101111;
        case 'H': return 0b101101111101101;
        case 'I': return 0b111010010010111;
        case 'J': return 0b001001001101111;
        case 'K': return 0b101101110101101;
        case 'L': return 0b100100100100111;
        case 'M': return 0b101111111101101;
        case 'N': return 0b111101101101101;
        case 'O': return 0b111101101101111;
        case 'P': return 0b111101111100100;
        case 'Q': return 0b111101101111001;
        case 'R': return 0b110101110101101;
        case 'S': return 0b111100111001111;
        case 'T': return 0b111010010010010;
        case 'U': return 0b101101101101111;
        case 'V': return 0b101101101101010;
        case 'W': return 0b101101111111101;
        case 'X': return 0b101101010101101;
        case 'Y': return 0b101101010010010;
        case 'Z': return 0b111001010100111;
        case '+': return 0b000010111010000;
        case '-': return 0b000000111000000;
        case '.': return 0b000000000000010;
        case '/': return 0b001001010100100;
        case '%': return 0b101001010100101;
        case ':': return 0b000010000010000;
        case '!': return 0b010010010000010;
        case '^': return 0b010101000000000;
        case '(': return 0b010100100100010;
        case ')': return 0b010001001001010;
        case '~': return 0b000000010101000;
        case '<': return 0b001010100010001;
        case '>': return 0b100010001010100;
        default:  return 0;
    }
}

void GfxCanvas::drawText35(int x, int y, const char* str, bool on, int step) {
    if (!str) return;
    int cx = x;
    while (*str) {
        const uint16_t bits = lookupGlyph35(*str++);
        if (bits) {
            for (int r = 0; r < 5; ++r) {
                const uint8_t row = static_cast<uint8_t>((bits >> ((4 - r) * 3)) & 7u);
                if (row & 4u) setPixel(cx + 0, y + r, on);
                if (row & 2u) setPixel(cx + 1, y + r, on);
                if (row & 1u) setPixel(cx + 2, y + r, on);
            }
        }
        cx += step;
    }
}

int GfxCanvas::measureText35Width(const char* str, int step) const {
    if (!str || !*str) return 0;
    const int n = static_cast<int>(strlen(str));
    return n * step - (step - 3);
}

void GfxCanvas::drawTextMixHalo(int x, int y, const char* utf8) {
    if (!utf8) return;
    // Pass 1: 1px dark knock-out halo so bright text stays crisp over halftone sun/clouds!
    for (int pass = 0; pass < 2; ++pass) {
        const bool fg = (pass == 1);
        const uint8_t* p = reinterpret_cast<const uint8_t*>(utf8);
        int cx = x;
        while (*p) {
            const uint16_t cp = decodeUtf8Next(p);
            if (cp < 0x80u) {
                char c = static_cast<char>(cp);
                if (c < 0x20 || c > 0x7E) c = '?';
                const uint8_t* glyph = VfdFonts::FONT_5X7[c - 0x20];
                for (int col = 0; col < 5; ++col) {
                    const uint8_t bits = glyph[col];
                    for (int row = 0; row < 7; ++row) {
                        if (!(bits & (1u << row))) continue;
                        if (!fg) {
                            for (int dy = -1; dy <= 1; ++dy)
                                for (int dx = -1; dx <= 1; ++dx)
                                    setPixel(cx + col + dx, y + 1 + row + dy, false);
                        } else {
                            setPixel(cx + col, y + 1 + row, true);
                        }
                    }
                }
                cx += 6;
            } else {
                uint16_t rows[10];
                if (lookupCn10Any(cp, rows)) {
                    for (int r = 0; r < 10; ++r) {
                        const uint16_t bits = rows[r];
                        if (!bits) continue;
                        for (int c = 0; c < 10; ++c) {
                            if (!(bits & (1u << (9 - c)))) continue;
                            if (!fg) {
                                for (int dy = -1; dy <= 1; ++dy)
                                    for (int dx = -1; dx <= 1; ++dx)
                                        setPixel(cx + c + dx, y + r + dy, false);
                            } else {
                                setPixel(cx + c, y + r, true);
                            }
                        }
                    }
                    cx += 10;
                } else {
                    if (fg) drawChar(cx, y + 1, '?', 1, true);
                    cx += 6;
                }
            }
        }
    }
}

void GfxCanvas::drawHalftoneCircle(int cx, int cy, int r, uint8_t level16) {
    if (r <= 0 || level16 == 0) return;
    const int r2 = r * r;
    const int y0 = (cy - r < 0) ? 0 : (cy - r);
    const int y1 = (cy + r >= H) ? (H - 1) : (cy + r);
    const int x0 = (cx - r < 0) ? 0 : (cx - r);
    const int x1 = (cx + r >= W) ? (W - 1) : (cx + r);
    for (int y = y0; y <= y1; ++y) {
        const int dy = y - cy;
        const int dy2 = dy * dy;
        const uint8_t* bRow = BAYER4_16[y & 3];
        for (int x = x0; x <= x1; ++x) {
            const int dx = x - cx;
            if (dx * dx + dy2 <= r2 && bRow[x & 3] < level16) {
                setPixel(x, y, true);
            }
        }
    }
}

void GfxCanvas::drawHalftoneCrescent(int cx, int cy, int r, int cutDx, int cutDy, int cutR, uint8_t level16) {
    if (r <= 0 || level16 == 0) return;
    const int r2 = r * r;
    const int cr2 = cutR * cutR;
    const int y0 = (cy - r < 0) ? 0 : (cy - r);
    const int y1 = (cy + r >= H) ? (H - 1) : (cy + r);
    const int x0 = (cx - r < 0) ? 0 : (cx - r);
    const int x1 = (cx + r >= W) ? (W - 1) : (cx + r);
    for (int y = y0; y <= y1; ++y) {
        const int dy = y - cy;
        const int cdy = y - (cy + cutDy);
        const uint8_t* bRow = BAYER4_16[y & 3];
        for (int x = x0; x <= x1; ++x) {
            const int dx = x - cx;
            const int cdx = x - (cx + cutDx);
            if (dx * dx + dy * dy <= r2 && cdx * cdx + cdy * cdy > cr2 && bRow[x & 3] < level16) {
                setPixel(x, y, true);
            }
        }
    }
}

void GfxCanvas::drawHalftoneRect(int x, int y, int w, int h, uint8_t level16, bool featherX) {
    if (w <= 0 || h <= 0 || level16 == 0) return;
    const int x0 = (x < 0) ? 0 : x;
    const int y0 = (y < 0) ? 0 : y;
    const int x1 = (x + w > W) ? W : (x + w);
    const int y1 = (y + h > H) ? H : (y + h);
    for (int yy = y0; yy < y1; ++yy) {
        const uint8_t* bRow = BAYER4_16[yy & 3];
        for (int xx = x0; xx < x1; ++xx) {
            uint8_t lv = level16;
            if (featherX) {
                const int edgeL = xx - x;
                const int edgeR = (x + w - 1) - xx;
                const int edge = (edgeL < edgeR) ? edgeL : edgeR;
                if (edge < 6) lv = (level16 > 1) ? static_cast<uint8_t>(level16 >> 1) : 1;
            }
            if (bRow[xx & 3] < lv) setPixel(xx, yy, true);
        }
    }
}

void GfxCanvas::drawSegmentedDonut(int cx, int cy, float rOut, float rIn,
                                   float pctSolid, float pctDither, float pctHollow) {
    if (pctSolid < 0.0f) pctSolid = 0.0f;
    if (pctDither < 0.0f) pctDither = 0.0f;
    if (pctHollow < 0.0f) pctHollow = 0.0f;
    const float sum = pctSolid + pctDither + pctHollow;
    if (sum <= 0.01f) return;

    const float s1 = (pctSolid / sum) * 360.0f;
    const float s2 = (pctDither / sum) * 360.0f;
    const float s3 = (pctHollow / sum) * 360.0f;
    const int activeSegs = (s1 > 1.0f ? 1 : 0) + (s2 > 1.0f ? 1 : 0) + (s3 > 1.0f ? 1 : 0);
    const float halfGap = (activeSegs > 1) ? 4.5f : 0.0f;

    const float a1Start = halfGap;
    const float a1End   = s1 - halfGap;
    const float a2Start = s1 + halfGap;
    const float a2End   = s1 + s2 - halfGap;
    const float a3Start = s1 + s2 + halfGap;
    const float a3End   = 360.0f - halfGap;

    const float rOut2 = rOut * rOut;
    const float rIn2  = rIn * rIn;
    const int y0 = static_cast<int>(floorf(cy - rOut - 1.0f));
    const int y1 = static_cast<int>(ceilf(cy + rOut + 1.0f));
    const int x0 = static_cast<int>(floorf(cx - rOut - 1.0f));
    const int x1 = static_cast<int>(ceilf(cx + rOut + 1.0f));
    constexpr float RAD2DEG = 57.2957795f;

    for (int y = (y0 < 0 ? 0 : y0); y <= (y1 >= H ? H - 1 : y1); ++y) {
        const float dy = static_cast<float>(y - cy);
        const float dy2 = dy * dy;
        for (int x = (x0 < 0 ? 0 : x0); x <= (x1 >= W ? W - 1 : x1); ++x) {
            const float dx = static_cast<float>(x - cx);
            const float d2 = dx * dx + dy2;
            if (d2 < rIn2 || d2 > rOut2) continue;

            float ang = atan2f(dy, dx) * RAD2DEG + 90.0f;
            if (ang < 0.0f) ang += 360.0f;
            if (ang >= 360.0f) ang -= 360.0f;

            if (s1 > 1.0f && ang >= a1Start && ang <= a1End) {
                setPixel(x, y, true); // Solid 100% bright arc
            } else if (s2 > 1.0f && ang >= a2Start && ang <= a2End) {
                if (((x + y) & 1) != 0) setPixel(x, y, true); // 50% crisp Bayer arc
            } else if (s3 > 1.0f && ang >= a3Start && ang <= a3End) {
                const float d = sqrtf(d2);
                if (d >= rOut - 1.08f || d <= rIn + 1.08f ||
                    (ang - a3Start) < 3.6f || (a3End - ang) < 3.6f) {
                    setPixel(x, y, true); // 1px hollow outline remainder arc
                }
            }
        }
    }
}

void GfxCanvas::drawSlantedDeckChar(int x, int y, int w, int h, char ch, int slant, bool coreOnly) {
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    // Bitmask: bit0=a(top), bit1=b(tr), bit2=c(br), bit3=d(bot), bit4=e(bl), bit5=f(tl), bit6=g(mid)
    uint8_t m = 0;
    if (ch >= '0' && ch <= '9') {
        m = VfdFonts::SEG7_DIGITS[ch - '0'];
    } else if (ch == 'H') {
        m = 0x76; // b,c,e,f,g
    } else if (ch == 'K') {
        m = 0x30; // e,f + custom diagonals below
    } else if (ch == 'Z') {
        m = 0x09; // a,d + custom diagonal below
    } else if (ch == 'D') {
        m = 0x5E; // b,c,d,e,g
    } else if (ch == 'B') {
        m = 0x7C; // c,d,e,f,g
    } else if (ch == '-') {
        m = 0x40; // g
    } else if (ch == '.') {
        if (coreOnly) setPixel(x + w / 2, y + h - 2, true);
        else fillRect(x + w / 2 - 1, y + h - 2, 2, 2, true);
        return;
    }

    const int mh = h / 2;
    const float invH = 1.0f / static_cast<float>(h > 1 ? h : 1);
    auto sx = [&](int px, int py) -> int {
        return static_cast<int>(roundf(static_cast<float>(px) + static_cast<float>(slant) * (1.0f - static_cast<float>(py) * invH)));
    };
    auto drawH = [&](int yo) {
        const int x0 = sx(x + 2, yo);
        const int x1 = sx(x + w - 2, yo);
        drawLine(x0, y + yo, x1, y + yo, true);
        if (!coreOnly) drawLine(x0 - 1, y + yo + 1, x1, y + yo + 1, true);
    };
    auto drawV = [&](bool right, bool bot) {
        const int y0 = bot ? (mh + 1) : 1;
        const int y1 = bot ? (h - 2) : (mh - 1);
        const int bx = right ? (x + w - 1) : x;
        const int dx = right ? -1 : 1;
        drawLine(sx(bx, y0), y + y0, sx(bx, y1), y + y1, true);
        if (!coreOnly) drawLine(sx(bx + dx, y0 + 1), y + y0 + 1, sx(bx + dx, y1 - 1), y + y1 - 1, true);
    };

    if (m & 0x01) drawH(0);
    if (m & 0x40) drawH(mh);
    if (m & 0x08) drawH(h - 2);
    if (m & 0x20) drawV(false, false);
    if (m & 0x10) drawV(false, true);
    if (m & 0x02) drawV(true, false);
    if (m & 0x04) drawV(true, true);

    if (ch == 'K') {
        drawLine(sx(x + 2, mh), y + mh, sx(x + w - 1, 1), y + 1, true);
        drawLine(sx(x + 2, mh), y + mh, sx(x + w - 1, h - 2), y + h - 2, true);
    } else if (ch == 'Z') {
        drawLine(sx(x + w - 1, 1), y + 1, sx(x + 1, h - 2), y + h - 2, true);
    }
}

// ============================================================================
// FW-35: True 4-level BAM hardware grayscale primitives (zero heap)
//   level 0 = 0% (OFF), 1 = 33% (LSB), 2 = 67% (MSB), 3 = 100% (MSB+LSB)
// ============================================================================
void GfxCanvas::drawHLineGray(int x, int y, int len, uint8_t level) {
    if (y < 0 || y >= H || len <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int x1 = x + len;
    if (x1 > W) x1 = W;
    for (int cx = x0; cx < x1; ++cx) setPixelGray(cx, y, level);
}

void GfxCanvas::drawVLineGray(int x, int y, int len, uint8_t level) {
    if (static_cast<unsigned>(x) >= W || len <= 0) return;
    int y0 = y < 0 ? 0 : y;
    int y1 = y + len;
    if (y1 > H) y1 = H;
    for (int cy = y0; cy < y1; ++cy) setPixelGray(x, cy, level);
}

void GfxCanvas::drawLineGray(int x0, int y0, int x1, int y1, uint8_t level) {
    int dx = abs(x1 - x0);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -abs(y1 - y0);
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    while (true) {
        setPixelGray(x0, y0, level);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void GfxCanvas::drawRectGray(int x, int y, int w, int h, uint8_t level) {
    if (w <= 0 || h <= 0) return;
    drawHLineGray(x, y, w, level);
    drawHLineGray(x, y + h - 1, w, level);
    drawVLineGray(x, y, h, level);
    drawVLineGray(x + w - 1, y, h, level);
}

void GfxCanvas::fillRectGray(int x, int y, int w, int h, uint8_t level) {
    if (w <= 0 || h <= 0) return;
    if (!grayEnabled_ || !fbLsb_) {
        fillRect(x, y, w, h, level >= 1);
        return;
    }
    if (level > 3) level = 3;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w; if (x1 > W) x1 = W;
    int y1 = y + h; if (y1 > H) y1 = H;
    if (x0 >= x1 || y0 >= y1) return;
    const bool msbOn = (level & 0x02u) != 0;
    const bool lsbOn = (level & 0x01u) != 0;
    const int span = x1 - x0;
    const int ye = y1 - 1;
    const int b0 = y0 >> 3;
    const int b1 = ye >> 3;
    const uint8_t topMask = static_cast<uint8_t>(0xFFu >> (y0 & 7));
    const uint8_t botMask = static_cast<uint8_t>(0xFFu << (7 - (ye & 7)));
    auto applyBand = [&](uint8_t (&plane)[BANDS][W], bool on) {
        if (b0 == b1) {
            const uint8_t m = static_cast<uint8_t>(topMask & botMask);
            uint8_t* row = plane[b0] + x0;
            if (on) { for (int i = 0; i < span; ++i) row[i] |= m; }
            else    { const uint8_t inv = static_cast<uint8_t>(~m); for (int i = 0; i < span; ++i) row[i] &= inv; }
            return;
        }
        uint8_t* rt = plane[b0] + x0;
        uint8_t* rb = plane[b1] + x0;
        if (on) {
            for (int i = 0; i < span; ++i) rt[i] |= topMask;
            for (int b = b0 + 1; b < b1; ++b) memset(plane[b] + x0, 0xFF, static_cast<size_t>(span));
            for (int i = 0; i < span; ++i) rb[i] |= botMask;
        } else {
            const uint8_t it = static_cast<uint8_t>(~topMask);
            const uint8_t ib = static_cast<uint8_t>(~botMask);
            for (int i = 0; i < span; ++i) rt[i] &= it;
            for (int b = b0 + 1; b < b1; ++b) memset(plane[b] + x0, 0x00, static_cast<size_t>(span));
            for (int i = 0; i < span; ++i) rb[i] &= ib;
        }
    };
    applyBand(fb_, msbOn);
    applyBand(*fbLsb_, lsbOn);
}

void GfxCanvas::fillTriangleGray(int x0, int y0, int x1, int y1, int x2, int y2, uint8_t level) {
    // Integer scanline triangle rasterizer for flat-shaded 3D polyhedra (zero heap)
    if (y0 > y1) { int t; t = y0; y0 = y1; y1 = t; t = x0; x0 = x1; x1 = t; }
    if (y1 > y2) { int t; t = y1; y1 = y2; y2 = t; t = x1; x1 = x2; x2 = t; }
    if (y0 > y1) { int t; t = y0; y0 = y1; y1 = t; t = x0; x0 = x1; x1 = t; }
    if (y0 == y2) return;
    const int minY = (y0 < 0) ? 0 : y0;
    const int maxY = (y2 >= H) ? (H - 1) : y2;
    for (int y = minY; y <= maxY; ++y) {
        const bool secondHalf = (y > y1) || (y1 == y0);
        const int segH = secondHalf ? (y2 - y1) : (y1 - y0);
        if (segH == 0) continue;
        int ax = x0 + ((x2 - x0) * (y - y0)) / (y2 - y0);
        int bx = secondHalf
            ? (x1 + ((x2 - x1) * (y - y1)) / segH)
            : (x0 + ((x1 - x0) * (y - y0)) / segH);
        if (ax > bx) { int t = ax; ax = bx; bx = t; }
        drawHLineGray(ax, y, bx - ax + 1, level);
    }
}

void GfxCanvas::drawCharGray(int x, int y, char c, uint8_t scale, uint8_t level) {
    if (c < 0x20 || c > 0x7E) c = '?';
    const uint8_t* glyph = VfdFonts::FONT_5X7[c - 0x20];
    if (scale <= 1) {
        for (int col = 0; col < 5; ++col) {
            uint8_t bits = glyph[col];
            for (int row = 0; row < 7; ++row) {
                if (bits & (1u << row)) setPixelGray(x + col, y + row, level);
            }
        }
    } else {
        for (int col = 0; col < 5; ++col) {
            uint8_t bits = glyph[col];
            for (int row = 0; row < 7; ++row) {
                if (bits & (1u << row)) fillRectGray(x + col * scale, y + row * scale, scale, scale, level);
            }
        }
    }
}

void GfxCanvas::drawTextGray(int x, int y, const char* str, uint8_t scale, uint8_t level) {
    if (!str) return;
    const int adv = 6 * (scale < 1 ? 1 : scale);
    int cx = x;
    while (*str) {
        drawCharGray(cx, y, *str++, scale, level);
        cx += adv;
    }
}

void GfxCanvas::drawText35Gray(int x, int y, const char* str, uint8_t level, int step) {
    if (!str) return;
    int cx = x;
    while (*str) {
        const uint16_t bits = lookupGlyph35(*str++);
        if (bits) {
            for (int r = 0; r < 5; ++r) {
                const uint8_t row = static_cast<uint8_t>((bits >> ((4 - r) * 3)) & 7u);
                if (row & 4u) setPixelGray(cx + 0, y + r, level);
                if (row & 2u) setPixelGray(cx + 1, y + r, level);
                if (row & 1u) setPixelGray(cx + 2, y + r, level);
            }
        }
        cx += step;
    }
}

void GfxCanvas::drawTextMixGray(int x, int y, const char* utf8, uint8_t level) {
    if (!utf8) return;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(utf8);
    int cx = x;
    uint16_t rows[10];
    while (*p) {
        const uint16_t cp = decodeUtf8Next(p);
        if (cp < 0x80u) {
            drawCharGray(cx, y + 1, static_cast<char>(cp), 1, level);
            cx += 6;
        } else if (lookupCn10Any(cp, rows)) {
            for (int r = 0; r < 10; ++r) {
                const uint16_t bits = rows[r];
                if (!bits) continue;
                for (int c = 0; c < 10; ++c) {
                    if (bits & (1u << (9 - c))) setPixelGray(cx + c, y + r, level);
                }
            }
            cx += 10;
        } else {
            drawCharGray(cx, y + 1, '?', 1, level);
            cx += 6;
        }
    }
}

void GfxCanvas::drawDiagHatch45Gray(int x, int y, int w, int h, int pitch, int thick, uint8_t level) {
    if (w <= 0 || h <= 0 || pitch <= 0) return;
    for (int py = 0; py < h; ++py) {
        for (int px = 0; px < w; ++px) {
            if (((px + py) % pitch) < thick) {
                setPixelGray(x + px, y + py, level);
            }
        }
    }
}

void GfxCanvas::drawSwissProgressBarGray(int x, int y, int w, int h, float ratio, bool showCursor) {
    if (w <= 2 || h <= 0) return;
    if (ratio < 0.0f) ratio = 0.0f;
    if (ratio > 1.0f) ratio = 1.0f;
    // L1 solid low-light track, L2 filled bar body, L3 bright 1px cursor tip
    fillRectGray(x, y, w, h, GRAY_1);
    const int fw = static_cast<int>(lroundf(ratio * static_cast<float>(w)));
    if (fw > 0) {
        fillRectGray(x, y, fw, h, GRAY_2);
    }
    if (showCursor) {
        const int curX = (fw >= w) ? (x + w - 1) : (x + fw);
        drawVLineGray(curX, (y > 0) ? (y - 1) : y, (y > 0 && y + h < H) ? (h + 2) : h, GRAY_3);
    }
}

void GfxCanvas::drawTextMixClippedGray(int x, int y, int maxW, const char* utf8, uint8_t level) {
    if (!utf8 || maxW <= 0) return;
    if (!grayEnabled()) { drawTextMixClipped(x, y, maxW, utf8, level >= 1); return; }
    const uint8_t* p = reinterpret_cast<const uint8_t*>(utf8);
    int cx = x;
    const int xEnd = x + maxW;
    uint16_t rows[10];
    while (*p) {
        const uint16_t cp = decodeUtf8Next(p);
        const int cw = (cp < 0x80u) ? 6 : (lookupCn10Any(cp, rows) ? 10 : 6);
        if (cx + cw > xEnd) break;
        if (cp < 0x80u) {
            drawCharGray(cx, y + 1, static_cast<char>(cp), 1, level);
        } else if (lookupCn10Any(cp, rows)) {
            for (int r = 0; r < 10; ++r) {
                const uint16_t bits = rows[r];
                if (!bits) continue;
                for (int c = 0; c < 10; ++c) {
                    if (bits & (1u << (9 - c))) setPixelGray(cx + c, y + r, level);
                }
            }
        }
        cx += cw;
    }
}

void GfxCanvas::drawTextMixEllipsisGray(int x, int y, int maxW, const char* utf8, uint8_t level) {
    if (!utf8 || maxW <= 0) return;
    if (!grayEnabled()) { drawTextMixEllipsis(x, y, maxW, utf8, level >= 1); return; }
    if (measureTextMix(utf8) <= maxW) {
        drawTextMixGray(x, y, utf8, level);
        return;
    }
    const int ellW = measureTextWidth("...", 1);
    if (maxW <= ellW) {
        drawTextGray(x, y + 1, "...", 1, level);
        return;
    }
    const int limit = maxW - ellW;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(utf8);
    int cx = x;
    uint16_t rows[10];
    while (*p) {
        const uint16_t cp = decodeUtf8Next(p);
        const int cw = (cp < 0x80u) ? 6 : (lookupCn10Any(cp, rows) ? 10 : 6);
        if (cx + cw > x + limit) break;
        if (cp < 0x80u) {
            drawCharGray(cx, y + 1, static_cast<char>(cp), 1, level);
        } else if (lookupCn10Any(cp, rows)) {
            for (int r = 0; r < 10; ++r) {
                const uint16_t bits = rows[r];
                if (!bits) continue;
                for (int c = 0; c < 10; ++c) {
                    if (bits & (1u << (9 - c))) setPixelGray(cx + c, y + r, level);
                }
            }
        }
        cx += cw;
    }
    drawTextGray(cx, y + 1, "...", 1, level);
}

void GfxCanvas::drawCircleGray(int cx, int cy, int r, uint8_t level) {
    if (r < 0) return;
    if (!grayEnabled()) { drawCircle(cx, cy, r, level >= 1); return; }
    int x = r, y = 0, err = 1 - x;
    while (x >= y) {
        setPixelGray(cx + x, cy + y, level); setPixelGray(cx + y, cy + x, level);
        setPixelGray(cx - y, cy + x, level); setPixelGray(cx - x, cy + y, level);
        setPixelGray(cx - x, cy - y, level); setPixelGray(cx - y, cy - x, level);
        setPixelGray(cx + y, cy - x, level); setPixelGray(cx + x, cy - y, level);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

void GfxCanvas::drawRoundRectGray(int x, int y, int w, int h, int r, uint8_t level) {
    if (w <= 0 || h <= 0) return;
    if (!grayEnabled()) { drawRoundRect(x, y, w, h, r, level >= 1); return; }
    if (r <= 0) { drawRectGray(x, y, w, h, level); return; }
    const int maxR = (w < h ? w : h) / 2;
    if (r > maxR) r = maxR;
    for (int py = 0; py < h; ++py) {
        const int inset = trueRoundInset(py, h, r);
        const int lx = x + inset;
        const int rx = x + w - 1 - inset;
        if (py == 0 || py == h - 1) {
            if (rx >= lx) drawHLineGray(lx, y + py, rx - lx + 1, level);
        } else {
            const int prevIns = trueRoundInset(py - 1, h, r);
            const int nextIns = trueRoundInset(py + 1, h, r);
            const int edgeL = (prevIns > nextIns ? prevIns : nextIns);
            const int span = (edgeL > inset) ? (edgeL - inset) : 1;
            drawHLineGray(lx, y + py, span, level);
            drawHLineGray(rx - span + 1, y + py, span, level);
        }
    }
}

void GfxCanvas::fillRoundRectGray(int x, int y, int w, int h, int r, uint8_t level) {
    if (w <= 0 || h <= 0) return;
    if (!grayEnabled()) { fillRoundRect(x, y, w, h, r, level >= 1); return; }
    if (r <= 0) { fillRectGray(x, y, w, h, level); return; }
    const int maxR = (w < h ? w : h) / 2;
    if (r > maxR) r = maxR;
    // Exact pixel-center circular arc span fill (matches fillRoundRect identically!)
    for (int py = 0; py < h; ++py) {
        const int inset = trueRoundInset(py, h, r);
        const int spanW = w - inset * 2;
        if (spanW > 0) drawHLineGray(x + inset, y + py, spanW, level);
    }
}
