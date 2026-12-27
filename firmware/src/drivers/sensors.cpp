#include "drivers/sensors.h"
#include "board_pins.h"
#include <math.h>
#include <sys/time.h>

bool SensorHub::begin(SensorSnapshot& snap) {
    // Locked to 100 kHz per NGSpice simulation (5x rise-time margin with 4.7k pullups)
    Wire.begin(BoardPins::I2C_SDA, BoardPins::I2C_SCL, BoardPins::I2C_FREQ);
    Wire.setTimeOut(50);

    // V4.0: AHT20 sits behind a 330R + 10uF RC filtered 3.3V rail -> wait >=40 ms before I2C probe.
    delay(50);

    ahtPresent_ = initAht20();
    // V3.8.30-R3: initAht20() kicks a measurement, so the first real sample lands
    // ~85 ms into the main loop. Until then ahtOk stays false -> UI shows N/A
    // instead of the 24.0 C / 45 % struct defaults.
    snap.ahtOk = false;

    rtcPresent_ = initRtc(snap);
    snap.rtcOk = rtcPresent_;

    if (rtcPresent_ && !snap.rtcPowerLost) {
        readRtcToSystemClock(snap);
    }

    return ahtPresent_ || rtcPresent_;
}

bool SensorHub::i2cReadRegs(uint8_t addr, uint8_t reg, uint8_t* buf, size_t len) {
    Wire.beginTransmission(addr);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;
    const size_t got = Wire.requestFrom(addr, static_cast<uint8_t>(len));
    if (got != len) return false;
    for (size_t i = 0; i < len; ++i) buf[i] = Wire.read();
    return true;
}

bool SensorHub::i2cWriteReg(uint8_t addr, uint8_t reg, uint8_t val) {
    Wire.beginTransmission(addr);
    Wire.write(reg);
    Wire.write(val);
    return Wire.endTransmission(true) == 0;
}

// ============================================================================
// U6: AHT20 (0x38) — Non-blocking Temp/Humidity driver with CRC-8
// ============================================================================
uint8_t SensorHub::crc8Aht20(const uint8_t* data, size_t len) {
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x31) : static_cast<uint8_t>(crc << 1);
        }
    }
    return crc;
}

// V3.8.30-R3: raw 0x71 status byte (bit7 = BUSY, bit3 = CALIBRATED).
bool SensorHub::ahtReadStatus(uint8_t& outStatus) {
    outStatus = 0xFF;
    Wire.beginTransmission(BoardPins::ADDR_AHT20);
    Wire.write(0x71);
    if (Wire.endTransmission() != 0) return false;                  // NACK
    if (Wire.requestFrom(BoardPins::ADDR_AHT20, static_cast<uint8_t>(1)) != 1) return false;
    outStatus = Wire.read();
    return (outStatus != 0xFF);
}

// V3.8.30-R3: hardened power-on probe.
//   esptool's soft reset does NOT cut the AHT20 3.3 V rail, so a reset that lands
//   mid-conversion (busy bit) or after a truncated I2C transaction used to fail the
//   very first probe forever. We now retry up to 3x, issuing the 0xBA soft reset
//   before every re-probe and the 0xBE/0x08/0x00 calibration command when needed.
bool SensorHub::initAht20() {
    delay(40); // AHT20 power-up settle time

    for (uint8_t attempt = 0; attempt < 3; ++attempt) {
        if (attempt > 0) delay(25);

        uint8_t status = 0xFF;
        bool ok = ahtReadStatus(status);

        // NACK / busy / not calibrated -> soft reset first, then probe again.
        if (!ok || (status & 0x80) != 0 || (status & 0x08) == 0) {
            Wire.beginTransmission(BoardPins::ADDR_AHT20);
            Wire.write(0xBA);                                        // soft reset
            if (Wire.endTransmission() != 0) continue;                // still NACK
            delay(25);
            ok = ahtReadStatus(status);
        }
        if (!ok) continue;

        if ((status & 0x08) == 0) {
            Wire.beginTransmission(BoardPins::ADDR_AHT20);
            Wire.write(0xBE);
            Wire.write(0x08);
            Wire.write(0x00);                                        // init/calibrate
            if (Wire.endTransmission() != 0) continue;
            delay(15);
            ok = ahtReadStatus(status);
            if (!ok || (status & 0x08) == 0) continue;
        }

        // Ready: kick the first measurement immediately so the main loop gets a real
        // sample ~85 ms later instead of waiting for the next 2 s poll slot.
        ahtMeasuring_ = false;
        ahtTimerMs_ = 0;
        ahtFailStreak_ = 0;
        ahtRecStage_ = AhtRecoverStage::IDLE;
        ahtRetryMs_ = 0;
        Wire.beginTransmission(BoardPins::ADDR_AHT20);
        Wire.write(0xAC);
        Wire.write(0x33);
        Wire.write(0x00);
        if (Wire.endTransmission() == 0) {
            ahtMeasuring_ = true;
            ahtTimerMs_ = millis();
        }
        return true;
    }
    return false;
}

