#include "ui/vfd_tube_fx.h"
#include <Arduino.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(ESP32)
#include <esp_heap_caps.h>
#endif

// V4.0: legacy tube-FX 1..8 step domain <-> GP1247AI 0..500 brightness scale.
static inline uint16_t tubeStepTo500(uint8_t s) {
    return static_cast<uint16_t>((static_cast<uint32_t>(s) * 500u + 4u) / 8u);
}

// ============================================================================
// AgedBallastChannel — Subtle Single-Slot Aged VFD Tube Ballast Twitch
// ============================================================================

void AgedBallastChannel::reset() {
    initialized_  = false;
    active_       = false;
    dropOff_      = false;
    coreOnly_     = false;
    nextEventMs_  = 0;
    eventStartMs_ = 0;
    lastRotateMs_ = 0;
    lastLevel_    = 0;
    phaseCount_   = 0;
}

void AgedBallastChannel::seed(uint32_t seedVal) {
    rng_ = (seedVal != 0) ? seedVal : 0x9E3779B9UL;
}

uint32_t AgedBallastChannel::nextRand() {
    uint32_t x = rng_;
    if (x == 0) x = 0x6D2B79F5UL;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_ = x;
    return x;
}

void AgedBallastChannel::scheduleNext(uint32_t nowMs, uint8_t level) {
    uint32_t gapMs;
    if (level >= 2) {
        // Retro obvious mode: 6,000 .. 12,000 ms
        gapMs = 6000UL + (nextRand() % 6001UL);
    } else {
        // Subtle occasional mode (default): 15,000 .. 30,000 ms
        gapMs = 15000UL + (nextRand() % 15001UL);
    }
    nextEventMs_ = nowMs + gapMs;
}

void AgedBallastChannel::loadPattern(uint8_t pat, uint32_t r) {
    // V3.8.28: 4 authentic physical-VFD ballast twitch rhythms (280..520 ms, crisp at 30 FPS)
    const int8_t j0 = static_cast<int8_t>((r >> 8) % 9u) - 4;  // -4..+4 ms organic variation
    const int8_t j1 = static_cast<int8_t>((r >> 12) % 9u) - 4;
    auto d = [](int base, int8_t jit) -> uint16_t {
        const int v = base + jit;
        return static_cast<uint16_t>(v < 50 ? 50 : v);
    };
    uint8_t n = 0;
    switch (pat & 3u) {
        case 0:
            // Mode 0 "嗞嗞" double short twitch (~280 ms): OFF 65 -> core 70 -> OFF 60 -> core 85
            phases_[n++] = { d(65, j0), 2 };
            phases_[n++] = { d(70, j1), 1 };
            phases_[n++] = { d(60, j0), 2 };
            phases_[n++] = { d(85, j1), 1 };
            break;
        case 1:
            // Mode 1 "嗞嗞嗞" rapid triple tremor (~390 ms): OFF 55 -> core 60 -> OFF 55 -> core 60 -> OFF 65 -> core 95
            phases_[n++] = { d(55, j0), 2 };
            phases_[n++] = { d(60, j1), 1 };
            phases_[n++] = { d(55, j1), 2 };
            phases_[n++] = { d(60, j0), 1 };
            phases_[n++] = { d(65, j0), 2 };
            phases_[n++] = { d(95, j1), 1 };
            break;
        case 2:
            // Mode 2 "嗞~嗞嗞" deep sag + struggling double re-strike (~520 ms): OFF 145 -> core 90 -> OFF 60 -> core 70 -> OFF 65 -> core 90
            phases_[n++] = { d(145, j0), 2 };
            phases_[n++] = { d(90,  j1), 1 };
            phases_[n++] = { d(60,  j0), 2 };
            phases_[n++] = { d(70,  j1), 1 };
            phases_[n++] = { d(65,  j0), 2 };
            phases_[n++] = { d(90,  j1), 1 };
            break;
        default:
            // Mode 3 "长虚芯" slow dim-filament breath (~380 ms): core 140 -> OFF 85 -> core 155
            phases_[n++] = { d(140, j0), 1 };
            phases_[n++] = { d(85,  j1), 2 };
            phases_[n++] = { d(155, j0), 1 };
            break;
    }
    phaseCount_ = n;
}

void AgedBallastChannel::update(uint32_t nowMs, uint8_t level, uint8_t slotCount, bool suppress) {
    if (level == 0 || slotCount == 0) {
        active_      = false;
        dropOff_     = false;
        coreOnly_    = false;
        lastLevel_   = 0;
        nextEventMs_ = 0;
        phaseCount_  = 0;
        return;
    }

    if (!initialized_) {
        initialized_ = true;
        rng_ ^= (nowMs * 2654435761UL) | 1UL;
        agedSlot_     = static_cast<uint8_t>(nextRand() % slotCount);
        lastRotateMs_ = nowMs;
        lastLevel_    = level;
        scheduleNext(nowMs, level);
    }

    if (agedSlot_ >= slotCount) {
        agedSlot_ = static_cast<uint8_t>(agedSlot_ % slotCount);
    }

    if (level != lastLevel_) {
        lastLevel_ = level;
        active_    = false;
        dropOff_   = false;
        coreOnly_  = false;
        scheduleNext(nowMs, level);
    }

    if (suppress) {
        if (active_) {
            active_   = false;
            dropOff_  = false;
            coreOnly_ = false;
            scheduleNext(nowMs, level);
        } else if (nextEventMs_ != 0 && static_cast<int32_t>(nowMs - nextEventMs_) >= 0) {
            // Postpone slightly so exiting scroll/EMP doesn't immediately stutter on the next frame
            nextEventMs_ = nowMs + 1600UL + (nextRand() % 2400UL);
        }
        return;
    }

    // Slowly rotate the slightly-aged tube slot once every ~15 minutes (never jumps wildly)
    static constexpr uint32_t ROTATE_INTERVAL_MS = 15UL * 60UL * 1000UL;
    if (!active_ && static_cast<uint32_t>(nowMs - lastRotateMs_) >= ROTATE_INTERVAL_MS) {
        lastRotateMs_ = nowMs;
        if (slotCount > 1) {
            agedSlot_ = static_cast<uint8_t>((agedSlot_ + 1u + (nextRand() % (slotCount - 1u))) % slotCount);
        }
    }

    if (!active_) {
        if (nextEventMs_ == 0) {
            scheduleNext(nowMs, level);
            return;
        }
        if (static_cast<int32_t>(nowMs - nextEventMs_) >= 0) {
            active_       = true;
            eventStartMs_ = nowMs;
            const uint32_t r = nextRand();
            loadPattern(static_cast<uint8_t>(r & 3u), r);
        }
    }

    if (active_) {
        const uint32_t el = static_cast<uint32_t>(nowMs - eventStartMs_);
        uint32_t acc = 0;
        bool inPhase = false;
        for (uint8_t i = 0; i < phaseCount_; ++i) {
            acc += phases_[i].durMs;
            if (el < acc) {
                dropOff_  = (phases_[i].state == 2);
                coreOnly_ = (phases_[i].state == 1);
                inPhase   = true;
                break;
            }
        }
        if (!inPhase) {
            active_   = false;
            dropOff_  = false;
            coreOnly_ = false;
            scheduleNext(nowMs, level);
        }
    }
}

// ============================================================================
// VfdTubeFx — Boot Cold-Start, Pure-HW Scheme A Sleep & Semantic Element Wake
// ============================================================================

void VfdTubeFx::renderBootFrame(GfxCanvas& gfx, const DeviceSettings& cfg, const SensorSnapshot& snap,
                                uint8_t displayBri, bool showFrame, uint8_t titleStage,
                                uint8_t diagLines, bool showStubbornTail) {
    gfx.clear(false);

    // TUBE-1: Outer rounded diagnostic bezel
    if (showFrame) {
        gfx.drawRoundRect(46, 4, 204, 56, 2, true);
    }

    // TUBE-2 + TUBE-4: Title capsule (stage 1 = hollow filament outline, stage 2 = full solid pill)
    // Full title width anchors X so stubborn tail ignites in-place with zero horizontal shift!
    if (titleStage > 0) {
        const char* fullTitle   = (cfg.language == 1) ? "VFD 桌面交互终端 V3.8.30" : "VFD TERMINAL S3 V3.8.30";
        const char* prefixTitle = (cfg.language == 1) ? "VFD 桌面交互终端 V3.8."   : "VFD TERMINAL S3 V3.8.";
        const int tx = 148 - (gfx.measureTextMix(fullTitle) >> 1);
        const char* drawStr = showStubbornTail ? fullTitle : prefixTitle;

        if (titleStage == 1) {
            gfx.drawRoundRect(70, 8, 156, 11, 2, true);
            gfx.drawTextMix(tx, 9, drawStr, true);
        } else {
            gfx.fillRoundRect(70, 8, 156, 11, 2, true);
            gfx.drawTextMix(tx, 9, drawStr, false);
        }
    }

    // TUBE-3: Hardware self-test telemetry lines (progressive 0..3 line ignition)
    if (diagLines >= 1) {
        char line[48];
        snprintf(line, sizeof(line), "VFD: SPI2 253x63  B%u/8", static_cast<unsigned>(displayBri));
        gfx.drawText(56, 24, line, 1, true);

        if (diagLines >= 2) {
            snprintf(line, sizeof(line), "AHT:%s  RTC:%s",
                     snap.ahtOk ? "OK" : "--",
                     snap.rtcOk ? "OK" : "--");
            gfx.drawText(56, 36, line, 1, true);
        }

        if (diagLines >= 3) {
            snprintf(line, sizeof(line), "FS :%s  WIFI:%s  %s",
                     snap.sdMounted ? "OK" : "--",
                     cfg.wifiSsid[0] ? "STA" : "AP",
                     cfg.language == 1 ? "CN" : "EN");
            gfx.drawText(56, 48, line, 1, true);
        }
    }
}

