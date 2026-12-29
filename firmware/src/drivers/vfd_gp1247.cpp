#include "drivers/vfd_gp1247.h"
#include <math.h>
#include <string.h>
#include <esp_timer.h>

// Frame-sync INT rising-edge counter (GPIO13) with FW-25 IRAM microsecond debounce.
// Real GP1247AI frame sync is 60..240 Hz (>= 4166 us period); pulses closer than
// 1500 us (> 666 Hz) are floating-pin ghost noise and are rejected cleanly in IRAM.
static volatile uint32_t gVfdIntEdges = 0;
static volatile uint32_t gVfdIntRejected = 0;
static volatile uint32_t gVfdIntLastUs = 0;
static TaskHandle_t      gVfdBamNotifyTask = nullptr;
static constexpr uint32_t INT_DEBOUNCE_US = 1500U;
static constexpr float    INT_NOISE_HZ_THRESH = 450.0f;

static void IRAM_ATTR vfdIntIsr() {
    const uint32_t nowUs = static_cast<uint32_t>(esp_timer_get_time());
    if (static_cast<uint32_t>(nowUs - gVfdIntLastUs) < INT_DEBOUNCE_US) {
        gVfdIntRejected = gVfdIntRejected + 1U;
        return;
    }
    gVfdIntLastUs = nowUs;
    gVfdIntEdges = gVfdIntEdges + 1U;
    if (gVfdBamNotifyTask != nullptr) {
        BaseType_t woken = pdFALSE;
        vTaskNotifyGiveFromISR(gVfdBamNotifyTask, &woken);
        if (woken == pdTRUE) portYIELD_FROM_ISR();
    }
}

uint32_t VfdGp1247::intEdgeCount() const {
    return gVfdIntEdges;
}

uint32_t VfdGp1247::intRejectedCount() const {
    return gVfdIntRejected;
}

bool VfdGp1247::begin() {
    // Safe boot pin state: filament (IO14) & HV (IO15) gates parked LOW.
    pinMode(BoardPins::VFD_FIL_EN, OUTPUT);
    digitalWrite(BoardPins::VFD_FIL_EN, LOW);
    pinMode(BoardPins::VFD_HV_EN, OUTPUT);
    digitalWrite(BoardPins::VFD_HV_EN, LOW);

    pinMode(BoardPins::VFD_RST, OUTPUT);
    digitalWrite(BoardPins::VFD_RST, HIGH);
    pinMode(BoardPins::VFD_CS, OUTPUT);
    digitalWrite(BoardPins::VFD_CS, HIGH);
    // Input with internal pull-down: keeps a floating INT pad quiet when no panel is fitted.
    pinMode(BoardPins::VFD_INT, INPUT_PULLDOWN);

    // SPI2 (FSPI): SCK=IO12, MOSI=IO11, CS controlled manually (IO10).
    spi_.begin(BoardPins::VFD_CLK, -1, BoardPins::VFD_DIO, -1);
    pinMode(BoardPins::VFD_CS, OUTPUT);
    digitalWrite(BoardPins::VFD_CS, HIGH);

    attachInterrupt(digitalPinToInterrupt(BoardPins::VFD_INT), vfdIntIsr, RISING);

    memset(fb_, 0, sizeof(fb_));
    memset(prev_, 0, sizeof(prev_));
    memset(fbLsb_, 0, sizeof(fbLsb_));
    memset(prevLsb_, 0, sizeof(prevLsb_));
    memset(tx_, 0, sizeof(tx_));
    memset(txLsb_, 0, sizeof(txLsb_));
    forceFull_ = true;
    powered_ = false;          // safe: panel stays unpowered until powerOn()
    invert_ = false;
    bamLabMode_ = false;
    grayActive_ = false;
    pendingMsb_ = false;
    pendingLsb_ = false;
    bamTaskInSpi_ = false;
    bamSlot_ = 0;
    bamWindowStartMs_ = millis();
    bamFrames_ = 0;
    bamHz_ = 0.0f;
    curPageY_ = 0;

    // FW-35: dedicated high-priority BAM flipper task on Core 1 (0xC0 dual-page window flip).
    // Uses ~12 us SPI per VFD_INT (224 Hz -> 74.7 Hz true 4-level grayscale, 0.27% bus load).
    if (bamTaskHandle_ == nullptr) {
        xTaskCreatePinnedToCore(bamTaskTrampoline, "vfd_bam", 3072, this,
                                configMAX_PRIORITIES - 3, &bamTaskHandle_, 1);
        gVfdBamNotifyTask = bamTaskHandle_;
    }
    lastSentBri_ = 0xFFFF;
    rawGate_ = true;
    targetBrightness_ = 0;
    curBright_ = 0.0f;
    tauMs_ = MANUAL_TAU_MS;
    lastDampMs_ = 0;
    frameSeq_ = 0;
    statWindowStartMs_ = millis();
    statFrames_ = 0;
    statBytes_ = 0;
    fps_ = 0.0f;
    avgBytes_ = 0;
    lastFrameUs_ = 0;
    lastBuildUs_ = 0;
    intEdgesAtWindow_ = gVfdIntEdges;
    intRejectedAtWindow_ = gVfdIntRejected;
    intHzStartMs_ = millis();
    intHz_ = 0.0f;
    intNoise_ = false;
    if (intDetached_) {
        attachInterrupt(digitalPinToInterrupt(BoardPins::VFD_INT), vfdIntIsr, RISING);
        intDetached_ = false;
    }
    intNextProbeMs_ = 0;
    intTimeouts_ = 0;
    intConsecTimeouts_ = 0;
    intLastEdgeSeen_ = gVfdIntEdges;

    Serial.printf("[VFD] GP1247AI FW-02 driver init: %dx%d, SPI2 %lu Hz LSBFIRST MODE0, RST=%d CS=%d DIO=%d CLK=%d INT=%d FIL_EN=%d HV_EN=%d (powered=false)\n",
                  WIDTH, HEIGHT, static_cast<unsigned long>(SPI_HZ),
                  BoardPins::VFD_RST, BoardPins::VFD_CS, BoardPins::VFD_DIO,
                  BoardPins::VFD_CLK, BoardPins::VFD_INT,
                  BoardPins::VFD_FIL_EN, BoardPins::VFD_HV_EN);
    return true;
}

