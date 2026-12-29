#pragma once
#include <stdint.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "drivers/gfx_canvas.h"
#include "ui/lone_trail_kit.h"

// ============================================================================
// Astra-Lite VFD Easing UI Engine (Zero Heap Allocation, SPI2 Tuned)
// Inspired by dcfsswindy/oled-ui-astra — fixed background + easing XOR capsule
// & PopInfo top pill, keeping active animation < 350 B/frame and settled = 0 B!
// ============================================================================

struct AstraEase {
    float val = 0.0f;
    float target = 0.0f;
    float vel = 0.0f;
    float alpha = 0.26f;
    bool springMode = false;

    void snap(float v) {
        val = v;
        target = v;
        vel = 0.0f;
    }

    void setTarget(float t) {
        target = t;
    }

    bool settled() const {
        return (fabsf(target - val) < 0.15f) && (!springMode || fabsf(vel) < 0.5f);
    }

    // Time-normalized update so easing feel is identical across 10..60 FPS.
    // V3.8.20 fix: sub-step spring integration (h <= 0.02s) + isfinite() guard!
    // Previously dt=0.08s after a full-screen 188ms UART blit made Euler spring diverge to NaN,
    // locking gPopInfo.isActive()=true forever and pinning AppClock at 40 FPS!
    float step(float dt) {
        if (!isfinite(val) || !isfinite(vel)) {
            val = target;
            vel = 0.0f;
            return val;
        }
        if (dt <= 0.0f || !isfinite(dt)) return val;
        if (dt > 0.12f) dt = 0.12f;

        if (!springMode) {
            const float k = 1.0f - powf(1.0f - alpha, 60.0f * dt);
            val += (target - val) * k;
            if (fabsf(target - val) < 0.15f) {
                val = target;
            }
        } else {
            // Light 2nd-order underdamped spring (~10-12% crisp overshoot), sub-stepped <= 20 ms
            constexpr float OMEGA = 18.5f;
            constexpr float ZETA  = 0.58f;
            float rem = dt;
            while (rem > 0.0001f) {
                const float h = (rem > 0.02f) ? 0.02f : rem;
                const float accel = (target - val) * (OMEGA * OMEGA) - vel * (2.0f * ZETA * OMEGA);
                vel += accel * h;
                val += vel * h;
                rem -= h;
            }
            if (!isfinite(val) || !isfinite(vel) ||
                (fabsf(target - val) < 0.15f && fabsf(vel) < 0.5f)) {
                val = target;
                vel = 0.0f;
            }
        }
        return val;
    }

    int rounded() const { return static_cast<int>(roundf(val)); }
};

class AstraPopInfo {
public:
    void init() {
        active_ = false;
        alertMode_ = false;
        exiting_ = false;
        enterStartMs_ = 0;
        exitStartMs_ = 0;
        hideAtMs_ = 0;
        showAtMs_ = 0;
        text_[0] = '\0';
        scrollPx_ = 0.0f;
    }

    void trigger(const char* msg, uint32_t nowMs, uint32_t holdMs = 1250) {
        if (!msg) return;
        snprintf(text_, sizeof(text_), "%.90s", msg);
        hideAtMs_ = nowMs + holdMs;
        showAtMs_ = nowMs;
        enterStartMs_ = nowMs;
        exiting_ = false;
        active_ = true;
        alertMode_ = false;
        scrollPx_ = 0.0f;
    }

    // V3.8.20: high-visibility top alert pill for scheduled Todo reminders (auto-scrolls long text!)
    void triggerAlert(const char* msg, uint32_t nowMs, uint32_t holdMs = 9500) {
        if (!msg) return;
        snprintf(text_, sizeof(text_), "%.90s", msg);
        hideAtMs_ = nowMs + holdMs;
        showAtMs_ = nowMs;
        enterStartMs_ = nowMs;
        exiting_ = false;
        active_ = true;
        alertMode_ = true;
        scrollPx_ = 0.0f;
    }

    void dismiss(uint32_t nowMs) {
        if (!active_) return;
        if (!exiting_) {
            exiting_ = true;
            exitStartMs_ = nowMs;
        }
        alertMode_ = false;
    }

    bool isActive() const { return active_; }
    bool isAlert() const { return active_ && alertMode_; }

