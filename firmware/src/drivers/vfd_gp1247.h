#pragma once
#include <Arduino.h>
#include <SPI.h>
#include <stdint.h>
#include "board_pins.h"

// ============================================================================
// Futaba GP1247AI VFD driver (253x63, SPI2, 180-degree software rotation).
//
// FW-02 real hardware implementation, per Futaba_GP1247AI_Specification-v3
// (pp.7-17):
//   - SPI2 (FSPI) 4 MHz (<= 4.167 MHz), LSBFIRST, SPI_MODE0, software CS (IO10)
//   - Hardware reset (IO9) + 0xAA software reset (+15 ms) + full init table
//   - 0xA0 10-bit dimming (0..500 hard cap), 0x55 GRAM clear (+20 ms)
//   - 0xF0 GRAM write to back page (Y=0 / Y=64), 0xC0 atomic display offset swap
//   - 0x08,0x03 frame-sync INT on IO13 (rising edge, IRAM ISR) + 25 ms fallback
//   - Dual-pin protection: IO14 filament / IO15 HV sequenced power-on / off
//   - Damped brightness engine (manual tau 100 ms / auto tau 1800 ms)
//   - 180-degree software rotation: fb[band][x] (MSB=top) -> column bytes
//     (bit0=physical top), verified by 4 corner pixels.
// ============================================================================
class VfdGp1247 {
public:
    static constexpr int WIDTH = BoardPins::VFD_WIDTH;       // 253
    static constexpr int HEIGHT = BoardPins::VFD_HEIGHT;     // 63
    static constexpr int BANDS = BoardPins::VFD_BANDS;       // 8
    static constexpr int FB_SIZE = BoardPins::VFD_FB_BYTES;  // 2024 B (8 x 253)
    static constexpr uint16_t BRIGHTNESS_MAX = 500;

    // Timing constraints (Futaba GP1247AI spec v3, pp.7-17)
    static constexpr uint32_t SPI_HZ = 4000000UL;          // <= 4.167 MHz
    static constexpr uint16_t RESET_LOW_MS = 1;            // >= 100 us
    static constexpr uint16_t RESET_RECOVER_MS = 2;        // >= 1 ms
    static constexpr uint16_t SW_RESET_DELAY_MS = 15;      // >= 10 ms after 0xAA
    static constexpr uint16_t CLEAR_DELAY_MS = 20;         // >= 10 ms after 0x55
    static constexpr uint16_t FIL_PREHEAT_MS = 160;        // >= 150 ms
    static constexpr uint16_t HV_SETTLE_MS = 25;           // >= 20 ms
    static constexpr uint16_t HV_DISCHARGE_MS = 90;        // >= 80 ms
    static constexpr uint32_t INT_TIMEOUT_US = 25000UL;    // 25 ms INT fallback
    static constexpr uint16_t MANUAL_TAU_MS = 100;
    static constexpr uint16_t AUTO_TAU_MS = 1800;

    // Safe pin/SPI/ISR init; leaves the panel unpowered (powered_ = false).
    bool begin();

    // Safe dual-pin power sequencing:
    //   powerOn(): IO15=LOW, 0xA0=0 -> IO14=HIGH -> >=150ms preheat -> IO15=HIGH
    //              -> >=20ms -> exit standby 0x6D -> hardwareInit() -> powered_=true
    //   powerOff(): fade 0xA0 to 0 -> 0x80,0x10 + 0x61 -> IO15=LOW -> >=80ms
    //               -> IO14=LOW -> powered_=false
    bool powerOn();
    void powerOff();
    void setPower(bool on);
    bool isPowered() const { return powered_; }

    void hardwareInit();
    void clearScreen();