void VfdGp1247::sendBytes(const uint8_t* data, size_t len) {
    if (!data || len == 0) return;
    spi_.beginTransaction(spiSettings_);
    digitalWrite(BoardPins::VFD_CS, LOW);
    delayMicroseconds(2);              // Tcss >= 240 ns
    spi_.writeBytes(data, static_cast<uint32_t>(len));
    delayMicroseconds(2);              // Tcsh >= 120 ns
    digitalWrite(BoardPins::VFD_CS, HIGH);
    delayMicroseconds(2);              // Tcsw >= 120 ns
    spi_.endTransaction();
}

void VfdGp1247::writeBrightnessNow(uint16_t value) {
    if (value > BRIGHTNESS_MAX) value = BRIGHTNESS_MAX;
    uint8_t cmd[3] = {
        0xA0,
        static_cast<uint8_t>((value >> 8) & 0x03),
        static_cast<uint8_t>(value & 0xFF)
    };
    sendBytes(cmd, sizeof(cmd));
    lastSentBri_ = value;
}

void VfdGp1247::hardwareInit() {
    // 1) Hardware reset: RST LOW >= 100 us, then HIGH >= 1 ms
    digitalWrite(BoardPins::VFD_RST, LOW);
    delay(RESET_LOW_MS);
    digitalWrite(BoardPins::VFD_RST, HIGH);
    delay(RESET_RECOVER_MS);

    // 2) Software reset 0xAA, MUST wait >= 10 ms
    static const uint8_t cAA[] = {0xAA};
    sendBytes(cAA, sizeof(cAA));
    delay(SW_RESET_DELAY_MS);

    // 3) Oscillator setting 0x78, 0x08
    static const uint8_t cOsc[] = {0x78, 0x08};
    sendBytes(cOsc, sizeof(cOsc));

    // 4) VFD mode 0xCC, 0x05, 0x00
    static const uint8_t cMode[] = {0xCC, 0x05, 0x00};
    sendBytes(cMode, sizeof(cMode));

    // 5) Display area 0xE0 ...
    static const uint8_t cArea[] = {0xE0, 0xFC, 0x3E, 0x00, 0x20, 0x80, 0x80, 0x80};
    sendBytes(cArea, sizeof(cArea));

    // 6) Internal speed 0xB1 ...
    static const uint8_t cSpeed[] = {0xB1, 0x20, 0x3F, 0x00, 0x01};
    sendBytes(cSpeed, sizeof(cSpeed));

    // 7) Brightness 0xA0 = 0 (ramp engine will raise it safely)
    static const uint8_t cBri0[] = {0xA0, 0x00, 0x00};
    sendBytes(cBri0, sizeof(cBri0));
    lastSentBri_ = 0;
    curBright_ = 0.0f;

    // 8) Clear GRAM 0x55, MUST wait >= 10 ms
    static const uint8_t cClr[] = {0x55};
    sendBytes(cClr, sizeof(cClr));
    delay(CLEAR_DELAY_MS);

    // 9) Frame-sync interrupt enable 0x08, 0x03 (ACT=1, INT=1, high-active pulse at G1)
    static const uint8_t cInt[] = {0x08, 0x03};
    sendBytes(cInt, sizeof(cInt));

    // 10) Display offset 0xC0 -> page A (Y=0)
    static const uint8_t cOff[] = {0xC0, 0x00, 0x00};
    sendBytes(cOff, sizeof(cOff));
    curPageY_ = 0;

    // 11) Normal scan / positive mode 0x80, 0x00 (or invert 0x01)
    uint8_t cScan[2] = {0x80, static_cast<uint8_t>(invert_ ? 0x01 : 0x00)};
    sendBytes(cScan, sizeof(cScan));

    intEdgesAtWindow_ = gVfdIntEdges;
    intRejectedAtWindow_ = gVfdIntRejected;
    intHzStartMs_ = millis();
    // #FW-41: preserve already-verified >=120Hz VFD_INT across sleep/wake so 4-level BAM
    // resumes at frame 0 (0ms delay!) instead of dropping to 1-bit for a 1000ms re-probe window.
    if (intVerifiedHigh_ && !intNoise_ && lastVerifiedIntHz_ >= 120.0f) {
        intHz_ = lastVerifiedIntHz_;
    } else {
        intHz_ = 0.0f;
    }
    intNoise_ = false;
    if (intDetached_) {
        attachInterrupt(digitalPinToInterrupt(BoardPins::VFD_INT), vfdIntIsr, RISING);
        intDetached_ = false;
    }
    intNextProbeMs_ = 0;
    intConsecTimeouts_ = 0;
    intLastEdgeSeen_ = gVfdIntEdges;
    rawGate_ = true;
    forceFull_ = true;     // GRAM was cleared by 0x55; next present() must repaint both pages
}

