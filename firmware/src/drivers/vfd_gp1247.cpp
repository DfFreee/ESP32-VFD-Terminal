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
    memset(tx_, 0, sizeof(tx_));
    forceFull_ = true;
    powered_ = false;          // safe: panel stays unpowered until powerOn()
    invert_ = false;
    bamLabMode_ = false;
    curPageY_ = 0;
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
    intDetached_ = false;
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
    intHz_ = 0.0f;
    intNoise_ = false;
    intDetached_ = false;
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

void VfdGp1247::powerOff() {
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

void VfdGp1247::buildFrameTx(uint8_t backPageY) {
    // FW-25: Bit-exact unrolled 180-deg column builder (zero inner loops / zero call overhead).
    // 0xF0, Xstart=0, Ystart=backPageY (0/64), C=0x3F (return length 64 rows).
    tx_[0] = 0xF0;
    tx_[1] = 0x00;
    tx_[2] = backPageY;
    tx_[3] = 0x3F;
    const uint8_t* r0 = fb_[0];
    const uint8_t* r1 = fb_[1];
    const uint8_t* r2 = fb_[2];
    const uint8_t* r3 = fb_[3];
    const uint8_t* r4 = fb_[4];
    const uint8_t* r5 = fb_[5];
    const uint8_t* r6 = fb_[6];
    const uint8_t* r7 = fb_[7];
    uint8_t* dst = tx_ + 4;
    for (int lx = WIDTH - 1; lx >= 0; --lx, dst += 8) {
        const uint8_t b0 = r0[lx], b1 = r1[lx], b2 = r2[lx], b3 = r3[lx];
        const uint8_t b4 = r4[lx], b5 = r5[lx], b6 = r6[lx], b7 = r7[lx];
        dst[0] = static_cast<uint8_t>((b6 << 7) | (b7 >> 1));
        dst[1] = static_cast<uint8_t>((b5 << 7) | (b6 >> 1));
        dst[2] = static_cast<uint8_t>((b4 << 7) | (b5 >> 1));
        dst[3] = static_cast<uint8_t>((b3 << 7) | (b4 >> 1));
        dst[4] = static_cast<uint8_t>((b2 << 7) | (b3 >> 1));
        dst[5] = static_cast<uint8_t>((b1 << 7) | (b2 >> 1));
        dst[6] = static_cast<uint8_t>((b0 << 7) | (b1 >> 1));
        dst[7] = static_cast<uint8_t>(b0 >> 1);
    }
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
            intConsecTimeouts_ = 5;
            detachInterrupt(digitalPinToInterrupt(BoardPins::VFD_INT));
            intDetached_ = true;
            intNextProbeMs_ = nowMs + 5000UL;
        } else {
            intNoise_ = false;
            intHz_ = accHz;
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
    if (full || memcmp(fb_, prev_, FB_SIZE) != 0) {
        memcpy(prev_, fb_, FB_SIZE);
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

    if (haveChange) {
        // Write full rotated frame to the BACK page.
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
    memcpy(out, prev_, FB_SIZE);
    if (seqOut) *seqOut = frameSeq_;
    portEXIT_CRITICAL(&fbMux_);
}