void VfdTubeFx::waitTick(uint16_t ms) {
    while (ms > 0) {
        if (tickCb_) tickCb_();
        const uint16_t step = (ms > 5) ? 5 : ms;
        delay(step);
        ms -= step;
    }
}

void VfdTubeFx::playBootColdStart(VfdGp1247& vfd, GfxCanvas& gfx, const DeviceSettings& cfg, const SensorSnapshot& snap) {
    // V4.0: map 0..500 GP1247AI brightness to the legacy 1..8 tube-FX step domain.
    const uint8_t targetBri = clampBri((static_cast<int>(cfg.vfd_brightness) * 8 + 499) / 500);

    // Direct instant-on when FX disabled or igniteStyle == 0
    if (!cfg.tubeFxEnabled || cfg.tubeIgniteStyle == 0) {
        vfd.setBrightnessImmediate(tubeStepTo500(targetBri));
        renderBootFrame(gfx, cfg, snap, targetBri, true, 2, 3, true);
        vfd.invalidate();
        vfd.present();
        return;
    }

    // #FW-40: 4-level grayscale thermal filament + aged ballast double-strike boot (~960ms)
    if (gfx.grayEnabled() && gfx.rawLsb() != nullptr) {
        renderBootFrame(gfx, cfg, snap, targetBri, true, 2, 3, true);
        memcpy(wakeSnapFb_, gfx.raw(), sizeof(wakeSnapFb_));
        memcpy(wakeSnapLsb_, gfx.rawLsb(), sizeof(wakeSnapLsb_));
        vfd.setBrightnessImmediate(tubeStepTo500(targetBri));
        vfd.invalidate();
        const uint32_t t0 = millis();
        const uint32_t totalMs = 960UL;
        bool s1 = false, s2 = false;
        while (true) {
            const uint32_t el = millis() - t0;
            if (!s1 && el >= 240UL) { s1 = true; emitSpark(135); }
            if (!s2 && el >= 490UL) { s2 = true; emitSpark(220); }
            renderGrayBallastBootFrame(gfx, wakeSnapFb_, wakeSnapLsb_, el, totalMs);
            vfd.present(15);
            if (el >= totalMs) break;
            waitTick(16);
        }
        memcpy(gfx.raw(), wakeSnapFb_, sizeof(wakeSnapFb_));
        memcpy(gfx.rawLsb(), wakeSnapLsb_, sizeof(wakeSnapLsb_));
        vfd.present(15);
        return;
    }

    // FW-12 aligned styles: 0=off(instant), 1=柔和(CRISP softer/slower), 2=标准(HARD), 3=凌厉(fast CRISP)
    const bool hardMode = (cfg.tubeIgniteStyle == 2);
    const bool softMode = (cfg.tubeIgniteStyle == 1);
    const bool sharpMode = (cfg.tubeIgniteStyle >= 3);
    auto waitStyle = [&](uint16_t ms) {
        if (softMode) ms = static_cast<uint16_t>((ms * 6) / 5);
        else if (sharpMode) ms = static_cast<uint16_t>((ms * 2) / 3);
        waitTick(ms);
    };

    if (!hardMode) {
        // ---- FW-12: CRISP branch shared by 1=柔和 & 3=凌厉; style-scaled waits ----
        vfd.sendRawBrightness(2);
        renderBootFrame(gfx, cfg, snap, targetBri, true, 0, 0, false);
        vfd.invalidate();
        vfd.present();
        emitSpark(60);
        waitStyle(120);

        // TUBE-2 hollow title outline
        vfd.sendRawBrightness(3);
        renderBootFrame(gfx, cfg, snap, targetBri, true, 1, 0, false);
        vfd.present();
        emitSpark(95);
        waitStyle(110);

        // TUBE-2 solid title capsule + TUBE-3 all 3 self-test lines
        vfd.sendRawBrightness(5);
        renderBootFrame(gfx, cfg, snap, targetBri, true, 2, 3, false);
        vfd.present();
        emitSpark(140);
        waitStyle(150);

        // TUBE-4 stubborn tail crisp single strike (~3 ms local 14-col patch!)
        renderBootFrame(gfx, cfg, snap, targetBri, true, 2, 3, true);
        vfd.present();
        vfd.sendRawBrightness(6);
        emitSpark(190);
        waitStyle(65);

        renderBootFrame(gfx, cfg, snap, targetBri, true, 2, 3, false);
        vfd.present();
        vfd.sendRawBrightness(3);
        waitStyle(75);

        renderBootFrame(gfx, cfg, snap, targetBri, true, 2, 3, true);
        vfd.present();
        vfd.sendRawBrightness(clampBri(static_cast<int>(targetBri) + 2));
        emitSpark(235);
        waitStyle(110);

        vfd.setBrightnessImmediate(tubeStepTo500(targetBri));
        return;
    }

    // ---- V3.8.28 HARD (~1450 ms total): authentic physical-VFD progressive 4-zone ignition ----
    // TUBE-1: Outer bezel strike (B1 90ms -> B3 70ms -> B1 85ms -> B4 65ms)
    vfd.sendRawBrightness(1);
    renderBootFrame(gfx, cfg, snap, targetBri, true, 0, 0, false);
    vfd.invalidate();
    vfd.present();
    emitSpark(45);
    waitTick(90);

    vfd.sendRawBrightness(3);
    emitSpark(70);
    waitTick(70);

    vfd.sendRawBrightness(1);
    waitTick(85);

    vfd.sendRawBrightness(4);
    emitSpark(90);
    waitTick(65);

    // TUBE-2: Hollow thin-core title capsule: B2 110ms -> B1 75ms -> solid pill B4 120ms
    vfd.sendRawBrightness(2);
    renderBootFrame(gfx, cfg, snap, targetBri, true, 1, 0, false);
    vfd.present();
    emitSpark(105);
    waitTick(110);

    vfd.sendRawBrightness(1);
    waitTick(75);

    vfd.sendRawBrightness(4);
    renderBootFrame(gfx, cfg, snap, targetBri, true, 2, 0, false);
    vfd.present();
    emitSpark(130);
    waitTick(120);

    // TUBE-3: Hardware self-test 3 lines progressively light up
    vfd.sendRawBrightness(3);
    renderBootFrame(gfx, cfg, snap, targetBri, true, 2, 1, false);
    vfd.present();
    emitSpark(140);
    waitTick(95);

    vfd.sendRawBrightness(5);
    renderBootFrame(gfx, cfg, snap, targetBri, true, 2, 3, false);
    vfd.present();
    emitSpark(160);
    waitTick(90);

    vfd.sendRawBrightness(2);
    waitTick(75);

    vfd.sendRawBrightness(5);
    emitSpark(150);
    waitTick(80);

    // TUBE-4: Stubborn tail local 3-strike ignition
    renderBootFrame(gfx, cfg, snap, targetBri, true, 2, 3, true);
    vfd.present();
    vfd.sendRawBrightness(6);
    emitSpark(185);
    waitTick(75);

    renderBootFrame(gfx, cfg, snap, targetBri, true, 2, 3, false);
    vfd.present();
    vfd.sendRawBrightness(4);
    waitTick(95);

    renderBootFrame(gfx, cfg, snap, targetBri, true, 2, 3, true);
    vfd.present();
    vfd.sendRawBrightness(6);
    emitSpark(210);
    waitTick(60);

    renderBootFrame(gfx, cfg, snap, targetBri, true, 2, 3, false);
    vfd.present();
    vfd.sendRawBrightness(3);
    waitTick(85);

    renderBootFrame(gfx, cfg, snap, targetBri, true, 2, 3, true);
    vfd.present();
    vfd.sendRawBrightness(clampBri(static_cast<int>(targetBri) + 2));
    emitSpark(245);
    waitTick(120);

    if (targetBri < 8) {
        vfd.sendRawBrightness(clampBri(static_cast<int>(targetBri) + 1));
        waitTick(70);
    }
    vfd.setBrightnessImmediate(tubeStepTo500(targetBri));
}

