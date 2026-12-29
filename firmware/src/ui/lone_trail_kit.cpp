#include "ui/lone_trail_kit.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#ifndef pgm_read_word
#define pgm_read_word(addr) (*reinterpret_cast<const uint16_t*>(addr))
#endif

// ============================================================================
// PROGMEM: authentic Rhine Lab ∞ contour, 220 equal-arc-length points from
// LBEILC/RhineLabUI brand.ts bootMarkContour (310x145), mapped to 253x63
// canonical center (126,26), scale 0.32, stored as (dx,dy)*10 relative to center.
// ============================================================================
static const int16_t kRhineLogoPts[220][2] PROGMEM = {
    {448,5}, {448,-6}, {447,-18}, {445,-29}, {443,-40}, {441,-51}, {437,-61}, {434,-72}, {429,-82}, {424,-92},
    {418,-102}, {412,-111}, {405,-120}, {398,-128}, {390,-136}, {381,-144}, {372,-150}, {363,-156}, {353,-162}, {343,-167},
    {332,-171}, {322,-174}, {311,-177}, {300,-179}, {289,-180}, {278,-181}, {266,-181}, {255,-180}, {244,-179}, {233,-177},
    {222,-174}, {211,-171}, {201,-167}, {191,-162}, {181,-157}, {171,-151}, {162,-145}, {153,-138}, {144,-131}, {136,-124},
    {127,-116}, {119,-108}, {111,-101}, {102,-94}, {94,-87}, {85,-79}, {77,-72}, {69,-64}, {60,-56}, {52,-49},
    {44,-41}, {36,-34}, {27,-26}, {19,-18}, {11,-11}, {3,-3}, {-5,5}, {-13,12}, {-22,20}, {-30,28},
    {-38,36}, {-46,43}, {-54,51}, {-62,59}, {-70,66}, {-79,74}, {-87,82}, {-95,89}, {-104,97}, {-112,104},
    {-121,111}, {-129,118}, {-138,125}, {-147,132}, {-156,139}, {-166,145}, {-175,151}, {-185,156}, {-195,162}, {-205,166},
    {-215,171}, {-226,174}, {-237,177}, {-248,179}, {-259,180}, {-270,181}, {-281,181}, {-293,180}, {-304,178}, {-315,176},
    {-325,172}, {-336,169}, {-346,164}, {-356,159}, {-366,153}, {-375,147}, {-384,140}, {-392,132}, {-400,124}, {-407,115},
    {-414,106}, {-420,97}, {-425,87}, {-430,77}, {-435,67}, {-438,56}, {-442,46}, {-444,35}, {-446,24}, {-447,12},
    {-448,1}, {-448,-10}, {-447,-21}, {-446,-32}, {-444,-43}, {-442,-54}, {-439,-65}, {-435,-76}, {-430,-86}, {-425,-96},
    {-419,-105}, {-413,-115}, {-406,-123}, {-398,-132}, {-390,-139}, {-381,-146}, {-372,-153}, {-362,-158}, {-352,-164}, {-342,-168},
    {-331,-172}, {-321,-175}, {-310,-177}, {-299,-179}, {-288,-180}, {-276,-181}, {-265,-181}, {-254,-180}, {-243,-178}, {-232,-176},
    {-221,-172}, {-211,-169}, {-200,-164}, {-190,-159}, {-180,-154}, {-171,-148}, {-161,-142}, {-152,-135}, {-143,-128}, {-135,-121},
    {-126,-114}, {-118,-107}, {-109,-99}, {-101,-92}, {-93,-84}, {-85,-76}, {-77,-68}, {-69,-60}, {-61,-52}, {-53,-44},
    {-45,-36}, {-37,-28}, {-30,-20}, {-22,-13}, {-14,-5}, {-5,3}, {3,11}, {11,18}, {19,26}, {27,34},
    {35,41}, {44,49}, {52,57}, {60,65}, {68,72}, {76,80}, {85,87}, {93,95}, {102,102}, {110,109},
    {119,116}, {128,123}, {137,130}, {146,136}, {156,142}, {165,148}, {175,154}, {185,159}, {195,164}, {205,168},
    {216,172}, {227,175}, {238,177}, {249,179}, {260,180}, {271,181}, {282,181}, {293,180}, {305,178}, {316,176},
    {326,174}, {337,170}, {348,166}, {358,162}, {368,156}, {377,150}, {386,143}, {395,136}, {403,128}, {410,120},
    {417,111}, {423,101}, {428,91}, {433,81}, {437,71}, {440,60}, {443,49}, {445,38}, {447,27}, {448,16},
};
// Plus / minus canonical segments relative to center *10 (left + / right -)
static const int16_t kRhinePlus[2][4] PROGMEM = {
    {-355, -5, -195, -5}, {-275, -85, -275, 75}
};
static const int16_t kRhineMinus[1][4] PROGMEM = {
    {205, -5, 346, -5}
};

static inline int clampI(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline int roundI(float v) { return static_cast<int>(lroundf(v)); }

// --- clipped polygon scanline fill (max 10 vertices) ---
static void fillPolyClipped(GfxCanvas& gfx, const int* xs, const int* ys, int n, bool on,
                            int clipY0, int clipY1) {
    if (n < 3) return;
    int minX = xs[0], maxX = xs[0], minY = ys[0], maxY = ys[0];
    for (int i = 1; i < n; ++i) {
        if (xs[i] < minX) minX = xs[i];
        if (xs[i] > maxX) maxX = xs[i];
        if (ys[i] < minY) minY = ys[i];
        if (ys[i] > maxY) maxY = ys[i];
    }
    minY = clampI(minY, 0, GfxCanvas::H - 1);
    maxY = clampI(maxY, 0, GfxCanvas::H - 1);
    if (clipY1 < 0) clipY1 = GfxCanvas::H;
    if (minY < clipY0) minY = clipY0;
    if (maxY >= clipY1) maxY = clipY1 - 1;
    if (minY > maxY) return;
    for (int y = minY; y <= maxY; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        int nodes[12];
        int nn = 0;
        for (int i = 0, j = n - 1; i < n; j = i++) {
            const float xi = xs[i], yi = ys[i], xj = xs[j], yj = ys[j];
            const bool cond = ((yi > py) != (yj > py));
            if (cond) {
                const float px = (xj - xi) * (py - yi) / (yj - yi + 1e-9f) + xi;
                if (nn < 12) nodes[nn++] = static_cast<int>(floorf(px));
            }
        }
        for (int a = 0; a < nn; ++a) {
            for (int b = a + 1; b < nn; ++b) {
                if (nodes[b] < nodes[a]) { const int t = nodes[a]; nodes[a] = nodes[b]; nodes[b] = t; }
            }
        }
        for (int k = 0; k + 1 < nn; k += 2) {
            int x0 = nodes[k], x1 = nodes[k + 1];
            if (x0 < 0) x0 = 0;
            if (x1 > GfxCanvas::W - 1) x1 = GfxCanvas::W - 1;
            if (x0 <= x1) gfx.drawHLine(x0, y, x1 - x0 + 1, on);
        }
    }
}

void LoneTrailKit::fillPoly(GfxCanvas& gfx, const int* xs, const int* ys, int n, bool on) {
    fillPolyClipped(gfx, xs, ys, n, on, 0, GfxCanvas::H);
}

// --- chamfer geometry (box x..x+w-1 / y..y+h-1; mask bit0 TL, bit1 TR, bit2 BR, bit3 BL) ---
static int buildChamferPts(int x, int y, int w, int h, int cut, uint8_t mask, int* xs, int* ys) {
    if (w < 1 || h < 1) return 0;
    int maxCut = w / 3;
    if (h / 2 < maxCut) maxCut = h / 2;
    if (cut > maxCut) cut = maxCut;
    if (cut < 0) cut = 0;
    const int x0 = x, x1 = x + w - 1, y0 = y, y1 = y + h - 1;
    const bool tl = (mask & 0x01) != 0, tr = (mask & 0x02) != 0;
    const bool br = (mask & 0x04) != 0, bl = (mask & 0x08) != 0;
    int n = 0;
    auto add = [&](int px, int py) { if (n < 10) { xs[n] = px; ys[n] = py; ++n; } };
    if (tl) { add(x0 + cut, y0); add(x1, y0); } else { add(x0, y0); add(x1, y0); }
    if (tr) add(x1 - cut, y0 + cut);
    if (br) { add(x1, y1 - cut); add(x1 - cut, y1); } else add(x1, y1);
    if (bl) { add(x0 + cut, y1); add(x0, y1 - cut); } else add(x0, y1);
    if (tl) add(x0, y0 + cut);
    return n;
}

void LoneTrailKit::drawChamferBox(GfxCanvas& gfx, int x, int y, int w, int h, int cut,
                                  bool on, uint8_t mask) {
    int xs[10], ys[10];
    const int n = buildChamferPts(x, y, w, h, cut, mask, xs, ys);
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        gfx.drawLine(xs[i], ys[i], xs[j], ys[j], on);
    }
}

void LoneTrailKit::fillChamferBox(GfxCanvas& gfx, int x, int y, int w, int h, int cut,
                                  bool on, uint8_t mask) {
    int xs[10], ys[10];
    const int n = buildChamferPts(x, y, w, h, cut, mask, xs, ys);
    fillPolyClipped(gfx, xs, ys, n, on, 0, GfxCanvas::H);
}

// --- geometric wide cut-corner digits ---
bool LoneTrailKit::glyphAdvance(char ch, int h, int& adv, int& w, int& q) {
    w = (h * 58 + 50) / 100;
    if (w < 8) w = 8;
    q = (h * 95 + 500) / 1000;
    if (q < 2) q = 2;
    if (ch == ':') adv = (h * 20 + 50) / 100; 
    else if (ch == ' ') adv = (h * 22 + 50) / 100;
    else if (ch == '-') { adv = (h * 44 + 50) / 100; w = adv; }
    else if (ch == 'T') adv = (h * 58 + 50) / 100;
    else if (ch == '.') { adv = (h * 22 + 50) / 100; w = adv; }
    else if (ch == '%') { adv = (h * 66 + 50) / 100; w = adv; }
    else adv = w;
    if (adv < 4) adv = 4;
    return true;
}