bool VfdGp1247::powerOn() {
    if (powered_) return true;

    // Safe dual-pin power-up order: HV LOW, brightness 0 -> FIL HIGH -> preheat
    // >= 150 ms -> HV HIGH -> >= 20 ms settle -> exit standby -> hardwareInit().
    digitalWrite(BoardPins::VFD_HV_EN, LOW);
    digitalWrite(BoardPins::VFD_FIL_EN, LOW);
    delay(10);

    static const uint8_t cBri0[] = {0xA0, 0x00, 0x00};
    sendBytes(cBri0, sizeof(cBri0));
    lastSentBri_ = 0;
    curBright_ = 0.0f;

    digitalWrite(BoardPins::VFD_FIL_EN, HIGH);
    delay(FIL_PREHEAT_MS);

    digitalWrite(BoardPins::VFD_HV_EN, HIGH);
    delay(HV_SETTLE_MS);

    // Exit standby 0x6D (panel power may have been cycled; hardwareInit then resets fully)
    static const uint8_t cWake[] = {0x6D};
    sendBytes(cWake, sizeof(cWake));
    delay(2);

    hardwareInit();
    powered_ = true;
    curBright_ = 0.0f;
    lastSentBri_ = 0;
    lastDampMs_ = 0;
    statWindowStartMs_ = millis();
    statFrames_ = 0;
    statBytes_ = 0;
    Serial.println("[VFD] powerOn complete (FIL preheat 160ms -> HV 25ms -> init)");
    return true;
}

void VfdGp1247::setGrayMode(bool on) {
    if (grayMode_ == on) return;
    grayMode_ = on;
    if (!on) {
        grayActive_ = false;
        bamHz_ = 0.0f;
        forceFull_ = true;
    } else {
        forceFull_ = true;
    }
}

void VfdGp1247::bamTaskTrampoline(void* arg) {
    static_cast<VfdGp1247*>(arg)->bamTaskLoop();
}