void VfdTubeFx::playSleepTransition(VfdGp1247& vfd, uint8_t sleepStyle, uint8_t curBri, bool fxEnabled) {
    if (!fxEnabled || sleepStyle == 0 || !vfd.isPowered()) return;
    curBri = clampBri(curBri);

    // V3.8.30 P0-2: Reverted to V3.8.25 pure 3-byte hardware anode brightness afterglow (Scheme A),
    // with gently extended phosphor decay tail (~325 ms at B4..B8, crisp non-redundant steps at B1..B3).
    // Touches ZERO pixels and keeps VFD GRAM completely intact!
    if (curBri >= 4) {
        const uint8_t bDip = clampBri(static_cast<int>(curBri) - 2);
        const uint8_t b60  = clampBri((static_cast<int>(curBri) * 3 + 2) / 5);
        const uint8_t b35  = clampBri((static_cast<int>(curBri) * 7 + 10) / 20);

        vfd.sendRawBrightness(bDip);
        delay(45);

        // Final capacitor discharge micro-flash right before extinguishing
        vfd.sendRawBrightness(curBri);
        delay(32);

        vfd.sendRawBrightness(b60);
        delay(78);

        vfd.sendRawBrightness(b35);
        delay(82);

        vfd.sendRawBrightness(1);
        delay(88);
    } else if (curBri == 3) {
        vfd.sendRawBrightness(1);
        delay(45);

        vfd.sendRawBrightness(3);
        delay(32);

        vfd.sendRawBrightness(2);
        delay(95);

        vfd.sendRawBrightness(1);
        delay(110);
    } else if (curBri == 2) {
        vfd.sendRawBrightness(1);
        delay(45);

        vfd.sendRawBrightness(2);
        delay(34);

        vfd.sendRawBrightness(1);
        delay(125);
    } else {
        // curBri == 1: crisp micro-kick to B2 then hold B1 phosphor tail before HV off
        vfd.sendRawBrightness(2);
        delay(32);

        vfd.sendRawBrightness(1);
        delay(120);
    }
}

// ============================================================================
// V3.8.30-R2: Multi-zone asynchronous cold-cathode ignition engine
//   1:1 hardware port of the legacy VFD cold-start simulator (IgnitionZone):
//   per-zone burst trains -> phosphor sputter (0 / 25% / 50% / 100%) -> HV
//   overdrive -> solid lock, composed into the real 1-bit 253x63 panel.
// ============================================================================

uint8_t VfdTubeFx::clampBri(int v) {
    if (v < 1) return 1;
    if (v > 8) return 8;
    return static_cast<uint8_t>(v);
}

uint32_t VfdTubeFx::wakeRand(uint8_t zoneIdx, uint16_t salt) const {
    uint32_t s = wakeSeed_ ^
                 (static_cast<uint32_t>(zoneIdx) * 0x85EBCA6BUL) ^
                 (static_cast<uint32_t>(salt) * 0xC2B2AE35UL) ^
                 (static_cast<uint32_t>(wakeFrameIdx_) * 0x27D4EB2FUL);
    s ^= (s << 13);
    s ^= (s >> 17);
    s ^= (s << 5);
    return s;
}

// Convert one semantic zone descriptor into a physical burst-train state machine.
void VfdTubeFx::buildZone(uint8_t idx, const WakeZone& def, uint16_t totalMs, uint8_t fastMode) {
    ActiveZone& z = wakeZones_[idx];
    z.x = def.x;
    z.y = def.y;
    z.w = def.w;
    z.h = (def.h == 0) ? 1 : def.h;
    z.flags = def.flags;
    z.level = 0;
    z.jitter = 0;
    z.seed = static_cast<uint8_t>(wakeRand(idx, 7) & 0xFF);

    // --- start/lock ratios (%) with the simulator's ±4% organic jitter (FAST zones stay exact)
    int sPct = def.startPct;
    if (!(def.flags & WZ_FAST)) sPct += (static_cast<int>(wakeRand(idx, 3) % 81) - 40) / 10;
    if (sPct < 3) sPct = 3;
    if (sPct > 82) sPct = 82;
    int lPct = def.lockPct;
    if (lPct < sPct + 14) lPct = sPct + 14;
    if (lPct > 100) lPct = 100;

    uint32_t sMs = (static_cast<uint32_t>(sPct) * totalMs) / 100U;
    uint32_t lMs = (static_cast<uint32_t>(lPct) * totalMs) / 100U;

    // --- panel-bandwidth guard #1: squeeze every sputter window so only 4..6 zones ever
    //     sputter at the same instant (locked/preheating zones cost 0 dirty bytes).
    uint16_t spanMin = 110;
    uint16_t spanMax = 180;
    if (def.flags & WZ_FAST) {
        spanMin = 55;
        spanMax = 90;
    } else if (def.flags & WZ_STUBBORN) {
        spanMin = 180;
        spanMax = 240;
    }
    if (fastMode) spanMax = static_cast<uint16_t>(spanMax * 3 / 4); // CRISP: snappier windows

    if (sMs + spanMin > totalMs) sMs = (totalMs > spanMin) ? (totalMs - spanMin) : 0U;
    uint32_t span = (lMs > sMs) ? (lMs - sMs) : spanMin;
    if (span > spanMax) span = spanMax;
    if (span < spanMin) span = spanMin;
    if (sMs + span > totalMs && sMs < totalMs) span = totalMs - sMs;

    z.startMs = static_cast<uint16_t>(sMs);
    z.lockMs  = static_cast<uint16_t>(sMs + span);

    // --- burst train (simulator: fast = 1 burst, otherwise 2..4 according to aging)
    const float aging = static_cast<float>(wakeAgingPct_) * 0.01f;
    uint8_t bursts = (def.flags & WZ_FAST) ? 1 : static_cast<uint8_t>(2.0f + aging * 2.2f + 0.5f);
    if (bursts < 1) bursts = 1;
    if (bursts > 4) bursts = 4;
    z.burstCount = bursts;

    for (uint8_t i = 0; i < bursts; ++i) {
        const uint32_t b0 = sMs + (span * static_cast<uint32_t>(i)) / bursts;
        const uint32_t bLen = span / bursts;
        const uint32_t pct = 58U + (wakeRand(idx, static_cast<uint16_t>(20U + i)) % 29U); // 58..86 %
        uint32_t b1 = b0 + (bLen * pct) / 100U;
        if (b1 > z.lockMs) b1 = z.lockMs;
        if (b1 < b0 + 6U) b1 = b0 + 6U;
        z.burstT0[i] = static_cast<uint16_t>(b0);
        z.burstT1[i] = static_cast<uint16_t>((b1 > 65535UL) ? 65535UL : b1);
        // amplitude ramp: 107 .. 240 (identical curve to the simulator's 0.42 .. 0.94)
        z.burstAmp[i] = (bursts <= 1)
            ? static_cast<uint8_t>(150)
            : static_cast<uint8_t>(107 + (static_cast<uint16_t>(i) * 133U) / static_cast<uint16_t>(bursts - 1));
    }
}

// Per-zone physics evaluation: returns the 0..3 phosphor level, stores 1px jitter in z.jitter.
uint8_t VfdTubeFx::evaluateZone(uint8_t idx, ActiveZone& z, uint16_t t) {
    z.jitter = 0;
    if (t < z.startMs) return 0;             // PREHEAT: dark, charges the anode rail
    if (t < z.lockMs) {                      // SPUTTERING: micro-arc burst train
        int8_t activeBurst = -1;
        for (uint8_t i = 0; i < z.burstCount; ++i) {
            if (t >= z.burstT0[i] && t <= z.burstT1[i]) {
                activeBurst = static_cast<int8_t>(i);
                break;
            }
        }
        if (activeBurst < 0) return 0;       // between bursts: the arc extinguishes

        const float aging = static_cast<float>(wakeAgingPct_) * 0.01f;
        const float freq = 75.0f + aging * 45.0f;                                   // 75..110 Hz
        const float wave = 0.55f + 0.45f * sinf(static_cast<float>(t) * 0.0062831853f * freq +
                                                static_cast<float>(z.seed));
        const uint32_t dropRoll = wakeRand(idx, 31) & 0xFFU;
        const bool dropout = dropRoll < static_cast<uint32_t>(255.0f * (0.12f + 0.32f * aging));
        const float amp = static_cast<float>(z.burstAmp[activeBurst]) * (1.0f / 255.0f);
        float val = amp * wave * (dropout ? 0.15f : 1.0f);
        if (val < 0.0f) val = 0.0f;
        const float v255 = val * 255.0f;

        uint8_t lvl = (v255 < 38.0f) ? 0 : (v255 < 120.0f) ? 1 : (v255 < 205.0f) ? 2 : 3;

        // WZ_SPARSE_SPARK: the first third of the window only ever sparks 25% sparsely
        if ((z.flags & WZ_SPARSE_SPARK) && lvl > 1) {
            const uint16_t third = static_cast<uint16_t>((z.lockMs - z.startMs) / 3U);
            if (t < static_cast<uint16_t>(z.startMs + third)) lvl = 1;
        }

        // 1px vertical sync micro-jitter: restrained (~0.18 * aging) and only on strong arcs
        if (!(z.flags & WZ_NO_JITTER) && aging > 0.25f && lvl >= 2) {
            const uint32_t jitRoll = wakeRand(idx, 47) & 0xFFU;
            if (jitRoll < static_cast<uint32_t>(255.0f * 0.18f * aging)) {
                z.jitter = ((wakeRand(idx, 53) & 1U) != 0U) ? 1 : -1;
            }
        }
        return lvl;
    }
    return 3;                                // OVERDRIVE / LOCKED: 100% solid phosphor
}

