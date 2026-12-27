#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <time.h>
#include "app_config.h"

// ============================================================================
// V4.0 FW-01 SensorHub — AHT20 (0x38) + RX8025T (0x32) only.
// The legacy 6-axis gyro/accelerometer (tilt wake, knock gesture,
// sand-hourglass tilt and ocean slosh) has been removed from the hardware
// baseline and from this driver.
// ============================================================================
class SensorHub {
public:
    bool begin(SensorSnapshot& snap);
    void poll(SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);

    // V3.8.30 (NVS v14): AHT20 thermal-drift + Magnus-Tetens RH compensation.
    static float magnusEs(float tC);
    void applyAhtCalibration(SensorSnapshot& snap, const DeviceSettings& cfg) const;

    // Sync RX8025T from POSIX local time (e.g. right after NTP lock)
    bool writeRtcFromTm(const struct tm& t, SensorSnapshot& snap);

    // Read RX8025T and push into ESP32 system clock on boot
    bool readRtcToSystemClock(SensorSnapshot& snap);

private:
    // --- AHT20 (0x38) non-blocking state machine ---
    bool initAht20();
    // V3.8.30-R3: raw 0x71 status probe (bit7 = busy, bit3 = calibrated)
    bool ahtReadStatus(uint8_t& outStatus);
    void pollAht20(SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);
    static uint8_t crc8Aht20(const uint8_t* data, size_t len);

    // --- RX8025T (0x32, direct register map 0x00..0x0F) ---
    bool initRtc(SensorSnapshot& snap);
    bool readRtcRaw(SensorSnapshot& snap);

    // Low-level I2C helpers
    bool i2cReadRegs(uint8_t addr, uint8_t reg, uint8_t* buf, size_t len);
    bool i2cWriteReg(uint8_t addr, uint8_t reg, uint8_t val);

    static uint8_t bcd2dec(uint8_t b) { return static_cast<uint8_t>(((b >> 4) * 10) + (b & 0x0F)); }
    static uint8_t dec2bcd(uint8_t d) { return static_cast<uint8_t>(((d / 10) << 4) | (d % 10)); }

    bool ahtPresent_ = false;
    bool ahtMeasuring_ = false;
    uint32_t ahtTimerMs_ = 0;

    // V3.8.30-R3: non-blocking runtime self-healing for a soft-reset-bruised AHT20
    enum class AhtRecoverStage : uint8_t { IDLE = 0, WAIT_RESET = 1, WAIT_CALIB = 2 };
    AhtRecoverStage ahtRecStage_ = AhtRecoverStage::IDLE;
    uint32_t ahtRetryMs_    = 0;
    uint8_t  ahtFailStreak_ = 0;

    // V3.8.30 (NVS v14): slow thermal-inertia filters feeding the dynamic compensation.
    uint32_t ahtLastCompMs_     = 0;     // dt base for the low-pass filters
    bool     ahtThermalPrimed_  = false; // brightness filter primed
    float    ahtThermalBri_     = 0.0f;  // LP(brightness, tau = 120 s)
    float    ahtThermalSocDelta_= 0.0f;  // LP(max(0, socTemp - rawTemp), tau = 30 s)
    bool     ahtSocPrimed_      = false; // SoC delta filter primed (needs socTempC > 1)

    bool rtcPresent_ = false;
    uint32_t rtcLastMs_ = 0;
    uint32_t rtcSysSyncMs_ = 0;   // V3.8.31: periodic RX8025T -> ESP32 system clock discipline
    uint8_t  rtcLastSec_ = 0xFF;
};
