#pragma once
#include <Arduino.h>
#include "apps/app_base.h"
#include "ui/astra_lite.h"

class AppPomodoro : public AppBase {
public:
    enum class UiState : uint8_t {
        PRESET_DECK = 0, // Top 5-tab horizontal card selector (first entry or paused->LEFT)
        WIZARD_1    = 1, // Custom step 1/2: focus duration (rolling digits)
        WIZARD_2    = 2, // Custom step 2/2: short / long / cycle rounds
        RUNNING     = 3  // Active Pomodoro timer screen (Scheme A / B / B+)
    };

    enum class Phase : uint8_t {
        FOCUS = 0,
        SHORT_BREAK = 1,
        LONG_BREAK = 2
    };

    AppId id() const override { return AppId::POMODORO; }
    uint32_t targetFrameMs() const override { return 16; }   // FW-26: 60 FPS

    void onEnter(const SensorSnapshot& snap, const DeviceSettings& cfg) override;
    void onExit() override {}
    bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) override;
    void render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) override;
    // V3.8.30-R2: semantic spatial ignition zones for the physical micro-arc engine
    uint8_t getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                         WakeZone* outZones, uint8_t maxZones) const override;

    // Called every main loop iteration so Pomodoro keeps counting in background!
    // Returns true on the exact tick a phase hits 00:00 (so main.cpp can wake & switch to Pomodoro).
    bool tickBackground(uint32_t nowMs, const DeviceSettings& cfg);

    // Optional toast queued for AstraPopInfo in main.cpp
    bool consumeToast(char* outBuf, size_t maxLen);
    bool consumeSettingsDirty();
    // FW-03: true once when a phase reaches 00:00 (main plays victory melody)
    bool consumePhaseDone() {
        const bool v = phaseDoneEvent_;
        phaseDoneEvent_ = false;
        return v;
    }
    // V3.8.20: completed focus minutes (logged into SD NAND /data/pomo_log.csv for Minus-One Screen!)
    uint16_t consumeCompletedFocusMin() {
        const uint16_t m = completedFocusMin_;
        completedFocusMin_ = 0;
        return m;
    }

    // WebUI integration helpers (zero-heap C string formatting)
    void applyPresetDefaults(uint8_t presetId, DeviceSettings& cfg);
    // FW-07: enter page straight into the M3E timer; double-OK toggles preset deck
    void togglePresetDeck(const DeviceSettings& cfg, uint32_t nowMs);
    void applyFromWeb(DeviceSettings& cfg, bool resetTimer, uint32_t nowMs);
    void remoteAction(const char* action, DeviceSettings& cfg, uint32_t nowMs);
    void formatStatusJson(char* out, size_t cap, const DeviceSettings& cfg) const;

    bool isWaitingConfirm() const { return waitingConfirm_; }
    bool isSessionActive() const { return sessionPrimed_; }
    bool isRunningActive() const { return sessionPrimed_ && uiState_ == UiState::RUNNING && !paused_ && !waitingConfirm_; }
    bool isPaused() const { return paused_; }
    bool blocksGlobalMediaSkip() const { return uiState_ == UiState::WIZARD_1 || uiState_ == UiState::WIZARD_2; }
    bool isWizard() const { return uiState_ == UiState::WIZARD_1 || uiState_ == UiState::WIZARD_2; }
    // FW-16 SW2 global B button: wizard step-back / focus cancel. Returns false when RUNNING+READY (fall to CLOCK).
    bool handleBack(DeviceSettings& cfg, uint32_t nowMs);
    Phase currentPhase() const { return phase_; }
    uint32_t remainSecInt() const { return (remainSec_ > 0.0f) ? static_cast<uint32_t>(remainSec_ + 0.5f) : 0UL; }

