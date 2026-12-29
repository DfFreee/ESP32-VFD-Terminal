#pragma once
#include <stdint.h>
#include "app_config.h"
#include "drivers/vfd_gp1247.h"
#include "drivers/gfx_canvas.h"
#include "apps/app_base.h"

// ============================================================================
// V3.8.30-R2 VFD Tube Physical Ignition Engine (VfdTubeFx)
//   - Zero dynamic heap allocation (all static/POD members, stack buffers only)
//   - millis() 49.7-day wraparound safe (unsigned elapsed / signed delta math)
//   - R2: Multi-zone asynchronous micro-arc ignition, 1:1 ported from the legacy
//         GP1247AI cold-start simulator (IgnitionZone physics): per-zone burst
//         trains -> phosphor sputter (0/25/50/100% levels) -> HV overdrive -> lock.
//   - Keeps the proven silent dark HV preheat (~150 ms) before t = 0.
//   - P0-2: Pure Hardware 3-Byte Anode Brightness Afterglow Sleep Decay (Scheme A)
//   - Reserves SparkCb hook for future PCB1 V2.3 BUZZER1 (IO47) arc micro-clicks.
// ============================================================================

struct AgedBallastChannel {
    struct Phase {
        uint16_t durMs;
        uint8_t  state; // 0=normal lit, 1=coreOnly thin filament, 2=dropOff dark
    };
    static constexpr uint8_t MAX_PHASES = 8;

    void reset();
    void seed(uint32_t seedVal);
    void update(uint32_t nowMs, uint8_t level /*0=off,1=subtle,2=retro*/, uint8_t slotCount, bool suppress);

    bool    active()   const { return active_; }
    uint8_t slot()     const { return agedSlot_; }
    bool    dropOff()  const { return active_ && dropOff_; }
    bool    coreOnly() const { return active_ && !dropOff_ && coreOnly_; }

private:
    uint32_t nextRand();
    void scheduleNext(uint32_t nowMs, uint8_t level);
    void loadPattern(uint8_t pat, uint32_t r);

    uint32_t rng_          = 0x9E3779B9UL;
    uint32_t nextEventMs_  = 0;
    uint32_t eventStartMs_ = 0;
    uint32_t lastRotateMs_ = 0;
    uint8_t  agedSlot_     = 0;
    uint8_t  lastLevel_    = 0;
    Phase    phases_[MAX_PHASES]{};
    uint8_t  phaseCount_   = 0;
    bool     initialized_  = false;
    bool     active_       = false;
    bool     dropOff_      = false;
    bool     coreOnly_     = false;
};

class VfdTubeFx {
public:
    using SparkCb = void (*)(uint8_t intensity);
    using TickCb  = void (*)(void);

    void setSparkCallback(SparkCb cb) { sparkCb_ = cb; }
    // FW-03: cooperative tick called during boot-ignition waits so non-blocking
    // buzzer arc one-shots terminate on time instead of sticking until loop().
    void setTickCallback(TickCb cb) { tickCb_ = cb; }

    // 1. 3+1 Staggered Cold-Start Boot Splash (replaces static renderBootSplash in setup())
    void playBootColdStart(VfdGp1247& vfd, GfxCanvas& gfx, const DeviceSettings& cfg, const SensorSnapshot& snap);

    // 2. P0-2 Pure Hardware 3-Byte Anode Brightness Afterglow Sleep Decay (Scheme A, extended smooth tail)
    //    Invoked right before vfd.setPower(false). Touches ZERO pixels and keeps GRAM intact.
    void playSleepTransition(VfdGp1247& vfd, uint8_t sleepStyle, uint8_t curBri, bool fxEnabled);

    // #FW-40: 4-level grayscale CRT/VFD beam collapse sleep transition (~380ms)
    //   0-130ms stepped decay -> 130-270ms vertical beam + L1 halo -> 270-380ms center dot L3->L2->L1->L0
    void playGraySleepTransition(VfdGp1247& vfd, GfxCanvas& gfx, uint8_t sleepStyle, uint8_t curBri, bool fxEnabled);

    // #FW-42: Pure, zero-heap 4-level Neon Tube COLD_START_HARD + EMP + HTML agedBallast engine
    static void renderGrayBallastBootFrame(GfxCanvas& gfx,
                                           const uint8_t snapMsb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                                           const uint8_t snapLsb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                                           uint32_t elapsedMs, uint32_t totalMs = 1060,
                                           float empOverride = -1.0f, uint32_t seed = 0x5A3F19C7UL);
    // #FW-42: Pure 4-level EMP horizontal tearing + snow noise + AC ripple + single-tube drop overlay
    static void renderGrayEmpOverlay(GfxCanvas& gfx, float empEnergy, int dropTube, uint32_t frameTick);
    // #FW-42 / #FW-43 / #FW-44: Steady-state single-digit aging twitch (STRICTLY clipped inside digitRect!)
    static void applyGrayBallastTwitch(GfxCanvas& gfx, uint32_t nowMs, uint8_t agedBallast,
                                       int8_t forceMode = -1, SparkCb sparkCb = nullptr,
                                       uint8_t agingFreq = 1,
                                       int16_t rx0 = -1, int16_t ry0 = -1, int16_t rx1 = -1, int16_t ry1 = -1);
    void triggerEmpPulse(uint32_t nowMs, float strength = 1.0f, bool allowTubeDrop = true);
    void triggerShortEmp(uint32_t nowMs, float strength = 0.45f) { triggerEmpPulse(nowMs, strength, false); }
    void applyEmpIfActive(GfxCanvas& gfx, uint32_t nowMs);
    bool isEmpActive() const { return empEnergy_ >= 0.01f; }
    SparkCb sparkCallback() const { return sparkCb_; }
    static void renderGraySleepFrame(GfxCanvas& gfx,
                                     const uint8_t snapMsb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                                     const uint8_t snapLsb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                                     uint32_t elapsedMs, uint32_t totalMs = 380);
    static void renderGrayWakeFrame(GfxCanvas& gfx,
                                    const uint8_t snapMsb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                                    const uint8_t snapLsb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                                    uint32_t elapsedMs, uint32_t totalMs = 320);

