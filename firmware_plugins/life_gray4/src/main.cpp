#include <Arduino.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include "board_pins.h"
#include "drivers/vfd_gp1247.h"
#include "drivers/gfx_canvas.h"
#include "life_core.h"

// ============================================================================
// GP1247AI ota_1 Standalone Plugin: 4-Level Grayscale Conway's Game of Life
// License: MIT
//
// Controls:
//   - Wheel OK    : re-seed current preset
//   - Wheel L / R : change speed (PAUSE / SLOW / MID / FAST)
//   - SW2 short   : cycle preset (Random / Gosper Glider Gun / Pulsar)
//   - SW2 long    : smooth 4-level fade out & return safely to main app0
// ============================================================================

static VfdGp1247 gVfd;
static GfxCanvas gCanvas(gVfd.framebuffer(), &gVfd.framebufferLsb());
static LifeGray4 gLife;

static uint8_t gSpeedIdx = 2; // 0=PAUSE, 1=SLOW, 2=MID, 3=FAST
static constexpr uint32_t SPEED_MS[4] = { 0UL, 320UL, 130UL, 55UL };
static uint32_t gLastStepMs = 0;
static uint32_t gLastRenderMs = 0;
static uint32_t gSeedCounter = 0xC0FFEE42u;

static bool readDebouncedEdge(int pin, bool& lastState, uint32_t& lastMs, uint32_t nowMs) {
    const bool cur = (digitalRead(pin) == LOW);
    if (cur != lastState && (nowMs - lastMs) >= 35UL) {
        lastMs = nowMs;
        lastState = cur;
        return cur; // rising press edge (active LOW)
    }
    return false;
}

static void returnToMainApp0() {
    // Ensure boot partition is app0 (redundant with setup() first line for maximum safety)
    const esp_partition_t* ota0 = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
    if (ota0) esp_ota_set_boot_partition(ota0);

    // Smooth brightness fade out before restart
    const uint16_t startBri = gVfd.brightness();
    for (int step = 8; step >= 0; --step) {
        gVfd.setBrightnessImmediate(static_cast<uint16_t>((startBri * step) / 8));
        delay(22);
    }
    gVfd.powerOff();
    ESP.restart();
}

void setup() {
    // ------------------------------------------------------------------------
    // SAFETY LAYER 2 (NON-NEGOTIABLE!): Restore boot partition back to ota_0
    // (app0) on the VERY FIRST LINE before touching SPI, VFD, or any hardware!
    // Even if power is pulled or WDT resets mid-plugin, next boot returns home.
    // ------------------------------------------------------------------------
    const esp_partition_t* ota0 = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, nullptr);
    if (ota0) esp_ota_set_boot_partition(ota0);

    pinMode(BoardPins::BUZZER_PWM, OUTPUT);
    digitalWrite(BoardPins::BUZZER_PWM, LOW);
    pinMode(BoardPins::WHEEL_LEFT, INPUT_PULLUP);
    pinMode(BoardPins::WHEEL_OK, INPUT_PULLUP);
    pinMode(BoardPins::WHEEL_RIGHT, INPUT_PULLUP);
    pinMode(BoardPins::KEY_BOOT, INPUT_PULLUP);

    Serial.begin(115200);
    Serial.println("[LIFE4G] Booted standalone ota_1 plugin; next boot locked to ota_0 (app0).");

    gVfd.begin();
    gVfd.setGrayMode(true);
    gVfd.powerOn();
    gVfd.setBrightnessImmediate(320);
    gVfd.setBrightness(320);

    gLife.seed(LifeGray4::PRESET_GLIDER_GUN, gSeedCounter);
    gLife.render(gCanvas, gSpeedIdx);
    gVfd.present(15);
    gLastStepMs = millis();
    gLastRenderMs = millis();
}

void loop() {
    static bool sL = false, sR = false, sOk = false;
    static uint32_t tL = 0, tR = 0, tOk = 0;
    static bool sSw2Down = false;
    static uint32_t tSw2DownMs = 0;

    const uint32_t nowMs = millis();
    gVfd.updateBrightness(nowMs);

    if (readDebouncedEdge(BoardPins::WHEEL_LEFT, sL, tL, nowMs)) {
        gSpeedIdx = static_cast<uint8_t>((gSpeedIdx + 3u) % 4u);
    }
    if (readDebouncedEdge(BoardPins::WHEEL_RIGHT, sR, tR, nowMs)) {
        gSpeedIdx = static_cast<uint8_t>((gSpeedIdx + 1u) % 4u);
    }
    if (readDebouncedEdge(BoardPins::WHEEL_OK, sOk, tOk, nowMs)) {
        gSeedCounter = gSeedCounter * 1664525u + 1013904223u + nowMs;
        gLife.seed(static_cast<LifeGray4::Preset>(gLife.preset()), gSeedCounter);
    }

    // SW2: short press cycles presets; long hold (>=1200ms) returns to main app0
    const bool sw2Raw = (digitalRead(BoardPins::KEY_BOOT) == LOW);
    if (sw2Raw && !sSw2Down) {
        sSw2Down = true;
        tSw2DownMs = nowMs;
    } else if (sw2Raw && sSw2Down && (nowMs - tSw2DownMs) >= 1200UL) {
        returnToMainApp0();
    } else if (!sw2Raw && sSw2Down) {
        const uint32_t held = nowMs - tSw2DownMs;
        sSw2Down = false;
        if (held >= 35UL && held < 1200UL) {
            const uint8_t nextP = static_cast<uint8_t>((gLife.preset() + 1u) % LifeGray4::PRESET_COUNT);
            gSeedCounter = gSeedCounter * 1664525u + 1013904223u + nowMs;
            gLife.seed(static_cast<LifeGray4::Preset>(nextP), gSeedCounter);
        }
    }

    const uint32_t stepMs = SPEED_MS[gSpeedIdx & 3];
    if (stepMs > 0 && (nowMs - gLastStepMs) >= stepMs) {
        gLastStepMs = nowMs;
        gLife.step();
    }

    if ((nowMs - gLastRenderMs) >= 33UL) {
        gLastRenderMs = nowMs;
        gLife.render(gCanvas, gSpeedIdx);
        gVfd.present(15);
    }
    delay(2);
}