void VfdGp1247::bamTaskLoop() {
    // GP1247AI spec v3 (pp.9, 14, 16): 253x128 dot RAM supports two full 253x64 pages!
    //   Bank A (Y=0)  = LSB bitplane (weight 1/3 -> 33.3%)
    //   Bank B (Y=64) = MSB bitplane (weight 2/3 -> 66.7%)
    // 3-slot BAM cycle @ VFD_INT=224 Hz -> 74.7 Hz zero-flicker true 4-level grayscale:
    //   slot 0: 0xC0 -> Y=0  (LSB shown); upload dirty MSB to hidden Bank B (Y=64)
    //   slot 1: 0xC0 -> Y=64 (MSB shown); upload dirty LSB to hidden Bank A (Y=0)
    //   slot 2: remain on Y=64 (MSB shown, 0 SPI bytes steady state!)
    static uint8_t bamStageBuf[4 + FB_SIZE]; // zero stack pressure, accessed solely by vfd_bam
    for (;;) {
        const uint32_t got = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
        if (got == 0 || !grayActive_ || !powered_) {
            continue;
        }
        bamTaskInSpi_ = true;
        if (bamSlot_ == 0) {
            uint8_t sw[3] = {0xC0, 0x00, 0x00}; // Bank A = LSB (33%)
            sendBytes(sw, sizeof(sw));
            curPageY_ = 0;
            if (pendingMsb_) {
                portENTER_CRITICAL(&fbMux_);
                memcpy(bamStageBuf, tx_, sizeof(tx_));
                pendingMsb_ = false;
                portEXIT_CRITICAL(&fbMux_);
                sendBytes(bamStageBuf, sizeof(bamStageBuf));
            }
            bamFrames_++;
            const uint32_t nowMs = millis();
            if ((nowMs - bamWindowStartMs_) >= 1000UL) {
                const float dt = (nowMs - bamWindowStartMs_) * 0.001f;
                bamHz_ = (dt > 0.0f) ? (static_cast<float>(bamFrames_) / dt) : 0.0f;
                bamWindowStartMs_ = nowMs;
                bamFrames_ = 0;
            }
            bamSlot_ = 1;
        } else if (bamSlot_ == 1) {
            uint8_t sw[3] = {0xC0, 0x00, 0x40}; // Bank B = MSB (67%)
            sendBytes(sw, sizeof(sw));
            curPageY_ = 64;
            if (pendingLsb_) {
                portENTER_CRITICAL(&fbMux_);
                memcpy(bamStageBuf, txLsb_, sizeof(txLsb_));
                pendingLsb_ = false;
                portEXIT_CRITICAL(&fbMux_);
                sendBytes(bamStageBuf, sizeof(bamStageBuf));
            }
            bamSlot_ = 2;
        } else {
            // slot 2 stays on Bank B (MSB) for its 2nd consecutive scan (0 SPI bytes!)
            bamSlot_ = 0;
        }
        bamTaskInSpi_ = false;
    }
}

void VfdGp1247::powerOff() {
    grayActive_ = false;
    bamHz_ = 0.0f;
    // Wait briefly for any in-flight BAM SPI write to finish before parking power.
    for (int i = 0; i < 30 && bamTaskInSpi_; ++i) delay(1);
    if (!powered_) {
        digitalWrite(BoardPins::VFD_HV_EN, LOW);
        digitalWrite(BoardPins::VFD_FIL_EN, LOW);
        return;
    }

    // 1) Gently fade 0xA0 to 0 before stopping the display.
    const int startBri = static_cast<int>(lroundf(curBright_));
    if (startBri > 0) {
        const int steps = 8;
        for (int i = 1; i <= steps; ++i) {
            const int v = startBri - (startBri * i) / steps;
            writeBrightnessNow(static_cast<uint16_t>(v < 0 ? 0 : v));
            delay(8);
        }
    }
    writeBrightnessNow(0);

    // 2) Stop scan (0x80, 0x10) then enter standby (0x61).
    static const uint8_t cStop[] = {0x80, 0x10};
    sendBytes(cStop, sizeof(cStop));
    static const uint8_t cStby[] = {0x61};
    sendBytes(cStby, sizeof(cStby));

    // 3) HV OFF first, wait >= 80 ms discharge, then filament OFF last.
    digitalWrite(BoardPins::VFD_HV_EN, LOW);
    delay(HV_DISCHARGE_MS);
    digitalWrite(BoardPins::VFD_FIL_EN, LOW);
    delay(5);

    powered_ = false;
    curBright_ = 0.0f;
    lastSentBri_ = 0;
    rawGate_ = true;
    Serial.println("[VFD] powerOff complete (fade -> 0x80/0x61 -> HV off -> 80ms -> FIL off)");
}

void VfdGp1247::setPower(bool on) {
    if (on) powerOn();
    else powerOff();
}

void VfdGp1247::clearScreen() {
    memset(fb_, 0, sizeof(fb_));
    memset(fbLsb_, 0, sizeof(fbLsb_));
    forceFull_ = true;
}

void VfdGp1247::setBrightness(uint16_t level0to500) {
    if (level0to500 > BRIGHTNESS_MAX) level0to500 = BRIGHTNESS_MAX;
    targetBrightness_ = level0to500;
}

