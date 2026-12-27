#pragma once
#include <Arduino.h>
#include <stdint.h>
#include "drivers/gfx_canvas.h"
#include "fonts_rhine_ofl.h"

// ============================================================================
// FW-17A LoneTrailKit — Arknights: Lone Trail / Rhine Lab 1-bit VFD toolkit
//   Zero heap allocation, PROGMEM tables, pure integer pixel drawing.
//   Ported from approved #UI-06 v3 preview geometry (lt2_lib.py / lt3_logo.py).
// ============================================================================
class LoneTrailKit {
public:
    struct ClearRect { int16_t x, y, w, h; };

    // ---- hard-edged chamfer geometric wide digits ----
    static int measureGeoText(const char* txt, int h);
    static void drawGeoText(GfxCanvas& gfx, const char* txt, int x, int y, int h,
                            bool on = true, bool clearHalo = false);
    // Vertical mechanical rolling transition for one digit cell (clipped y..y+h)
    static void drawGeoDigitScroll(GfxCanvas& gfx, uint8_t oldD, uint8_t newD, float prog01,
                                   int x, int y, int h, bool on = true);

    // ---- chamfer containers / stamps / crosses / hatch ----
    static void drawChamferBox(GfxCanvas& gfx, int x, int y, int w, int h, int cut = 4,
                               bool on = true, uint8_t mask = 0x0F);
    static void fillChamferBox(GfxCanvas& gfx, int x, int y, int w, int h, int cut = 4,
                               bool on = true, uint8_t mask = 0x0F);
    static int drawStamp(GfxCanvas& gfx, int x, int y, int h, const char* txt,
                         int cutTR = 4, bool filled = true);
    static void drawCrosshair(GfxCanvas& gfx, int cx, int cy, int arm = 2, bool on = true);
    static void drawCornerBrackets(GfxCanvas& gfx, int x, int y, int w, int h, int arm = 3,
                                   bool on = true);
    static void drawCautionHatch(GfxCanvas& gfx, int x, int y, int w, int h, int step = 4,
                                 bool border = true);

    // ---- aerospace ruler / fuel / burn bar / 180-deg gauge ----
    static void drawVernierRuler(GfxCanvas& gfx, int x, int y, int w, float frac01,
                                 bool showEnds = true);
    static void drawVerticalFuelBar(GfxCanvas& gfx, int x, int y, int w, int h, float frac01);
    static void drawSegmentedBurnBar(GfxCanvas& gfx, int x, int y, int w, int h, float frac01,
                                     bool arrowTip = true);
    static void drawHalfArcGauge(GfxCanvas& gfx, int cx, int cy, int r, float frac01,
                                 const char* topVal, const char* botLbl);

    // ---- deep-space starfield (3 tiers + meteor, 2px clear moat) ----
    static bool inKeepOut(const ClearRect* keepOut, uint8_t keepCount, int x, int y, int margin = 2);
    static void drawStar4(GfxCanvas& gfx, int cx, int cy, int r = 2, bool on = true);
    static void drawStarCross(GfxCanvas& gfx, int cx, int cy, bool on = true);
    static void drawRingedPlanet(GfxCanvas& gfx, int cx, int cy, int r = 3);
    static void drawSkyDomeArc(GfxCanvas& gfx, int x0, int x1, int yPeak, int yEdge, float starPos01);
    static void drawStarfieldSafe(GfxCanvas& gfx, uint32_t seed, uint32_t nowMs,
                                  const ClearRect* keepOut, uint8_t keepCount,
                                  bool allowMeteor = true);
    static void drawDashedEllipse(GfxCanvas& gfx, int cx, int cy, int rx, int ry, float rotDeg,
                                  float a0, float a1, int dash = 3, int gap = 3, bool on = true);

    // ---- authentic Rhine Lab infinity logo (220-pt single stroke) ----
    static void drawRhineInfinityLogo(GfxCanvas& gfx, int cx, int cy, float scale,
                                      float strokeProg01, bool drawPlusMinus = true,
                                      bool tipSpark = false, bool on = true);
    // Authentic Rhine "+" (left loop) / "-" (right loop) canonical segments.
    static void drawRhinePlusMinus(GfxCanvas& gfx, int cx, int cy, float scale, bool on = true);
    static void drawRhineLogoSlice(GfxCanvas& gfx, int cx, int cy, float scale,
                                   float start01, float len01, float strokeNorm01, bool on = true);
    static void drawDualOrbitScan(GfxCanvas& gfx, int cx, int cy, float prog01, float scale = 1.0f);
    static int logoContourPointCount() { return 220; }

