#include "drivers/input_wheel.h"
#include "board_pins.h"
#include <math.h>

void InputController::begin() {
    btnLeft_.pin  = BoardPins::WHEEL_LEFT;
    btnOk_.pin    = BoardPins::WHEEL_OK;
    btnRight_.pin = BoardPins::WHEEL_RIGHT;

    // External 10k + 100nF hardware RC pull-ups exist; INPUT_PULLUP is safe & clean
    pinMode(btnLeft_.pin, INPUT_PULLUP);
    pinMode(btnOk_.pin, INPUT_PULLUP);
    pinMode(btnRight_.pin, INPUT_PULLUP);

    // ADC1_CH0 (GPIO1) for LDR1 (GL5528)
    analogReadResolution(12);
    analogSetPinAttenuation(BoardPins::ADC_LDR, ADC_11db);
}

bool InputController::updateBtn(DebouncedBtn& b, uint32_t nowMs, bool& justPressed, bool& justReleased) {
    justPressed = false;
    justReleased = false;
    const bool rawPressed = (digitalRead(b.pin) == LOW); // SW3 active LOW
    if (rawPressed != b.lastRaw) {
        b.lastRaw = rawPressed;
        b.changeMs = nowMs;
    }
    if ((nowMs - b.changeMs) >= 22 && rawPressed != b.stablePressed) {
        b.stablePressed = rawPressed;
        if (rawPressed) justPressed = true;
        else justReleased = true;
    }
    return b.stablePressed;
}

WheelEvent InputController::pollWheel(uint32_t nowMs, bool swapLR) {
    bool lp = false, lr = false;
    bool rp = false, rr = false;
    bool op = false, orl = false;

    const bool leftDown  = updateBtn(btnLeft_,  nowMs, lp, lr);
    const bool rightDown = updateBtn(btnRight_, nowMs, rp, rr);
    const bool okDown    = updateBtn(btnOk_,    nowMs, op, orl);

    auto mapLR = [swapLR](WheelEvent ev) -> WheelEvent {
        if (!swapLR) return ev;
        if (ev == WheelEvent::LEFT)       return WheelEvent::RIGHT;
        if (ev == WheelEvent::RIGHT)      return WheelEvent::LEFT;
        if (ev == WheelEvent::LEFT_LONG)  return WheelEvent::RIGHT_LONG;
        if (ev == WheelEvent::RIGHT_LONG) return WheelEvent::LEFT_LONG;
        return ev;
    };

    // Record press timestamps before any early return so simultaneous edges never drop state
    if (lp) {
        leftPressStartMs_ = nowMs;
        leftLongFired_ = false;
        okPendingSingle_ = false;
    }
    if (rp) {
        rightPressStartMs_ = nowMs;
        rightLongFired_ = false;
        okPendingSingle_ = false;
    }
    if (op) {
        okPressStartMs_ = nowMs;
        okLongFired_ = false;
    }

    // 550 ms hold detection for global media track skip (fires ONCE immediately, locks out release)
    if (leftDown && !leftLongFired_ && (nowMs - leftPressStartMs_) >= 550UL) {
        leftLongFired_ = true;
        okPendingSingle_ = false;
        return mapLR(WheelEvent::LEFT_LONG);
    }
    if (rightDown && !rightLongFired_ && (nowMs - rightPressStartMs_) >= 550UL) {
        rightLongFired_ = true;
        okPendingSingle_ = false;
        return mapLR(WheelEvent::RIGHT_LONG);
    }

    // Short LEFT / RIGHT fire cleanly on release (< 550 ms) with zero stray flip after long-press
    if (lr) {
        const bool wasLong = leftLongFired_;
        leftLongFired_ = false;
        if (!wasLong) {
            okPendingSingle_ = false;
            return mapLR(((nowMs - leftPressStartMs_) >= 550UL) ? WheelEvent::LEFT_LONG : WheelEvent::LEFT);
        }
    }
    if (rr) {
        const bool wasLong = rightLongFired_;
        rightLongFired_ = false;
        if (!wasLong) {
            okPendingSingle_ = false;
            return mapLR(((nowMs - rightPressStartMs_) >= 550UL) ? WheelEvent::RIGHT_LONG : WheelEvent::RIGHT);
        }
    }

    if (okDown && !okLongFired_ && (nowMs - okPressStartMs_) >= 650UL) {
        okLongFired_ = true;
        okPendingSingle_ = false;
        return WheelEvent::OK_LONG;
    }

    if (orl) {
        if (!okLongFired_) {
            if (okPendingSingle_ && (nowMs - okFirstReleaseMs_) <= 320UL) {
                okPendingSingle_ = false;
                return WheelEvent::OK_DOUBLE;
            }
            okPendingSingle_ = true;
            okFirstReleaseMs_ = nowMs;
        }
    }

    if (okPendingSingle_ && (nowMs - okFirstReleaseMs_) > 320UL) {
        okPendingSingle_ = false;
        return WheelEvent::OK_SHORT;
    }

    return WheelEvent::NONE;
}