// V3.8.31 (NVS v14): Magnus-Tetens saturation vapour pressure [hPa].
float SensorHub::magnusEs(float tC) {
    return 6.112f * expf((17.62f * tC) / (243.12f + tC));
}

// Recompute the compensated temperature / humidity from the raw AHT20 readings.
//   delta = fixed offset - k_soc * LP(SoC - rawT) - k_vfd * LP(brightness)
//   RH  = rawRH * Es(rawT) / Es(calT)   (constant absolute humidity, Magnus-Tetens)
void SensorHub::applyAhtCalibration(SensorSnapshot& snap, const DeviceSettings& cfg) const {
    if (!snap.ahtOk) return;
    const float rawT = snap.rawTempC;
    const float rawH = snap.rawHumidityPct;

    if (cfg.ahtAutoComp == 0) {
        snap.ahtCompDeltaC = 0.0f;
        snap.tempC = rawT;
        snap.humidityPct = rawH;
        return;
    }

    float delta = static_cast<float>(cfg.ahtTempOffDeci) * 0.1f;
    if (cfg.ahtSocKPermille > 0 && snap.socTempC > 1.0f) {
        delta -= (static_cast<float>(cfg.ahtSocKPermille) * 0.001f) * ahtThermalSocDelta_;
    }
    if (cfg.ahtBriKCent > 0) {
        // FW-02 review fix: ahtBriKCent is calibrated per legacy 1..8 brightness
        // step; normalize the 0..500 currentBrightness (factor 8/500) so the
        // dynamic VFD self-heating term is not amplified 62.5x.
        const float brightSteps8 = ahtThermalBri_ * (8.0f / 500.0f);
        delta -= (static_cast<float>(cfg.ahtBriKCent) * 0.01f) * brightSteps8;
    }

    const float calT = rawT + delta;
    float calRh = rawH;
    if (fabsf(calT - rawT) > 0.02f) {
        const float esCal = magnusEs(calT);
        if (esCal > 1.0f) {                       // guards the 243.12 K pole + NaN
            const float esRaw = magnusEs(rawT);
            calRh = rawH * (esRaw / esCal);
        }
    }
    calRh += static_cast<float>(cfg.ahtRhOffPct);
    if (calRh < 0.0f)   calRh = 0.0f;
    if (calRh > 100.0f) calRh = 100.0f;

    snap.ahtCompDeltaC = delta;
    snap.tempC = calT;
    snap.humidityPct = calRh;
}

