#pragma once
#include <stdint.h>
#include "board_pins.h"

class GfxCanvas {
public:
    enum GrayLevel : uint8_t {
        GRAY_0 = 0, // 0%   (MSB=0, LSB=0)
        GRAY_1 = 1, // 33%  (MSB=0, LSB=1)
        GRAY_2 = 2, // 67%  (MSB=1, LSB=0)
        GRAY_3 = 3  // 100% (MSB=1, LSB=1)
    };

    static constexpr int W = BoardPins::VFD_WIDTH;
    static constexpr int H = BoardPins::VFD_HEIGHT;
    static constexpr int BANDS = BoardPins::VFD_BANDS;
    static constexpr int BUF_SIZE = BANDS * W;

    explicit GfxCanvas(uint8_t (&fb)[BANDS][W], uint8_t (*fbLsb)[BANDS][W] = nullptr)
        : fb_(fb), fbLsb_(fbLsb) {}

    void attachLsb(uint8_t (&fbLsb)[BANDS][W]) { fbLsb_ = &fbLsb; }
    void setGrayEnabled(bool en) { grayEnabled_ = en; }
    bool grayEnabled() const { return grayEnabled_ && (fbLsb_ != nullptr); }

    void clear(bool fill = false);

    inline void setPixel(int x, int y, bool on = true) {
        if (static_cast<unsigned>(x) >= W || static_cast<unsigned>(y) >= H) return;
        const uint8_t mask = static_cast<uint8_t>(0x80u >> (y & 7));
        const int b = y >> 3;
        if (on) {
            fb_[b][x] |= mask;
            if (fbLsb_) (*fbLsb_)[b][x] |= mask;
        } else {
            const uint8_t inv = static_cast<uint8_t>(~mask);
            fb_[b][x] &= inv;
            if (fbLsb_) (*fbLsb_)[b][x] &= inv;
        }
    }

    inline void setPixelGray(int x, int y, uint8_t level) {
        if (static_cast<unsigned>(x) >= W || static_cast<unsigned>(y) >= H) return;
        if (level > 3) level = 3;
        if (!grayEnabled_ || !fbLsb_) {
            setPixel(x, y, level >= 1);
            return;
        }
        const uint8_t mask = static_cast<uint8_t>(0x80u >> (y & 7));
        const uint8_t inv = static_cast<uint8_t>(~mask);
        const int b = y >> 3;
        if (level & 0x02u) fb_[b][x] |= mask;
        else               fb_[b][x] &= inv;
        if (level & 0x01u) (*fbLsb_)[b][x] |= mask;
        else               (*fbLsb_)[b][x] &= inv;
    }

    inline uint8_t getPixelGray(int x, int y) const {
        if (static_cast<unsigned>(x) >= W || static_cast<unsigned>(y) >= H) return 0;
        const uint8_t mask = static_cast<uint8_t>(0x80u >> (y & 7));
        const int b = y >> 3;
        const uint8_t msb = (fb_[b][x] & mask) ? 2u : 0u;
        const uint8_t lsb = (fbLsb_ && ((*fbLsb_)[b][x] & mask)) ? 1u : 0u;
        return static_cast<uint8_t>(msb | lsb);
    }

    inline bool getPixel(int x, int y) const {
        if (static_cast<unsigned>(x) >= W || static_cast<unsigned>(y) >= H) return false;
        const uint8_t mask = static_cast<uint8_t>(0x80u >> (y & 7));
        return (fb_[y >> 3][x] & mask) != 0 || (fbLsb_ && ((*fbLsb_)[y >> 3][x] & mask) != 0);
    }

    inline void xorPixel(int x, int y) {
        if (static_cast<unsigned>(x) >= W || static_cast<unsigned>(y) >= H) return;
        const uint8_t mask = static_cast<uint8_t>(0x80u >> (y & 7));
        fb_[y >> 3][x] ^= mask;
        if (fbLsb_) (*fbLsb_)[y >> 3][x] ^= mask;
    }

    void drawHLine(int x, int y, int len, bool on = true);
    void drawVLine(int x, int y, int len, bool on = true);
    void drawLine(int x0, int y0, int x1, int y1, bool on = true);
    void drawRect(int x, int y, int w, int h, bool on = true);
    void fillRect(int x, int y, int w, int h, bool on = true);
    void invertRect(int x, int y, int w, int h);

    // Astra-Lite V2 rounded/chamfered rectangle primitives (pure integer math)
    void drawRoundRect(int x, int y, int w, int h, int r = 2, bool on = true);
    void fillRoundRect(int x, int y, int w, int h, int r = 2, bool on = true);
    void invertRoundRect(int x, int y, int w, int h, int r = 2);

    void drawCircle(int cx, int cy, int r, bool on = true);
    void fillCircle(int cx, int cy, int r, bool on = true);

    // CRT V2 arc & Bayer halftone gauge primitives
    void drawArc(int cx, int cy, int r, float startDeg, float endDeg, bool on = true);
    void fillBayerSector(int cx, int cy, int rInner, int rOuter, float startDeg, float sweepDeg, float density01 = 0.56f);
    void fillBayerCircleLiquid(int cx, int cy, int r, float frac01, float density01 = 0.56f);