// Compose every visible zone into the real 253x63 band framebuffer (FW-37: true 4-level gray cold-cathode!).
void VfdTubeFx::composeZones(GfxCanvas& gfx) {
    uint8_t (*dst)[VfdGp1247::WIDTH] = gfx.raw();
    uint8_t (*dstLsb)[VfdGp1247::WIDTH] = gfx.rawLsb() ? *gfx.rawLsb() : nullptr;
    memset(dst, 0, sizeof(wakeSnapFb_));
    if (dstLsb) memset(dstLsb, 0, sizeof(wakeSnapLsb_));
    const bool useGray = wakeSnapGray_ && gfx.grayEnabled() && (dstLsb != nullptr);

    for (uint8_t i = 0; i < wakeZoneCount_; ++i) {
        const ActiveZone& z = wakeZones_[i];
        if (z.level == 0) continue;

        uint16_t w = (z.w == 0) ? static_cast<uint16_t>(VfdGp1247::WIDTH) : z.w;
        if (z.x >= VfdGp1247::WIDTH) continue;
        if (static_cast<uint32_t>(z.x) + w > static_cast<uint32_t>(VfdGp1247::WIDTH)) {
            w = static_cast<uint16_t>(VfdGp1247::WIDTH - z.x);
        }
        const uint8_t hh = (z.h == 0) ? 1 : z.h;
        const int jit = static_cast<int>(z.jitter);

        for (uint8_t ry = 0; ry < hh; ++ry) {
            const int srcY = static_cast<int>(z.y) + ry;
            if (srcY > VfdGp1247::HEIGHT - 1) break;
            int dstY = srcY - jit;
            if (dstY < static_cast<int>(z.y)) dstY = z.y;
            if (dstY > static_cast<int>(z.y) + hh - 1) dstY = static_cast<int>(z.y) + hh - 1;
            if (dstY < 0 || dstY > VfdGp1247::HEIGHT - 1) continue;

            const uint8_t dBit = static_cast<uint8_t>(0x80u >> (dstY & 7));
            const uint8_t sMask = static_cast<uint8_t>(0x80u >> (srcY & 7));
            const uint8_t* sRow = wakeSnapFb_[srcY >> 3];
            const uint8_t* sLsbRow = useGray ? wakeSnapLsb_[srcY >> 3] : nullptr;
            uint8_t* dRow = dst[dstY >> 3];
            uint8_t* dLsbRow = useGray ? dstLsb[dstY >> 3] : nullptr;

            for (uint16_t rx = 0; rx < w; ++rx) {
                const uint16_t sx = static_cast<uint16_t>(z.x + rx);
                if (useGray) {
                    const uint8_t tgtMsb = (sRow[sx] & sMask) ? 2u : 0u;
                    const uint8_t tgtLsb = (sLsbRow[sx] & sMask) ? 1u : 0u;
                    const uint8_t tgtLv = static_cast<uint8_t>(tgtMsb | tgtLsb);
                    if (tgtLv == 0) continue;
                    // Smooth physical cold-cathode ignition: L1 preheat -> L2 glow -> locked target level
                    const uint8_t outLv = (z.level < tgtLv) ? z.level : tgtLv;
                    if (outLv & 0x02u) dRow[sx] |= dBit;
                    if (outLv & 0x01u) dLsbRow[sx] |= dBit;
                    continue;
                }
                if ((sRow[sx] & sMask) == 0) continue;
                if (z.level == 1) {
                    // 25% sparse phosphor sparks (zone-fixed Bayer mask, never re-phased)
                    if ((((sx + z.seed) & 1) != 0) || (((dstY + (z.seed >> 1)) & 1) != 0)) continue;
                } else if (z.level == 2) {
                    // 50% half-lit filament (zone-fixed checkerboard mask)
                    if ((((sx ^ dstY) ^ (z.seed & 1)) & 1) != 0) continue;
                }
                dRow[sx] |= dBit;
            }
        }
    }
}

// ============================================================================
// #FW-41: True Neon Tube Skeleton-First 4-Level Physical Phosphor Engine
//   1:1 spiritual upgrade of 256x64 VFD Neon Tube Physics Simulator (COLD_START_HARD):
//     - Zero heap allocation (2-bit packed static morphological layer map = 4,032 B)
//     - 2-pass morphological erosion classifies every lit pixel into:
//         1 = CORE  (inner glowing filament skeleton; thin 1px strokes preserved!)
//         2 = MID   (middle ionization ring hugging skeleton)
//         3 = OUTER (outermost stroke edge)
//     - 4 independent physical tubes (TUBE-1..4) with staggered delays 0/+45/+90/+145ms
//       (TUBE-4 = lagging faulty digit struggling twice before catching up!)
// ============================================================================
static inline uint8_t sampleSnapGray(const uint8_t msb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                                     const uint8_t lsb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                                     int x, int y) {
    if (static_cast<unsigned>(x) >= VfdGp1247::WIDTH || static_cast<unsigned>(y) >= VfdGp1247::HEIGHT) return 0;
    const uint8_t mask = static_cast<uint8_t>(0x80u >> (y & 7));
    const int b = y >> 3;
    return static_cast<uint8_t>(((msb[b][x] & mask) ? 2u : 0u) | ((lsb[b][x] & mask) ? 1u : 0u));
}

static constexpr int NEON_ROW_BYTES = (VfdGp1247::WIDTH + 3) / 4; // 64 bytes/row * 63 = 4032 B
static uint8_t gNeonLayer[VfdGp1247::HEIGHT][NEON_ROW_BYTES];
static uint32_t gNeonCacheHash = 0;

static inline uint8_t getNeonLayer(int x, int y) {
    if (static_cast<unsigned>(x) >= VfdGp1247::WIDTH || static_cast<unsigned>(y) >= VfdGp1247::HEIGHT) return 0;
    return static_cast<uint8_t>((gNeonLayer[y][x >> 2] >> ((x & 3) * 2)) & 0x03u);
}

static inline void setNeonLayer(int x, int y, uint8_t lv) {
    const int byteIdx = x >> 2;
    const int shift = (x & 3) * 2;
    gNeonLayer[y][byteIdx] = static_cast<uint8_t>((gNeonLayer[y][byteIdx] & ~(0x03u << shift)) | ((lv & 0x03u) << shift));
}

static void ensureNeonLayers(const uint8_t snapMsb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                             const uint8_t snapLsb[VfdGp1247::BANDS][VfdGp1247::WIDTH]) {
    // Fast FNV-1a fingerprint so erosion runs only once per unique snapshot frame!
    uint32_t h = 2166136261UL;
    for (int b = 0; b < VfdGp1247::BANDS; ++b) {
        for (int x = 0; x < VfdGp1247::WIDTH; x += 2) {
            h = (h ^ snapMsb[b][x]) * 16777619UL;
            h = (h ^ snapLsb[b][x]) * 16777619UL;
        }
    }
    if (h == gNeonCacheHash) return;
    gNeonCacheHash = h;
    memset(gNeonLayer, 0, sizeof(gNeonLayer));

    const int W = VfdGp1247::WIDTH;
    const int H = VfdGp1247::HEIGHT;
    // Pass 1: OUTER = lit pixel touching background (4-neighbor); interior starts as MID (2)
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (sampleSnapGray(snapMsb, snapLsb, x, y) == 0) continue;
            const bool nU = sampleSnapGray(snapMsb, snapLsb, x, y - 1) > 0;
            const bool nD = sampleSnapGray(snapMsb, snapLsb, x, y + 1) > 0;
            const bool nL = sampleSnapGray(snapMsb, snapLsb, x - 1, y) > 0;
            const bool nR = sampleSnapGray(snapMsb, snapLsb, x + 1, y) > 0;
            if (nU && nD && nL && nR) setNeonLayer(x, y, 2); // interior candidate
            else                      setNeonLayer(x, y, 3); // OUTER skin
        }
    }
    // Pass 2: Erode interior again -> true deep skeleton = CORE (1); border of interior = MID (2)
    // Also promote 1px/2px thin strokes (where NO nearby CORE pixel exists) to CORE so tiny text stays legible!
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (getNeonLayer(x, y) != 2) continue;
            const bool iU = (getNeonLayer(x, y - 1) == 2 || getNeonLayer(x, y - 1) == 1);
            const bool iD = (getNeonLayer(x, y + 1) == 2 || getNeonLayer(x, y + 1) == 1);
            const bool iL = (getNeonLayer(x - 1, y) == 2 || getNeonLayer(x - 1, y) == 1);
            const bool iR = (getNeonLayer(x + 1, y) == 2 || getNeonLayer(x + 1, y) == 1);
            if (iU && iD && iL && iR) setNeonLayer(x, y, 1); // deep inner CORE skeleton!
        }
    }
    // Preserve thin strokes (e.g. 1-2px tiny date/labels): if an OUTER pixel has NO CORE/MID 8-neighbor, make it CORE
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (getNeonLayer(x, y) != 3) continue;
            bool hasThickNeighbor = false;
            for (int dy = -1; dy <= 1 && !hasThickNeighbor; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    const uint8_t nl = getNeonLayer(x + dx, y + dy);
                    if (nl == 1 || nl == 2) { hasThickNeighbor = true; break; }
                }
            }
            if (!hasThickNeighbor) setNeonLayer(x, y, 1);
        }
    }
}