    // ---- FW-18: real SIL OFL PROGMEM text + compact 3x5 micro font ----
    static int measureOflText(const RhineOflFont& font, const char* txt);
    static void drawOflText(GfxCanvas& gfx, const RhineOflFont& font, const char* txt,
                            int x, int y, bool on = true);
    static void drawOflTextCentered(GfxCanvas& gfx, const RhineOflFont& font, const char* txt,
                                    int cx, int y, bool on = true);
    static void drawOflTextRight(GfxCanvas& gfx, const RhineOflFont& font, const char* txt,
                                 int rightX, int y, bool on = true);
    // FW-22: single-char OFL clipped draw + telemetry digit roll (Plan A) + smooth tick ruler
    static int measureOflChar(const RhineOflFont& font, char ch);
    static void drawOflCharClipped(GfxCanvas& gfx, const RhineOflFont& font, char ch,
                                   int x, int y, int clipY0, int clipY1,
                                   bool on = true, bool interlace = false);
    static void drawOflDigitTelemetryRoll(GfxCanvas& gfx, const RhineOflFont& font,
                                          char oldCh, char newCh, float prog01,
                                          int x, int y, int dir = +1,
                                          bool on = true, bool showLockLine = true,
                                          int clipY0Override = -1, int clipY1Override = -1);
    static int measureMicro35(const char* txt);
    static void drawMicro35(GfxCanvas& gfx, int x, int y, const char* txt, bool on = true);
    static void drawMicro35Centered(GfxCanvas& gfx, int cx, int y, const char* txt, bool on = true);
    static void drawMicro35Right(GfxCanvas& gfx, int rightX, int y, const char* txt, bool on = true);

    // ---- FW-18: pure Rhine Lab architectural primitives (Theme 1) ----
    static void drawRhineRail(GfxCanvas& gfx, int x, int sliderY, int sliderH = 7);
    static void drawRhineNodes(GfxCanvas& gfx, int rightX, int y, int count, int activeIdx);
    static void drawRhineTickRuler(GfxCanvas& gfx, int x0, int x1, int baseY, int count,
                                   int activeIdx, int normalH = 4, int activeH = 10);
    static void drawRhineTickRulerSmooth(GfxCanvas& gfx, int x0, int x1, int baseY,
                                         int count, float activePos,
                                         int normalH = 4, int activeH = 10);
    static void drawRhineSectionPlate(GfxCanvas& gfx, int x, int y, int w, int h,
                                      const char* code4, const char* subLabel);
    static void drawRhineWarnBox(GfxCanvas& gfx, int x, int y, const char* text, int h = 12);
    static void drawRhineOpticalRing(GfxCanvas& gfx, int cx, int cy, int pct);
    static void drawRhineOpticalRingAt(GfxCanvas& gfx, int cx, int cy, int rOuter, int rInner, int pct);
    static void drawRhineOpticalRingNoCenter(GfxCanvas& gfx, int cx, int cy, int rOuter, int rInner, int pct);
    static void drawRhineDualRing(GfxCanvas& gfx, int cx, int cy, int r0, int r1, int pct);

    // ---- #FW-29: Rhine VFD 2.0 Swiss Brutalist Split primitives (pure 1-bit, zero heap) ----
    static void drawDiagHatch45(GfxCanvas& gfx, int x, int y, int w, int h,
                                int pitch = 6, int thick = 2, bool on = true);
    static void drawBayer25Rect(GfxCanvas& gfx, int x, int y, int w, int h, bool on = true);
    static void drawSwissProgressBar(GfxCanvas& gfx, int x, int y, int w, int h,
                                     float ratio, bool showCursor = true);
    static void drawInvertedBadge(GfxCanvas& gfx, int x, int y, int w, int h,
                                  const char* text, const RhineOflFont* font = nullptr,
                                  bool centered = true);
    static void drawInvertedBadgeMix(GfxCanvas& gfx, int x, int y, int w, int h,
                                     const char* text, bool centered = true);
    static void drawSwissPosterRail(GfxCanvas& gfx, int x, int y, int w, int h,
                                    const char* indexNum, const char* subLabel,
                                    bool topHatch = false);
    // ---- #FW-32 / #FW-33: 60FPS SmoothPageIndicator(WormEffect) liquid bridge dots (zero heap) ----
    static void drawWormDots(GfxCanvas& gfx, int anchorX, int centerY, int count,
                             int fromIdx, int toIdx, float prog01,
                             int pitch = 9, int dotR = 1, int pillHalfW = 3,
                             bool alignRight = false, bool on = true);

    // ---- helpers shared by page renderers ----
    static void drawStarfieldDots(GfxCanvas& gfx, int x0, int x1, int y0, int y1, int step = 8);
    static void drawDiamond(GfxCanvas& gfx, int cx, int cy, int r, bool on = true, bool fill = true);
    static void drawArcPoints(GfxCanvas& gfx, int cx, int cy, int r, float a0, float a1,
                              bool on = true, int thick = 1);
    static void drawThickLine(GfxCanvas& gfx, float x0, float y0, float x1, float y1,
                              float halfW, bool on = true);
    static void fillPoly(GfxCanvas& gfx, const int* xs, const int* ys, int n, bool on);

private:
    static bool glyphAdvance(char ch, int h, int& adv, int& w, int& q);
    static void drawGeoGlyph(GfxCanvas& gfx, char ch, int x, int y, int h, bool on,
                             int clipY0, int clipY1);
    static void hbar(GfxCanvas& gfx, int x, int y, int w, int q, int yc, bool on);
    static void vbar(GfxCanvas& gfx, int cx, int q, int ya, int yb, bool on);
};