void SensorHub::pollAht20(SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    // Hand the sensor over to the (non-blocking) recovery flow and go dark cleanly.
    auto scheduleRecovery = [&]() {
        Serial.println("[AHT20] Consecutive read failures -> scheduling soft-reset recovery");
        snap.ahtOk = false;
        ahtPresent_ = false;
        ahtMeasuring_ = false;
        ahtRecStage_ = AhtRecoverStage::IDLE;
        ahtRetryMs_ = nowMs;
    };
    auto markOnline = [&]() {
        ahtPresent_ = true;
        ahtRecStage_ = AhtRecoverStage::IDLE;
        ahtMeasuring_ = false;
        ahtTimerMs_ = 0;
        ahtFailStreak_ = 0;
        ahtRetryMs_ = 0;
        Serial.println("[AHT20] Recovered online!");
    };

    // ==================================================================
    // A) Not online -> non-blocking soft-reset / calibrate recovery loop
    // ==================================================================
    if (!ahtPresent_) {
        switch (ahtRecStage_) {
            case AhtRecoverStage::IDLE: {
                if (ahtRetryMs_ != 0U && (nowMs - ahtRetryMs_) < 5000UL) return;
                Wire.beginTransmission(BoardPins::ADDR_AHT20);
                Wire.write(0xBA);                                  // soft reset
                if (Wire.endTransmission() == 0) {
                    ahtRecStage_ = AhtRecoverStage::WAIT_RESET;
                } else {
                    Serial.println("[AHT20] Soft-reset NACK, retry in 5 s");
                }
                ahtRetryMs_ = nowMs;
                return;
            }
            case AhtRecoverStage::WAIT_RESET: {
                if ((nowMs - ahtRetryMs_) < 25UL) return;
                uint8_t status = 0;
                if (!ahtReadStatus(status)) {
                    ahtRecStage_ = AhtRecoverStage::IDLE;
                    ahtRetryMs_ = nowMs;
                    return;
                }
                if ((status & 0x08) == 0) {
                    Wire.beginTransmission(BoardPins::ADDR_AHT20);
                    Wire.write(0xBE);
                    Wire.write(0x08);
                    Wire.write(0x00);
                    (void)Wire.endTransmission();
                    ahtRecStage_ = AhtRecoverStage::WAIT_CALIB;
                    ahtRetryMs_ = nowMs;
                    return;
                }
                markOnline();
                return;
            }
            case AhtRecoverStage::WAIT_CALIB:
            default: {
                if ((nowMs - ahtRetryMs_) < 20UL) return;
                uint8_t status = 0;
                if (ahtReadStatus(status) && (status & 0x08) != 0) {
                    markOnline();
                } else {
                    ahtRecStage_ = AhtRecoverStage::IDLE;
                    ahtRetryMs_ = nowMs;                           // retry in 5 s
                }
                return;
            }
        }
    }

    // ==================================================================
    // B) Online -> normal 2 s sampling
    // ==================================================================
    if (!ahtMeasuring_) {
        if (ahtTimerMs_ != 0 && (nowMs - ahtTimerMs_) < 2000) return;
        Wire.beginTransmission(BoardPins::ADDR_AHT20);
        Wire.write(0xAC);
        Wire.write(0x33);
        Wire.write(0x00);
        if (Wire.endTransmission() == 0) {
            ahtMeasuring_ = true;
            ahtTimerMs_ = nowMs;
        } else if (++ahtFailStreak_ >= 5) {
            scheduleRecovery();
        }
        return;
    }

    // Wait >= 85 ms for conversion without blocking render loop
    if ((nowMs - ahtTimerMs_) < 85) return;

    bool good = false;
    uint8_t raw[7]{};
    if (Wire.requestFrom(BoardPins::ADDR_AHT20, static_cast<uint8_t>(7)) == 7) {
        for (int i = 0; i < 7; ++i) raw[i] = Wire.read();
        if ((raw[0] & 0x80) == 0 && crc8Aht20(raw, 6) == raw[6]) {
            good = true;
            const uint32_t rawH = (static_cast<uint32_t>(raw[1]) << 12) |
                                  (static_cast<uint32_t>(raw[2]) << 4) |
                                  (static_cast<uint32_t>(raw[3]) >> 4);
            const uint32_t rawT = (static_cast<uint32_t>(raw[3] & 0x0F) << 16) |
                                  (static_cast<uint32_t>(raw[4]) << 8) |
                                  static_cast<uint32_t>(raw[5]);
            snap.rawHumidityPct = (rawH * 100.0f) / 1048576.0f;
            snap.rawTempC = (rawT * 200.0f) / 1048576.0f - 50.0f;
            snap.ahtOk = true;

            // ---- slow thermal-inertia filters (zero heap, first-order low pass) ----
            const uint32_t dtMs = (ahtLastCompMs_ == 0) ? 0U : (nowMs - ahtLastCompMs_);
            ahtLastCompMs_ = nowMs;
            const float tgtBri = snap.displaySleeping ? 0.0f
                                                      : static_cast<float>(snap.currentBrightness);
            const bool socKnown = (snap.socTempC > 1.0f);
            const float tgtSoc = socKnown ? fmaxf(0.0f, snap.socTempC - snap.rawTempC) : 0.0f;

            if (!ahtThermalPrimed_) {
                ahtThermalBri_ = tgtBri;
                ahtThermalPrimed_ = true;
                if (socKnown) {
                    ahtThermalSocDelta_ = tgtSoc;
                    ahtSocPrimed_ = true;
                }
            } else if (dtMs > 0U && dtMs < 60000U) {   // ignore sleep/wake gaps > 1 min
                const float dt = static_cast<float>(dtMs) * 0.001f;
                ahtThermalBri_ += (tgtBri - ahtThermalBri_) * (dt / (120.0f + dt));   // tau 120 s
                if (socKnown) {
                    if (!ahtSocPrimed_) {
                        ahtThermalSocDelta_ = tgtSoc;
                        ahtSocPrimed_ = true;
                    } else {
                        ahtThermalSocDelta_ += (tgtSoc - ahtThermalSocDelta_) * (dt / (30.0f + dt)); // tau 30 s
                    }
                }
            }

            ahtFailStreak_ = 0;
            snap.ahtOk = true;
            applyAhtCalibration(snap, cfg);
        }
    }
    ahtMeasuring_ = false;
    ahtTimerMs_ = nowMs;

    if (!good) {
        if (ahtFailStreak_ < 255) ++ahtFailStreak_;
        if (ahtFailStreak_ >= 5) scheduleRecovery();
    }
}