void LoneTrailKit::hbar(GfxCanvas& gfx, int x, int y, int w, int q, int yc, bool on) {
    const int xs[6] = {x, x + q, x + w - 1 - q, x + w - 1, x + w - 1 - q, x + q};
    const int ys[6] = {yc, yc - q, yc - q, yc, yc + q, yc + q};
    fillPoly(gfx, xs, ys, 6, on);
    (void)y;
}
void LoneTrailKit::vbar(GfxCanvas& gfx, int cx, int q, int ya, int yb, bool on) {
    const int xs[5] = {cx, cx + q, cx + q, cx, cx - q};
    const int ys[5] = {ya, ya + q, yb - q, yb, yb - q};
    fillPoly(gfx, xs, ys, 5, on);
}

static void geoGlyphClipped(GfxCanvas& gfx, char ch, int x, int y, int h, bool on,
                            int clipY0, int clipY1) {
    // Use a local transparent buffer only for clipped glyph? For clip != full canvas,
    // render to stack buffer then blit rows; fast enough for single-digit scroll.
    if (clipY0 == 0 && clipY1 >= GfxCanvas::H) {
        // direct drawing via temporary full-canvas? Simpler always use stack buffer for clip-safe.
    }
    uint8_t tmp[GfxCanvas::BANDS][GfxCanvas::W];
    memset(tmp, 0, sizeof(tmp));
    GfxCanvas g(tmp);
    int adv = 0, w = 0, q = 0;
    // replicate glyph metrics
    w = (h * 58 + 50) / 100; if (w < 8) w = 8;
    q = (h * 95 + 500) / 1000; if (q < 2) q = 2;
    adv = w;
    if (ch == ':') adv = (h * 20 + 50) / 100;
    else if (ch == ' ') adv = (h * 22 + 50) / 100;
    else if (ch == '-') { adv = (h * 44 + 50) / 100; w = adv; }
    else if (ch == 'T') adv = (h * 58 + 50) / 100;
    else if (ch == '.') { adv = (h * 22 + 50) / 100; w = adv; }
    else if (ch == '%') { adv = (h * 66 + 50) / 100; w = adv; }
    if (adv < 4) adv = 4;
    (void)adv;
    if (ch == ':') {
        const int cw = adv;
        const int cx = x + cw / 2;
        int rr = (h * 75 + 500) / 1000; if (rr < 2) rr = 2;
        LoneTrailKit::drawDiamond(g, cx, y + static_cast<int>(lroundf(h * 0.31f)), rr, true, true);
        LoneTrailKit::drawDiamond(g, cx, y + static_cast<int>(lroundf(h * 0.69f)), rr, true, true);
    } else if (ch == ' ') {
        return;
    } else if (ch == '.') {
        const int rr = q; LoneTrailKit::drawDiamond(g, x + w / 2, y + h - 1 - q, rr, true, true);
    } else if (ch == '-') {
        const int yc = y + h / 2;
        const int xs[6] = {x, x + q, x + w - 1 - q, x + w - 1, x + w - 1 - q, x + q};
        const int ys[6] = {yc, yc - q, yc - q, yc, yc + q, yc + q};
        LoneTrailKit::fillPoly(g, xs, ys, 6, true);
    } else if (ch == 'T') {
        const int yt = y + q, yc = y + 2 * q;
        const int xs[6] = {x, x + q, x + w - 1 - q, x + w - 1, x + w - 1 - q, x + q};
        const int ys[6] = {yc, yc - q, yc - q, yc, yc + q, yc + q};
        LoneTrailKit::fillPoly(g, xs, ys, 6, true);
        const int cx = x + w / 2;
        const int vx[5] = {cx, cx + q, cx + q, cx, cx - q};
        const int vy[5] = {y + q, y + 2 * q, y + h - 1 - q, y + h - 1, y + h - 1 - q};
        LoneTrailKit::fillPoly(g, vx, vy, 5, true);
        (void)yt;
    } else if (ch == '%') {
        int rr = (h * 11 + 50) / 100; if (rr < 2) rr = 2;
        g.drawCircle(x + w / 4, y + h / 4, rr, true);
        g.drawCircle(x + (w * 3) / 4, y + (h * 3) / 4, rr, true);
        g.drawLine(x + w / 5, y + h - 2, x + (w * 5) / 6, y + 2, true);
        g.drawLine(x + w / 5 + 1, y + h - 2, x + (w * 5) / 6 + 1, y + 2, true);
    } else {
        const char* segs = nullptr;
        switch (ch) {
            case '0': segs = "ABCDEF"; break;
            case '1': segs = "BC"; break;
            case '2': segs = "ABGED"; break;
            case '3': segs = "ABGCD"; break;
            case '4': segs = "FGBC"; break;
            case '5': segs = "AFGCD"; break;
            case '6': segs = "AFGECD"; break;
            case '7': segs = "ABC"; break;
            case '8': segs = "ABCDEFG"; break;
            case '9': segs = "ABCDFG"; break;
            default: return;
        }
        const int x0 = x, x1 = x + w - 1;
        const int xl = x + q, xr = x + w - 1 - q;
        const int yt = y + q, ym = y + h / 2, yb = y + h - 1 - q;
        auto has = [&](char s) { return strchr(segs, s) != nullptr; };
        if (has('A')) {
            const int xs[6] = {x0, x0 + q, x1 - q, x1, x1 - q, x0 + q};
            const int ys[6] = {yt, yt - q, yt - q, yt, yt + q, yt + q};
            LoneTrailKit::fillPoly(g, xs, ys, 6, true);
        }
        if (has('G')) {
            const int xs[6] = {x0, x0 + q, x1 - q, x1, x1 - q, x0 + q};
            const int ys[6] = {ym, ym - q, ym - q, ym, ym + q, ym + q};
            LoneTrailKit::fillPoly(g, xs, ys, 6, true);
        }
        if (has('D')) {
            const int xs[6] = {x0, x0 + q, x1 - q, x1, x1 - q, x0 + q};
            const int ys[6] = {yb, yb - q, yb - q, yb, yb + q, yb + q};
            LoneTrailKit::fillPoly(g, xs, ys, 6, true);
        }
        if (has('F')) {
            const int xs[5] = {xl, xl + q, xl + q, xl, xl - q};
            const int ys[5] = {y + q, y + 2 * q, y + h / 2, y + h / 2 + q, y + h / 2};
            LoneTrailKit::fillPoly(g, xs, ys, 5, true);
        }
        if (has('B')) {
            const int xs[5] = {xr, xr + q, xr + q, xr, xr - q};
            const int ys[5] = {y + q, y + 2 * q, y + h / 2, y + h / 2 + q, y + h / 2};
            LoneTrailKit::fillPoly(g, xs, ys, 5, true);
        }
        if (has('E')) {
            const int xs[5] = {xl, xl + q, xl + q, xl, xl - q};
            const int ys[5] = {y + h / 2, y + h / 2 + q, y + h - 1 - 2 * q, y + h - 1 - q, y + h - 1 - 2 * q};
            LoneTrailKit::fillPoly(g, xs, ys, 5, true);
        }
        if (has('C')) {
            const int xs[5] = {xr, xr + q, xr + q, xr, xr - q};
            const int ys[5] = {y + h / 2, y + h / 2 + q, y + h - 1 - 2 * q, y + h - 1 - q, y + h - 1 - 2 * q};
            LoneTrailKit::fillPoly(g, xs, ys, 5, true);
        }
    }
    // blit clipped rows from temp to gfx
    for (int yy = clampI(clipY0, 0, GfxCanvas::H - 1); yy < clampI(clipY1, 0, GfxCanvas::H); ++yy) {
        const uint8_t bit = static_cast<uint8_t>(0x80u >> (yy & 7));
        const int band = yy >> 3;
        for (int xx = 0; xx < GfxCanvas::W; ++xx) {
            if (tmp[band][xx] & bit) gfx.setPixel(xx, yy, on);
        }
    }
}

int LoneTrailKit::measureGeoText(const char* txt, int h) {
    if (!txt) return 0;
    const int gap = static_cast<int>(lroundf(h * 0.11f)) < 2 ? 2 : static_cast<int>(lroundf(h * 0.11f));
    int w = 0;
    const int len = static_cast<int>(strlen(txt));
    for (int i = 0; i < len; ++i) {
        int adv, gw, q;
        glyphAdvance(txt[i], h, adv, gw, q);
        w += adv;
        if (i < len - 1) w += (txt[i] == ':') ? (gap > 1 ? gap - 1 : 1) : gap;
    }
    return w;
}

void LoneTrailKit::drawGeoText(GfxCanvas& gfx, const char* txt, int x, int y, int h,
                               bool on, bool clearHalo) {
    if (!txt) return;
    if (clearHalo) {
        const int tw = measureGeoText(txt, h);
        gfx.fillRect(x - 2, y - 2, tw + 4, h + 4, false);
    }
    const int gap = static_cast<int>(lroundf(h * 0.11f)) < 2 ? 2 : static_cast<int>(lroundf(h * 0.11f));
    int cx = x;
    for (const char* p = txt; *p; ++p) {
        int adv, gw, q;
        glyphAdvance(*p, h, adv, gw, q);
        geoGlyphClipped(gfx, *p, cx, y, h, on, 0, GfxCanvas::H);
        cx += adv;
        if (p[1]) cx += (*p == ':') ? (gap > 1 ? gap - 1 : 1) : gap;
    }
}