private:
    struct NextPreview {
        const char* tagCn;
        const char* tagEn;
        uint8_t mins;
        bool highlight; // Inverse header badge for LONG break or WARMUP->25 upgrade
    };

    void startFreshSession(const DeviceSettings& cfg, uint32_t nowMs);
    void stopSession(const DeviceSettings& cfg, bool withToast);
    void advancePhase(const DeviceSettings& cfg, uint32_t nowMs);
    // FW-22 Rhine telemetry roll/round/ruler state helpers
    void primeRhineWiz1(const DeviceSettings& cfg, uint32_t nowMs);
    void primeRhineWiz2(const DeviceSettings& cfg, uint32_t nowMs);
    void updateRhineWiz2(const DeviceSettings& cfg, uint32_t nowMs, int dir);
    NextPreview getNextPreview(const DeviceSettings& cfg) const;
    void queueToast(const char* msg);
    void updateRollingDigits(uint32_t nowMs);
    void updateWizardDigits(uint8_t val, uint32_t nowMs);

    void drawHourglass(GfxCanvas& gfx, int cx, int cy, int halfW, int halfH,
                       float prog01, uint32_t nowMs, bool withRing) const;
    void renderLoneTrail(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);
    void renderPresetDeck(GfxCanvas& gfx, const DeviceSettings& cfg, float dt);
    void renderWizard(GfxCanvas& gfx, const DeviceSettings& cfg, uint32_t nowMs);
    void renderMainTimer(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);

    UiState uiState_ = UiState::PRESET_DECK;
    Phase phase_ = Phase::FOCUS;
    uint8_t roundIdx_ = 1;
    bool inWarmup_ = false;      // True during WARMUP 15/3 rounds prior to 25/5 graduation
    bool paused_ = false;
    bool ready_ = false;       // FW-09: first entry waits in READY state until OK / WebUI start
    bool waitingConfirm_ = false;
    bool sessionPrimed_ = false;

    uint32_t totalSec_ = 25 * 60;
    float remainSec_ = 25.0f * 60.0f;
    uint32_t lastTickMs_ = 0;
    uint32_t lastRenderMs_ = 0;
    uint32_t phaseFlashUntilMs_ = 0;

    // 180-deg hourglass flip animation on phase change
    float flipAnim_ = 0.0f;

    // Preset deck & custom wizard UI state
    uint8_t selTab_ = 0;
    uint8_t wiz2Sub_ = 0; // 0=short, 1=long, 2=rounds
    AstraEase tabX_{};
    AstraEase tabW_{};

    // Smooth-rolling Reboot93 dot-matrix digits (MM:SS + wizard)
    uint8_t dOld_[4]{2, 5, 0, 0};
    uint8_t dCur_[4]{2, 5, 0, 0};
    uint32_t dStartMs_[4]{0, 0, 0, 0};
    uint8_t wizOld_[2]{2, 5};
    uint8_t wizCur_[2]{2, 5};
    uint32_t wizStartMs_[2]{0, 0};
    // FW-22 Rhine RL-04/RL-05A/RL-05B motion state
    uint8_t  wiz1Old_[2]{2, 5};
    uint8_t  wiz1Cur_[2]{2, 5};
    uint32_t wiz1StartMs_[2]{0, 0};
    int8_t   wiz1Dir_ = 1;
    float    wiz1RulerPos_ = 0.0f;
    float    wiz1RulerFrom_ = 0.0f;
    float    wiz1RulerTo_ = 0.0f;
    uint32_t wiz1RulerStartMs_ = 0;
    bool     wiz1RulerPrimed_ = false;
    uint8_t  wiz1RulerLastVal_ = 255;
    uint8_t  wiz2Old_[3][2]{};
    uint8_t  wiz2Cur_[3][2]{};
    uint32_t wiz2StartMs_[3][2]{};
    int8_t   wiz2Dir_[3]{1, 1, 1};
    bool     wiz2RollPrimed_ = false;
    uint8_t  rhineRoundOld_[2]{0, 1};
    uint8_t  rhineRoundCur_[2]{0, 1};
    uint32_t rhineRoundStartMs_[2]{0, 0};
    uint8_t  rhineRoundLastSeen_ = 255;
    bool     rhineRoundPrimed_ = false;
    // FW-33: 60FPS Worm liquid indicator state (wizard 2-step + Rhine main rounds)
    uint8_t  wormWizPrev_ = 255;
    uint8_t  wormWizFrom_ = 0;
    uint32_t wormWizStartMs_ = 0;
    uint8_t  wormRndPrev_ = 255;
    uint8_t  wormRndFrom_ = 0;
    uint32_t wormRndStartMs_ = 0;

    // Damped IMU sand slosh physics + 12 loose grains
    float sandAngle_ = 0.0f;
    float sandVel_ = 0.0f;
    float shakeEnergy_ = 0.0f;
    float grainU_[12]{};
    float grainV_[12]{};

    // Cross-module notifications for main.cpp
    char pendingToast_[48]{};
    bool hasPendingToast_ = false;
    bool settingsDirty_ = false;
    bool phaseDoneEvent_ = false;
    uint32_t morphStartMs_ = 0;   // FW-05 ring->8-lobe scallop morph start (start/pause/phase done)
    uint16_t completedFocusMin_ = 0;
};