void VfdGp1247::setBrightnessTau(uint16_t tauMs) {
    if (tauMs < 10) tauMs = 10;
    tauMs_ = tauMs;
}

void VfdGp1247::setBrightnessImmediate(uint16_t level0to500) {
    if (level0to500 > BRIGHTNESS_MAX) level0to500 = BRIGHTNESS_MAX;
    curBright_ = static_cast<float>(level0to500);
    if (powered_) {
        writeBrightnessNow(level0to500);
    }
}

uint16_t VfdGp1247::brightness() const {
    if (curBright_ <= 0.0f) return 0;
    if (curBright_ >= static_cast<float>(BRIGHTNESS_MAX)) return BRIGHTNESS_MAX;
    return static_cast<uint16_t>(lroundf(curBright_));
}

void VfdGp1247::updateBrightness(uint32_t nowMs) {
    if (!powered_) return;
    updateIntHz(nowMs);

    uint32_t dtMs = (lastDampMs_ == 0) ? 16 : (nowMs - lastDampMs_);
    lastDampMs_ = nowMs;
    if (dtMs > 200) dtMs = 200;
    if (dtMs == 0) return;

    const float target = static_cast<float>(targetBrightness_);
    if (fabsf(target - curBright_) >= 0.25f) {
        const float alpha = 1.0f - expf(-static_cast<float>(dtMs) / static_cast<float>(tauMs_));
        curBright_ += (target - curBright_) * alpha;
        if (fabsf(target - curBright_) < 0.35f) curBright_ = target;
    }
    const uint16_t q = brightness();
    if (q != lastSentBri_) {
        writeBrightnessNow(q);
    }
}

void VfdGp1247::sendRawBrightness(uint8_t level1to8) {
    if (level1to8 < 1) level1to8 = 1;
    if (level1to8 > 8) level1to8 = 8;
    const uint16_t v = static_cast<uint16_t>((static_cast<uint32_t>(level1to8) * 500u + 4u) / 8u);
    // Immediate 0xA0 pulse; target stays untouched so damping resumes afterwards.
    curBright_ = static_cast<float>(v);
    if (powered_) writeBrightnessNow(v);
}

void VfdGp1247::sendRawDisplayGate(bool on) {
    rawGate_ = on;
    if (!powered_) return;
    uint8_t cmd[2] = {0x80, static_cast<uint8_t>((on ? 0x00 : 0x10) | (invert_ ? 0x01 : 0x00))};
    sendBytes(cmd, sizeof(cmd));
}

void VfdGp1247::setInvert(bool on) {
    invert_ = on;
    if (!powered_) return;
    // FW-13 P2: preserve rawGate_ bit (0x10 = display blank) when toggling invert bit 0x01
    uint8_t cmd[2] = {0x80, static_cast<uint8_t>((on ? 0x01 : 0x00) | (rawGate_ ? 0x00 : 0x10))};
    sendBytes(cmd, sizeof(cmd));
}

void VfdGp1247::maybeFastTick() {
    const uint32_t now = millis();
    if (fastTickCb_ && (now - lastFastTickMs_) >= 4) {
        lastFastTickMs_ = now;
        fastTickCb_();
    }
}

void VfdGp1247::flipColumn180(const uint8_t fb[BANDS][WIDTH], uint16_t physX, uint8_t out[8]) {
    if (physX >= WIDTH) {
        memset(out, 0, 8);
        return;
    }
    // 180-degree rotation: physical column px -> logical column lx = 252 - px.
    // logical (lx, ly) -> physical (252-lx, 62-ly). fb[band] MSB = top row.
    const uint16_t lx = static_cast<uint16_t>((WIDTH - 1) - physX);
    uint64_t col = 0;
    for (int b = 0; b < BANDS; ++b) {
        col = (col << 8) | static_cast<uint64_t>(fb[b][lx]);
    }
    // col bit63 = logical row 0; after >>1, output bit p = physical row p.
    const uint64_t rot = col >> 1;
    for (int j = 0; j < 8; ++j) {
        out[j] = static_cast<uint8_t>((rot >> (8 * j)) & 0xFFu);
    }
}