void LoneTrailKit::drawGeoDigitScroll(GfxCanvas& gfx, uint8_t oldD, uint8_t newD, float prog01,
                                      int x, int y, int h, bool on) {
    int adv, w, q;
    glyphAdvance('0', h, adv, w, q);
    prog01 = prog01 < 0.0f ? 0.0f : (prog01 > 1.0f ? 1.0f : prog01);
    // clear target cell then overlay old (moving up) + new (entering from below), clipped to y..y+h
    gfx.fillRect(x, y, w, h, false);
    uint8_t tmp[GfxCanvas::BANDS][GfxCanvas::W];
    memset(tmp, 0, sizeof(tmp));
    GfxCanvas g(tmp);
    const int off = static_cast<int>(lroundf(prog01 * static_cast<float>(h)));
    const char oldCh = static_cast<char>('0' + (oldD % 10));
    const char newCh = static_cast<char>('0' + (newD % 10));
    geoGlyphClipped(g, oldCh, x, y - off, h, true, 0, GfxCanvas::H);
    geoGlyphClipped(g, newCh, x, y + h - off, h, true, 0, GfxCanvas::H);
    for (int yy = y; yy < y + h && yy < GfxCanvas::H; ++yy) {
        if (yy < 0) continue;
        const uint8_t bit = static_cast<uint8_t>(0x80u >> (yy & 7));
        const int band = yy >> 3;
        for (int xx = x; xx < x + w && xx < GfxCanvas::W; ++xx) {
            if (xx < 0) continue;
            if (tmp[band][xx] & bit) gfx.setPixel(xx, yy, on);
        }
    }
}

// --- stamp / cross / hatch ---
int LoneTrailKit::drawStamp(GfxCanvas& gfx, int x, int y, int h, const char* txt,
                            int cutTR, bool filled) {
    const char* s = txt ? txt : "";
    int tw = gfx.measureTextMix(s);
    if (tw > 150) tw = 150;
    // Hard anti-clipping gate: >=6px right padding before cut corner + 3px safety
    const int w = tw + 6 + cutTR + 3;
    if (filled) {
        fillChamferBox(gfx, x, y, w, h, cutTR, true, 0x02);
        gfx.drawTextMix(x + 4, y + (h - 10) / 2, s, false);
    } else {
        drawChamferBox(gfx, x, y, w, h, cutTR, true, 0x02);
        gfx.drawTextMix(x + 4, y + (h - 10) / 2, s, true);
    }
    return w;
}

void LoneTrailKit::drawCrosshair(GfxCanvas& gfx, int cx, int cy, int arm, bool on) {
    gfx.drawHLine(cx - arm, cy, arm * 2 + 1, on);
    gfx.drawVLine(cx, cy - arm, arm * 2 + 1, on);
}
void LoneTrailKit::drawCornerBrackets(GfxCanvas& gfx, int x, int y, int w, int h, int arm, bool on) {
    gfx.drawHLine(x, y, arm, on); gfx.drawVLine(x, y, arm, on);
    gfx.drawHLine(x + w - arm, y, arm, on); gfx.drawVLine(x + w - 1, y, arm, on);
    gfx.drawHLine(x, y + h - 1, arm, on); gfx.drawVLine(x, y + h - arm, arm, on);
    gfx.drawHLine(x + w - arm, y + h - 1, arm, on); gfx.drawVLine(x + w - 1, y + h - arm, arm, on);
}
void LoneTrailKit::drawCautionHatch(GfxCanvas& gfx, int x, int y, int w, int h, int step, bool border) {
    if (step < 2) step = 2;
    for (int d = -h; d < w + h; d += step) {
        for (int yy = 0; yy < h; ++yy) {
            const int xx = d + yy;
            if (xx >= 0 && xx < w) gfx.setPixel(x + xx, y + yy, true);
        }
    }
    if (border) gfx.drawRect(x, y, w, h, true);
}

// --- aerospace widgets ---
void LoneTrailKit::drawVernierRuler(GfxCanvas& gfx, int x, int y, int w, float frac01, bool showEnds) {
    if (w < 8) return;
    frac01 = frac01 < 0.0f ? 0.0f : (frac01 > 1.0f ? 1.0f : frac01);
    gfx.drawHLine(x, y, w, true);
    for (int s = 0; s <= 60; ++s) {
        const int px = x + (w - 1) * s / 60;
        const int len = (s % 5 == 0) ? 3 : 1;
        if (px >= 0 && px < GfxCanvas::W) gfx.drawVLine(px, y + 1, len, true);
    }
    const int px = x + static_cast<int>(lroundf(static_cast<float>(w - 1) * frac01));
    // solid triangle pointer above rail (y-5..y-1)
    for (int row = 0; row < 5; ++row) {
        const int half = 3 - row * 3 / 4;
        gfx.drawHLine(px - half, y - 5 + row, half * 2 + 1, true);
    }
    if (showEnds && y >= 8) {
        gfx.drawText35(x - 10, y - 7, "00", true, 4);
        gfx.drawText35(x + w - 4, y - 7, "60", true, 4);
    }
}
void LoneTrailKit::drawVerticalFuelBar(GfxCanvas& gfx, int x, int y, int w, int h, float frac01) {
    if (w < 5 || h < 8) return;
    frac01 = frac01 < 0.0f ? 0.0f : (frac01 > 1.0f ? 1.0f : frac01);
    drawChamferBox(gfx, x, y, w, h, 2, true, 0x02 | 0x08);
    // left ticks
    for (int s = 0; s <= 60; s += 5) {
        const int ty = y + 2 + (h - 5) * (60 - s) / 60;
        const int len = (s % 10 == 0) ? 3 : 2;
        gfx.drawHLine(x - len, ty, len + 1, true);
    }
    const int innerH = h - 5;
    const int fillH = static_cast<int>(lroundf(innerH * frac01));
    if (fillH > 0) gfx.fillRect(x + 2, y + h - 3 - fillH + 1, w - 4, fillH, true);
}
void LoneTrailKit::drawSegmentedBurnBar(GfxCanvas& gfx, int x, int y, int w, int h, float frac01, bool arrowTip) {
    if (w < 12 || h < 3) return;
    frac01 = frac01 < 0.0f ? 0.0f : (frac01 > 1.0f ? 1.0f : frac01);
    // baseline + ticks + fuel segments
    for (int xx = x; xx < x + w; xx += 8) gfx.drawVLine(xx, y, h, true);
    gfx.drawHLine(x, y + h / 2, w, true);
    const int fillEnd = x + static_cast<int>(lroundf((w - 24) * frac01));
    for (int sx = x + 2; sx + 6 <= fillEnd; sx += 12) gfx.fillRect(sx, y, 9, h, true);
    if (arrowTip) {
        const int ax = fillEnd + 4;
        for (int row = 0; row < h; ++row) {
            const int half = abs(row - h / 2);
            const int len = (h / 2 + 1 - half) * 2;
            if (len > 0) gfx.drawHLine(ax, y + row, len + 1, true);
        }
    }
}
void LoneTrailKit::drawHalfArcGauge(GfxCanvas& gfx, int cx, int cy, int r, float frac01,
                                    const char* topVal, const char* botLbl) {
    frac01 = frac01 < 0.0f ? 0.0f : (frac01 > 1.0f ? 1.0f : frac01);
    drawArcPoints(gfx, cx, cy, r, 180.0f, 360.0f, true, 1);
    for (int a = 180; a <= 360; a += 15) {
        const float rad = static_cast<float>(a) * 3.14159265f / 180.0f;
        const int x0 = cx + static_cast<int>(lroundf(cosf(rad) * (r - 3)));
        const int y0 = cy + static_cast<int>(lroundf(sinf(rad) * (r - 3)));
        const int x1 = cx + static_cast<int>(lroundf(cosf(rad) * r));
        const int y1 = cy + static_cast<int>(lroundf(sinf(rad) * r));
        gfx.drawLine(x0, y0, x1, y1, true);
    }
    const float ang = (180.0f + 180.0f * frac01) * 3.14159265f / 180.0f;
    const int nx = cx + static_cast<int>(lroundf(cosf(ang) * (r - 6)));
    const int ny = cy + static_cast<int>(lroundf(sinf(ang) * (r - 6)));
    gfx.drawLine(cx, cy, nx, ny, true);
    gfx.drawLine(cx + 1, cy, nx + 1, ny, true);
    gfx.fillCircle(cx, cy, 2, true);
    if (topVal && topVal[0]) {
        const int tw = gfx.measureTextWidth(topVal, 1);
        gfx.drawText(cx - tw / 2, cy + 3, topVal, 1, true);
    }
    if (botLbl && botLbl[0]) {
        const int tw = gfx.measureText35Width(botLbl, 4);
        gfx.drawText35(cx - tw / 2, cy + 12, botLbl, true, 4);
    }
}