static uint32_t fxXorShift(uint32_t& s) {
    if (s == 0) s = 0x6D2B79F5UL;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

static inline int neonTubeXToId(int x) {
    if (x < 64)  return 0;
    if (x < 128) return 1;
    if (x < 192) return 2;
    return 3;
}

// #FW-42: Exact 11-step COLD_START_HARD ionization sequence from HTML Neon Tube Physics Simulator
struct NeonHardStep {
    uint16_t durMs;
    uint8_t  lum;       // 0..3 (L0..L3)
    bool     coreOnly;
    bool     spark;
    bool     injectEmp;
};
static constexpr NeonHardStep kColdStartHard[11] = {
    { 170, 0, true,  false, false }, // 0: HV charge dark
    {  22, 1, true,  true,  false }, // 1: tentative L1 skeleton micro-flash + crack
    { 150, 0, true,  false, false }, // 2: dark gap
    {  35, 2, true,  true,  false }, // 3: L2 skeleton strike + crack
    {  85, 0, true,  false, false }, // 4: dark gap
    {  45, 3, true,  true,  true  }, // 5: strong L3 skeleton strike + EMP (~0.85)!
    {  30, 1, false, false, false }, // 6: L1 phosphor afterglow
    {  18, 2, true,  true,  false }, // 7: L2 skeleton re-strike + crack
    { 115, 1, false, false, false }, // 8: L1 faint afterglow
    {  55, 3, true,  true,  false }, // 9: full L3 glowing core lock + crack
    { 140, 3, false, false, false }, // 10: radial outer ionization expansion (mid->outer->full)
};

void VfdTubeFx::renderGrayEmpOverlay(GfxCanvas& gfx, float empEnergy, int dropTube, uint32_t frameTick) {
    if (empEnergy < 0.04f || !gfx.grayEnabled() || gfx.rawLsb() == nullptr) return;
    const int W = VfdGp1247::WIDTH;
    const int H = VfdGp1247::HEIGHT;
    uint32_t rng = 0x9E3779B9UL ^ (frameTick * 2654435761UL);

    // 1) Optional single-tube brief blackout drop during severe EMP
    if (dropTube >= 0 && dropTube < 4) {
        const int x0 = dropTube * 64;
        const int x1 = (dropTube == 3) ? W : (x0 + 64);
        gfx.fillRectGray(x0, 0, x1 - x0, H, GfxCanvas::GRAY_0);
    }

    // 2) 60Hz AC hum ripple modulation — ONLY on strong EMP (>0.58f), keep short lightning EMP crisp & clean!
    if (empEnergy > 0.58f) {
        const float acHum = sinf(static_cast<float>(frameTick) * 1.9f);
        if (fabsf(acHum) > 0.45f) {
            const int bandOff = static_cast<int>(frameTick & 3u);
            for (int y = bandOff; y < H; y += 4) {
                for (int x = 0; x < W; ++x) {
                    const uint8_t lv = gfx.getPixelGray(x, y);
                    if (lv >= 2) gfx.setPixelGray(x, y, static_cast<uint8_t>(lv - 1));
                }
            }
        }
    }

    // 3) Localized 1~2px horizontal scanline tearing (short EMP: 2~3 clean tears; full EMP: up to 6)
    if (empEnergy > 0.08f) {
        int tearLines = static_cast<int>(floorf(empEnergy * 6.0f));
        if (empEnergy <= 0.55f && tearLines > 3) tearLines = 3;
        if (empEnergy > 0.20f && tearLines < 2) tearLines = 2;
        uint8_t rowBuf[VfdGp1247::WIDTH];
        for (int t = 0; t < tearLines; ++t) {
            const uint32_t r = fxXorShift(rng);
            if ((r & 0xFFu) > static_cast<uint32_t>(empEnergy * 255.0f)) continue;
            const int ty = static_cast<int>((r >> 8) % static_cast<uint32_t>(H));
            const int dir = ((r >> 16) & 1u) ? 1 : -1;
            const int mag = 1 + static_cast<int>((r >> 17) & 1u); // +-1..2px
            const int shift = dir * mag;
            for (int x = 0; x < W; ++x) rowBuf[x] = gfx.getPixelGray(x, ty);
            for (int x = 0; x < W; ++x) {
                const int sx = x - shift;
                gfx.setPixelGray(x, ty, (sx >= 0 && sx < W) ? rowBuf[sx] : static_cast<uint8_t>(GfxCanvas::GRAY_0));
            }
        }

        // 4) Random high-frequency snow noise dots (short EMP stays restrained <= 12 sparks!)
        int noiseDots = static_cast<int>(floorf(empEnergy * 36.0f));
        if (empEnergy <= 0.55f && noiseDots > 12) noiseDots = 12;
        for (int n = 0; n < noiseDots; ++n) {
            const uint32_t r = fxXorShift(rng);
            const int nx = static_cast<int>(r % static_cast<uint32_t>(W));
            const int ny = static_cast<int>((r >> 10) % static_cast<uint32_t>(H));
            const uint8_t cur = gfx.getPixelGray(nx, ny);
            const uint8_t sparkLv = ((r >> 19) & 1u) ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_1;
            gfx.setPixelGray(nx, ny, (cur == 0) ? sparkLv : static_cast<uint8_t>(GfxCanvas::GRAY_0));
        }
    }
}

void VfdTubeFx::renderGrayBallastBootFrame(GfxCanvas& gfx,
                                           const uint8_t snapMsb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                                           const uint8_t snapLsb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                                           uint32_t elapsedMs, uint32_t totalMs,
                                           float empOverride, uint32_t seed) {
    // #FW-44: smoothly scale 11-step timeline when running crisp 680ms wakeAnimMode=1
    if (totalMs > 0 && totalMs != 1060UL) {
        elapsedMs = (elapsedMs * 1060UL) / totalMs;
    }
    ensureNeonLayers(snapMsb, snapLsb);
    const int W = VfdGp1247::WIDTH;
    const int H = VfdGp1247::HEIGHT;
    gfx.clear(false);

    // 4 independent physical neon tubes with staggered HTML offsets (TUBE-4 = lagging faulty tube!)
    static const uint16_t TUBE_DELAY[4] = { 0, 45, 90, 145 };
    uint8_t cLv[4]{}, mLv[4]{}, oLv[4]{};
    float empAuto = 0.0f;

    for (int t = 0; t < 4; ++t) {
        if (elapsedMs < TUBE_DELAY[t]) continue;
        const uint32_t lt = elapsedMs - TUBE_DELAY[t];
        // Slight per-tube organic duration variance (0.90..1.10 on steps 1..10)
        uint32_t acc = 0;
        bool found = false;
        for (int s = 0; s < 11; ++s) {
            uint32_t dur = kColdStartHard[s].durMs;
            if (s > 0 && seed != 0) {
                const uint32_t h = ((seed ^ (static_cast<uint32_t>(t) * 1103515245UL + static_cast<uint32_t>(s) * 12345UL)) >> 8) & 0xFFu;
                const int pct = 92 + static_cast<int>(h % 17u); // 92%..108%
                dur = (dur * static_cast<uint32_t>(pct)) / 100UL;
                if (dur < 12UL) dur = 12UL;
            }
            if (lt < acc + dur) {
                const uint32_t inStep = lt - acc;
                const NeonHardStep& st = kColdStartHard[s];
                if (st.injectEmp) {
                    const float p = static_cast<float>(inStep) / 16.0f;
                    const float e = 0.85f * powf(0.94f, p);
                    if (e > empAuto) empAuto = e;
                } else if (s > 5 && s < 10) {
                    const float since5 = static_cast<float>(lt - 462UL) / 16.0f;
                    if (since5 > 0.0f) {
                        const float e = 0.85f * powf(0.94f, since5);
                        if (e > empAuto) empAuto = e;
                    }
                }
                if (s == 10) {
                    // Radial outer ionization expansion: core=L3/mid=L1 -> mid=L2/outer=L1 -> full!
                    if      (inStep < 45UL) { cLv[t] = 3; mLv[t] = 1; oLv[t] = 0; }
                    else if (inStep < 95UL) { cLv[t] = 3; mLv[t] = 2; oLv[t] = 1; }
                    else                    { cLv[t] = 3; mLv[t] = 3; oLv[t] = 3; }
                } else if (st.coreOnly) {
                    cLv[t] = st.lum; mLv[t] = 0; oLv[t] = 0;
                } else {
                    cLv[t] = st.lum; mLv[t] = st.lum; oLv[t] = st.lum;
                }
                found = true;
                break;
            }
            acc += dur;
        }
        if (!found) {
            cLv[t] = 3; mLv[t] = 3; oLv[t] = 3;
        }
    }

    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const uint8_t tgt = sampleSnapGray(snapMsb, snapLsb, x, y);
            if (tgt == 0) continue;
            const uint8_t layer = getNeonLayer(x, y);
            const int tid = neonTubeXToId(x);
            const uint8_t cap = (layer == 1) ? cLv[tid] : ((layer == 2) ? mLv[tid] : oLv[tid]);
            if (cap == 0) continue;
            gfx.setPixelGray(x, y, (cap < tgt) ? cap : tgt);
        }
    }

    const float emp = (empOverride >= 0.0f) ? empOverride : empAuto;
    if (emp >= 0.04f) {
        renderGrayEmpOverlay(gfx, emp, -1, elapsedMs / 16UL);
    }
}