void VfdGp1247::buildPlaneTx(const uint8_t src[BANDS][WIDTH], uint8_t dst[4 + FB_SIZE], uint8_t pageY) {
    // FW-25/FW-35: Bit-exact unrolled 180-deg column builder for either GRAM page (Y=0 / Y=64).
    // 0xF0, Xstart=0, Ystart=pageY, C=0x3F (return length 64 rows).
    dst[0] = 0xF0;
    dst[1] = 0x00;
    dst[2] = pageY;
    dst[3] = 0x3F;
    const uint8_t* r0 = src[0];
    const uint8_t* r1 = src[1];
    const uint8_t* r2 = src[2];
    const uint8_t* r3 = src[3];
    const uint8_t* r4 = src[4];
    const uint8_t* r5 = src[5];
    const uint8_t* r6 = src[6];
    const uint8_t* r7 = src[7];
    uint8_t* out = dst + 4;
    for (int lx = WIDTH - 1; lx >= 0; --lx, out += 8) {
        const uint8_t b0 = r0[lx], b1 = r1[lx], b2 = r2[lx], b3 = r3[lx];
        const uint8_t b4 = r4[lx], b5 = r5[lx], b6 = r6[lx], b7 = r7[lx];
        out[0] = static_cast<uint8_t>((b6 << 7) | (b7 >> 1));
        out[1] = static_cast<uint8_t>((b5 << 7) | (b6 >> 1));
        out[2] = static_cast<uint8_t>((b4 << 7) | (b5 >> 1));
        out[3] = static_cast<uint8_t>((b3 << 7) | (b4 >> 1));
        out[4] = static_cast<uint8_t>((b2 << 7) | (b3 >> 1));
        out[5] = static_cast<uint8_t>((b1 << 7) | (b2 >> 1));
        out[6] = static_cast<uint8_t>((b0 << 7) | (b1 >> 1));
        out[7] = static_cast<uint8_t>(b0 >> 1);
    }
}

void VfdGp1247::buildFrameTx(uint8_t backPageY) {
    buildPlaneTx(fb_, tx_, backPageY);
}

void VfdGp1247::updateIntHz(uint32_t nowMs) {
    if (intHzStartMs_ == 0) intHzStartMs_ = nowMs;
    // FW-25: if floating-pin noise detached GPIO13, briefly re-probe every 5s so a
    // real GP1247AI panel (60..240 Hz) plugged in later auto-recovers with ~0% ISR overhead.
    if (intDetached_) {
        if (static_cast<int32_t>(nowMs - intNextProbeMs_) >= 0) {
            intDetached_ = false;
            intEdgesAtWindow_ = gVfdIntEdges;
            intRejectedAtWindow_ = gVfdIntRejected;
            intHzStartMs_ = nowMs;
            attachInterrupt(digitalPinToInterrupt(BoardPins::VFD_INT), vfdIntIsr, RISING);
        }
        return;
    }
    const uint32_t dt = nowMs - intHzStartMs_;
    // Fast 150ms early-quench when noise is hammering >450Hz, else normal 1000ms window
    const uint32_t windowMs = intNoise_ ? 150UL : 1000UL;
    if (dt >= windowMs) {
        const uint32_t edges = gVfdIntEdges;
        const uint32_t rej = gVfdIntRejected;
        const uint32_t deltaAcc = edges - intEdgesAtWindow_;
        const uint32_t deltaRej = rej - intRejectedAtWindow_;
        const float rawHz = static_cast<float>(deltaAcc + deltaRej) * 1000.0f / static_cast<float>(dt);
        const float accHz = static_cast<float>(deltaAcc) * 1000.0f / static_cast<float>(dt);
        // FW-25: if raw rate > 450 Hz (floating GPIO13 ghost noise), lock headless fast path
        // and detach the ISR for 5s (eliminates ~10k spurious ISRs/sec on unpopulated benches!).
        if (rawHz > INT_NOISE_HZ_THRESH || accHz > INT_NOISE_HZ_THRESH) {
            intNoise_ = true;
            intHz_ = 0.0f;
            intVerifiedHigh_ = false;
            lastVerifiedIntHz_ = 0.0f;
            intConsecTimeouts_ = 5;
            detachInterrupt(digitalPinToInterrupt(BoardPins::VFD_INT));
            intDetached_ = true;
            intNextProbeMs_ = nowMs + 5000UL;
        } else {
            intNoise_ = false;
            intHz_ = accHz;
            if (accHz >= 120.0f) {
                intVerifiedHigh_ = true;
                lastVerifiedIntHz_ = accHz;
            } else if (powered_ && dt >= 1000UL && accHz < 100.0f) {
                intVerifiedHigh_ = false;
                lastVerifiedIntHz_ = 0.0f;
            }
        }
        intEdgesAtWindow_ = edges;
        intRejectedAtWindow_ = rej;
        intHzStartMs_ = nowMs;
    }
}