// --- starfield & deep sky ---
bool LoneTrailKit::inKeepOut(const ClearRect* keepOut, uint8_t keepCount, int x, int y, int margin) {
    if (!keepOut) return false;
    for (uint8_t i = 0; i < keepCount; ++i) {
        const ClearRect& r = keepOut[i];
        if (x >= r.x - margin && x < r.x + r.w + margin &&
            y >= r.y - margin && y < r.y + r.h + margin) return true;
    }
    return false;
}
void LoneTrailKit::drawStar4(GfxCanvas& gfx, int cx, int cy, int r, bool on) {
    if (r < 1) r = 1;
    gfx.drawVLine(cx, cy - r, r * 2 + 1, on);
    gfx.drawHLine(cx - r, cy, r * 2 + 1, on);
    if (r >= 3) {
        gfx.setPixel(cx - 1, cy - 1, on); gfx.setPixel(cx + 1, cy - 1, on);
        gfx.setPixel(cx - 1, cy + 1, on); gfx.setPixel(cx + 1, cy + 1, on);
    }
}
void LoneTrailKit::drawStarCross(GfxCanvas& gfx, int cx, int cy, bool on) {
    gfx.setPixel(cx, cy, on);
    gfx.setPixel(cx - 1, cy, on); gfx.setPixel(cx + 1, cy, on);
    gfx.setPixel(cx, cy - 1, on); gfx.setPixel(cx, cy + 1, on);
}
void LoneTrailKit::drawRingedPlanet(GfxCanvas& gfx, int cx, int cy, int r) {
    gfx.drawCircle(cx, cy, r, true);
    for (int a = 0; a < 360; a += 8) {
        const float rad = static_cast<float>(a) * 3.14159265f / 180.0f;
        float ox = cosf(rad) * static_cast<float>(r + 4);
        float oy = sinf(rad) * static_cast<float>(r * 0.45f);
        const float th = -20.0f * 3.14159265f / 180.0f;
        const float rx = ox * cosf(th) - oy * sinf(th);
        const float ry = ox * sinf(th) + oy * cosf(th);
        if (fabsf(ry) > 1.0f || fabsf(rx) > r * 0.6f) {
            gfx.setPixel(cx + static_cast<int>(lroundf(rx)), cy + static_cast<int>(lroundf(ry)), true);
        }
    }
}
void LoneTrailKit::drawSkyDomeArc(GfxCanvas& gfx, int x0, int x1, int yPeak, int yEdge, float starPos01) {
    if (x1 <= x0) return;
    const float mid = 0.5f * static_cast<float>(x0 + x1);
    const float half = 0.5f * static_cast<float>(x1 - x0);
    const float amp = static_cast<float>(yEdge - yPeak);
    for (int x = x0; x <= x1; ++x) {
        const float u = (static_cast<float>(x) - mid) / half;
        const int y = yEdge - static_cast<int>(lroundf(amp * (1.0f - u * u)));
        if ((x & 1) == 0) gfx.setPixel(x, y, true);
    }
    starPos01 = starPos01 < 0.0f ? 0.0f : (starPos01 > 1.0f ? 1.0f : starPos01);
    const int sx = x0 + static_cast<int>(lroundf((x1 - x0) * starPos01));
    const float u = (static_cast<float>(sx) - mid) / half;
    const int sy = yEdge - static_cast<int>(lroundf(amp * (1.0f - u * u)));
    drawStar4(gfx, sx, sy, 2, true);
}
void LoneTrailKit::drawStarfieldSafe(GfxCanvas& gfx, uint32_t seed, uint32_t nowMs,
                                     const ClearRect* keepOut, uint8_t keepCount, bool allowMeteor) {
    // deterministic LCG candidates: sparse 3 magnitudes
    uint32_t s = seed ? seed : 0xA5A5F00DUL;
    auto next = [&]() { s = s * 1664525UL + 1013904223UL; return s; };
    for (int i = 0; i < 46; ++i) {
        const uint32_t r1 = next(), r2 = next();
        const int x = 4 + static_cast<int>(r1 % (GfxCanvas::W - 8));
        const int y = 3 + static_cast<int>(r2 % (GfxCanvas::H - 6));
        if (inKeepOut(keepOut, keepCount, x, y, 2)) continue;
        const int kind = static_cast<int>((r1 >> 16) % 12);
        if (kind < 8) {
            gfx.setPixel(x, y, true);
        } else if (kind < 11) {
            const bool bright = (static_cast<int>((nowMs / 900UL + static_cast<uint32_t>(i * 7))) & 1) == 0;
            if (bright) drawStarCross(gfx, x, y, true);
            else gfx.setPixel(x, y, true);
        } else {
            if (x > 8 && x < GfxCanvas::W - 8 && y > 8 && y < GfxCanvas::H - 8) {
                drawStar4(gfx, x, y, 2, true);
            }
        }
    }
    if (allowMeteor) {
        const uint32_t phase = nowMs % 6400UL;
        if (phase < 720UL) {
            const int p = static_cast<int>(phase * 100UL / 720UL);
            const int mx = 40 + (p * 170) / 100;
            const int my = 16 - (p * 12) / 100;
            for (int k = 0; k < 10; ++k) {
                const int xx = mx - k, yy = my + k;
                if (xx >= 0 && xx < GfxCanvas::W && yy >= 0 && yy < GfxCanvas::H &&
                    !inKeepOut(keepOut, keepCount, xx, yy, 2)) {
                    gfx.setPixel(xx, yy, (k > 8) || ((k & 1) == 0));
                }
            }
        }
    }
}
void LoneTrailKit::drawDashedEllipse(GfxCanvas& gfx, int cx, int cy, int rx, int ry, float rotDeg,
                                     float a0, float a1, int dash, int gap, bool on) {
    const float rot = rotDeg * 3.14159265f / 180.0f;
    const float cr = cosf(rot), sr = sinf(rot);
    const int n = static_cast<int>(a1 - a0);
    for (int i = 0; i < n; ++i) {
        if ((i % (dash + gap)) >= dash) continue;
        const float a = (a0 + static_cast<float>(i)) * 3.14159265f / 180.0f;
        const float ex = static_cast<float>(rx) * cosf(a);
        const float ey = static_cast<float>(ry) * sinf(a);
        const int x = cx + static_cast<int>(lroundf(ex * cr - ey * sr));
        const int y = cy + static_cast<int>(lroundf(ex * sr + ey * cr));
        gfx.setPixel(x, y, on);
    }
}
void LoneTrailKit::drawStarfieldDots(GfxCanvas& gfx, int x0, int x1, int y0, int y1, int step) {
    if (step < 2) step = 2;
    for (int y = y0; y < y1; y += step) {
        for (int x = x0; x < x1; x += step) {
            if (((x * 13 + y * 7) % 11) == 0) gfx.setPixel(x, y, true);
        }
    }
}
void LoneTrailKit::drawDiamond(GfxCanvas& gfx, int cx, int cy, int r, bool on, bool fill) {
    if (r <= 0) { gfx.setPixel(cx, cy, on); return; }
    for (int dy = -r; dy <= r; ++dy) {
        const int half = r - abs(dy);
        if (fill) gfx.drawHLine(cx - half, cy + dy, half * 2 + 1, on);
        else {
            gfx.setPixel(cx - half, cy + dy, on);
            gfx.setPixel(cx + half, cy + dy, on);
        }
    }
}
void LoneTrailKit::drawArcPoints(GfxCanvas& gfx, int cx, int cy, int r, float a0, float a1,
                                 bool on, int thick) {
    const int steps = static_cast<int>(fabsf(a1 - a0)) + 1;
    for (int i = 0; i <= steps; ++i) {
        const float a = (a0 + (a1 - a0) * static_cast<float>(i) / static_cast<float>(steps ? steps : 1)) * 3.14159265f / 180.0f;
        const int x = cx + static_cast<int>(lroundf(cosf(a) * r));
        const int y = cy + static_cast<int>(lroundf(sinf(a) * r));
        if (thick <= 1) gfx.setPixel(x, y, on);
        else gfx.fillCircle(x, y, thick - 1, on);
    }
}
void LoneTrailKit::drawThickLine(GfxCanvas& gfx, float x0, float y0, float x1, float y1,
                                 float halfW, bool on) {
    const int minx = static_cast<int>(floorf((x0 < x1 ? x0 : x1) - halfW - 1.0f));
    const int maxx = static_cast<int>(ceilf((x0 > x1 ? x0 : x1) + halfW + 1.0f));
    const int miny = static_cast<int>(floorf((y0 < y1 ? y0 : y1) - halfW - 1.0f));
    const int maxy = static_cast<int>(ceilf((y0 > y1 ? y0 : y1) + halfW + 1.0f));
    const float vx = x1 - x0, vy = y1 - y0;
    const float L2 = vx * vx + vy * vy;
    for (int y = miny; y <= maxy; ++y) {
        if (y < 0 || y >= GfxCanvas::H) continue;
        for (int x = minx; x <= maxx; ++x) {
            if (x < 0 || x >= GfxCanvas::W) continue;
            float t = L2 > 1e-9f ? ((static_cast<float>(x) - x0) * vx + (static_cast<float>(y) - y0) * vy) / L2 : 0.0f;
            t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
            const float qx = x0 + vx * t, qy = y0 + vy * t;
            const float dx = static_cast<float>(x) - qx, dy = static_cast<float>(y) - qy;
            if (dx * dx + dy * dy <= halfW * halfW) gfx.setPixel(x, y, on);
        }
    }
}

// --- Rhine infinity logo (weave break 2px, 220-pt single stroke) ---
static void logoPt(int i, int cx, int cy, float scale, float& x, float& y) {
    const int16_t dx10 = static_cast<int16_t>(pgm_read_word(&kRhineLogoPts[i][0]));
    const int16_t dy10 = static_cast<int16_t>(pgm_read_word(&kRhineLogoPts[i][1]));
    x = static_cast<float>(cx) + static_cast<float>(dx10) * scale * 0.1f;
    y = static_cast<float>(cy) + static_cast<float>(dy10) * scale * 0.1f;
}