void VfdTubeFx::applyGrayBallastTwitch(GfxCanvas& gfx, uint32_t nowMs, uint8_t agedBallast,
                                       int8_t forceMode, SparkCb sparkCb, uint8_t agingFreq,
                                       int16_t rx0, int16_t ry0, int16_t rx1, int16_t ry1) {
    if (agedBallast == 0 || !gfx.grayEnabled() || gfx.rawLsb() == nullptr) return;
    // #FW-44: STRICT single-digit rect isolation — if no valid digitRect was registered, do nothing!
    if (rx0 < 0 || ry0 < 0 || rx1 <= rx0 || ry1 <= ry0) return;
    const int bx0 = (rx0 < 0) ? 0 : rx0;
    const int by0 = (ry0 < 0) ? 0 : ry0;
    const int bx1 = (rx1 >= GfxCanvas::W) ? (GfxCanvas::W - 1) : rx1;
    const int by1 = (ry1 >= GfxCanvas::H) ? (GfxCanvas::H - 1) : ry1;
    if (bx1 <= bx0 || by1 <= by0) return;

    static uint32_t sLastTickMs = 0;
    static uint8_t  sDropLeft = 0;
    static uint8_t  sDropMode = 0; // 1 = coreOnly L1/L2, 2 = brief blackout
    static uint32_t sRng = 0xC0DECAFEUL;

    uint8_t activeMode = 0;
    if (forceMode >= 0) {
        activeMode = static_cast<uint8_t>(forceMode);
    } else {
        if (sLastTickMs == 0 || (nowMs - sLastTickMs) >= 16UL) {
            sLastTickMs = nowMs;
            if (sDropLeft > 0) {
                sDropLeft--;
            } else {
                const uint32_t r = fxXorShift(sRng);
                static constexpr uint32_t kFreqThresh[4] = { 3u, 8u, 15u, 28u };
                const uint32_t thresh = kFreqThresh[(agingFreq <= 3) ? agingFreq : 1];
                if ((r % 1000u) < thresh) {
                    sDropLeft = 1u + static_cast<uint8_t>((r >> 12) & 1u);
                    sDropMode = ((r >> 14) & 1u) ? 2u : 1u;
                    if (sparkCb) sparkCb(85);
                }
            }
        }
        if (sDropLeft > 0) activeMode = sDropMode;
    }

    if (activeMode == 0) return;
    if (activeMode == 2) {
        // Brief blackout STRICTLY inside registered single-digit bounding box!
        gfx.fillRectGray(bx0, by0, bx1 - bx0 + 1, by1 - by0 + 1, GfxCanvas::GRAY_0);
        return;
    }
    // activeMode == 1: #FW-44 TRUE FULL-SCREEN 253x63 DISTANCE-TRANSFORM INNER CORE SKELETON!
    //   - dist == 1 (OUTER outermost 1px rim) -> L0 pure black (NEVER a hollow outer box!)
    //   - dist == 2 (MID) -> L0 on thick strokes; L1 ONLY on thin strokes (<=4px, no dist>=3 in 5x5)
    //   - dist >= 3 (TRUE inset inner filament core >=2px inside every edge!) -> L2/L3 crisp core!
    constexpr int W = GfxCanvas::W;
    constexpr int H = GfxCanvas::H;
    static uint8_t* sDistBuf = nullptr;
    if (!sDistBuf) {
#if defined(ESP32)
        sDistBuf = static_cast<uint8_t*>(heap_caps_malloc(W * H, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!sDistBuf) sDistBuf = static_cast<uint8_t*>(malloc(W * H));
#else
        sDistBuf = static_cast<uint8_t*>(malloc(W * H));
#endif
        if (!sDistBuf) return;
    }
    auto sDistAt = [&](int x, int y) -> uint8_t& { return sDistBuf[y * W + x]; };
    // Pass 1: forward 4-connected Manhattan distance from L0 background across ENTIRE 253x63 canvas
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (gfx.getPixelGray(x, y) == 0) {
                sDistAt(x, y) = 0;
            } else if (x == 0 || y == 0 || x == W - 1 || y == H - 1) {
                sDistAt(x, y) = 1;
            } else {
                uint8_t d = 250;
                if (sDistAt(x, y - 1) < d) d = sDistAt(x, y - 1);
                if (sDistAt(x - 1, y) < d) d = sDistAt(x - 1, y);
                sDistAt(x, y) = static_cast<uint8_t>(d + 1);
            }
        }
    }
    // Pass 2: backward sweep completes exact distance-to-background transform
    for (int y = H - 2; y >= 1; --y) {
        for (int x = W - 2; x >= 1; --x) {
            uint8_t d = sDistAt(x, y);
            if (d == 0) continue;
            if (sDistAt(x, y + 1) + 1 < d) d = static_cast<uint8_t>(sDistAt(x, y + 1) + 1);
            if (sDistAt(x + 1, y) + 1 < d) d = static_cast<uint8_t>(sDistAt(x + 1, y) + 1);
            sDistAt(x, y) = d;
        }
    }
    // Apply strictly inside registered single-digit box [bx0..bx1, by0..by1]
    for (int y = by0; y <= by1; ++y) {
        for (int x = bx0; x <= bx1; ++x) {
            const uint8_t d = sDistAt(x, y);
            if (d == 0) continue;
            if (d == 1) {
                // Outermost 1px edge -> MUST be L0 pure black!
                gfx.setPixelGray(x, y, GfxCanvas::GRAY_0);
            } else if (d == 2) {
                // Check 5x5 neighborhood for any true core (dist >= 3)
                bool hasDeepCore = false;
                const int wy0 = (y - 2 < 0) ? 0 : (y - 2);
                const int wy1 = (y + 2 >= H) ? (H - 1) : (y + 2);
                const int wx0 = (x - 2 < 0) ? 0 : (x - 2);
                const int wx1 = (x + 2 >= W) ? (W - 1) : (x + 2);
                for (int wy = wy0; wy <= wy1 && !hasDeepCore; ++wy) {
                    for (int wx = wx0; wx <= wx1; ++wx) {
                        if (sDistAt(wx, wy) >= 3) { hasDeepCore = true; break; }
                    }
                }
                gfx.setPixelGray(x, y, hasDeepCore ? GfxCanvas::GRAY_0 : GfxCanvas::GRAY_1);
            } else if (d == 3) {
                gfx.setPixelGray(x, y, GfxCanvas::GRAY_2);
            } else {
                // Deep center axis (dist >= 4) -> crisp L3 glowing inner tube filament!
                gfx.setPixelGray(x, y, GfxCanvas::GRAY_3);
            }
        }
    }
}

void VfdTubeFx::triggerEmpPulse(uint32_t nowMs, float strength, bool allowTubeDrop) {
    if (strength < 0.1f) strength = 0.1f;
    if (strength > 1.0f) strength = 1.0f;
    if (strength > empEnergy_) empEnergy_ = strength;
    empLastTickMs_ = nowMs;
    empFrameTick_ = nowMs / 16UL;
    empAllowDrop_ = allowTubeDrop;
    empRng_ ^= (nowMs * 2654435761UL) | 1UL;
    if (allowTubeDrop) {
        empDropTube_ = static_cast<int8_t>(fxXorShift(empRng_) & 3u);
        empDropFrames_ = 2;
        emitSpark(static_cast<uint8_t>(constrain(static_cast<int>(strength * 230.0f), 60, 240)));
    } else {
        // #FW-46: thunderstorm lightning uses per-digit non-destructive neon FX in AppClock;
        // never wipe 1/4 of the screen or spray snow onto empty sky!
        empDropTube_ = -1;
        empDropFrames_ = 0;
    }
}

void VfdTubeFx::applyEmpIfActive(GfxCanvas& gfx, uint32_t nowMs) {
    if (empEnergy_ < 0.01f) {
        empEnergy_ = 0.0f;
        empDropTube_ = -1;
        empDropFrames_ = 0;
        return;
    }
    if (empLastTickMs_ == 0 || (nowMs - empLastTickMs_) >= 16UL) {
        empLastTickMs_ = nowMs;
        empFrameTick_++;
        empEnergy_ *= 0.94f;
        if (empEnergy_ < 0.01f) empEnergy_ = 0.0f;
        if (empDropFrames_ > 0) {
            empDropFrames_--;
        } else if (empAllowDrop_ && empEnergy_ > 0.05f && ((fxXorShift(empRng_) & 0xFFu) < static_cast<uint32_t>(empEnergy_ * 56.0f))) {
            empDropTube_ = static_cast<int8_t>(fxXorShift(empRng_) & 3u);
            empDropFrames_ = 1 + static_cast<uint8_t>(fxXorShift(empRng_) & 1u);
            emitSpark(static_cast<uint8_t>(constrain(static_cast<int>(empEnergy_ * 200.0f), 60, 240)));
        } else {
            empDropTube_ = -1;
        }
    }
    if (empAllowDrop_ && empEnergy_ >= 0.04f) {
        renderGrayEmpOverlay(gfx, empEnergy_, (empDropFrames_ > 0) ? empDropTube_ : -1, empFrameTick_);
    }
}