uint32_t VfdGp1247::present(uint8_t mergeGap) {
    (void)mergeGap;
    if (inPresent_) return 0;          // FW-13 P0: re-entrancy guard (never nested SPI frame)
    inPresent_ = true;
    const uint32_t t0 = micros();

    // Cooperative callbacks: keep wheel sampling + buzzer tick alive (HTTP pump removed in FW-13).
    maybeFastTick();
    if (pumpCb_) pumpCb_();

    bool full = false;
    bool haveChange = false;
    portENTER_CRITICAL(&fbMux_);
    full = forceFull_;
    forceFull_ = false;
    if (full || memcmp(fb_, prev_, FB_SIZE) != 0 ||
        (grayMode_ && memcmp(fbLsb_, prevLsb_, FB_SIZE) != 0)) {
        memcpy(prev_, fb_, FB_SIZE);
        memcpy(prevLsb_, fbLsb_, FB_SIZE);
        haveChange = true;
        frameSeq_++;
    }
    portEXIT_CRITICAL(&fbMux_);

    if (!powered_) {
        inPresent_ = false;
        lastFrameUs_ = micros() - t0;
        return 0;
    }

    uint32_t txBytes = 0;
    const uint32_t now = millis();
    updateIntHz(now);

    // FW-35: safety auto-fallback — enable 74.7Hz 2-bit BAM only when genuine
    // VFD_INT >= 120 Hz is present and noise-free; otherwise fall back cleanly to 1-bit 60FPS.
    const bool wantGray = grayMode_ && powered_ && !intNoise_ && (intHz_ >= 120.0f);
    bool justLoadedBoth = false;
    if (wantGray && !grayActive_) {
        const uint32_t tb0 = micros();
        buildPlaneTx(prev_, tx_, 64);      // Bank B = MSB (67%)
        buildPlaneTx(prevLsb_, txLsb_, 0); // Bank A = LSB (33%)
        lastBuildUs_ = micros() - tb0;
        // #FW-41: synchronously preload BOTH Bank B (MSB) and Bank A (LSB) right on wake frame 0
        // before enabling BAM flipping, guaranteeing true 4-level grayscale from millisecond 0!
        sendBytes(tx_, sizeof(tx_));
        sendBytes(txLsb_, sizeof(txLsb_));
        uint8_t swB[3] = {0xC0, 0x00, 0x40};
        sendBytes(swB, sizeof(swB));
        curPageY_ = 64;
        portENTER_CRITICAL(&fbMux_);
        pendingMsb_ = false;
        pendingLsb_ = false;
        bamSlot_ = 0;
        bamFrames_ = 0;
        bamWindowStartMs_ = now;
        portEXIT_CRITICAL(&fbMux_);
        grayActive_ = true;
        justLoadedBoth = true;
        if (bamTaskHandle_ != nullptr) {
            xTaskNotifyGive(bamTaskHandle_);
        }
    } else if (!wantGray && grayActive_) {
        grayActive_ = false;
        bamHz_ = 0.0f;
        for (int i = 0; i < 20 && bamTaskInSpi_; ++i) delay(1);
    }

    if (haveChange) {
        if (grayActive_) {
            if (!justLoadedBoth) {
                // Zero-tear dual-page BAM path: stage rotated MSB (Bank B Y=64) & LSB (Bank A Y=0)
                // into tx_ / txLsb_; vfdBamTask uploads each plane strictly while the OTHER bank is displayed.
                const uint32_t tb0 = micros();
                buildPlaneTx(prev_, tmpMsb_, 64);
                buildPlaneTx(prevLsb_, tmpLsb_, 0);
                portENTER_CRITICAL(&fbMux_);
                memcpy(tx_, tmpMsb_, sizeof(tx_));
                memcpy(txLsb_, tmpLsb_, sizeof(txLsb_));
                pendingMsb_ = true;
                pendingLsb_ = true;
                portEXIT_CRITICAL(&fbMux_);
                lastBuildUs_ = micros() - tb0;
            }
            txBytes = 2U * (4 + FB_SIZE) + 6;
            statFrames_++;
            statBytes_ += txBytes;
            const uint32_t now2 = millis();
            if ((now2 - statWindowStartMs_) >= 1000UL) {
                const float dt = (now2 - statWindowStartMs_) * 0.001f;
                fps_ = (dt > 0.0f) ? (static_cast<float>(statFrames_) / dt) : 0.0f;
                avgBytes_ = (statFrames_ > 0) ? (statBytes_ / statFrames_) : 0;
                statWindowStartMs_ = now2;
                statFrames_ = 0;
                statBytes_ = 0;
            }
            lastFrameUs_ = micros() - t0;
            inPresent_ = false;
            return txBytes;
        }

        // Write full rotated frame to the BACK page (classic 1-BIT 60FPS path).
        const uint8_t backPageY = (curPageY_ == 0) ? 64 : 0;
        const uint32_t tb0 = micros();
        buildFrameTx(backPageY);
        lastBuildUs_ = micros() - tb0;
        sendBytes(tx_, sizeof(tx_));

        // Wait for the next INT rising edge (frame sync) after the payload,
        // with a 25 ms fallback so a missing panel / INT never blocks the loop.
        // FW-03/FW-25 optimization: after 5 consecutive timeouts OR when floating-pin
        // noise (>450 Hz) is detected, skip the 25ms wait to keep full frame rate.
        const uint32_t edgesAfterPayload = gVfdIntEdges;
        if (!intNoise_ && edgesAfterPayload != intLastEdgeSeen_) {
            intLastEdgeSeen_ = edgesAfterPayload;
            intConsecTimeouts_ = 0;            // genuine panel INT is alive again
        }
        if (!intNoise_ && intConsecTimeouts_ < 5) {
            const uint32_t waitStart = micros();
            bool gotEdge = false;
            while ((micros() - waitStart) < INT_TIMEOUT_US) {
                if (gVfdIntEdges != edgesAfterPayload) {
                    gotEdge = true;
                    break;
                }
                maybeFastTick();
                if (pumpCb_) pumpCb_();
                delayMicroseconds(120);
            }
            if (!gotEdge) {
                intTimeouts_++;
                if (intConsecTimeouts_ < 255) intConsecTimeouts_++;
                intLastEdgeSeen_ = gVfdIntEdges;
            } else {
                intConsecTimeouts_ = 0;
                intLastEdgeSeen_ = gVfdIntEdges;
            }
        }

        // FW-13 P0: re-check power right before 0xC0 page flip; never send SPI while unpowered.
        if (!powered_) {
            inPresent_ = false;
            lastFrameUs_ = micros() - t0;
            return 0;
        }
        // Atomic page switch to the freshly written back page.
        uint8_t sw[3] = {0xC0, 0x00, backPageY};
        sendBytes(sw, sizeof(sw));
        curPageY_ = backPageY;

        txBytes = 4 + FB_SIZE + 3;
        statFrames_++;
        statBytes_ += txBytes;

        const uint32_t now2 = millis();
        if ((now2 - statWindowStartMs_) >= 1000UL) {
            const float dt = (now2 - statWindowStartMs_) * 0.001f;
            fps_ = (dt > 0.0f) ? (static_cast<float>(statFrames_) / dt) : 0.0f;
            avgBytes_ = (statFrames_ > 0) ? (statBytes_ / statFrames_) : 0;
            statWindowStartMs_ = now2;
            statFrames_ = 0;
            statBytes_ = 0;
        }
    }

    lastFrameUs_ = micros() - t0;
    inPresent_ = false;
    return txBytes;
}