    // Damped brightness: target 0..500 (hard cap 500), current returned by brightness().
    void setBrightness(uint16_t level0to500);
    void setBrightnessTau(uint16_t tauMs);
    uint16_t brightnessTau() const { return tauMs_; }
    void setBrightnessImmediate(uint16_t level0to500);
    void updateBrightness(uint32_t nowMs);
    uint16_t brightness() const;
    uint16_t targetBrightness() const { return targetBrightness_; }

    // Legacy tube-FX 1..8 step pulse (mapped to 0..500 immediate 0xA0 write).
    void sendRawBrightness(uint8_t level1to8);
    void sendRawDisplayGate(bool on);

    // Hardware inversion (0x80,0x01) / reserved 4-level BAM lab switch / FW-35 true 4-level BAM grayscale.
    void setInvert(bool on);
    bool invert() const { return invert_; }
    void setBamLabMode(bool on) { bamLabMode_ = on; }
    bool bamLabMode() const { return bamLabMode_; }
    void setGrayMode(bool on);
    bool grayMode() const { return grayMode_; }
    bool isGrayActive() const { return grayActive_; }
    float bamHz() const { return bamHz_; }

    // Back-buffer in native band layout: fb[band 0..7][x 0..252], MSB = top.
    uint8_t (&framebuffer())[BANDS][WIDTH] { return fb_; }
    const uint8_t (&framebuffer() const)[BANDS][WIDTH] { return fb_; }
    // FW-35: LSB bitplane (weight 1/3) for true 4-level hardware grayscale via dual-page 0xC0 flipping.
    uint8_t (&framebufferLsb())[BANDS][WIDTH] { return fbLsb_; }
    const uint8_t (&framebufferLsb() const)[BANDS][WIDTH] { return fbLsb_; }
    void invalidate() { forceFull_ = true; }

    // Writes the full 180-degree rotated frame to the back page, waits for the
    // frame-sync INT (25 ms timeout), then swaps pages with 0xC0.
    uint32_t present(uint8_t mergeGap = 16);

    // Cooperative hooks invoked while waiting for INT / in present().
    void setPumpCallback(void (*cb)(void)) { pumpCb_ = cb; }
    void setFastTickCallback(void (*cb)(void)) { fastTickCb_ = cb; }

    // Legacy early-boot helper.
    void writeHardwareText(const char* text, uint16_t x, uint8_t yBand, bool doubleSize = false, bool inverse = false);

    // Thread-safe copy of last committed frame for WebUI live mirror.
    void copyCommittedFrame(uint8_t out[FB_SIZE], uint32_t* seqOut = nullptr) const;
    // FW-36: thread-safe dual-plane copy (MSB + LSB) for 2-bit true grayscale mirror (VM_FLAG_GRAY2).
    void copyCommittedPlanes(uint8_t outMsb[FB_SIZE], uint8_t outLsb[FB_SIZE],
                             uint32_t* seqOut = nullptr, bool* grayOut = nullptr) const;
    uint32_t frameSeq() const { return frameSeq_; }

    // Telemetry
    float measuredFps() const { return fps_; }
    uint32_t avgBytesPerFrame() const { return avgBytes_; }
    uint32_t lastFrameUs() const { return lastFrameUs_; }
    float intFps() const { return intHz_; }
    uint32_t intEdgeCount() const;
    uint32_t intRejectedCount() const;
    bool intNoiseDetected() const { return intNoise_; }
    uint32_t intTimeoutCount() const { return intTimeouts_; }
    uint32_t lastBuildUs() const { return lastBuildUs_; }

    // Pure 180-degree rotation helper (unit-testable): returns the 8 GRAM
    // column bytes for physical column physX (out[0] = physical rows 0..7,
    // bit0 = physical top). Mapping: logical (lx,ly) -> physical (252-lx, 62-ly).
    static void flipColumn180(const uint8_t fb[BANDS][WIDTH], uint16_t physX, uint8_t out[8]);

private:
    void maybeFastTick();
    void sendBytes(const uint8_t* data, size_t len);
    void writeBrightnessNow(uint16_t value);
    void buildFrameTx(uint8_t backPageY);
    void buildPlaneTx(const uint8_t src[BANDS][WIDTH], uint8_t dst[4 + FB_SIZE], uint8_t pageY);
    void updateIntHz(uint32_t nowMs);
    static void bamTaskTrampoline(void* arg);
    void bamTaskLoop();