void VfdTubeFx::renderGraySleepFrame(GfxCanvas& gfx,
                                     const uint8_t snapMsb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                                     const uint8_t snapLsb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                                     uint32_t elapsedMs, uint32_t totalMs) {
    const int W = GfxCanvas::W;
    const int H = GfxCanvas::H;
    const int cy = 31;
    const int cx = 126;
    gfx.clear(false);
    if (elapsedMs >= totalMs) return;

    // 0..130ms: Stepped phosphor decay (L3->L2, L2->L1, L1->L0)
    if (elapsedMs < 130UL) {
        const uint8_t drop = (elapsedMs < 55UL) ? 0 : (elapsedMs < 95UL ? 1 : 2);
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                const uint8_t lv = sampleSnapGray(snapMsb, snapLsb, x, y);
                if (lv > drop) gfx.setPixelGray(x, y, static_cast<uint8_t>(lv - drop));
            }
        }
        return;
    }

    // 130..270ms: Vertical beam collapse symmetrically around y=31 into L3 core + L1 feathered halo
    if (elapsedMs < 270UL) {
        const float p = static_cast<float>(elapsedMs - 130UL) / 140.0f;
        const float e = p * p * (3.0f - 2.0f * p); // smoothstep
        const float halfH = 31.0f * (1.0f - e) + 1.0f;
        if (halfH > 3.5f) {
            for (int dy = -static_cast<int>(ceilf(halfH)); dy <= static_cast<int>(ceilf(halfH)); ++dy) {
                const int dstY = cy + dy;
                if (static_cast<unsigned>(dstY) >= static_cast<unsigned>(H)) continue;
                const float normY = (static_cast<float>(dy) / halfH) * 0.5f + 0.5f;
                const int srcY = constrain(static_cast<int>(lroundf(normY * (H - 1))), 0, H - 1);
                const bool nearEdge = (fabsf(static_cast<float>(dy)) >= halfH - 1.5f);
                for (int x = 0; x < W; ++x) {
                    const uint8_t lv = sampleSnapGray(snapMsb, snapLsb, x, srcY);
                    if (lv == 0) continue;
                    // Concentrate energy as beam compresses vertically
                    uint8_t outLv = (halfH < 10.0f) ? GfxCanvas::GRAY_3 : ((lv >= 2) ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_1);
                    if (nearEdge && halfH < 12.0f) outLv = GfxCanvas::GRAY_1;
                    gfx.setPixelGray(x, dstY, outLv);
                }
            }
        }
        // Horizontal L3 core scan line + L1 feathered halo emerges strongly in final collapse
        if (e > 0.35f) {
            gfx.drawHLineGray(0, cy, W, GfxCanvas::GRAY_3);
            if (e > 0.55f) {
                gfx.drawHLineGray(0, cy - 1, W, GfxCanvas::GRAY_1);
                gfx.drawHLineGray(0, cy + 1, W, GfxCanvas::GRAY_1);
                if (e > 0.80f) {
                    gfx.drawHLineGray(4, cy - 2, W - 8, GfxCanvas::GRAY_1);
                    gfx.drawHLineGray(4, cy + 2, W - 8, GfxCanvas::GRAY_1);
                }
            }
        }
        return;
    }

    // 270..380ms: Horizontal beam shrinks into center dot (126,31) then fades L3->L2->L1->L0
    const float p = static_cast<float>(elapsedMs - 270UL) / 110.0f;
    if (p < 0.52f) {
        const float q = p / 0.52f;
        const int halfW = static_cast<int>(lroundf(126.0f * (1.0f - q * q)));
        if (halfW >= 2) {
            gfx.drawHLineGray(cx - halfW, cy, halfW * 2 + 1, GfxCanvas::GRAY_3);
            gfx.drawHLineGray(cx - halfW + 2, cy - 1, max(0, (halfW - 2) * 2 + 1), GfxCanvas::GRAY_1);
            gfx.drawHLineGray(cx - halfW + 2, cy + 1, max(0, (halfW - 2) * 2 + 1), GfxCanvas::GRAY_1);
        }
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx)
                if (dx * dx + dy * dy <= 5) gfx.setPixelGray(cx + dx, cy + dy, GfxCanvas::GRAY_3);
    } else {
        const float q = (p - 0.52f) / 0.48f;
        const uint8_t dotLv = (q < 0.30f) ? GfxCanvas::GRAY_3 : ((q < 0.62f) ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_1);
        const float rad = (q < 0.30f) ? 3.2f : ((q < 0.62f) ? 2.4f : 1.5f);
        const int ir = static_cast<int>(ceilf(rad + 1.0f));
        for (int dy = -ir; dy <= ir; ++dy) {
            for (int dx = -ir; dx <= ir; ++dx) {
                const float d2 = static_cast<float>(dx * dx + dy * dy);
                if (d2 <= rad * rad) gfx.setPixelGray(cx + dx, cy + dy, dotLv);
                else if (dotLv >= 2 && d2 <= (rad + 1.5f) * (rad + 1.5f)) gfx.setPixelGray(cx + dx, cy + dy, GfxCanvas::GRAY_1);
            }
        }
    }
}

void VfdTubeFx::renderGrayWakeFrame(GfxCanvas& gfx,
                                    const uint8_t snapMsb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                                    const uint8_t snapLsb[VfdGp1247::BANDS][VfdGp1247::WIDTH],
                                    uint32_t elapsedMs, uint32_t totalMs) {
    const int W = GfxCanvas::W;
    const int H = GfxCanvas::H;
    const int cy = 31;
    const int cx = 126;
    gfx.clear(false);
    if (elapsedMs >= totalMs) {
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const uint8_t lv = sampleSnapGray(snapMsb, snapLsb, x, y);
                if (lv > 0) gfx.setPixelGray(x, y, lv);
            }
        return;
    }

    // 0..80ms: Center phosphor spark L1 -> L2 -> L3
    if (elapsedMs < 80UL) {
        const float p = static_cast<float>(elapsedMs) / 80.0f;
        const uint8_t lv = (p < 0.35f) ? GfxCanvas::GRAY_1 : ((p < 0.70f) ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_3);
        const float r = 1.6f + 1.8f * p;
        const int ir = static_cast<int>(ceilf(r + 1.5f));
        for (int dy = -ir; dy <= ir; ++dy) {
            for (int dx = -ir; dx <= ir; ++dx) {
                const float d2 = static_cast<float>(dx * dx + dy * dy);
                if (d2 <= r * r) gfx.setPixelGray(cx + dx, cy + dy, lv);
                else if (lv >= 2 && d2 <= (r + 1.4f) * (r + 1.4f)) gfx.setPixelGray(cx + dx, cy + dy, GfxCanvas::GRAY_1);
            }
        }
        return;
    }

    // 80..180ms: Horizontal beam sweep outward with L3 core + L1 feathered halo
    if (elapsedMs < 180UL) {
        const float p = static_cast<float>(elapsedMs - 80UL) / 100.0f;
        const float e = 1.0f - (1.0f - p) * (1.0f - p);
        const int halfW = max(2, static_cast<int>(lroundf(126.0f * e)));
        gfx.drawHLineGray(cx - halfW, cy, halfW * 2 + 1, GfxCanvas::GRAY_3);
        gfx.drawHLineGray(cx - halfW + 2, cy - 1, max(0, (halfW - 2) * 2 + 1), GfxCanvas::GRAY_1);
        gfx.drawHLineGray(cx - halfW + 2, cy + 1, max(0, (halfW - 2) * 2 + 1), GfxCanvas::GRAY_1);
        return;
    }

    // 180..320ms: Elastic vertical unveil developing L1 -> L2 -> exact true 4-level target
    const float p = static_cast<float>(elapsedMs - 180UL) / 140.0f;
    const float e = 1.0f - (1.0f - p) * (1.0f - p) * (1.0f - p);
    const int halfH = max(1, static_cast<int>(lroundf(31.0f * e)));
    const int y0 = max(0, cy - halfH);
    const int y1 = min(H - 1, cy + halfH);
    const uint8_t capLv = (p < 0.30f) ? 1 : ((p < 0.65f) ? 2 : 3);
    for (int y = y0; y <= y1; ++y) {
        for (int x = 0; x < W; ++x) {
            const uint8_t lv = sampleSnapGray(snapMsb, snapLsb, x, y);
            if (lv == 0) continue;
            gfx.setPixelGray(x, y, (lv < capLv) ? lv : capLv);
        }
    }
    if (p < 0.72f) {
        gfx.drawHLineGray(0, y0, W, GfxCanvas::GRAY_1);
        gfx.drawHLineGray(0, y1, W, GfxCanvas::GRAY_1);
    }
}

void VfdTubeFx::playGraySleepTransition(VfdGp1247& vfd, GfxCanvas& gfx, uint8_t sleepStyle, uint8_t curBri, bool fxEnabled) {
    if (!fxEnabled || sleepStyle == 0 || !vfd.isPowered()) return;
    if (!gfx.grayEnabled() || gfx.rawLsb() == nullptr) {
        playSleepTransition(vfd, sleepStyle, curBri, fxEnabled);
        return;
    }
    memcpy(wakeSnapFb_, gfx.raw(), sizeof(wakeSnapFb_));
    memcpy(wakeSnapLsb_, gfx.rawLsb(), sizeof(wakeSnapLsb_));
    const uint32_t t0 = millis();
    const uint32_t totalMs = 380UL;
    while (true) {
        const uint32_t el = millis() - t0;
        renderGraySleepFrame(gfx, wakeSnapFb_, wakeSnapLsb_, el, totalMs);
        vfd.present(15);
        if (el >= totalMs) break;
        delay(16);
    }
    gfx.clear(false);
    vfd.present(15);
    delay(24);
}