void LoneTrailKit::drawRhineInfinityLogo(GfxCanvas& gfx, int cx, int cy, float scale,
                                         float strokeProg01, bool drawPlusMinus, bool tipSpark, bool on) {
    if (scale <= 0.05f) return;
    strokeProg01 = strokeProg01 < 0.0f ? 0.0f : (strokeProg01 > 1.0f ? 1.0f : strokeProg01);
    const float halfW = 2.15f * scale;
    const float gap = 2.0f * scale;
    const float progressPoints = strokeProg01 * 220.0f;
    const int overStart = 46, overEnd = 65;
    const int underStart = 156, underEnd = 175;
    // crossing point canonical relative to center (dx=-0.45, dy=0.40) -> at scale
    const float crossX = static_cast<float>(cx) - 0.45f * scale;
    const float crossY = static_cast<float>(cy) + 0.40f * scale;
    for (int i = 0; i < 220; ++i) {
        float t = progressPoints - static_cast<float>(i);
        if (t <= 0.0f) break;
        if (t > 1.0f) t = 1.0f;
        float x0, y0, x1, y1;
        logoPt(i, cx, cy, scale, x0, y0);
        logoPt((i + 1) % 220, cx, cy, scale, x1, y1);
        const float ex = x0 + (x1 - x0) * t;
        const float ey = y0 + (y1 - y0) * t;
        const bool under = (i >= underStart && i <= underEnd);
        const bool nearCross = under && (fabsf(x0 - crossX) < 14.0f * scale + 2.0f) && (fabsf(y0 - crossY) < 14.0f * scale + 2.0f);
        // pixel loop for segment
        const int minx = static_cast<int>(floorf((x0 < ex ? x0 : ex) - halfW - 1.0f));
        const int maxx = static_cast<int>(ceilf((x0 > ex ? x0 : ex) + halfW + 1.0f));
        const int miny = static_cast<int>(floorf((y0 < ey ? y0 : ey) - halfW - 1.0f));
        const int maxy = static_cast<int>(ceilf((y0 > ey ? y0 : ey) + halfW + 1.0f));
        const float vx = ex - x0, vy = ey - y0;
        const float L2 = vx * vx + vy * vy;
        for (int y = miny; y <= maxy; ++y) {
            if (y < 0 || y >= GfxCanvas::H) continue;
            for (int x = minx; x <= maxx; ++x) {
                if (x < 0 || x >= GfxCanvas::W) continue;
                float tt = L2 > 1e-9f ? ((static_cast<float>(x) - x0) * vx + (static_cast<float>(y) - y0) * vy) / L2 : 0.0f;
                tt = tt < 0.0f ? 0.0f : (tt > 1.0f ? 1.0f : tt);
                const float qx = x0 + vx * tt, qy = y0 + vy * tt;
                const float dx = static_cast<float>(x) - qx, dy = static_cast<float>(y) - qy;
                if (dx * dx + dy * dy > halfW * halfW) continue;
                if (nearCross) {
                    // weave break: under strand clears over strand by 2px
                    float minOver = 1e9f;
                    for (int kk = overStart; kk <= overEnd; ++kk) {
                        float ax, ay, bx, by;
                        logoPt(kk, cx, cy, scale, ax, ay);
                        logoPt((kk + 1) % 220, cx, cy, scale, bx, by);
                        const float ovx = bx - ax, ovy = by - ay;
                        const float oL2 = ovx * ovx + ovy * ovy;
                        float ot = oL2 > 1e-9f ? ((static_cast<float>(x) - ax) * ovx + (static_cast<float>(y) - ay) * ovy) / oL2 : 0.0f;
                        ot = ot < 0.0f ? 0.0f : (ot > 1.0f ? 1.0f : ot);
                        const float ox = ax + ovx * ot, oy = ay + ovy * ot;
                        const float odx = static_cast<float>(x) - ox, ody = static_cast<float>(y) - oy;
                        const float d2 = odx * odx + ody * ody;
                        if (d2 < minOver) minOver = d2;
                    }
                    if (minOver <= (halfW + gap) * (halfW + gap)) continue;
                }
                gfx.setPixel(x, y, on);
            }
        }
    }
    if (drawPlusMinus && strokeProg01 > 0.72f) {
        drawRhinePlusMinus(gfx, cx, cy, scale, on);
    }
    if (tipSpark && strokeProg01 < 0.995f) {
        const int idx = clampI(static_cast<int>(strokeProg01 * 220.0f), 0, 219);
        float tx, ty;
        logoPt(idx, cx, cy, scale, tx, ty);
        drawStar4(gfx, static_cast<int>(lroundf(tx)), static_cast<int>(lroundf(ty)), 2, on);
    }
}

void LoneTrailKit::drawRhinePlusMinus(GfxCanvas& gfx, int cx, int cy, float scale, bool on) {
    if (scale <= 0.05f) return;
    const float pmHalf = 2.0f * scale;
    for (int i = 0; i < 2; ++i) {
        // NOTE: pgm_read_word() is unsigned; cast back to int16_t or negative
        // canonical offsets become huge positives and render off-screen.
        const float ax = static_cast<float>(cx) +
            static_cast<float>(static_cast<int16_t>(pgm_read_word(&kRhinePlus[i][0]))) * scale * 0.1f;
        const float ay = static_cast<float>(cy) +
            static_cast<float>(static_cast<int16_t>(pgm_read_word(&kRhinePlus[i][1]))) * scale * 0.1f;
        const float bx = static_cast<float>(cx) +
            static_cast<float>(static_cast<int16_t>(pgm_read_word(&kRhinePlus[i][2]))) * scale * 0.1f;
        const float by = static_cast<float>(cy) +
            static_cast<float>(static_cast<int16_t>(pgm_read_word(&kRhinePlus[i][3]))) * scale * 0.1f;
        drawThickLine(gfx, ax, ay, bx, by, pmHalf, on);
    }
    const float mx = static_cast<float>(cx) +
        static_cast<float>(static_cast<int16_t>(pgm_read_word(&kRhineMinus[0][0]))) * scale * 0.1f;
    const float my = static_cast<float>(cy) +
        static_cast<float>(static_cast<int16_t>(pgm_read_word(&kRhineMinus[0][1]))) * scale * 0.1f;
    const float mx2 = static_cast<float>(cx) +
        static_cast<float>(static_cast<int16_t>(pgm_read_word(&kRhineMinus[0][2]))) * scale * 0.1f;
    const float my2 = static_cast<float>(cy) +
        static_cast<float>(static_cast<int16_t>(pgm_read_word(&kRhineMinus[0][3]))) * scale * 0.1f;
    drawThickLine(gfx, mx, my, mx2, my2, pmHalf, on);
}

void LoneTrailKit::drawDualOrbitScan(GfxCanvas& gfx, int cx, int cy, float prog01, float scale) {
    prog01 = prog01 < 0.0f ? 0.0f : (prog01 > 1.0f ? 1.0f : prog01);
    if (scale <= 0.02f) return;
    const int r = static_cast<int>(lroundf(28.0f * scale));
    const int dx = static_cast<int>(lroundf(24.0f * scale));
    if (r < 2) return;
    const float offY = (1.0f - prog01) * 10.0f * scale;
    const float sweep = 300.0f * prog01;
    const int yL = cy + static_cast<int>(lroundf(offY));
    const int yR = cy - static_cast<int>(lroundf(offY));
    const int cLx = cx - dx, cRx = cx + dx;
    // left arc clockwise, right arc counter-clockwise, growing 0 -> 300 degrees
    drawArcPoints(gfx, cLx, yL, r, 200.0f - sweep * 0.5f, 200.0f + sweep * 0.5f, true, 1);
    drawArcPoints(gfx, cRx, yR, r, 340.0f - sweep * 0.5f, 340.0f + sweep * 0.5f, true, 1);
    // satellite heads at arc ends
    const float aL = (200.0f + sweep * 0.5f) * 3.14159265f / 180.0f;
    const float aR = (340.0f - sweep * 0.5f) * 3.14159265f / 180.0f;
    const int sxL = cLx + static_cast<int>(lroundf(cosf(aL) * static_cast<float>(r)));
    const int syL = yL + static_cast<int>(lroundf(sinf(aL) * static_cast<float>(r)));
    const int sxR = cRx + static_cast<int>(lroundf(cosf(aR) * static_cast<float>(r)));
    const int syR = yR + static_cast<int>(lroundf(sinf(aR) * static_cast<float>(r)));
    drawStar4(gfx, sxL, syL, (r >= 12) ? 2 : 1, true);
    drawStar4(gfx, sxR, syR, (r >= 12) ? 2 : 1, true);
}

void LoneTrailKit::drawRhineLogoSlice(GfxCanvas& gfx, int cx, int cy, float scale,
                                      float start01, float len01, float strokeNorm01, bool on) {
    if (scale <= 0.05f || len01 <= 0.00002f) return;
    strokeNorm01 = strokeNorm01 < 0.0f ? 0.0f : (strokeNorm01 > 1.0f ? 1.0f : strokeNorm01);
    len01 = len01 < 0.0f ? 0.0f : (len01 > 1.0f ? 1.0f : len01);
    const float pen = 0.35f + strokeNorm01 * 2.25f * (scale / 0.84f);
    auto visible = [&](int i) -> bool {
        float t = static_cast<float>(i) / 220.0f;
        float d = t - start01;
        d = d - floorf(d);
        return d <= len01 + 1e-6f;
    };
    float px[220], py[220];
    bool vis[220];
    for (int i = 0; i < 220; ++i) {
        const int16_t dx10 = static_cast<int16_t>(pgm_read_word(&kRhineLogoPts[i][0]));
        const int16_t dy10 = static_cast<int16_t>(pgm_read_word(&kRhineLogoPts[i][1]));
        px[i] = static_cast<float>(cx) + static_cast<float>(dx10) * scale * 0.1f;
        py[i] = static_cast<float>(cy) + static_cast<float>(dy10) * scale * 0.1f;
        vis[i] = visible(i);
    }
    for (int i = 0; i < 220; ++i) {
        const int j = (i + 1) % 220;
        if (vis[i] && vis[j]) {
            drawThickLine(gfx, px[i], py[i], px[j], py[j], pen, on);
        } else if (vis[i]) {
            drawThickLine(gfx, px[i], py[i], px[i], py[i], pen, on);
        }
    }
}

// ============================================================================
// FW-18: real SIL OFL PROGMEM text + 3x5 micro font + pure Rhine Lab (v4)
// architectural primitives. Zero heap; all tables read-only PROGMEM.
// ============================================================================
static const RhineOflGlyph* findOflGlyph(const RhineOflFont& font, char ch) {
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    for (uint8_t i = 0; i < font.glyphCount; ++i) {
        RhineOflGlyph g;
        memcpy(&g, &font.glyphs[i], sizeof(g));
        if (g.ch == ch) return &font.glyphs[i];
    }
    return nullptr;
}

