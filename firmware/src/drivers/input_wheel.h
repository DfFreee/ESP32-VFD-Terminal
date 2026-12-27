#pragma once
#include <Arduino.h>
#include "app_config.h"

enum class WheelEvent : uint8_t {
    NONE = 0,
    LEFT,
    RIGHT,
    OK_SHORT,
    OK_LONG,
    OK_DOUBLE,
    LEFT_LONG,
    RIGHT_LONG
};

class InputController {
public:
    void begin();
    WheelEvent pollWheel(uint32_t nowMs, bool swapLR = false);
    void pollLightSensor(SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);

private:
    struct DebouncedBtn {
        int pin = -1;
        bool stablePressed = false;
        bool lastRaw = false;
        uint32_t changeMs = 0;
    };

    bool updateBtn(DebouncedBtn& b, uint32_t nowMs, bool& justPressed, bool& justReleased);

    DebouncedBtn btnLeft_;
    DebouncedBtn btnOk_;
    DebouncedBtn btnRight_;

    uint32_t leftPressStartMs_ = 0;
    bool leftLongFired_ = false;
    uint32_t rightPressStartMs_ = 0;
    bool rightLongFired_ = false;

    uint32_t okPressStartMs_ = 0;
    bool okLongFired_ = false;
    bool okPendingSingle_ = false;
    uint32_t okFirstReleaseMs_ = 0;

    // LDR1 (GL5528) median filter + 500-level continuous auto target state
    uint32_t ldrLastMs_ = 0;
    float ldrSamples_[5]{};
    uint8_t ldrSampleIdx_ = 0;
    uint8_t ldrSampleCount_ = 0;
    uint16_t lastAutoTarget_ = 300;
    bool autoTargetPrimed_ = false;
};