void InputController::pollLightSensor(SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    if ((nowMs - ldrLastMs_) < 200) return; // 5 Hz
    ldrLastMs_ = nowMs;

    // 5-sample median filter on ESP32 calibrated millivolts (GL5528 divider:
    // +3V3 -- R36 10k -- IO1(ADC) -- GL5528 -- GND; bright = LOW voltage).
    float s0 = static_cast<float>(analogReadMilliVolts(BoardPins::ADC_LDR));
    float s1 = static_cast<float>(analogReadMilliVolts(BoardPins::ADC_LDR));
    float s2 = static_cast<float>(analogReadMilliVolts(BoardPins::ADC_LDR));
    float s3 = static_cast<float>(analogReadMilliVolts(BoardPins::ADC_LDR));
    float s4 = static_cast<float>(analogReadMilliVolts(BoardPins::ADC_LDR));
    float s[5] = {s0, s1, s2, s3, s4};
    for (int i = 1; i < 5; ++i) {           // tiny insertion sort (zero heap)
        const float key = s[i];
        int j = i - 1;
        while (j >= 0 && s[j] > key) {
            s[j + 1] = s[j];
            --j;
        }
        s[j + 1] = key;
    }
    const float mv = s[2];
    snap.ldrMilliVolts = static_cast<uint16_t>(mv + 0.5f);

    // GL5528 physics: R10 = 15 kOhm @ 10 lux, gamma = 0.6.
    //   R_ldr = 10k * V / max(3300 - V, 10)
    //   Lux   = 10 * (15000 / R_ldr)^(1/0.6)
    //   norm  = log10(clamp(Lux,1..500)) / log10(500) -> [autoMinBright..autoMaxBright]
    const float v = fmaxf(0.0f, fminf(3300.0f, mv));
    float rLdr = 10000.0f * v / fmaxf(3300.0f - v, 10.0f);
    if (rLdr < 10.0f) rLdr = 10.0f;
    float lux = 10.0f * powf(15000.0f / rLdr, 1.0f / 0.6f);
    lux = fmaxf(1.0f, fminf(500.0f, lux));
    snap.ldrLux = lux;

    float norm = log10f(lux) / log10f(500.0f);
    norm = fmaxf(0.0f, fminf(1.0f, norm));

    uint16_t lo = cfg.autoMinBright;
    uint16_t hi = cfg.autoMaxBright;
    if (lo > 500) lo = 500;
    if (hi > 500) hi = 500;
    if (lo > hi) {
        const uint16_t t = lo;
        lo = hi;
        hi = t;
    }
    const uint16_t target = static_cast<uint16_t>(
        lroundf(static_cast<float>(lo) + norm * static_cast<float>(hi - lo)));
    const uint16_t clamped = (target < lo) ? lo : ((target > hi) ? hi : target);

    // +/-4 deadband on target changes prevents flicker from passing shadows.
    if (!autoTargetPrimed_) {
        lastAutoTarget_ = clamped;
        autoTargetPrimed_ = true;
    } else if (abs(static_cast<int>(clamped) - static_cast<int>(lastAutoTarget_)) >= 4) {
        lastAutoTarget_ = clamped;
    } else if (lastAutoTarget_ < lo) {
        lastAutoTarget_ = lo;
    } else if (lastAutoTarget_ > hi) {
        lastAutoTarget_ = hi;
    }

    snap.autoBrightTarget = lastAutoTarget_;
    // Legacy compatibility mirror for old WebUI / UI code.
    snap.recommendedBrightness = static_cast<uint8_t>(
        constrain((static_cast<int>(lastAutoTarget_) * 8 + 250) / 500, 1, 8));
}