int LoneTrailKit::measureOflText(const RhineOflFont& font, const char* txt) {
    if (!txt) return 0;
    int w = 0;
    for (const char* p = txt; *p; ++p) {
        const RhineOflGlyph* gp = findOflGlyph(font, *p);
        if (!gp) { w += 4; continue; }
        RhineOflGlyph g;
        memcpy(&g, gp, sizeof(g));
        w += g.adv;
    }
    return w;
}

void LoneTrailKit::drawOflText(GfxCanvas& gfx, const RhineOflFont& font, const char* txt,
                               int x, int y, bool on) {
    if (!txt) return;
    int cx = x;
    for (const char* p = txt; *p; ++p) {
        const RhineOflGlyph* gp = findOflGlyph(font, *p);
        if (!gp) { cx += 4; continue; }
        RhineOflGlyph g;
        memcpy(&g, gp, sizeof(g));
        if (g.w && g.h) {
            const int rowBytes = (g.w + 7) / 8;
            const int gx0 = cx + g.xoff;
            const int gy0 = y + font.asc + g.yoff;
            for (int row = 0; row < g.h; ++row) {
                const int sy = gy0 + row;
                if (sy < 0 || sy >= GfxCanvas::H) continue;
                for (int col = 0; col < g.w; ++col) {
                    const int sx = gx0 + col;
                    if (sx < 0 || sx >= GfxCanvas::W) continue;
                    const uint8_t b = font.bits[g.off + row * rowBytes + (col >> 3)];
                    if (b & (0x80u >> (col & 7))) gfx.setPixel(sx, sy, on);
                }
            }
        }
        cx += g.adv;
    }
}

void LoneTrailKit::drawOflTextCentered(GfxCanvas& gfx, const RhineOflFont& font, const char* txt,
                                       int cx, int y, bool on) {
    const int w = measureOflText(font, txt);
    drawOflText(gfx, font, txt, cx - w / 2, y, on);
}

void LoneTrailKit::drawOflTextRight(GfxCanvas& gfx, const RhineOflFont& font, const char* txt,
                                    int rightX, int y, bool on) {
    const int w = measureOflText(font, txt);
    drawOflText(gfx, font, txt, rightX - w, y, on);
}

// ============================================================================
// FW-22 Plan A: single-char clipped OFL drawing + telemetry digit roll
// ============================================================================
int LoneTrailKit::measureOflChar(const RhineOflFont& font, char ch) {
    const RhineOflGlyph* gp = findOflGlyph(font, ch);
    if (!gp) return 4;
    RhineOflGlyph g;
    memcpy(&g, gp, sizeof(g));
    return g.adv;
}

void LoneTrailKit::drawOflCharClipped(GfxCanvas& gfx, const RhineOflFont& font, char ch,
                                      int x, int y, int clipY0, int clipY1,
                                      bool on, bool interlace) {
    const RhineOflGlyph* gp = findOflGlyph(font, ch);
    if (!gp) return;
    RhineOflGlyph g;
    memcpy(&g, gp, sizeof(g));
    if (!(g.w && g.h)) return;
    if (clipY0 < 0) clipY0 = 0;
    if (clipY1 > GfxCanvas::H - 1) clipY1 = GfxCanvas::H - 1;
    if (clipY1 < clipY0) return;
    const int rowBytes = (g.w + 7) / 8;
    const int gx0 = x + g.xoff;
    const int gy0 = y + font.asc + g.yoff;
    for (int row = 0; row < g.h; ++row) {
        const int sy = gy0 + row;
        if (sy < clipY0 || sy > clipY1) continue;
        if (interlace && (sy & 1)) continue;
        for (int col = 0; col < g.w; ++col) {
            const int sx = gx0 + col;
            if (sx < 0 || sx >= GfxCanvas::W) continue;
            const uint8_t b = font.bits[g.off + row * rowBytes + (col >> 3)];
            if (b & (0x80u >> (col & 7))) gfx.setPixel(sx, sy, on);
        }
    }
}

void LoneTrailKit::drawOflDigitTelemetryRoll(GfxCanvas& gfx, const RhineOflFont& font,
                                             char oldCh, char newCh, float prog01,
                                             int x, int y, int dir,
                                             bool on, bool showLockLine,
                                             int clipY0Override, int clipY1Override) {
    const int baseClipY0 = (clipY0Override >= 0) ? clipY0Override : y;
    int baseClipY1 = (clipY1Override >= 0) ? clipY1Override : (y + font.asc + 1);
    if (baseClipY1 > GfxCanvas::H - 1) baseClipY1 = GfxCanvas::H - 1;
    // Stationary state: pixel-identical to normal drawOflText glyph rendering (clipped if requested).
    if (prog01 >= 1.0f || oldCh == newCh) {
        drawOflCharClipped(gfx, font, newCh, x, y,
                           (clipY0Override >= 0) ? baseClipY0 : 0,
                           (clipY1Override >= 0) ? baseClipY1 : (GfxCanvas::H - 1),
                           on, false);
        return;
    }
    if (prog01 < 0.0f) prog01 = 0.0f;
    const int clipY0 = baseClipY0;
    const int clipY1 = baseClipY1;
    const int travel = font.asc + 3;
    if (prog01 < 0.78f) {
        const float u = prog01 / 0.78f;
        const float q = 1.0f - u;
        const float ease = 1.0f - q * q * q;
        float over = 0.0f;
        if (u >= 0.68f) {
            const float overAmp = (font.asc >= 16) ? 1.4f : 0.9f;
            over = sinf(((u - 0.68f) / 0.32f) * 3.14159265f) * overAmp;
        }
        const int shiftPx = static_cast<int>(lroundf(ease * static_cast<float>(travel) + over));
        drawOflCharClipped(gfx, font, oldCh, x, y - dir * shiftPx, clipY0, clipY1, on, u > 0.14f);
        drawOflCharClipped(gfx, font, newCh, x, y + dir * (travel - shiftPx), clipY0, clipY1, on, false);
        return;
    }
    // Last 50ms: precise landing + 1px frequency-lock line collapsing symmetrically to zero.
    drawOflCharClipped(gfx, font, newCh, x, y, clipY0, clipY1, on, false);
    if (showLockLine) {
        const float lu = (prog01 - 0.78f) / 0.22f;
        const int adv = measureOflChar(font, newCh);
        const int lineW = static_cast<int>(lroundf((1.0f - lu) * static_cast<float>(adv - 2)));
        if (lineW >= 2) {
            const int ly = (clipY1 < GfxCanvas::H) ? clipY1 : (GfxCanvas::H - 1);
            gfx.drawHLine(x + (adv - lineW) / 2, ly, lineW, on);
        }
    }
}

static const RhineMicro35Glyph* findMicro35(char ch) {
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    for (uint8_t i = 0; i < RHINE_MICRO35_COUNT; ++i) {
        RhineMicro35Glyph g;
        memcpy(&g, &RHINE_MICRO35[i], sizeof(g));
        if (g.ch == ch) return &RHINE_MICRO35[i];
    }
    return nullptr;
}

int LoneTrailKit::measureMicro35(const char* txt) {
    if (!txt || !*txt) return 0;
    const int n = static_cast<int>(strlen(txt));
    return n * 4 - 1;
}

void LoneTrailKit::drawMicro35(GfxCanvas& gfx, int x, int y, const char* txt, bool on) {
    if (!txt) return;
    int cx = x;
    for (const char* p = txt; *p; ++p) {
        const RhineMicro35Glyph* gp = findMicro35(*p);
        if (gp) {
            RhineMicro35Glyph g;
            memcpy(&g, gp, sizeof(g));
            for (int row = 0; row < 5; ++row) {
                const uint8_t bits = g.rows[row];
                if (bits & 4u) gfx.setPixel(cx + 0, y + row, on);
                if (bits & 2u) gfx.setPixel(cx + 1, y + row, on);
                if (bits & 1u) gfx.setPixel(cx + 2, y + row, on);
            }
        }
        cx += 4;
    }
}

void LoneTrailKit::drawMicro35Centered(GfxCanvas& gfx, int cx, int y, const char* txt, bool on) {
    drawMicro35(gfx, cx - measureMicro35(txt) / 2, y, txt, on);
}

void LoneTrailKit::drawMicro35Right(GfxCanvas& gfx, int rightX, int y, const char* txt, bool on) {
    drawMicro35(gfx, rightX - measureMicro35(txt), y, txt, on);
}

void LoneTrailKit::drawRhineRail(GfxCanvas& gfx, int x, int sliderY, int sliderH) {
    gfx.drawVLine(x, 0, GfxCanvas::H, true);
    gfx.fillRect(x - 1, sliderY, 3, sliderH, true);
}

void LoneTrailKit::drawRhineNodes(GfxCanvas& gfx, int rightX, int y, int count, int activeIdx) {
    if (count <= 0) return;
    if (count > 6) count = 6;
    if (activeIdx < 0) activeIdx = 0;
    if (activeIdx >= count) activeIdx = count - 1;
    const int leftX = rightX - (count - 1) * 10;
    gfx.drawHLine(leftX, y, rightX - leftX + 1, true);
    for (int i = 0; i < count; ++i) {
        const int cx = rightX - (count - 1 - i) * 10;
        if (i == activeIdx) {
            for (int dy = -3; dy <= 3; ++dy) {
                for (int dx = -3; dx <= 3; ++dx) {
                    const float d = sqrtf(static_cast<float>(dx * dx + dy * dy));
                    if (d >= 2.2f && d <= 3.35f) gfx.setPixel(cx + dx, y + dy, true);
                }
            }
            gfx.fillRect(cx - 1, y - 1, 3, 3, true);
        } else if (i < activeIdx) {
            gfx.fillRect(cx - 1, y - 1, 3, 3, true);
        } else {
            gfx.fillRect(cx, y - 1, 2, 2, true);
        }
    }
}