// ============================================================================
// U8: Epson RX8025T-UB (0x32) — Direct registers 0x00..0x0F (TCXO RTC)
// ============================================================================
bool SensorHub::initRtc(SensorSnapshot& snap) {
    uint8_t flagReg = 0;
    if (!i2cReadRegs(BoardPins::ADDR_RX8025T, 0x0E, &flagReg, 1)) {
        return false;
    }

    // Bit 1 = VLF (Voltage Low / Oscillation Stop flag)
    snap.rtcPowerLost = (flagReg & 0x02) != 0;

    // Extension reg 0x0D: normal operation, timers off
    i2cWriteReg(BoardPins::ADDR_RX8025T, 0x0D, 0x00);
    // Control reg 0x0F: CSEL1:0 = 01 (2.0s TCXO temp-comp interval), interrupts off
    i2cWriteReg(BoardPins::ADDR_RX8025T, 0x0F, 0x40);
    // FW-13 P2: keep VLF flag latched until writeRtcFromTm() writes a valid time (never clear early)
    return readRtcRaw(snap);
}

bool SensorHub::readRtcRaw(SensorSnapshot& snap) {
    uint8_t buf[7]{};
    if (!i2cReadRegs(BoardPins::ADDR_RX8025T, 0x00, buf, 7)) return false;

    snap.second = bcd2dec(buf[0] & 0x7F);
    snap.minute = bcd2dec(buf[1] & 0x7F);
    snap.hour   = bcd2dec(buf[2] & 0x3F);

    // RX8025T weekday reg (0x03) is 1-hot bitmask (bit0=Sun .. bit6=Sat)
    uint8_t wk = buf[3] & 0x7F;
    uint8_t dow = 0;
    for (uint8_t i = 0; i < 7; ++i) {
        if (wk & (1u << i)) { dow = i; break; }
    }
    snap.weekday = dow;

    snap.day    = bcd2dec(buf[4] & 0x3F);
    snap.month  = bcd2dec(buf[5] & 0x1F);
    snap.year   = 2000 + bcd2dec(buf[6]);
    return true;
}

bool SensorHub::writeRtcFromTm(const struct tm& t, SensorSnapshot& snap) {
    if (!rtcPresent_) return false;
    const uint8_t yr = (t.tm_year >= 100) ? static_cast<uint8_t>((t.tm_year - 100) % 100) : 26;
    const uint8_t wkBit = static_cast<uint8_t>(1u << (t.tm_wday % 7));

    Wire.beginTransmission(BoardPins::ADDR_RX8025T);
    Wire.write(0x00);
    Wire.write(dec2bcd(static_cast<uint8_t>(t.tm_sec)));
    Wire.write(dec2bcd(static_cast<uint8_t>(t.tm_min)));
    Wire.write(dec2bcd(static_cast<uint8_t>(t.tm_hour)));
    Wire.write(wkBit);
    Wire.write(dec2bcd(static_cast<uint8_t>(t.tm_mday)));
    Wire.write(dec2bcd(static_cast<uint8_t>(t.tm_mon + 1)));
    Wire.write(dec2bcd(yr));
    if (Wire.endTransmission(true) != 0) return false;

    i2cWriteReg(BoardPins::ADDR_RX8025T, 0x0E, 0x00); // Clear VLF
    snap.rtcPowerLost = false;
    const bool ok = readRtcRaw(snap);
    if (ok) {
        rtcLastSec_ = snap.second;
        rtcSysSyncMs_ = millis();
    }
    return ok;
}