    // FW-17B / #UI-08: damped top-edge popup (220ms easeOutCubic -14 -> +2 in, 180ms easeInCubic +2 -> -15 out)
    // 200ms easeOutCubic slide-down 8px out). FW-20 Lone theme uses a pure right-angle
    // solid inverse Rhine bar (1px black moat, no old 45deg ears, strictly centered text).
    static float easeOutCubic(float x) {
        if (x <= 0.0f) return 0.0f;
        if (x >= 1.0f) return 1.0f;
        const float q = 1.0f - x;
        return 1.0f - q * q * q;
    }

    static float easeInCubic(float x) {
        if (x <= 0.0f) return 0.0f;
        if (x >= 1.0f) return 1.0f;
        return x * x * x;
    }

    void updateAndDraw(GfxCanvas& gfx, float dt, uint32_t nowMs, bool loneTheme = false) {
        if (!active_) return;
        if (!exiting_ && static_cast<int32_t>(nowMs - hideAtMs_) >= 0) {
            exiting_ = true;
            exitStartMs_ = hideAtMs_;
        }
        int py = 2;
        if (!exiting_) {
            const float p = constrain((nowMs - enterStartMs_) / 220.0f, 0.0f, 1.0f);
            py = -14 + static_cast<int>(lroundf(16.0f * easeOutCubic(p)));
        } else {
            const float p = constrain((nowMs - exitStartMs_) / 180.0f, 0.0f, 1.0f);
            py = 2 - static_cast<int>(lroundf(17.0f * easeInCubic(p)));
            if (p >= 1.0f) {
                active_ = false;
                alertMode_ = false;
                return;
            }
        }

        const int tw = gfx.measureTextMix(text_);
        const int maxInner = GfxCanvas::W - 18;
        const uint32_t ageMs = nowMs - showAtMs_;

        if (loneTheme) {
            // FW-20/21 Rhine pure right-angle solid inverse bar: zero chamfer/ears,
            // 2px left/right pure-black moat + 1px top/bottom moat.
            const int boxW = (tw + 18 > GfxCanvas::W - 4) ? (GfxCanvas::W - 4) : (tw + 18);
            const int boxX = (GfxCanvas::W - boxW) / 2;
            gfx.fillRect(boxX - 2, py - 1, boxW + 4, 14, false); // 2px L/R + 1px T/B pure-black moat
            gfx.fillRect(boxX, py, boxW, 12, true);              // solid inverse bar, square corners
            if (tw <= boxW - 12) {
                const int tx = boxX + (boxW - tw) / 2;
                gfx.drawTextMix(tx, py + 1, text_, false);       // horizontally + vertically centered
            } else {
                if (ageMs > 900UL) {
                    scrollPx_ += dt * 26.0f;
                    const float maxS = static_cast<float>(tw - (boxW - 12) + 2);
                    if (scrollPx_ > maxS) scrollPx_ = 0.0f;
                }
                gfx.drawTextMixClipped(boxX + 6 - static_cast<int>(scrollPx_), py + 1, boxW - 12, text_, false);
            }
            return;
        }

        // #FW-38B Snowflake-style centered Dynamic Island capsule popup (M3E + 4-GRAY)!
        if (gfx.grayEnabled()) {
            const int h = alertMode_ ? 14 : 13;
            const int r = h / 2;
            const int dotPad = alertMode_ ? 0 : 7;
            const int boxW = (tw + 16 + dotPad > GfxCanvas::W - 8) ? (GfxCanvas::W - 8) : (tw + 16 + dotPad);
            const int boxX = (GfxCanvas::W - boxW) / 2;
            // Subtle L0 breathing moat around the floating island
            gfx.fillRoundRectGray(boxX - 2, py - 1, boxW + 4, h + 2, r + 1, GfxCanvas::GRAY_0);
            if (alertMode_) {
                // High-priority alert: blazing L3 capsule + razor-sharp L0 black text
                gfx.fillRoundRectGray(boxX, py, boxW, h, r, GfxCanvas::GRAY_3);
                int textX = boxX + 8;
                if (tw > maxInner) {
                    if (ageMs > 900UL) {
                        scrollPx_ += dt * 26.0f;
                        const float maxS = static_cast<float>(tw - maxInner + 18);
                        if (scrollPx_ > maxS) scrollPx_ = 0.0f;
                    }
                    textX -= static_cast<int>(scrollPx_);
                }
                gfx.drawTextMixClipped(textX, py + (h - 10) / 2, boxW - 16, text_, false);
            } else {
                // Standard Dynamic Island: soft L1 capsule + crisp L2 1px outline + L3 status dot & text
                gfx.fillRoundRectGray(boxX, py, boxW, h, r, GfxCanvas::GRAY_1);
                gfx.drawRoundRectGray(boxX, py, boxW, h, r, GfxCanvas::GRAY_2);
                gfx.fillRectGray(boxX + 6, py + h / 2 - 1, 3, 3, GfxCanvas::GRAY_3);
                gfx.drawTextMixClippedGray(boxX + 12, py + (h - 10) / 2, boxW - 18, text_, GfxCanvas::GRAY_3);
            }
            return;
        }

        // FW-11 M3E solid bright capsule + black text + 1px pure-black outer moat (1-bit fallback)
        if (alertMode_) {
            const int boxW = (tw + 14 > GfxCanvas::W - 4) ? (GfxCanvas::W - 4) : (tw + 14);
            const int boxX = (GfxCanvas::W - boxW) / 2;
            gfx.fillRoundRect(boxX - 1, py - 1, boxW + 2, 14, 7, false); // 1px pure black moat
            gfx.fillRoundRect(boxX, py, boxW, 12, 6, true);             // solid bright capsule
            int textX = boxX + 7;
            if (tw > maxInner) {
                if (ageMs > 900UL) {
                    scrollPx_ += dt * 26.0f;
                    const float maxS = static_cast<float>(tw - maxInner + 18);
                    if (scrollPx_ > maxS) scrollPx_ = 0.0f;
                }
                textX -= static_cast<int>(scrollPx_);
            }
            gfx.drawTextMix(textX, py + 1, text_, false);               // fixed black text
            if (boxX > 1) gfx.fillRect(0, py - 1, boxX - 1, 14, false);
            if (boxX + boxW + 1 < GfxCanvas::W) gfx.fillRect(boxX + boxW + 1, py - 1, GfxCanvas::W - (boxX + boxW) - 1, 14, false);
            return;
        }

        const int boxW = (tw + 12 > GfxCanvas::W - 6) ? (GfxCanvas::W - 6) : (tw + 12);
        int boxX = (GfxCanvas::W - boxW) / 2;
        if (boxX < 3) boxX = 3;
        gfx.fillRoundRect(boxX - 1, py - 1, boxW + 2, 13, 6, false);    // 1px pure black moat
        gfx.fillRoundRect(boxX, py, boxW, 11, 5, true);                 // solid bright capsule
        gfx.drawTextMixClipped(boxX + 6, py + 1, boxW - 12, text_, false); // fixed black text
    }

private:
    uint32_t enterStartMs_ = 0;
    uint32_t exitStartMs_ = 0;
    uint32_t hideAtMs_ = 0;
    uint32_t showAtMs_ = 0;
    bool active_ = false;
    bool alertMode_ = false;
    bool exiting_ = false;
    float scrollPx_ = 0.0f;
    char text_[96]{};
};

