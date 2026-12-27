#include "ui/vfd_tube_fx.h"
#include <Arduino.h>
#include <stdio.h>
#include <string.h>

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

// Compose every visible zone into the real 253x63 band framebuffer (bitwise OR).
void VfdTubeFx::composeZones(GfxCanvas& gfx) {
    uint8_t (*dst)[VfdGp1247::WIDTH] = gfx.raw();
    memset(dst, 0, sizeof(wakeSnapFb_));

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
            uint8_t* dRow = dst[dstY >> 3];

            for (uint16_t rx = 0; rx < w; ++rx) {
                const uint16_t sx = static_cast<uint16_t>(z.x + rx);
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

void VfdTubeFx::beginWakeIgnition(VfdGp1247& vfd, GfxCanvas& gfx, uint8_t igniteStyle, uint8_t agedBallast,
                                  uint8_t targetBri, const WakeZone* zones, uint8_t zoneCount) {
    wakeTargetBri_ = clampBri(targetBri);
    wakeActive_ = false;
    wakeOverdrive_ = false;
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

    // Snapshot the fully rendered target frame BEFORE the panel is wiped.
    memcpy(wakeSnapFb_, gfx.raw(), sizeof(wakeSnapFb_));

    // Silent dark HV preheat (proven V3.8.29 behaviour): wipe GRAM + software shadow,
    // then energise the VFD DC-DC + filament while the panel stays 100% black.
    vfd.clearScreen();
    vfd.setPower(true);
    vfd.setBrightnessImmediate(tubeStepTo500(wakeTargetBri_));
    wakeLastBri_ = wakeTargetBri_;
    memset(gfx.raw(), 0, sizeof(wakeSnapFb_));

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
        // Opaque full-frame pages (video / offload / raw PC frame) only need two crisp
        // arc strikes, not the full 0.5/0.85 s semantic choreography.
        wakeTotalMs_ = softMode ? 420 : (fastMode ? 230 : 360);
        wakeZoneCount_ = 1;
        buildZone(0, full, wakeTotalMs_, static_cast<uint8_t>(fastMode));
    }

    const uint32_t nowMs = millis();
    wakePreheatEnd_ = nowMs + PREHEAT_MS;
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

    // Bandwidth guard #2a: never push faster than ~35 FPS, and let the UART breathe.
    if (!finished && wakeLastFrameMs_ != 0 && (nowMs - wakeLastFrameMs_) < MIN_FRAME_MS) return;

    if (!finished) {
        ++wakeFrameIdx_;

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