    // 3. V3.8.30-R2 Multi-zone asynchronous ignition.
    //    `gfx` must already hold the fully rendered target frame: it is snapshotted into the
    //    static 2KB wakeSnapFb_, then the panel buffer is zeroed so every zone can be composed
    //    from black. A ~150 ms silent dark HV preheat runs before t = 0.
    //    zones == nullptr / zoneCount == 0 -> one clean whole-screen HV arc strike.
    void beginWakeIgnition(VfdGp1247& vfd, GfxCanvas& gfx, uint8_t igniteStyle, uint8_t agedBallast,
                           uint8_t targetBri, const WakeZone* zones, uint8_t zoneCount,
                           bool isBallastBoot = false, uint16_t ballastDurationMs = 1060);
    void tickWake(VfdGp1247& vfd, GfxCanvas& gfx, uint32_t nowMs);
    void cancelWake(VfdGp1247& vfd);
    bool isWakeActive() const { return wakeActive_; }

private:
    void emitSpark(uint8_t intensity) const {
        if (sparkCb_) sparkCb_(intensity);
    }

    static uint8_t clampBri(int v);
    static void renderBootFrame(GfxCanvas& gfx, const DeviceSettings& cfg, const SensorSnapshot& snap,
                                uint8_t displayBri, bool showFrame, uint8_t titleStage,
                                uint8_t diagLines, bool showStubbornTail);

    // ---- R2 ignition zone state machine (per zone, ~36 bytes of POD) ----
    struct ActiveZone {
        uint16_t x;
        uint16_t w;
        uint16_t startMs;
        uint16_t lockMs;
        uint16_t burstT0[4];
        uint16_t burstT1[4];
        uint8_t  y;
        uint8_t  h;
        uint8_t  burstAmp[4];
        uint8_t  burstCount;
        uint8_t  seed;
        uint8_t  flags;
        uint8_t  level;   // last composed level 0..3 (bandwidth: skip redundant presents)
        int8_t   jitter;  // last composed 1px vertical jitter
    };

    static constexpr uint8_t  MAX_IGNITE_ZONES = MAX_WAKE_ZONES;
    static constexpr uint16_t PREHEAT_MS       = 150;
    static constexpr uint16_t OVERDRIVE_MS     = 40;
    static constexpr uint16_t MIN_FRAME_MS     = 28;
    static constexpr uint16_t MIN_FRAME_GRAY_MS = 16; // FW-37: 60FPS true 4-level cold-cathode ignition

    uint32_t wakeRand(uint8_t zoneIdx, uint16_t salt) const;
    void     waitTick(uint16_t ms);
    void     buildZone(uint8_t idx, const WakeZone& def, uint16_t totalMs, uint8_t fastMode);
    uint8_t  evaluateZone(uint8_t idx, ActiveZone& z, uint16_t t);
    void     composeZones(GfxCanvas& gfx);

    SparkCb  sparkCb_       = nullptr;
    TickCb   tickCb_        = nullptr;
    bool     wakeActive_    = false;
    bool     wakeBrightness_= false;  // true while we own HW brightness (ignition in progress)
    bool     wakeOverdrive_ = false;
    bool     wakeBallastMode_ = false; // #FW-40: 960ms 4-level thermal ballast boot vs 320ms gentle wake
    bool     wakeStrike1Done_ = false;
    bool     wakeStrike2Done_ = false;
    bool     waitPowerOk_   = false;

    uint32_t wakeStartMs_    = 0;     // t = 0 reference (after preheat)
    uint32_t wakePreheatEnd_ = 0;
    uint32_t wakeOverdriveEnd_ = 0;
    uint32_t wakeLastFrameMs_  = 0;
    uint16_t wakeTotalMs_    = 850;
    uint8_t  wakeTargetBri_  = 5;
    uint8_t  wakeLastBri_    = 0;
    uint8_t  wakeOverdriveBri_ = 5;
    uint8_t  wakeAgingPct_   = 45;
    uint8_t  wakeZoneCount_  = 0;
    uint16_t wakeFrameIdx_   = 0;
    uint32_t wakeSeed_       = 0x5A3F19C7UL;
    ActiveZone wakeZones_[MAX_IGNITE_ZONES]{};
    uint8_t  wakeSnapFb_[VfdGp1247::BANDS][VfdGp1247::WIDTH]{};
    uint8_t  wakeSnapLsb_[VfdGp1247::BANDS][VfdGp1247::WIDTH]{}; // FW-37: dual-plane tonal snapshot
    bool     wakeSnapGray_ = false;
    // #FW-42: independent EMP pulse state (zero heap, decays *= 0.94 per ~16ms frame)
    float    empEnergy_ = 0.0f;
    bool     empAllowDrop_ = true;
    uint32_t empLastTickMs_ = 0;
    uint32_t empFrameTick_ = 0;
    int8_t   empDropTube_ = -1;
    uint8_t  empDropFrames_ = 0;
    uint32_t empRng_ = 0x7F4A7C15UL;
};
