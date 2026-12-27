#pragma once
#include <math.h>
#include <stdint.h>
#include "drivers/gfx_canvas.h"

// ============================================================================
// FW-04 m3e_kit — Material 3 Expressive 1-bit native high-contrast toolkit
//   - Pure 1-bit: no Bayer tonal gray under digits/text; containers are solid
//     inverted pills or 1px/inner-black outlined squircles.
//   - Dual damping: Spatial (zeta ~0.68, light overshoot) & Effects (zeta ~1.0,
//     zero overshoot), sharing the robust <=20 ms sub-step spring kernel from
//     AstraEase (isfinite guarded, dt clamped).
//   - Hero rounded bold digits (46px / 36px / 20px) ported 1:1 from the
//     approved #UI-05 preview geometry (thick round-capped segments, 1px black
//     stroke halo). Also provides M3 gap linear track, circular arc, wavy
//     progress, 8-lobe scallop and halo/inverse text helpers.
// ============================================================================
class M3eKit {
public:
    struct Spring {
        float val = 0.0f;
        float target = 0.0f;
        float vel = 0.0f;
        float omega = 18.5f;
        float zeta = 0.68f;

        void snap(float v) { val = v; target = v; vel = 0.0f; }
        void setTarget(float t) { target = t; }
        bool settled() const {
            return fabsf(target - val) < 0.15f && fabsf(vel) < 0.5f;
        }
        float step(float dt);
    };

    static Spring makeSpatial(float init = 0.0f) {
        Spring s;
        s.omega = 18.5f;
        s.zeta = 0.68f;
        s.snap(init);
        return s;
    }
    static Spring makeEffects(float init = 0.0f) {
        Spring s;
        s.omega = 18.5f;
        s.zeta = 1.0f;
        s.snap(init);
        return s;
    }

    struct HeroMetrics {
        int t;
        int w;
        int wOne;
        int wColon;
        int wDot;
        int wDash;
        int wSpace;
        int gap;
    };

    static HeroMetrics heroMetrics(int h);
    static int heroAdvance(char ch, int h);
    static int heroMeasure(const char* str, int h);

    // Draw one glyph (digit / '-' / ':' / '.' / ' ') at (x,y) with height h.
    // halo=true draws a 1px pure-black stroke halo (outer thick stroke pass).
    // clipY0/clipY1 provide vertical clipping for spring roll transitions.
    static void drawHeroGlyph(GfxCanvas& gfx, char ch, int x, int y, int h,
                              bool on = true, bool halo = true,
                              int clipY0 = 0, int clipY1 = GfxCanvas::H);
    static int drawHeroText(GfxCanvas& gfx, const char* str, int x, int y, int h,
                            bool on = true, bool halo = true,
                            int clipY0 = 0, int clipY1 = GfxCanvas::H);

    // ---- restrained M3 controls ----
    static void drawPillFilled(GfxCanvas& gfx, int x, int y, int w, int h, bool on = true, bool halo = true);
    static void drawSquircleOutlined(GfxCanvas& gfx, int x, int y, int w, int h, int r = 0,
                                     bool on = true, bool haloOuter = false);
    // 3px elapsed bar + 3px gap + 1px unwalked rail + 3x3 stop dot (clock 60s track)
    static void drawM3LinearGapTrack(GfxCanvas& gfx, int x0, int x1, int y, float frac01, bool on = true);
    // Thick rounded circular countdown arc (FW-05 pomodoro ring); track is 1px ring
    static void drawM3CircularArc(GfxCanvas& gfx, int cx, int cy, int radius, int thickness,
                                  float frac01, bool on = true);
    // 2px sine wavy progress; flatten01=1 straightens it (e.g. paused 250 ms lerp)
    static void drawM3WavyProgress(GfxCanvas& gfx, int x, int y, int w, int h, float frac01,
                                   float phaseRad, float ampPx, float flatten01 = 0.0f, bool on = true);
    static void drawScallop8(GfxCanvas& gfx, int cx, int cy, int radius, float rotationRad, bool on = true);
    static void drawCircleFill(GfxCanvas& gfx, float cx, float cy, float r, bool on = true);

    // Halo text helpers (5x7 crisp & 3x5 micro)
    static void drawTextHalo(GfxCanvas& gfx, const char* str, int x, int y, uint8_t scale = 1, bool on = true);
    static void drawTextRightHalo(GfxCanvas& gfx, const char* str, int xRight, int y, uint8_t scale = 1, bool on = true);
    static void drawText35Halo(GfxCanvas& gfx, const char* str, int x, int y, bool on = true, int step = 4);
    static void drawText35RightHalo(GfxCanvas& gfx, const char* str, int xRight, int y, bool on = true, int step = 4);
    // Unified M3E pill text helpers: 10px CJK/mixed text gets (h-10)/2 breathing margin
    // (14px pill -> 2px top + 2px bottom). Returns total pill width.
    static int drawPillText(GfxCanvas& gfx, int x, int y, int h, const char* text,
                            bool filled = true, bool halo = true, int padX = 5);
    static int drawBadgeText(GfxCanvas& gfx, int xRight, int y, int h, const char* text,
                             bool filled = true, bool halo = true, int padX = 4);

private:
    static void setPxClip(GfxCanvas& gfx, int x, int y, bool on, int clipY0, int clipY1);
    static void thickLine(GfxCanvas& gfx, float x0, float y0, float x1, float y1, float width,
                          bool on, int clipY0, int clipY1);
    static void heroPass(GfxCanvas& gfx, char ch, int x, int y, int h, int width,
                         float strokeW, bool on, int clipY0, int clipY1);
};