bool SensorHub::readRtcToSystemClock(SensorSnapshot& snap) {
    if (!rtcPresent_ || snap.rtcPowerLost || !readRtcRaw(snap)) return false;
    if (snap.year < 2024 || snap.month < 1 || snap.month > 12 || snap.day < 1 || snap.day > 31) {
        return false;
    }
    struct tm t{};
    t.tm_year = snap.year - 1900;
    t.tm_mon  = snap.month - 1;
    t.tm_mday = snap.day;
    t.tm_hour = snap.hour;
    t.tm_min  = snap.minute;
    t.tm_sec  = snap.second;
    time_t epoch = mktime(&t);
    if (epoch >= 1704067200L) {
        const time_t sysNow = time(nullptr);
        const long long diff = static_cast<long long>(epoch) - static_cast<long long>(sysNow);
        if (diff <= -1LL || diff >= 1LL) {
            struct timeval tv{epoch, 0};
            settimeofday(&tv, nullptr);
        }
        rtcLastSec_ = snap.second;
        rtcSysSyncMs_ = millis();
    }
    return true;
}

void SensorHub::poll(SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    pollAht20(snap, cfg, nowMs);

    if ((nowMs - rtcLastMs_) >= 250) {
        rtcLastMs_ = nowMs;
        // V3.8.31: keep the onboard +-3.8 ppm RX8025T TCXO as the primary wall-clock
        // even after NTP lock (ESP32-S3 INT_RC + 80/240 MHz sleep DFS drifts ~10 s / 12 h).
        if (rtcPresent_ && !snap.rtcPowerLost && readRtcRaw(snap) && snap.year >= 2024) {
            const bool secTicked = (rtcLastSec_ != 0xFFu) && (snap.second != rtcLastSec_);
            rtcLastSec_ = snap.second;
            // Re-discipline ESP32's internal POSIX clock from RX8025T every 10 min on a
            // fresh second edge so SD logs / weather caches stay aligned without sub-sec jump.
            if (secTicked && (rtcSysSyncMs_ == 0U || (nowMs - rtcSysSyncMs_) >= 600000UL)) {
                struct tm t{};
                t.tm_year = snap.year - 1900;
                t.tm_mon  = snap.month - 1;
                t.tm_mday = snap.day;
                t.tm_hour = snap.hour;
                t.tm_min  = snap.minute;
                t.tm_sec  = snap.second;
                const time_t epoch = mktime(&t);
                if (epoch >= 1704067200L) {
                    const long long diff = static_cast<long long>(epoch) - static_cast<long long>(time(nullptr));
                    if (diff <= -1LL || diff >= 1LL) {
                        struct timeval tv{epoch, 125000};
                        settimeofday(&tv, nullptr);
                    }
                    rtcSysSyncMs_ = nowMs;
                }
            }
        } else {
            time_t now = time(nullptr);
            struct tm lt{};
            localtime_r(&now, &lt);
            if (lt.tm_year + 1900 >= 2024) {
                snap.year    = static_cast<uint16_t>(lt.tm_year + 1900);
                snap.month   = static_cast<uint8_t>(lt.tm_mon + 1);
                snap.day     = static_cast<uint8_t>(lt.tm_mday);
                snap.weekday = static_cast<uint8_t>(lt.tm_wday);
                snap.hour    = static_cast<uint8_t>(lt.tm_hour);
                snap.minute  = static_cast<uint8_t>(lt.tm_min);
                snap.second  = static_cast<uint8_t>(lt.tm_sec);
            } else if (rtcPresent_) {
                readRtcRaw(snap);
            }
        }
    }
}