void LoneTrailKit::drawRhineTickRuler(GfxCanvas& gfx, int x0, int x1, int baseY, int count,
                                      int activeIdx, int normalH, int activeH) {
    if (count <= 0) return;
    if (count == 1) {
        gfx.drawVLine(x0, baseY - activeH + 1, activeH, true);
        return;
    }
    for (int i = 0; i < count; ++i) {
        const int x = x0 + static_cast<int>(lroundf(static_cast<float>(x1 - x0) * i / (count - 1)));
        const int h = (i == activeIdx) ? activeH : normalH;
        gfx.drawVLine(x, baseY - h + 1, h, true);
    }
}

void LoneTrailKit::drawRhineTickRulerSmooth(GfxCanvas& gfx, int x0, int x1, int baseY,
                                            int count, float activePos,
                                            int normalH, int activeH) {
    if (count <= 0) return;
    if (count == 1) {
        const float dist = fabsf(activePos);
        int h = normalH;
        if (dist < 1.0f) h = normalH + static_cast<int>(lroundf(static_cast<float>(activeH - normalH) * (1.0f - dist)));
        if (h < 1) h = 1;
        gfx.drawVLine(x0, baseY - h + 1, h, true);
        return;
    }
    for (int i = 0; i < count; ++i) {
        const int x = x0 + static_cast<int>(lroundf(static_cast<float>(x1 - x0) * i / (count - 1)));
        const float dist = fabsf(static_cast<float>(i) - activePos);
        int h = normalH;
        if (dist < 1.0f) {
            h = normalH + static_cast<int>(lroundf(static_cast<float>(activeH - normalH) * (1.0f - dist)));
        }
        if (h < 1) h = 1;
        gfx.drawVLine(x, baseY - h + 1, h, true);
    }
}

void LoneTrailKit::drawRhineSectionPlate(GfxCanvas& gfx, int x, int y, int w, int h,
                                         const char* code4, const char* subLabel) {
    // FW-27: SECTION centered above plate with >=2px pure black gap (plate starts at y=12, SECTION at y=2..8 -> 3px gap)
    const int secW = gfx.measureTextWidth("SECTION", 1);
    const int secY = (y >= 10) ? (y - 10) : 1;
    gfx.drawText(x + (w - secW) / 2, secY, "SECTION", 1, true);
    gfx.fillRect(x, y, w, h, true);
    // inverse top-right 3x3 dot
    gfx.fillRect(x + w - 7, y + 3, 3, 3, false);
    // inverse black authentic 220-pt Rhine infinity logo centered vertically in upper platen
    drawRhineInfinityLogo(gfx, x + w / 2, y + 14, 0.38f, 1.0f, true, false, false);
    if (code4 && *code4) {
        const int cw = measureOflText(RH_MB15, code4);
        drawOflText(gfx, RH_MB15, code4, x + (w - cw) / 2, y + 25, false);
    }
    if (subLabel && *subLabel) {
        const int sw = gfx.measureTextWidth(subLabel, 1);
        gfx.drawText(x + (w - sw) / 2, y + h - 9, subLabel, 1, false);
    }
}

void LoneTrailKit::drawRhineWarnBox(GfxCanvas& gfx, int x, int y, const char* text, int h) {
    if (!text) text = "";
    const int tw = gfx.measureTextWidth(text, 1);
    const int th = 3;
    const int pad = 2;
    const int w = th + pad + tw + pad + th;
    if (h < 7) h = 7;
    if (h > 7) {
        gfx.drawHLine(x, y, w, true);
        gfx.drawHLine(x, y + h - 1, w, true);
    }
    gfx.fillRect(x, y, th, h, true);
    gfx.fillRect(x + w - th, y, th, h, true);
    gfx.drawText(x + th + pad, y + (h - 7) / 2, text, 1, true);
}

void LoneTrailKit::drawRhineOpticalRingAt(GfxCanvas& gfx, int cx, int cy, int rOuter, int rInner, int pct) {
    pct = clampI(pct, 0, 100);
    const float ro = static_cast<float>(rOuter);
    const float ri = static_cast<float>(rInner);
    // outer 1px circle + 8 precision inward ticks (cardinal slightly longer)
    for (int y = cy - rOuter - 2; y <= cy + rOuter + 2; ++y) {
        for (int x = cx - rOuter - 2; x <= cx + rOuter + 2; ++x) {
            const float d = sqrtf(static_cast<float>((x - cx) * (x - cx) + (y - cy) * (y - cy)));
            if (fabsf(d - ro) <= 0.55f) gfx.setPixel(x, y, true);
        }
    }
    for (int k = 0; k < 8; ++k) {
        const float a = static_cast<float>(k * 45 - 90) * 3.14159265f / 180.0f;
        const int len = ((k & 1) == 0) ? 3 : 2;
        for (int j = 0; j < len; ++j) {
            const float rr = ro - 0.5f - j;
            gfx.setPixel(cx + static_cast<int>(lroundf(cosf(a) * rr)),
                         cy + static_cast<int>(lroundf(sinf(a) * rr)), true);
        }
    }
    // inner 2px solid progress arc R=rInner..rInner+1 from 12 o'clock clockwise
    const float sweep = 6.2831853f * pct / 100.0f;
    if (sweep > 0.0001f) {
        const float r0 = ri - 0.6f, r1 = ri + 1.1f;
        for (int y = cy - rInner - 3; y <= cy + rInner + 3; ++y) {
            for (int x = cx - rInner - 3; x <= cx + rInner + 3; ++x) {
                const float dx = static_cast<float>(x - cx), dy = static_cast<float>(y - cy);
                const float d = sqrtf(dx * dx + dy * dy);
                if (d < r0 || d > r1) continue;
                float a = atan2f(dy, dx) + 1.5707963f; // 0 at top, clockwise
                while (a < 0.0f) a += 6.2831853f;
                while (a >= 6.2831853f) a -= 6.2831853f;
                if (a <= sweep) gfx.setPixel(x, y, true);
            }
        }
    }
    // centre percentage: straight-stroke JetBrains Mono Medium 15px (RH_JB15), no distortion
    char buf[8];
    snprintf(buf, sizeof(buf), "%d%%", pct);
    const int tw = measureOflText(RH_JB15, buf);
    drawOflText(gfx, RH_JB15, buf, cx - tw / 2, cy - RH_JB15.asc / 2, true);
}

void LoneTrailKit::drawRhineOpticalRing(GfxCanvas& gfx, int cx, int cy, int pct) {
    drawRhineOpticalRingAt(gfx, cx, cy, 22, 18, pct);
}

// FW-22: same optical ring as drawRhineOpticalRingAt but without the static center
// percentage, so AppPcMon can draw its throttled RH_JB15 telemetry roll inside.
void LoneTrailKit::drawRhineOpticalRingNoCenter(GfxCanvas& gfx, int cx, int cy, int rOuter, int rInner, int pct) {
    pct = clampI(pct, 0, 100);
    const float ro = static_cast<float>(rOuter);
    const float ri = static_cast<float>(rInner);
    for (int y = cy - rOuter - 2; y <= cy + rOuter + 2; ++y) {
        for (int x = cx - rOuter - 2; x <= cx + rOuter + 2; ++x) {
            const float d = sqrtf(static_cast<float>((x - cx) * (x - cx) + (y - cy) * (y - cy)));
            if (fabsf(d - ro) <= 0.55f) gfx.setPixel(x, y, true);
        }
    }
    for (int k = 0; k < 8; ++k) {
        const float a = static_cast<float>(k * 45 - 90) * 3.14159265f / 180.0f;
        const int len = ((k & 1) == 0) ? 3 : 2;
        for (int j = 0; j < len; ++j) {
            const float rr = ro - 0.5f - j;
            gfx.setPixel(cx + static_cast<int>(lroundf(cosf(a) * rr)),
                         cy + static_cast<int>(lroundf(sinf(a) * rr)), true);
        }
    }
    const float sweep = 6.2831853f * pct / 100.0f;
    if (sweep > 0.0001f) {
        const float r0 = ri - 0.6f, r1 = ri + 1.1f;
        for (int y = cy - rInner - 3; y <= cy + rInner + 3; ++y) {
            for (int x = cx - rInner - 3; x <= cx + rInner + 3; ++x) {
                const float dx = static_cast<float>(x - cx), dy = static_cast<float>(y - cy);
                const float d = sqrtf(dx * dx + dy * dy);
                if (d < r0 || d > r1) continue;
                float a = atan2f(dy, dx) + 1.5707963f;
                while (a < 0.0f) a += 6.2831853f;
                while (a >= 6.2831853f) a -= 6.2831853f;
                if (a <= sweep) gfx.setPixel(x, y, true);
            }
        }
    }
}

void LoneTrailKit::drawRhineDualRing(GfxCanvas& gfx, int cx, int cy, int r0, int r1, int pct) {
    gfx.drawCircle(cx, cy, r0, true);
    gfx.drawCircle(cx, cy, r1, true);
    const float sweep = 6.2831853f * clampI(pct, 0, 100) / 100.0f;
    const int steps = static_cast<int>(120 * clampI(pct, 0, 100) / 100.0f);
    for (int i = 0; i <= steps; ++i) {
        const float a = -1.5707963f + sweep * static_cast<float>(i) / 100.0f;
        const float rr = (r0 + r1) * 0.5f;
        gfx.setPixel(cx + static_cast<int>(lroundf(cosf(a) * rr)),
                     cy + static_cast<int>(lroundf(sinf(a) * rr)), true);
    }
}

