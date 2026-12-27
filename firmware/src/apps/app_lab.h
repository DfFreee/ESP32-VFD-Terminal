#pragma once
#include <stdint.h>
#include "apps/app_base.h"
#include "drivers/buzzer.h"

// ============================================================================
// FW-05/FW-20 MODULES pages (independent AppIds entered from Astra > 扩展模块 menu)
//   AppLab3d    : 60 FPS rotating 3D wireframe cube + fps/INT + BAM lab state
//   AppMusicBox : 6 built-in 8-bit tunes preview (wheel select, OK play/pause)
//   AppLabGame  : 253x63 wide Breakout mini-game with buzzer SFX
// ============================================================================
class AppLab3d : public AppBase {
public:
    AppId id() const override { return AppId::LAB3D; }
    uint32_t targetFrameMs() const override { return 16; }   // 60 FPS

    void onEnter(const SensorSnapshot& snap, const DeviceSettings& cfg) override;
    bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) override;
    void render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) override;
    uint8_t getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                         WakeZone* outZones, uint8_t maxZones) const override;

private:
    uint8_t speedLevel_ = 1;   // 0=slow, 1=normal, 2=fast
};

class AppMusicBox : public AppBase {
public:
    explicit AppMusicBox(Buzzer& buzzer) : buzzer_(buzzer) {}
    AppId id() const override { return AppId::MUSICBOX; }
    uint32_t targetFrameMs() const override { return 16; }   // FW-26: 60 FPS

    void onEnter(const SensorSnapshot& snap, const DeviceSettings& cfg) override;
    void onExit() override;
    bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) override;
    void render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) override;
    uint8_t getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                         WakeZone* outZones, uint8_t maxZones) const override;
    uint8_t tune() const { return tuneIdx_; }

private:
    Buzzer& buzzer_;
    uint8_t tuneIdx_ = 0;
    bool playing_ = false;
    uint32_t startedMs_ = 0;
};

class AppLabGame : public AppBase {
public:
    explicit AppLabGame(Buzzer& buzzer) : buzzer_(buzzer) {}
    AppId id() const override { return AppId::LABGAME; }
    uint32_t targetFrameMs() const override { return 16; }   // FW-26: 60 FPS

    void onEnter(const SensorSnapshot& snap, const DeviceSettings& cfg) override;
    bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) override;
    void render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) override;
    uint8_t getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                         WakeZone* outZones, uint8_t maxZones) const override;

private:
    void resetGame();
    void stepPhysics(uint32_t nowMs);
    bool brickSolid(int row, int col) const;

    Buzzer& buzzer_;
    uint8_t bricks_[3][12]{};
    float paddleX_ = 100.0f;
    float ballX_ = 126.0f;
    float ballY_ = 46.0f;
    float vx_ = 95.0f;
    float vy_ = -85.0f;
    uint32_t lastMs_ = 0;
    uint16_t score_ = 0;
    bool launched_ = false;
    bool gameOver_ = false;
    bool cleared_ = false;
};