void VfdGp1247::writeHardwareText(const char* text, uint16_t x, uint8_t yBand, bool doubleSize, bool inverse) {
    (void)text; (void)x; (void)yBand; (void)doubleSize; (void)inverse;
    // Legacy early-boot helper; all UI drawing goes through GfxCanvas + present().
}

void VfdGp1247::copyCommittedFrame(uint8_t out[FB_SIZE], uint32_t* seqOut) const {
    portENTER_CRITICAL(&fbMux_);
    if (grayMode_) {
        // FW-35: composite plane (MSB | LSB) keeps L1/L2/L3 elements crisp in 1-bit Studio/WebUI mirrors.
        const uint8_t* msb = &prev_[0][0];
        const uint8_t* lsb = &prevLsb_[0][0];
        for (int i = 0; i < FB_SIZE; ++i) out[i] = static_cast<uint8_t>(msb[i] | lsb[i]);
    } else {
        memcpy(out, prev_, FB_SIZE);
    }
    if (seqOut) *seqOut = frameSeq_;
    portEXIT_CRITICAL(&fbMux_);
}

void VfdGp1247::copyCommittedPlanes(uint8_t outMsb[FB_SIZE], uint8_t outLsb[FB_SIZE],
                                    uint32_t* seqOut, bool* grayOut) const {
    portENTER_CRITICAL(&fbMux_);
    memcpy(outMsb, prev_, FB_SIZE);
    const bool g = grayMode_;
    if (g) {
        memcpy(outLsb, prevLsb_, FB_SIZE);
    } else {
        memcpy(outLsb, prev_, FB_SIZE);
    }
    if (seqOut) *seqOut = frameSeq_;
    if (grayOut) *grayOut = g;
    portEXIT_CRITICAL(&fbMux_);
}