void VfdTubeFx::beginWakeIgnition(VfdGp1247& vfd, GfxCanvas& gfx, uint8_t igniteStyle, uint8_t agedBallast,
                                  uint8_t targetBri, const WakeZone* zones, uint8_t zoneCount,
                                  bool isBallastBoot, uint16_t ballastDurationMs) {
    wakeTargetBri_ = clampBri(targetBri);
    wakeActive_ = false;
    wakeOverdrive_ = false;
    wakeBallastMode_ = isBallastBoot;
    wakeStrike1Done_ = false;
    wakeStrike2Done_ = false;
    wakeFrameIdx_ = 0;
    wakeLastFrameMs_ = 0;
    wakeZoneCount_ = 0;

    if (igniteStyle > 3) igniteStyle = 2; // FW-12 defensive clamp
    if (igniteStyle == 0) {                       // FX disabled -> straight to full brightness
        vfd.setPower(true);
        vfd.setBrightnessImmediate(tubeStepTo500(wakeTargetBri_));
        vfd.invalidate();
        return;
    }

    // FW-12 timing / aging mapping: 1=柔和 760ms, 2=标准 850ms, 3=凌厉 450ms fast bursts
    const bool softMode = (igniteStyle == 1);
    const bool fastMode = (igniteStyle >= 3);
    wakeTotalMs_ = softMode ? 760 : (igniteStyle == 2 ? 850 : 450);
    wakeAgingPct_ = (agedBallast == 0) ? 20 : (agedBallast == 1) ? 45 : 78;
    if (softMode && wakeAgingPct_ > 30) wakeAgingPct_ -= 12;
    wakeSeed_ = millis() ^ 0x9E3779B9UL;

    // Snapshot the fully rendered target frame (dual-plane in 4-level gray!) BEFORE wipe.
    memcpy(wakeSnapFb_, gfx.raw(), sizeof(wakeSnapFb_));
    if (gfx.grayEnabled() && gfx.rawLsb() != nullptr) {
        memcpy(wakeSnapLsb_, gfx.rawLsb(), sizeof(wakeSnapLsb_));
        wakeSnapGray_ = true;
        // #FW-42 / #FW-44: 1060ms full COLD_START_HARD or 680ms crisp wake neon ignition vs 320ms soft wake
        wakeTotalMs_ = wakeBallastMode_ ? (ballastDurationMs > 200 ? ballastDurationMs : 1060) : 320;
    } else {
        memset(wakeSnapLsb_, 0, sizeof(wakeSnapLsb_));
        wakeSnapGray_ = false;
    }

    // Silent dark HV preheat (proven V3.8.29 behaviour): wipe GRAM + software shadow,
    // then energise the VFD DC-DC + filament while the panel stays 100% black.
    vfd.clearScreen();
    vfd.setPower(true);
    vfd.setBrightnessImmediate(tubeStepTo500(wakeTargetBri_));
    wakeLastBri_ = wakeTargetBri_;
    memset(gfx.raw(), 0, sizeof(wakeSnapFb_));
    if (gfx.rawLsb() != nullptr) memset(gfx.rawLsb(), 0, sizeof(wakeSnapLsb_));

    // Build per-zone burst trains (whole-screen arc strike when no zones are supplied).
    if (zones && zoneCount) {
        wakeZoneCount_ = (zoneCount > MAX_IGNITE_ZONES) ? MAX_IGNITE_ZONES : zoneCount;
        for (uint8_t i = 0; i < wakeZoneCount_; ++i) {
            buildZone(i, zones[i], wakeTotalMs_, static_cast<uint8_t>(fastMode));
        }
    } else {
        WakeZone full{};
        full.x = 0;
        full.y = 0;
        full.w = 0;               // 0 == full 256 px width
        full.h = VfdGp1247::HEIGHT;
        full.startPct = 4;
        full.lockPct = 95;                       // lock almost immediately: no idle tail wait
        full.flags = WZ_STUBBORN;
        full.group = 0;
        if (!wakeSnapGray_) {
            wakeTotalMs_ = softMode ? 420 : (fastMode ? 230 : 360);
        }
        wakeZoneCount_ = 1;
        buildZone(0, full, wakeTotalMs_, static_cast<uint8_t>(fastMode));
    }

    const uint32_t nowMs = millis();
    wakePreheatEnd_ = nowMs + (wakeSnapGray_ ? 40UL : PREHEAT_MS);
    wakeStartMs_ = wakePreheatEnd_;                // t = 0 starts after the silent preheat
    wakeActive_ = true;
}

void VfdTubeFx::tickWake(VfdGp1247& vfd, GfxCanvas& gfx, uint32_t nowMs) {
    if (!wakeActive_) return;
    if (!vfd.isPowered()) {
        wakeActive_ = false;
        return;
    }
    // Phase 0: silent dark HV preheat — flat black, zero UART traffic.
    if (static_cast<int32_t>(nowMs - wakePreheatEnd_) < 0) return;

    const uint32_t elapsedMs = nowMs - wakeStartMs_;
    const uint32_t totalMs = wakeTotalMs_;
    const bool finished = (elapsedMs >= totalMs);

    // Bandwidth guard #2a: 60FPS in true 4-level gray mode, ~35FPS in legacy 1-bit mode.
    const uint16_t minFrameMs = (wakeSnapGray_ && gfx.grayEnabled()) ? MIN_FRAME_GRAY_MS : MIN_FRAME_MS;
    if (!finished && wakeLastFrameMs_ != 0 && (nowMs - wakeLastFrameMs_) < minFrameMs) return;

    if (!finished) {
        ++wakeFrameIdx_;

        // #FW-40: Native 4-level grayscale physical phosphor boot / wake engine (60FPS)
        if (wakeSnapGray_ && gfx.grayEnabled() && gfx.rawLsb() != nullptr) {
            if (wakeBallastMode_) {
                if (!wakeStrike1Done_ && elapsedMs >= 170UL) {
                    wakeStrike1Done_ = true;
                    emitSpark(125);
                }
                if (!wakeStrike2Done_ && elapsedMs >= 462UL) {
                    wakeStrike2Done_ = true;
                    emitSpark(225);
                }
                renderGrayBallastBootFrame(gfx, wakeSnapFb_, wakeSnapLsb_, elapsedMs, totalMs, -1.0f, wakeSeed_);
            } else {
                renderGrayWakeFrame(gfx, wakeSnapFb_, wakeSnapLsb_, elapsedMs, totalMs);
            }
            vfd.present(15);
            if (!wakeActive_ || !vfd.isPowered()) return;
            wakeLastFrameMs_ = millis();
            return;
        }

        bool changed = false;
        uint8_t strikes = 0;
        uint8_t sputtering = 0;
        for (uint8_t i = 0; i < wakeZoneCount_; ++i) {
            ActiveZone& z = wakeZones_[i];
            const uint8_t oldLvl = z.level;
            const int8_t oldJit = z.jitter;
            const uint16_t t = (elapsedMs > 65535UL) ? 65535 : static_cast<uint16_t>(elapsedMs);
            const uint8_t lvl = evaluateZone(static_cast<uint8_t>(i), z, t);
            z.level = lvl;
            if (lvl != oldLvl || z.jitter != oldJit) changed = true;
            if (oldLvl == 0 && lvl > 0) ++strikes;
            if (lvl > 0 && t < z.lockMs) ++sputtering;
        }

        // 3-byte hardware anode "voltage ripple": +1 step on a fresh strike, -1 while
        // sputtering — free 60..120 Hz HV texture without a single extra pixel byte.
        uint8_t wantBri = wakeTargetBri_;
        if (strikes > 0) {
            const int arcI = 90 + static_cast<int>(strikes) * 30;
            emitSpark(static_cast<uint8_t>((arcI > 245) ? 245 : arcI));
        }
        if (strikes > 0)            wantBri = clampBri(static_cast<int>(wakeTargetBri_) + 1);
        else if (sputtering > 0)    wantBri = clampBri(static_cast<int>(wakeTargetBri_) - 1);
        if (wantBri != wakeLastBri_) {
            vfd.sendRawBrightness(wantBri);
            wakeLastBri_ = wantBri;
        }

        // Bandwidth guard #2b: if no zone changed level/jitter, the frame is identical —
        // skip the whole compose + present pass (saves 40..50% of the UART budget).
        if (!changed) return;

        composeZones(gfx);
        vfd.present(15);
        if (!wakeActive_ || !vfd.isPowered()) return;
        wakeLastFrameMs_ = millis();   // after the blit: present() can cost 10..40 ms
        return;
    }

    // ---- Final lock: exact steady-state frame + 40 ms HV overdrive overshoot ----
    if (!wakeOverdrive_) {
        wakeOverdrive_ = true;
        wakeOverdriveBri_ = clampBri(static_cast<int>(wakeTargetBri_) + 2);
        memcpy(gfx.raw(), wakeSnapFb_, sizeof(wakeSnapFb_));   // backfill stray pixels (rain/snow/particles)
        if (wakeSnapGray_ && gfx.rawLsb() != nullptr) {
            memcpy(gfx.rawLsb(), wakeSnapLsb_, sizeof(wakeSnapLsb_));
        }
        vfd.present(15);
        if (!wakeActive_ || !vfd.isPowered()) return;
        vfd.sendRawBrightness(wakeOverdriveBri_);
        wakeLastBri_ = wakeOverdriveBri_;
        wakeOverdriveEnd_ = millis() + OVERDRIVE_MS;
        wakeLastFrameMs_ = millis();   // after the blit: present() can cost 10..40 ms
        return;
    }
    if (static_cast<int32_t>(nowMs - wakeOverdriveEnd_) >= 0) {
        vfd.setBrightnessImmediate(tubeStepTo500(wakeTargetBri_));
        wakeLastBri_ = wakeTargetBri_;
        wakeActive_ = false;
    }
}

void VfdTubeFx::cancelWake(VfdGp1247& vfd) {
    if (!wakeActive_) return;
    wakeActive_ = false;
    wakeOverdrive_ = false;
    if (vfd.isPowered()) {
        vfd.setBrightnessImmediate(tubeStepTo500(wakeTargetBri_));
        wakeLastBri_ = wakeTargetBri_;
        vfd.invalidate();   // next normal present() re-pushes the whole frame
    }
}