    // V3.8.19 Spatial Bayer halftone shapes, segmented donut ring & 80s car-deck slanted digits
    void drawHalftoneCircle(int cx, int cy, int r, uint8_t level16);
    void drawHalftoneCrescent(int cx, int cy, int r, int cutDx, int cutDy, int cutR, uint8_t level16);
    void drawHalftoneRect(int x, int y, int w, int h, uint8_t level16, bool featherX = false);
    void drawSegmentedDonut(int cx, int cy, float rOut, float rIn, float pctSolid, float pctDither, float pctHollow);
    void drawSlantedDeckChar(int x, int y, int w, int h, char ch, int slant = 4, bool coreOnly = false);

    // Sprites & 16x16 icons
    void drawAsciiSprite(const char* const* rows, int w, int h, int cx, int cy, bool flipX = false, bool on = true);
    void drawIcon16x16(int x, int y, const uint16_t rows[16], bool on = true);

    // 3x5 micro font + 5x7 crisp text + V3.0 UTF-8 10x10 Chinese mixed renderer (+ 1px dark halo + SD GB2312 hook)
    using ExtCn10LookupFn = bool (*)(uint16_t cp, uint16_t outRows[10]);
    static void setExtCn10Lookup(ExtCn10LookupFn fn);

    void drawText35(int x, int y, const char* str, bool on = true, int step = 4);
    int measureText35Width(const char* str, int step = 4) const;
    void drawChar(int x, int y, char c, uint8_t scale = 1, bool on = true);
    void drawText(int x, int y, const char* str, uint8_t scale = 1, bool on = true);
    void drawTextInverse(int x, int y, const char* str, int padX = 2, int padY = 1);
    int measureTextWidth(const char* str, uint8_t scale = 1) const;
    void drawTextMix(int x, int y, const char* utf8, bool on = true);
    void drawTextMixClipped(int x, int y, int maxW, const char* utf8, bool on = true);
    // FW-19: safe UTF-8 ellipsis truncation (never splits a multibyte char) + 2-line balanced wrap
    void drawTextMixEllipsis(int x, int y, int maxW, const char* utf8, bool on = true);
    void drawTextMix2LinesEllipsis(int x, int y, int maxW, int lineH, const char* utf8, bool on = true);
    bool drawTextMixMarquee(int clipX, int y, int clipW, const char* utf8, uint32_t elapsedMs, bool on = true);
    void drawTextMixHalo(int x, int y, const char* utf8);
    int measureTextMix(const char* utf8) const;

    // Beveled retro VFD 7-segment digit (0..9) + V3.8.25 coreOnly thin filament skeleton
    void drawSeg7Digit(int x, int y, int w, int h, int thick, uint8_t digit, bool coreOnly = false);
    void drawSeg7Colon(int x, int y, int h, int thick, bool on);

    // Reboot93 Futaba dot-matrix tube digit & clipped per-digit vertical scroll + V3.8.25 coreOnly filament
    void drawDotMatrixDigit(int x, int y, uint8_t digit, int cellSize = 4, int gap = 1,
                            int clipTop = 0, int clipBot = H, bool coreOnly = false);
    void drawDotMatrixDigitScroll(int x, int y, uint8_t prevDigit, uint8_t nextDigit,
                                  float progress01, int cellSize = 4, int gap = 1, bool coreOnly = false);
    void drawDotMatrixColon(int x, int y, int cellSize, int gap, bool on);

    // UI widgets
    void drawProgressBar(int x, int y, int w, int h, float frac);

    // FW-35: true 4-level BAM hardware grayscale drawing primitives (zero heap)
    void drawHLineGray(int x, int y, int len, uint8_t level);
    void drawVLineGray(int x, int y, int len, uint8_t level);
    void drawLineGray(int x0, int y0, int x1, int y1, uint8_t level);
    void drawRectGray(int x, int y, int w, int h, uint8_t level);
    void fillRectGray(int x, int y, int w, int h, uint8_t level);
    void drawRoundRectGray(int x, int y, int w, int h, int r, uint8_t level);
    void fillRoundRectGray(int x, int y, int w, int h, int r, uint8_t level);
    void fillTriangleGray(int x0, int y0, int x1, int y1, int x2, int y2, uint8_t level);
    void drawCharGray(int x, int y, char c, uint8_t scale, uint8_t level);
    void drawTextGray(int x, int y, const char* str, uint8_t scale, uint8_t level);
    void drawText35Gray(int x, int y, const char* str, uint8_t level, int step = 4);
    void drawTextMixGray(int x, int y, const char* utf8, uint8_t level);
    void drawTextMixClippedGray(int x, int y, int maxW, const char* utf8, uint8_t level);
    void drawTextMixEllipsisGray(int x, int y, int maxW, const char* utf8, uint8_t level);
    void drawCircleGray(int cx, int cy, int r, uint8_t level);
    void drawDiagHatch45Gray(int x, int y, int w, int h, int pitch = 6, int thick = 2, uint8_t level = GRAY_1);
    void drawSwissProgressBarGray(int x, int y, int w, int h, float ratio, bool showCursor = true);

    uint8_t (&raw())[BANDS][W] { return fb_; }
    uint8_t (*rawLsb())[BANDS][W] { return fbLsb_; }

private:
    uint8_t (&fb_)[BANDS][W];
    uint8_t (*fbLsb_)[BANDS][W] = nullptr;
    bool grayEnabled_ = true;
};
