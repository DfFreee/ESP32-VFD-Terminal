#pragma once
#include <Arduino.h>
#include <stdint.h>
#include "app_config.h"
#include "drivers/gfx_canvas.h"

// ============================================================================
// FW-18 UiTransitionEngine — RhineLabUI original boot + inspiration-B page transition
//   Zero heap: static 2024B fbFrom_ + 2024B fbTo_ double-frame snapshots (4,048B).
//   4 modes:
//     BOOT_RHINE      ~11178ms 100% RhineLabUI original 5-act boot @1.8x (f170..673)
//     THEME_TO_LONE   ~1100ms  M3E -> Lone checker wipe + ∞ stroke + decrypt reveal
//     THEME_TO_M3E    ~950ms   Lone -> M3E Muelsyse droplet ripple dissolve
//     PAGE_SWITCH     250ms M3E / 320ms Rhine inspiration-B architecture beats
// ============================================================================
class UiTransitionEngine {
public:
    enum class Mode : uint8_t {
        NONE = 0,
        BOOT_RHINE = 1,
        THEME_TO_LONE = 2,
        THEME_TO_M3E = 3,
        PAGE_SWITCH = 4
    };

    struct Hooks {
        void (*typeTick)(uint8_t step);
        void (*confirm)();
        void (*decrypt)();
        void (*drop)();
        Hooks(void (*t)(uint8_t) = nullptr, void (*c)() = nullptr,
              void (*d)() = nullptr, void (*dr)() = nullptr)
            : typeTick(t), confirm(c), decrypt(d), drop(dr) {}
    };

    static constexpr int FRAME_BYTES = GfxCanvas::BUF_SIZE;

    // Zero-heap static double-plane frame snapshots (8,096 B total: MSB + LSB for 4-level gray!)
    uint8_t fbFrom_[FRAME_BYTES]{};
    uint8_t fbTo_[FRAME_BYTES]{};
    uint8_t fbFromLsb_[FRAME_BYTES]{};
    uint8_t fbToLsb_[FRAME_BYTES]{};

    // Frame capture helpers (raw packed 8x253 framebuffer)
    void captureFrom(const uint8_t* fb);
    void captureTo(const uint8_t* fb);
    void captureFromCanvas(GfxCanvas& g);
    void captureToCanvas(GfxCanvas& g);

    void clear();
    void cancel();

    // Mode starters (caller pre-fills fbFrom_/fbTo_ with real rendered pages)
    void beginBootIntro(uint32_t nowMs, const Hooks& hooks);
    void beginThemeToLone(uint32_t nowMs, const Hooks& hooks);
    void beginThemeToM3e(uint32_t nowMs, const Hooks& hooks);
    void beginPageSwitch(uint8_t targetApp, int8_t dir, uint8_t pageAnimMode, bool loneTheme,
                         uint32_t nowMs, const Hooks& hooks, bool keepFromBuffer = false);

    bool isActive() const { return mode_ != Mode::NONE; }
    Mode mode() const { return mode_; }
    uint32_t startMs() const { return startMs_; }
    uint32_t durationMs() const { return durationMs_; }
    uint8_t targetApp() const { return targetApp_; }
    int8_t direction() const { return dir_; }
    uint8_t pageAnimMode() const { return pageAnimMode_; }
    uint32_t elapsedMs(uint32_t nowMs) const;

    // Composite active animation into out. At end copies fbTo_ and deactivates.
    void render(GfxCanvas& out, uint32_t nowMs, const DeviceSettings& cfg);

    // Pure helpers (offline self-check / unit testable)
    static uint8_t bayer4x4(int x, int y);
    static bool checkerFrost(int x, int y);
    static float easeOutExpo(float x);
    static float easeOutCubic(float x);
    static float easeOutCubicBezier(float x);
    static bool getPix(const uint8_t* buf, int x, int y);

private:
    void renderBootRhine(GfxCanvas& gfx, float t, uint32_t nowMs);
    void renderThemeToLone(GfxCanvas& gfx, float t, uint32_t nowMs);
    void renderThemeToM3e(GfxCanvas& gfx, float t, uint32_t nowMs);
    void renderScanCurtain(GfxCanvas& gfx, float p, bool leftToRight);
    void renderPageSwitch(GfxCanvas& gfx, float t, uint32_t nowMs, const DeviceSettings& cfg);
    void renderLandingSign(GfxCanvas& gfx, uint8_t appId, float p3, uint32_t nowMs);
    void copyToCanvas(GfxCanvas& gfx);

    Mode mode_ = Mode::NONE;
    uint32_t startMs_ = 0;
    uint32_t durationMs_ = 0;
    uint8_t pageAnimMode_ = 2;
    uint8_t targetApp_ = 0;
    int8_t dir_ = 0;
    bool loneTheme_ = true;
    Hooks hooks_{};

    // edge-triggered audio / tick state
    uint8_t lastTypeChars_ = 0;
    uint8_t typeTickStep_ = 0;
    bool confirmFired_ = false;
    bool decryptFired_ = false;
    bool dropFired_ = false;
    bool pageTickFired_ = false;
    bool skeletonBuilt_ = false;
};