// ============================================================================
// #FW-29: Rhine VFD 2.0 — Direction A "Swiss Brutalist Split" primitives
//   Pure integer math, zero heap allocation, strictly 1-bit GP1247AI optimized.
// ============================================================================
void LoneTrailKit::drawDiagHatch45(GfxCanvas& gfx, int x, int y, int w, int h,
                                   int pitch, int thick, bool on) {
    if (w <= 0 || h <= 0 || pitch <= 0) return;
    const int x0 = clampI(x, 0, GfxCanvas::W);
    const int y0 = clampI(y, 0, GfxCanvas::H);
    const int x1 = clampI(x + w, 0, GfxCanvas::W);
    const int y1 = clampI(y + h, 0, GfxCanvas::H);
    if (gfx.grayEnabled() && on) {
        // FW-36: industrial 45° diagonal hatch steps down to subtle L1 (33%) when 4-level gray is active
        for (int py = y0; py < y1; ++py) {
            for (int px = x0; px < x1; ++px) {
                if (((px + py) % pitch) < thick) gfx.setPixelGray(px, py, GfxCanvas::GRAY_1);
            }
        }
        return;
    }
    for (int py = y0; py < y1; ++py) {
        for (int px = x0; px < x1; ++px) {
            if (((px + py) % pitch) < thick) gfx.setPixel(px, py, on);
        }
    }
}

void LoneTrailKit::drawBayer25Rect(GfxCanvas& gfx, int x, int y, int w, int h, bool on) {
    if (w <= 0 || h <= 0) return;
    const int x0 = clampI(x, 0, GfxCanvas::W);
    const int y0 = clampI(y, 0, GfxCanvas::H);
    const int x1 = clampI(x + w, 0, GfxCanvas::W);
    const int y1 = clampI(y + h, 0, GfxCanvas::H);
    if (gfx.grayEnabled() && on) {
        // FW-36: replace noisy 25% Bayer speckle with smooth solid L1 (33%) phosphor fill
        gfx.fillRectGray(x0, y0, x1 - x0, y1 - y0, GfxCanvas::GRAY_1);
        return;
    }
    for (int py = y0; py < y1; ++py) {
        if ((py & 1) != 0) continue;
        for (int px = x0; px < x1; ++px) {
            if ((px & 1) == 0) gfx.setPixel(px, py, on);
        }
    }
}

void LoneTrailKit::drawSwissProgressBar(GfxCanvas& gfx, int x, int y, int w, int h,
                                        float ratio, bool showCursor) {
    if (w <= 0 || h <= 0) return;
    if (gfx.grayEnabled()) {
        // FW-36: unified 4-level gray Swiss progress bar (L1 track + L2 fill + L3 cursor)
        gfx.drawSwissProgressBarGray(x, y, w, h, ratio, showCursor);
        return;
    }
    if (ratio < 0.0f) ratio = 0.0f;
    if (ratio > 1.0f) ratio = 1.0f;
    const int fillW = static_cast<int>(lroundf(static_cast<float>(w) * ratio));
    gfx.fillRect(x, y, w, h, false);
    drawBayer25Rect(gfx, x, y, w, h, true);
    if (fillW > 0) gfx.fillRect(x, y, fillW, h, true);
    if (showCursor && fillW >= 2 && fillW <= w - 2) {
        gfx.fillRect(x + fillW - 2, y, 2, h, false);
        const int cy0 = (y > 0) ? (y - 1) : 0;
        const int ch = (y > 0 && y + h < GfxCanvas::H) ? (h + 2) : h;
        gfx.fillRect(x + fillW, cy0, 2, ch, true);
    }
}

void LoneTrailKit::drawInvertedBadge(GfxCanvas& gfx, int x, int y, int w, int h,
                                     const char* text, const RhineOflFont* font,
                                     bool centered) {
    if (w <= 0 || h <= 0) return;
    gfx.fillRect(x, y, w, h, true);
    if (!text || !*text) return;
    if (font) {
        const int tw = measureOflText(*font, text);
        const int tx = centered ? (x + (w - tw) / 2) : (x + 3);
        const int ty = y + (h - static_cast<int>(font->asc)) / 2;
        drawOflText(gfx, *font, text, tx, ty, false);
    } else {
        const int tw = gfx.measureTextWidth(text, 1);
        const int tx = centered ? (x + (w - tw) / 2) : (x + 3);
        const int ty = y + (h - 7) / 2;
        gfx.drawText(tx, ty, text, 1, false);
    }
}

void LoneTrailKit::drawInvertedBadgeMix(GfxCanvas& gfx, int x, int y, int w, int h,
                                        const char* text, bool centered) {
    if (w <= 0 || h <= 0) return;
    gfx.fillRect(x, y, w, h, true);
    if (!text || !*text) return;
    const int tw = gfx.measureTextMix(text);
    const int tx = centered ? (x + (w - tw) / 2) : (x + 3);
    const int ty = y + (h - 10) / 2;
    gfx.drawTextMix(tx, ty, text, false);
}

void LoneTrailKit::drawSwissPosterRail(GfxCanvas& gfx, int x, int y, int w, int h,
                                       const char* indexNum, const char* subLabel,
                                       bool topHatch) {
    if (w <= 0 || h <= 0) return;
    gfx.fillRect(x, y, w, h, true);
    int idxY = y + 6;
    if (topHatch) {
        drawDiagHatch45(gfx, x, y, w, 5, 6, 2, false);
        idxY = y + 9;
    }
    if (indexNum && *indexNum) {
        drawOflText(gfx, RH_M28, indexNum, x + 5, idxY, false);
    }
    if (subLabel && *subLabel) {
        gfx.drawText(x + 5, idxY + 23, subLabel, 1, false);
    }
}

// ============================================================================
// #FW-32: 60FPS SmoothPageIndicator(WormEffect) liquid bridge dots (zero heap)
//   - Stationary: inactive = subtle 3x3 cross dot, active = 3px-tall rounded pill
//   - Transition (0..0.5): head stretches easeOutCubic from fromIdx to toIdx (full bridge!)
//   - Transition (0.5..1): tail retracts easeInOutCubic into toIdx
// ============================================================================
void LoneTrailKit::drawWormDots(GfxCanvas& gfx, int anchorX, int centerY, int count,
                                int fromIdx, int toIdx, float prog01,
                                int pitch, int dotR, int pillHalfW,
                                bool alignRight, bool on) {
    if (count <= 0) return;
    if (pitch < 5) pitch = 5;
    if (dotR < 1) dotR = 1;
    if (pillHalfW < 2) pillHalfW = 2;
    if (fromIdx < 0) fromIdx = 0;
    if (fromIdx >= count) fromIdx = count - 1;
    if (toIdx < 0) toIdx = 0;
    if (toIdx >= count) toIdx = count - 1;

    const int totalSpan = (count - 1) * pitch;
    const int xStart = alignRight ? (anchorX - totalSpan - pillHalfW) : (anchorX - totalSpan / 2);

    const bool useGray = gfx.grayEnabled() && on;
    auto putDot = [&](int px, int py) {
        if (useGray) gfx.setPixelGray(px, py, GfxCanvas::GRAY_1);
        else         gfx.setPixel(px, py, on);
    };
    auto drawCrossDot = [&](int cx, int cy) {
        // 3x3 rounded dot (5 pixels, crisp M3E look; L1 dim when grayMode=1, cutout L0 when on=false)
        putDot(cx, cy - 1);
        putDot(cx - 1, cy);
        putDot(cx, cy);
        putDot(cx + 1, cy);
        putDot(cx, cy + 1);
    };

    for (int i = 0; i < count; ++i) {
        drawCrossDot(xStart + i * pitch, centerY);
    }

    auto drawPill = [&](int x0, int x1, int cy) {
        if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
        const int w = x1 - x0 + 1;
        if (useGray) {
            // Active pill stays crisp L3 (100%)
            if (w <= 2) {
                gfx.drawVLineGray(x0, cy - 1, 3, GfxCanvas::GRAY_3);
                return;
            }
            gfx.drawHLineGray(x0 + 1, cy - 1, w - 2, GfxCanvas::GRAY_3);
            gfx.drawHLineGray(x0,     cy,     w,     GfxCanvas::GRAY_3);
            gfx.drawHLineGray(x0 + 1, cy + 1, w - 2, GfxCanvas::GRAY_3);
            return;
        }
        if (w <= 2) {
            gfx.drawVLine(x0, cy - 1, 3, on);
            return;
        }
        gfx.drawHLine(x0 + 1, cy - 1, w - 2, on);
        gfx.drawHLine(x0,     cy,     w,     on);
        gfx.drawHLine(x0 + 1, cy + 1, w - 2, on);
    };

    const float pxFrom = static_cast<float>(xStart + fromIdx * pitch);
    const float pxTo   = static_cast<float>(xStart + toIdx * pitch);

    if (fromIdx == toIdx || prog01 >= 1.0f) {
        const int cx = static_cast<int>(lroundf(pxTo));
        drawPill(cx - pillHalfW, cx + pillHalfW, centerY);
        return;
    }
    if (prog01 < 0.0f) prog01 = 0.0f;

    float tailX, headX;
    if (prog01 <= 0.5f) {
        // First half: stretch head fast from source to target (creates liquid bridge at p=0.5!)
        const float u = prog01 * 2.0f;
        const float q = 1.0f - u;
        const float easeOut = 1.0f - q * q * q;
        tailX = pxFrom;
        headX = pxFrom + (pxTo - pxFrom) * easeOut;
    } else {
        // Second half: keep head anchored at target, retract tail smoothly
        const float v = (prog01 - 0.5f) * 2.0f;
        const float easeInOut = (v < 0.5f)
            ? (4.0f * v * v * v)
            : (1.0f - powf(-2.0f * v + 2.0f, 3.0f) * 0.5f);
        headX = pxTo;
        tailX = pxFrom + (pxTo - pxFrom) * easeInOut;
    }

    const int leftEdge  = static_cast<int>(lroundf((tailX < headX ? tailX : headX))) - pillHalfW;
    const int rightEdge = static_cast<int>(lroundf((tailX > headX ? tailX : headX))) + pillHalfW;
    drawPill(leftEdge, rightEdge, centerY);
}