// 9 Hand-crafted 16x16 app icons (MSB=left bit15 .. LSB=right bit0)
namespace AstraIcons {
// V3.8.20: index == AppId (0..7 main ring + 8 BRIEFING Minus-One Screen)
static const uint16_t APP_ICONS_16[9][16] = {
    // 0: CLOCK (Analog/Digital dial)
    {0x07E0,0x1FF8,0x381C,0x6006,0x4182,0xC183,0xC183,0xC1F3,
     0xC1F3,0xC003,0x4002,0x6006,0x381C,0x1FF8,0x07E0,0x0000},
    // 1: DEPRECATED_UNUSED placeholder icon
    {0x0000,0x0000,0x0180,0x0380,0x07C0,0x0FF0,0x3FFE,0x7FFF,
     0xFFFF,0x3FFE,0x0FF0,0x0380,0x01C0,0x00E0,0x0000,0x0000},
    // 2: AUDIO VIZ (5-bar equalizer)
    {0x0000,0x0030,0x0C30,0x0C30,0x0C36,0x0C36,0x6C36,0x6DB6,
     0x6DB6,0x6DB6,0x6DB6,0x6DB6,0x6DB6,0x6DB6,0x6DB6,0x0000},
    // 3: PC MONITOR (CRT Oscilloscope wave)
    {0x7FFE,0x8001,0x8001,0x8081,0x81C1,0x8361,0x9631,0xB41D,
     0xA005,0x8001,0x8001,0x7FFE,0x03C0,0x0FF0,0x0000,0x0000},
    // 4: BAD APPLE / RETRO VIDEO (Apple silhouette)
    {0x0060,0x00C0,0x0180,0x0E70,0x3FF8,0x7FFC,0x7FFC,0xFFFE,
     0xFFFE,0xFFFE,0x7FFC,0x7FFC,0x3FF8,0x1FF0,0x0E70,0x0000},
    // 5: POMODORO (Hourglass)
    {0x3FFC,0x3FFC,0x1818,0x1FF8,0x0FF0,0x07E0,0x03C0,0x0180,
     0x0180,0x03C0,0x0660,0x0DB0,0x1FF8,0x1FF8,0x3FFC,0x3FFC},
    // 6: DIAGNOSTICS (Gauge + Wrench)
    {0x07E0,0x1C38,0x300C,0x6186,0x43C2,0xC663,0xCC33,0xC813,
     0xC183,0x43C2,0x6186,0x300C,0x1FF8,0x07E0,0x0000,0x0000},
    // 7: PIXEL WASH (Checker/Equalizer)
    {0xAA55,0x55AA,0xAA55,0x55AA,0x0000,0xFFFF,0xFFFF,0x0000,
     0x0000,0xFFFF,0xFFFF,0x0000,0xAA55,0x55AA,0xAA55,0x55AA},
    // 8: BRIEFING (Minus-One 3-card dashboard)
    {0xFFFF,0x8001,0xBF7D,0xA505,0xA575,0xA505,0xBF7D,0x8001,
     0x8001,0xBFFD,0xA005,0xBF7D,0xA005,0xBFFD,0x8001,0xFFFF},
};

// FW-17 v21 Astra menu 16x16 icons (9 items: LANG, UI THEME, MANBR, AUTOB, BUZZER, CLICK, RADAR, WASH, LAB)
static const uint16_t V4_MENU_ICONS_16[9][16] = {
    // 0: LANG
    {0x0FF0,0x0FF0,0x300C,0x300C,0xCF33,0xCF33,0xCC33,0xCC33,0xCC33,0xCC33,0xCF33,0xCF33,0x300C,0x300C,0x0FF0,0x0FF0},
    // 1: UI THEME (Lone Trail infinity star-orbit emblem)
    {0x03C0,0x0C30,0x300C,0x6006,0xC003,0xC003,0xC183,0xCDB3,0xCDB3,0xC183,0xC003,0xC003,0x6006,0x300C,0x0C30,0x03C0},
    // 2: MANBR
    {0x0300,0x0300,0x3330,0x3330,0x0FC0,0x0FC0,0xCFCC,0xCFCC,0x0FC0,0x0FC0,0x3330,0x3330,0x0300,0x0300,0x0000,0x0000},
    // 3: AUTOB
    {0x03C0,0x03C0,0x03C0,0x03C0,0xFFFF,0xFFFF,0x3FFC,0x3FFC,0x0FF0,0x0FF0,0x3C3C,0x3C3C,0xF00F,0xF00F,0x0000,0x0000},
    // 4: BUZZER
    {0x03C0,0x03C0,0x0FF0,0x0FF0,0x3FFC,0x3FFC,0x3FFC,0x3FFC,0x3FFC,0x3FFC,0xFFFF,0xFFFF,0x03C0,0x03C0,0x0000,0x0000},
    // 5: CLICK
    {0x00FC,0x00FC,0x00CC,0x00CC,0x00C0,0x00C0,0x00C0,0x00C0,0x0FC0,0x0FC0,0x3FC0,0x3FC0,0x3F00,0x3F00,0x0000,0x0000},
    // 6: RADAR
    {0x0300,0x0300,0x3030,0x3030,0xC30C,0xC30C,0x0FC0,0x0FC0,0xC30C,0xC30C,0x3030,0x3030,0x0300,0x0300,0x0000,0x0000},
    // 7: WASH
    {0xCCCC,0xCCCC,0x3333,0x3333,0xCCCC,0xCCCC,0x3333,0x3333,0x0000,0x0000,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0x0000,0x0000},
    // 8: LAB
    {0x03C0,0x03C0,0x03C0,0x03C0,0x0C30,0x0C30,0x0C30,0x0C30,0x300C,0x300C,0x300C,0x300C,0xC003,0xC003,0xFFFF,0xFFFF}
};

} // namespace AstraIcons