    SPIClass spi_{FSPI};
    SPISettings spiSettings_{SPI_HZ, LSBFIRST, SPI_MODE0};

    uint8_t fb_[BANDS][WIDTH]{};
    uint8_t prev_[BANDS][WIDTH]{};
    uint8_t fbLsb_[BANDS][WIDTH]{};   // FW-35: LSB plane (Bank A Y=0, weight 1/3)
    uint8_t prevLsb_[BANDS][WIDTH]{};
    uint8_t tx_[4 + FB_SIZE]{};       // MSB / 1-bit TX buffer (0xF0 + 2024 B)
    uint8_t txLsb_[4 + FB_SIZE]{};    // LSB TX buffer (0xF0 + 2024 B)
    uint8_t tmpMsb_[4 + FB_SIZE]{};   // Staging buffer (moved off 8KB loopTask stack)
    uint8_t tmpLsb_[4 + FB_SIZE]{};
    mutable portMUX_TYPE fbMux_ = portMUX_INITIALIZER_UNLOCKED;

    bool forceFull_ = true;
    bool powered_ = false;
    bool invert_ = false;
    bool bamLabMode_ = false;
    bool grayMode_ = true;
    volatile bool grayActive_ = false;
    volatile bool pendingMsb_ = false;
    volatile bool pendingLsb_ = false;
    volatile bool bamTaskInSpi_ = false;
    uint8_t bamSlot_ = 0;             // 0: Bank A (LSB), 1/2: Bank B (MSB)
    uint32_t bamWindowStartMs_ = 0;
    uint32_t bamFrames_ = 0;
    volatile float bamHz_ = 0.0f;
    TaskHandle_t bamTaskHandle_ = nullptr;
    uint8_t curPageY_ = 0;        // currently displayed GRAM page (0 or 64)
    uint16_t lastSentBri_ = 0xFFFF; // last 0xA0 value written (0..500)
    bool rawGate_ = true;
    bool inPresent_ = false; // FW-13 P0 re-entrancy guard for present()

    uint16_t targetBrightness_ = 0;
    float curBright_ = 0.0f;
    uint16_t tauMs_ = MANUAL_TAU_MS;
    uint32_t lastDampMs_ = 0;

    uint32_t frameSeq_ = 0;

    void (*pumpCb_)(void) = nullptr;
    void (*fastTickCb_)(void) = nullptr;
    uint32_t lastFastTickMs_ = 0;

    uint32_t statWindowStartMs_ = 0;
    uint32_t statFrames_ = 0;
    uint32_t statBytes_ = 0;
    float fps_ = 0.0f;
    uint32_t avgBytes_ = 0;
    uint32_t lastFrameUs_ = 0;
    uint32_t lastBuildUs_ = 0;

    // Frame-sync INT telemetry
    uint32_t intEdgesAtWindow_ = 0;
    uint32_t intRejectedAtWindow_ = 0;
    uint32_t intHzStartMs_ = 0;
    float intHz_ = 0.0f;
    bool intNoise_ = false;
    bool intDetached_ = false;
    uint32_t intNextProbeMs_ = 0;
    uint32_t intTimeouts_ = 0;
    uint8_t intConsecTimeouts_ = 0;   // FW-03: >=5 -> headless no-panel mode (skip 25ms wait)
    uint32_t intLastEdgeSeen_ = 0;    // last INT edge count observed
    bool intVerifiedHigh_ = false;    // #FW-41: persist verified >=120Hz INT across sleep/wake
    float lastVerifiedIntHz_ = 0.0f;
};
