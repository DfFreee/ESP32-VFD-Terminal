#include "apps/app_pcmon.h"
#include "ui/lone_trail_kit.h"
#include "ui/m3e_kit.h"
#include "board_pins.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

AppPcMon::AudioInjectFn AppPcMon::audioInject = nullptr;

uint8_t AppPcMon::crc8(const uint8_t* data, size_t len) {
    uint8_t crc = 0x00;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x07) : static_cast<uint8_t>(crc << 1);
        }
    }
    return crc;
}

void AppPcMon::beginNetwork() {
    if (!udpStarted_) {
        udpStarted_ = udp_.begin(BoardPins::PCMON_UDP_PORT);
    }
}

void AppPcMon::onEnter(const SensorSnapshot&, const DeviceSettings&) {
    beginNetwork();
    if (!scopePrimed_) {
        for (int i = 0; i < SCOPE_W; ++i) {
            cpuHist_[i] = 28;
            gpuHist_[i] = 36;
        }
        sweepX_ = 0;
        scopePrimed_ = true;
    }
    dispPrimed_ = false;
    lastAnimMs_ = 0;
    ringRollPrimed_ = false;
    cardRollPrimed_ = false;
    for (int i = 0; i < 3; ++i) { alertPrev_[i] = false; alertStartMs_[i] = 0; }
    quadPrimed_ = false;
    quadLastMs_ = 0;
}

void AppPcMon::stepDampedMetrics(uint32_t nowMs) {
    const float tgtCpuPct  = static_cast<float>(cpuPct_ > 100 ? 100 : cpuPct_);
    const float tgtGpuPct  = static_cast<float>(gpuPct_ > 100 ? 100 : gpuPct_);
    const float tgtRamPct  = static_cast<float>(ramPct_ > 100 ? 100 : ramPct_);
    const float tgtFanPct  = (fanPct_ <= 100) ? static_cast<float>(fanPct_) : dFanPct_.val;
    const float tgtCpuTemp = static_cast<float>(cpuTemp_);
    const float tgtGpuTemp = static_cast<float>(gpuTemp_);
    const float tgtCpuW    = static_cast<float>(cpuPowerW_ > 999 ? 999 : cpuPowerW_);
    const float tgtGpuW    = static_cast<float>(gpuPowerW_ > 999 ? 999 : gpuPowerW_);
    const float tgtCpuFreq = static_cast<float>(cpuFreq100MHz_);
    const float tgtGpuFreq = static_cast<float>(gpuFreq100MHz_);
    const float tgtVramMB  = static_cast<float>(vramUsedMB_);

    if (!dispPrimed_) {
        dCpuPct_.snap(tgtCpuPct);
        dGpuPct_.snap(tgtGpuPct);
        dRamPct_.snap(tgtRamPct);
        dFanPct_.snap((fanPct_ <= 100) ? static_cast<float>(fanPct_) : 0.0f);
        dCpuTemp_.snap(tgtCpuTemp);
        dGpuTemp_.snap(tgtGpuTemp);
        dCpuPowerW_.snap(tgtCpuW);
        dGpuPowerW_.snap(tgtGpuW);
        dCpuFreq_.snap(tgtCpuFreq);
        dGpuFreq_.snap(tgtGpuFreq);
        dVramUsedMB_.snap(tgtVramMB);
        dispPrimed_ = true;
        lastAnimMs_ = nowMs;
        return;
    }

    const int32_t dtSigned = static_cast<int32_t>(nowMs - lastAnimMs_);
    lastAnimMs_ = nowMs;
    if (dtSigned <= 0) return;
    float dt = static_cast<float>(dtSigned) * 0.001f;
    if (dt > 0.12f) dt = 0.12f;

    // 2nd-order critically damped spring (omega = 8.8 rad/s -> ~0.48s silky mechanical gauge settle)
    dCpuPct_.step(tgtCpuPct, dt, 8.8f, 0.15f);
    dGpuPct_.step(tgtGpuPct, dt, 8.8f, 0.15f);
    dRamPct_.step(tgtRamPct, dt, 8.5f, 0.15f);
    if (fanPct_ <= 100) dFanPct_.step(tgtFanPct, dt, 8.0f, 0.15f);
    dCpuTemp_.step(tgtCpuTemp, dt, 7.5f, 0.12f);
    dGpuTemp_.step(tgtGpuTemp, dt, 7.5f, 0.12f);
    dCpuPowerW_.step(tgtCpuW, dt, 8.8f, 0.25f);
    dGpuPowerW_.step(tgtGpuW, dt, 8.8f, 0.25f);
    dCpuFreq_.step(tgtCpuFreq, dt, 9.0f, 0.08f);
    dGpuFreq_.step(tgtGpuFreq, dt, 9.0f, 0.08f);
    if (vramTotalMB_ > 0) dVramUsedMB_.step(tgtVramMB, dt, 8.5f, 8.0f);
    else                  dVramUsedMB_.snap(0.0f);
}

bool AppPcMon::onWheel(WheelEvent ev, const SensorSnapshot&, DeviceSettings& cfg) {
    if (ev == WheelEvent::OK_SHORT) {
        // FW-19: Rhine skips SCOPE (3 views: 1 Rings -> 2 3-Card -> 3 Burn -> 1);
        // M3E keeps all 4 canonical views (0 Scope -> 1 -> 2 -> 3 -> 0).
        if (cfg.uiTheme == 1) {
            if (viewMode_ < 1 || viewMode_ > 3) viewMode_ = 1;
            else viewMode_ = (viewMode_ >= 3) ? 1 : static_cast<uint8_t>(viewMode_ + 1);
        } else {
            viewMode_ = static_cast<uint8_t>((viewMode_ + 1) % 4);
        }
        return true;
    }
    return false;
}

void AppPcMon::pushScopeSample(uint8_t cpu, uint8_t gpu) {
    cpuHist_[sweepX_] = (cpu > 100) ? 100 : cpu;
    gpuHist_[sweepX_] = (gpu > 100) ? 100 : gpu;
    sweepX_ = static_cast<uint8_t>((sweepX_ + 1) % SCOPE_W);
}

void AppPcMon::handlePacket(uint8_t type, const uint8_t* payload, uint16_t len, uint32_t nowMs) {
    lastPktMs_ = nowMs;
    // V3.8.1: the AUDIO page is driven exclusively by UDP 4214 (real spectrum + lyrics).
    // The old 4210 relay is gone on purpose: it let a synthetic spectrum drive the page.
    switch (type) {
        case 0x01: // TELEMETRY (Legacy 8B or V2 16B)
            if (len >= 8) {
                cpuPct_    = payload[0];
                ramPct_    = payload[1];
                gpuPct_    = payload[2];
                cpuTemp_   = payload[3];
                netRxKbps_ = static_cast<uint16_t>(payload[4] | (payload[5] << 8));
                netTxKbps_ = static_cast<uint16_t>(payload[6] | (payload[7] << 8));
                if (len >= 16) {
                    hasV2Ext_      = true;
                    gpuTemp_       = payload[8];
                    cpuFreq100MHz_ = payload[9];
                    gpuFreq100MHz_ = payload[10];
                    cpuPowerW_     = static_cast<uint16_t>(payload[11] | (payload[12] << 8));
                    gpuPowerW_     = static_cast<uint16_t>(payload[13] | (payload[14] << 8));
                    fanPct_        = payload[15];
                } else {
                    hasV2Ext_ = false;
                }
                // V3 extension: VRAM used/total in MB (backward compatible by length)
                if (len >= 20) {
                    vramUsedMB_  = static_cast<uint16_t>(payload[16] | (payload[17] << 8));
                    vramTotalMB_ = static_cast<uint16_t>(payload[18] | (payload[19] << 8));
                } else {
                    // FW-13 P1: LIVE V1/V2 telemetry has no VRAM fields -> never retain fake demo 8192MB
                    vramUsedMB_ = 0;
                    vramTotalMB_ = 0;
                }
                pushScopeSample(cpuPct_, gpuPct_);
                lastScopeSampleMs_ = nowMs;
            }
            break;
        case 0x04: // RAW 2048-byte frame (USB Serial / large MTU)
            if (len == BoardPins::VFD_FB_BYTES) {
                memcpy(rawFrame_, payload, BoardPins::VFD_FB_BYTES);
                rawHalfMask_ = 0x03;
                hasRawFrame_ = true;
                lastRawMs_ = nowMs;
            }
            break;
        case 0x06: // V3.8.17 sub-MTU RAW half-frame over Wi-Fi UDP: [0]=halfIdx(0|1), [1..1024]=bands
            if (len == (1 + BoardPins::VFD_FB_BYTES / 2) && payload[0] <= 1) {
                const size_t half = BoardPins::VFD_FB_BYTES / 2;
                memcpy(rawFrame_ + static_cast<size_t>(payload[0]) * half, payload + 1, half);
                rawHalfMask_ |= static_cast<uint8_t>(1u << payload[0]);
                if (rawHalfMask_ == 0x03) {
                    hasRawFrame_ = true;
                    lastRawMs_ = nowMs;
                }
            }
            break;
        default:
            break;
    }
}

void AppPcMon::pollSerialStream(uint32_t nowMs) {
    int budget = 512;
    while (Serial.available() && budget-- > 0) {
        const uint8_t b = static_cast<uint8_t>(Serial.read());
        switch (serState_) {
            case 0: serState_ = (b == 0xAA) ? 1 : 0; break;
            case 1: serState_ = (b == 0x55) ? 2 : (b == 0xAA ? 1 : 0); break;
            case 2: serType_ = b; serState_ = 3; break;
            case 3: serLen_ = b; serState_ = 4; break;
            case 4:
                serLen_ |= static_cast<uint16_t>(b) << 8;
                serPos_ = 0;
                if (serLen_ > sizeof(serBuf_)) serState_ = 0;
                else serState_ = (serLen_ == 0) ? 6 : 5;
                break;
            case 5:
                serBuf_[serPos_++] = b;
                if (serPos_ >= serLen_) serState_ = 6;
                break;
            case 6:
                {
                    uint8_t hdr[3] = {serType_, static_cast<uint8_t>(serLen_ & 0xFF), static_cast<uint8_t>(serLen_ >> 8)};
                    uint8_t c = crc8(hdr, 3);
                    for (uint16_t i = 0; i < serLen_; ++i) {
                        c ^= serBuf_[i];
                        for (int k = 0; k < 8; ++k) c = (c & 0x80) ? static_cast<uint8_t>((c << 1) ^ 0x07) : static_cast<uint8_t>(c << 1);
                    }
                    if (c == b) {
                        handlePacket(serType_, serBuf_, serLen_, nowMs);
                    }
                    serState_ = 0;
                }
                break;
        }
    }
}

void AppPcMon::pollPackets(uint32_t nowMs) {
    if (udpStarted_) {
        int packets = 0;
        while (packets++ < 6) {
            const int pktSize = udp_.parsePacket();
            if (pktSize <= 0) break;
            const int n = udp_.read(udpBuf_, sizeof(udpBuf_));
            if (n >= 6 && udpBuf_[0] == 0xAA && udpBuf_[1] == 0x55) {
                const uint8_t type = udpBuf_[2];
                const uint16_t plen = static_cast<uint16_t>(udpBuf_[3] | (udpBuf_[4] << 8));
                if (plen + 6 == n && crc8(udpBuf_ + 2, plen + 3) == udpBuf_[5 + plen]) {
                    handlePacket(type, udpBuf_ + 5, plen, nowMs);
                }
            }
        }
    }
    pollSerialStream(nowMs);
}

void AppPcMon::drainPackets() {
    if (!udpStarted_) return;
    int packets = 0;
    while (packets++ < 16) {
        if (udp_.parsePacket() <= 0) break;
        udp_.read(udpBuf_, sizeof(udpBuf_));
    }
}

// ============================================================================
// View 0: CRT Dual-Core Sweep Oscilloscope (Left CPU / Right GPU)
// Stationary waveform history + moving 3px dark erase gap -> < 70 B/frame!
// ============================================================================
void AppPcMon::renderCrtDualScope(GfxCanvas& gfx, bool connected, uint32_t nowMs) {
    (void)nowMs;
    auto drawPane = [&](int bx, const char* title, float pctF, const uint8_t hist[SCOPE_W],
                        const char* statLine) {
        const float pctClamped = constrain(pctF, 0.0f, 100.0f);
        const uint8_t pctDisp  = static_cast<uint8_t>(lroundf(pctClamped));
        // Rounded border frame (125x62) with broken-line top header + dotted coordinate grid
        gfx.drawRoundRect(bx, 1, 125, 62, 2, true);
        // Shift title >= x=46 on left pane to avoid mild top-left burn-in zone!
        const int tx = bx + 46;
        const int tw = gfx.measureTextWidth(title, 1);
        gfx.fillRect(tx - 3, 0, tw + 6, 8, false);
        gfx.drawText(tx, 0, title, 1, true);

        // Scope bezel + sparse 8x8 dotted coordinate grid
        constexpr int wh0 = 38;
        gfx.drawRect(bx + 44 - 1, 20 - 1, SCOPE_W + 2, wh0 + 2, true);
        for (int gy = 7; gy < wh0; gy += 8) {
            for (int gx = 4; gx < SCOPE_W; gx += 8) {
                gfx.setPixel(bx + 44 + gx, 20 + gy, true);
            }
        }

        // Per-channel body (graduated liquid gauge + phosphor waveform trace)
        // Left sub-zone (40px): Graduated circular liquid gauge + 3-digit inset box
        const int gcx = bx + 20;
        const int gcy = 40;
        constexpr int gr = 15;
        gfx.drawCircle(gcx, gcy, gr, true);
        gfx.fillBayerCircleLiquid(gcx, gcy, gr - 1, pctClamped * 0.01f, 0.56f);
        // Outer radial ticks around gauge
        for (int a = 0; a < 8; ++a) {
            const float rad = a * 0.785398f;
            const int x0 = gcx + static_cast<int>(roundf(cosf(rad) * (gr + 1)));
            const int y0 = gcy + static_cast<int>(roundf(sinf(rad) * (gr + 1)));
            const int x1 = gcx + static_cast<int>(roundf(cosf(rad) * (gr + 2)));
            const int y1 = gcy + static_cast<int>(roundf(sinf(rad) * (gr + 2)));
            gfx.setPixel(x0, y0, true);
            gfx.setPixel(x1, y1, true);
        }
        // 3-digit framed readout cleanly positioned at y=18..28 (clear of top-left burn-in)
        char num[6];
        snprintf(num, sizeof(num), "%03u", static_cast<unsigned>(pctDisp));
        gfx.fillRect(bx + 19, 17, 23, 11, false);
        gfx.drawRect(bx + 19, 17, 23, 11, true);
        gfx.drawText(bx + 22, 19, num, 1, true);

        // Right sub-zone (78px): 76x38 dotted CRT sweep scope (bezel + grid already lit in stage 1)
        const int wx = bx + 44;
        const int wy = 20;
        constexpr int wh = 38;

        // Sweep oscilloscope trace: leave 3px dark gap ahead of write cursor sweepX_!
        const int gap0 = sweepX_;
        const int gap1 = (sweepX_ + 1) % SCOPE_W;
        const int gap2 = (sweepX_ + 2) % SCOPE_W;
        int prevY = -1;
        for (int x = 0; x < SCOPE_W; ++x) {
            if (x == gap0 || x == gap1 || x == gap2) {
                prevY = -1;
                continue;
            }
            const int curY = wy + wh - 2 - ((hist[x] * (wh - 4)) / 100);
            if (prevY >= 0) {
                gfx.drawLine(wx + x - 1, prevY, wx + x, curY, true);
            } else {
                gfx.setPixel(wx + x, curY, true);
            }
            prevY = curY;
        }

        // Compact status strip + bright phosphor sweep cursor dot
        gfx.drawText(bx + 44, 10, statLine, 1, true);

        const int headX = (sweepX_ + SCOPE_W - 1) % SCOPE_W;
        const int headY = wy + wh - 2 - ((hist[headX] * (wh - 4)) / 100);
        gfx.fillRect(wx + headX - 1, headY - 1, 2, 2, true);
    };

    const unsigned cTemp = static_cast<unsigned>(constrain(lroundf(dCpuTemp_.val), 0L, 199L));
    const unsigned gTemp = static_cast<unsigned>(constrain(lroundf(dGpuTemp_.val), 0L, 199L));
    const unsigned cFreq = static_cast<unsigned>(constrain(lroundf(dCpuFreq_.val), 0L, 255L));
    const unsigned gFreq = static_cast<unsigned>(constrain(lroundf(dGpuFreq_.val), 0L, 255L));
    const unsigned cPow  = static_cast<unsigned>(constrain(lroundf(dCpuPowerW_.val), 0L, 999L));
    const unsigned gPow  = static_cast<unsigned>(constrain(lroundf(dGpuPowerW_.val), 0L, 999L));
    const unsigned rPct  = static_cast<unsigned>(constrain(lroundf(dRamPct_.val), 0L, 100L));

    char cpuStat[20];
    char gpuStat[20];
    if (hasV2Ext_ || !connected) {
        snprintf(cpuStat, sizeof(cpuStat), "%2uC %u.%uG %2uW",
                 cTemp, cFreq / 10u, cFreq % 10u, cPow);
        snprintf(gpuStat, sizeof(gpuStat), "%2uC %u.%uG %3uW",
                 gTemp, gFreq / 10u, gFreq % 10u, gPow);
    } else {
        snprintf(cpuStat, sizeof(cpuStat), "%2uC NET:%uK", cTemp, static_cast<unsigned>(netRxKbps_));
        snprintf(gpuStat, sizeof(gpuStat), "RAM:%u%% TX:%u", rPct, static_cast<unsigned>(netTxKbps_));
    }

    drawPane(1,   "CPU", dCpuPct_.val, cpuHist_, cpuStat);
    drawPane(130, "GPU", dGpuPct_.val, gpuHist_, gpuStat);
}

// ============================================================================
// View 1: CRT Quad 270-Degree Notched Bayer Arc Gauges (CPU / GPU / RAM / FAN)
// ============================================================================
void AppPcMon::renderCrtQuadArcs(GfxCanvas& gfx) {
    struct Dial {
        int cx;
        const char* label;
        float valF;
        float maxVal;
    };
    const bool hasFan = (fanPct_ <= 100);
    const Dial dials[4] = {
        { 32, "CPU", dCpuPct_.val, 100.0f},
        { 96, "GPU", dGpuPct_.val, 100.0f},
        {160, "RAM", dRamPct_.val, 100.0f},
        {224, hasFan ? "CFAN" : "TMP", hasFan ? dFanPct_.val : dCpuTemp_.val, 100.0f}
    };

    constexpr int cy = 31;
    constexpr int rOut = 22;
    constexpr int rIn  = 14;

    for (int i = 0; i < 4; ++i) {
        const Dial& d = dials[i];
        const float frac = constrain(d.valF / d.maxVal, 0.0f, 1.0f);
        const unsigned valDisp = static_cast<unsigned>(constrain(lroundf(d.valF), 0L, 199L));

        // 270-degree outer & inner contour from 90 deg (6 o'clock) clockwise to 360 deg (3 o'clock),
        // leaving the entire 0..90 deg bottom-right quadrant cleanly open as a 90-degree notch!
        gfx.drawArc(d.cx, cy, rOut, 90.0f, 360.0f, true);
        gfx.drawArc(d.cx, cy, rIn,  90.0f, 360.0f, true);
        gfx.drawVLine(d.cx, cy + rIn, rOut - rIn + 1, true); // 0% start cap (90 deg)
        gfx.drawHLine(d.cx + rIn, cy, rOut - rIn + 1, true); // 100% end cap (360 deg)
        // Bayer halftone filled active arc sector (~56% optical density)
        gfx.fillBayerSector(d.cx, cy, rIn + 1, rOut - 1, 90.0f, frac * 270.0f, 0.56f);

        // Inset 23x13 numeric box sitting cleanly inside the open bottom-right 90-degree notch
        const int bx = d.cx + 3;
        const int by = cy + 4;
        gfx.fillRect(bx, by, 23, 13, false);
        gfx.drawRect(bx, by, 23, 13, true);
        char num[6];
        snprintf(num, sizeof(num), "%u", valDisp);
        const int tw = gfx.measureTextWidth(num, 1);
        gfx.drawText(bx + (23 - tw) / 2, by + 3, num, 1, true);

        // Label cleanly tucked below bottom-left arc (y=55..61, clear of circle rim & top-left burn-in)
        gfx.drawText(d.cx - 21, 55, d.label, 1, true);
    }
}


// ============================================================================
// FW-17A Lone Trail v3 LONE THEME PC Monitor (4 views, real telemetry data):
//   0 LT3-06 cockpit half-arc gauges + bidirectional flow scale
//   1 LT3-07 punch-card telemetry table + independent HOT alert block
//   2 Lone dual-channel oscilloscope
//   3 Lone 4-track segmented burn bars
// ============================================================================
void AppPcMon::renderLoneTrail(GfxCanvas& gfx, bool connected, uint32_t nowMs) {
    gfx.clear(false);
    const bool g4 = gfx.grayEnabled();
    if (viewMode_ < 1 || viewMode_ > 3) viewMode_ = 1;
    const uint8_t vm = viewMode_;
    const int cpu = constrain(static_cast<int>(lroundf(dispPrimed_ ? dCpuPct_.val : static_cast<float>(cpuPct_))), 0, 100);
    const int gpu = constrain(static_cast<int>(lroundf(dispPrimed_ ? dGpuPct_.val : static_cast<float>(gpuPct_))), 0, 100);
    const int ram = constrain(static_cast<int>(lroundf(dispPrimed_ ? dRamPct_.val : static_cast<float>(ramPct_))), 0, 100);
    // #FW-30 / #COMP-09: honest unknown sentinels (0 = unknown temp, 255 = unknown fan!)
    const int cpuT = (cpuTemp_ == 0) ? 0 : constrain(static_cast<int>(lroundf(dispPrimed_ ? dCpuTemp_.val : static_cast<float>(cpuTemp_))), 1, 125);
    const int gpuT = (gpuTemp_ == 0) ? 0 : constrain(static_cast<int>(lroundf(dispPrimed_ ? dGpuTemp_.val : static_cast<float>(gpuTemp_))), 1, 125);
    const bool fanKnown = (fanPct_ <= 100);
    const int fan = fanKnown ? constrain(static_cast<int>(lroundf(dispPrimed_ ? dFanPct_.val : static_cast<float>(fanPct_))), 0, 100) : 255;
    const float rxMb = static_cast<float>(netRxKbps_) / 1000.0f;

    // #FW-30 / #FW-34: update 32-sample load & net sparkline rings at 1 Hz (past 32s real history!)
    if (!sparkPrimed_) {
        for (int i = 0; i < SPARK_N; ++i) {
            cpuSpark_[i] = static_cast<uint8_t>(cpu);
            gpuSpark_[i] = static_cast<uint8_t>(gpu);
            ramSpark_[i] = static_cast<uint8_t>(ram);
            netRxSpark_[i] = netRxKbps_;
            netTxSpark_[i] = netTxKbps_;
        }
        sparkPrimed_ = true;
        lastSparkMs_ = nowMs;
    } else if ((nowMs - lastSparkMs_) >= 1000UL) {
        lastSparkMs_ = nowMs;
        sparkHead_ = static_cast<uint8_t>((sparkHead_ + 1) % SPARK_N);
        cpuSpark_[sparkHead_] = static_cast<uint8_t>(cpu);
        gpuSpark_[sparkHead_] = static_cast<uint8_t>(gpu);
        ramSpark_[sparkHead_] = static_cast<uint8_t>(ram);
        netRxSpark_[sparkHead_] = netRxKbps_;
        netTxSpark_[sparkHead_] = netTxKbps_;
        if (netRxKbps_ > netRxMaxKbps_) netRxMaxKbps_ = netRxKbps_;
        else if (netRxMaxKbps_ > 256) netRxMaxKbps_ = static_cast<uint16_t>(netRxMaxKbps_ * 95 / 100);
        if (netTxKbps_ > netTxMaxKbps_) netTxMaxKbps_ = netTxKbps_;
        else if (netTxMaxKbps_ > 128) netTxMaxKbps_ = static_cast<uint16_t>(netTxMaxKbps_ * 95 / 100);
    }

    // #FW-34 [修-04]: 60FPS EMA smooth damping on Swiss progress bars & cursors!
    if (!barEmaPrimed_) {
        barEmaPrimed_ = true;
        barEmaPct_[0] = static_cast<float>(cpu);
        barEmaPct_[1] = static_cast<float>(gpu);
        barEmaPct_[2] = static_cast<float>(ram);
    } else {
        barEmaPct_[0] += (static_cast<float>(cpu) - barEmaPct_[0]) * 0.14f;
        barEmaPct_[1] += (static_cast<float>(gpu) - barEmaPct_[1]) * 0.14f;
        barEmaPct_[2] += (static_cast<float>(ram) - barEmaPct_[2]) * 0.14f;
    }

    // 500ms display text throttle (prevents jittery flickering digits)
    if (lastTxtThrottleMs_ == 0 || (nowMs - lastTxtThrottleMs_) >= 500UL) {
        lastTxtThrottleMs_ = nowMs;
        dispCpuPctT_ = cpu; dispGpuPctT_ = gpu; dispRamPctT_ = ram;
        dispCpuTempT_ = cpuT; dispGpuTempT_ = gpuT; dispFanPctT_ = fan;
    }

    // #FW-33: track Rhine PcMon subview (1/3..3/3 -> 0..2) for 260ms Worm liquid dots
    const uint8_t curWormV = static_cast<uint8_t>(constrain(vm - 1, 0, 2));
    if (wormPrevView_ == 255) {
        wormPrevView_ = wormFromView_ = curWormV;
        wormViewStartMs_ = 0;
    } else if (curWormV != wormPrevView_) {
        wormFromView_ = wormPrevView_;
        wormPrevView_ = curWormV;
        wormViewStartMs_ = nowMs;
    }
    const float viewWormP = (wormViewStartMs_ != 0 && (nowMs - wormViewStartMs_) < 260UL)
        ? (static_cast<float>(nowMs - wormViewStartMs_) / 260.0f) : 1.0f;

    if (vm == 1) {
        // #FW-29 / #FW-30 / #FW-33 Direction A2: Swiss Brutalist Split Host Telemetry (real probes or --C/F--)
        LoneTrailKit::drawInvertedBadge(gfx, 0, 0, 22, 63, "", nullptr, true);
        LoneTrailKit::drawOflTextCentered(gfx, RH_MB12, "02", 11, 5, false);
        LoneTrailKit::drawDiagHatch45(gfx, 0, 21, 22, 42, 6, 2, false);

        LoneTrailKit::drawInvertedBadge(gfx, 27, 2, 98, 10, "HOST TELEMETRY", nullptr, true);
        // 3 Worm liquid dots centered in open moat between badge (end x=125) and UDP label (start x>=198)
        LoneTrailKit::drawWormDots(gfx, 161, 7, 3, static_cast<int>(wormFromView_), static_cast<int>(curWormV), viewWormP, 9, 1, 3, false);
        const char* linkLbl = connected ? "UDP 4210 LIVE" : "STANDBY";
        const int lw = gfx.measureText35Width(linkLbl, 4);
        gfx.drawText35(250 - lw, 4, linkLbl, true, 4);

        const int ramGB = hasV2Ext_ ? static_cast<int>(lroundf(static_cast<float>(vramUsedMB_) / 1024.0f)) : 0;
        const bool blink = ((nowMs / 350UL) & 1UL) == 0;
        struct RowSpec { const char* tag; int pct; char val[8]; char side[8]; bool hot; int y; };
        RowSpec rows[3] = {
            {"CPU", dispCpuPctT_, "", "", dispCpuTempT_ >= 80, 17},
            {"GPU", dispGpuPctT_, "", "", dispGpuTempT_ >= 80, 33},
            {"RAM", dispRamPctT_, "", "", dispRamPctT_ >= 92, 49},
        };
        snprintf(rows[0].val, sizeof(rows[0].val), "%d%%", dispCpuPctT_);
        if (dispCpuTempT_ > 0) snprintf(rows[0].side, sizeof(rows[0].side), "%dC", dispCpuTempT_);
        else snprintf(rows[0].side, sizeof(rows[0].side), "--C");
        snprintf(rows[1].val, sizeof(rows[1].val), "%d%%", dispGpuPctT_);
        if (dispGpuTempT_ > 0) snprintf(rows[1].side, sizeof(rows[1].side), "%dC", dispGpuTempT_);
        else snprintf(rows[1].side, sizeof(rows[1].side), "--C");
        snprintf(rows[2].val, sizeof(rows[2].val), "%d%%", dispRamPctT_);
        if (hasV2Ext_ && ramGB > 0) snprintf(rows[2].side, sizeof(rows[2].side), "%dG", constrain(ramGB, 0, 999));
        else if (dispFanPctT_ <= 100) snprintf(rows[2].side, sizeof(rows[2].side), "F%d%%", dispFanPctT_);
        else snprintf(rows[2].side, sizeof(rows[2].side), "F--");

        for (int i = 0; i < 3; ++i) {
            const RowSpec& r = rows[i];
            LoneTrailKit::drawInvertedBadge(gfx, 27, r.y, 28, 11, r.tag, nullptr, true);
            LoneTrailKit::drawSwissProgressBar(gfx, 60, r.y + 1, 118, 9, constrain(barEmaPct_[i] / 100.0f, 0.0f, 1.0f), true);
            const int vw = gfx.measureTextWidth(r.val, 1);
            gfx.drawText(210 - vw, r.y + 2, r.val, 1, true);
            if (r.hot && !blink) {
                gfx.drawRect(215, r.y, 35, 11, true);
                const int sw = gfx.measureTextWidth(r.side, 1);
                gfx.drawText(215 + (35 - sw) / 2, r.y + 2, r.side, 1, true);
            } else {
                LoneTrailKit::drawInvertedBadge(gfx, 215, r.y, 35, 11, r.side, nullptr, true);
            }
        }
    } else if (vm == 2) {
        // #FW-30 [修-10]: graphical 3-card telemetry with 32s live Sparkline area charts!
        LoneTrailKit::drawInvertedBadge(gfx, 0, 0, 22, 63, "", nullptr, true);
        LoneTrailKit::drawOflTextCentered(gfx, RH_MB12, "02", 11, 5, false);
        LoneTrailKit::drawDiagHatch45(gfx, 0, 21, 22, 42, 6, 2, false);
        LoneTrailKit::drawInvertedBadge(gfx, 27, 2, 112, 9, "2/3 TRI-TELEMETRY", nullptr, true);
        gfx.drawText(162, 3, connected ? "LIVE" : "DEMO", 1, true);
        LoneTrailKit::drawWormDots(gfx, 248, 6, 3, static_cast<int>(wormFromView_), static_cast<int>(curWormV), viewWormP, 9, 1, 3, true);

        auto drawSparkCard = [&](int x, const char* title, int pct, const char* sub, const uint8_t* hist) {
            constexpr int cw = 72;
            // Top title chip (left) + single calm sub-readout (right)
            LoneTrailKit::drawInvertedBadge(gfx, x, 14, 28, 9, title, nullptr, true);
            const int sw = gfx.measureTextWidth(sub, 1);
            gfx.drawText(x + cw - sw, 15, sub, 1, true);

            // Middle: calm 500ms-throttled percentage in sharp JetBrains Mono 15
            char pb[8];
            snprintf(pb, sizeof(pb), "%d%%", pct);
            const int pw = LoneTrailKit::measureOflText(RH_JB15, pb);
            LoneTrailKit::drawOflText(gfx, RH_JB15, pb, x + (cw - pw) / 2, 26, true);

            // Bottom: 18px-tall real-time Sparkline area chart (FW-36: solid L1 low-light fill + L3 crisp line!)
            constexpr int gy = 43, gh = 18;
            if (g4) gfx.drawHLineGray(x, gy + gh - 1, cw, GfxCanvas::GRAY_1);
            else    gfx.drawHLine(x, gy + gh - 1, cw, true);
            int prevPy = -1;
            int prevPx = -1;
            for (int s = 0; s < SPARK_N; ++s) {
                const uint8_t idx = static_cast<uint8_t>((sparkHead_ + 1 + s) % SPARK_N);
                const int v = constrain(static_cast<int>(hist[idx]), 0, 100);
                const int px = x + (s * (cw - 1)) / (SPARK_N - 1);
                const int py = gy + gh - 1 - (v * (gh - 2)) / 100;
                if (g4) {
                    if (prevPx >= 0) {
                        const int spanX = px - prevPx;
                        for (int xx = prevPx; xx <= px; ++xx) {
                            const int interpY = (spanX > 0) ? (prevPy + ((py - prevPy) * (xx - prevPx)) / spanX) : py;
                            if (interpY + 1 < gy + gh - 1) {
                                gfx.drawVLineGray(xx, interpY + 1, (gy + gh - 1) - (interpY + 1), GfxCanvas::GRAY_1);
                            }
                        }
                        gfx.drawLineGray(prevPx, prevPy, px, py, GfxCanvas::GRAY_3);
                    } else {
                        gfx.setPixelGray(px, py, GfxCanvas::GRAY_3);
                    }
                } else {
                    // 25% Bayer area fill beneath curve
                    for (int yy = py + 1; yy < gy + gh - 1; ++yy) {
                        if (((px + yy) & 1) == 0 && (yy & 1) == 0) gfx.setPixel(px, yy, true);
                    }
                    if (prevPx >= 0) gfx.drawLine(prevPx, prevPy, px, py, true);
                    else gfx.setPixel(px, py, true);
                }
                prevPx = px; prevPy = py;
            }
        };

        char sCpu[10], sGpu[10], sRam[10];
        if (dispCpuTempT_ > 0) snprintf(sCpu, sizeof(sCpu), "%dC", dispCpuTempT_);
        else snprintf(sCpu, sizeof(sCpu), "--C");
        if (dispGpuTempT_ > 0) snprintf(sGpu, sizeof(sGpu), "%dC", dispGpuTempT_);
        else snprintf(sGpu, sizeof(sGpu), "--C");
        if (dispFanPctT_ <= 100) snprintf(sRam, sizeof(sRam), "F%d%%", dispFanPctT_);
        else snprintf(sRam, sizeof(sRam), "F--");

        drawSparkCard(27,  "CPU", dispCpuPctT_, sCpu, cpuSpark_);
        drawSparkCard(103, "GPU", dispGpuPctT_, sGpu, gpuSpark_);
        drawSparkCard(179, "RAM", dispRamPctT_, sRam, ramSpark_);
    } else {
        // #FW-34 [修-05]: Completely redesigned 3/3 POWER & NET (zero overlap with 1/3!)
        //   Top (y=14..35): 3 frameless Swiss modules -> CPU (W/GHz), GPU (W/VRAM), FAN (%/C)
        //   Bottom (y=38..61): Dual-track DL/UL real-time network Sparklines + auto-scaled KB/s / MB/s
        LoneTrailKit::drawInvertedBadge(gfx, 0, 0, 22, 63, "", nullptr, true);
        LoneTrailKit::drawOflTextCentered(gfx, RH_MB12, "02", 11, 5, false);
        LoneTrailKit::drawDiagHatch45(gfx, 0, 21, 22, 42, 6, 2, false);
        LoneTrailKit::drawInvertedBadge(gfx, 27, 2, 102, 9, "3/3 POWER & NET", nullptr, true);
        LoneTrailKit::drawWormDots(gfx, 248, 6, 3, static_cast<int>(wormFromView_), static_cast<int>(curWormV), viewWormP, 9, 1, 3, true);

        auto fmtRate = [](uint16_t kbps, char* dst, size_t cap) {
            if (kbps >= 1000) snprintf(dst, cap, "%.1fM", static_cast<float>(kbps) / 1000.0f);
            else snprintf(dst, cap, "%uK", static_cast<unsigned>(kbps));
        };

        char cSub1[14], cSub2[14], gSub1[14], gSub2[14], fSub1[14], fSub2[14];
        if (cpuPowerW_ > 0) snprintf(cSub1, sizeof(cSub1), "%uW", static_cast<unsigned>(cpuPowerW_));
        else snprintf(cSub1, sizeof(cSub1), "%d%%", dispCpuPctT_);
        if (cpuFreq100MHz_ > 0) snprintf(cSub2, sizeof(cSub2), "%.1fG", static_cast<float>(cpuFreq100MHz_) / 10.0f);
        else snprintf(cSub2, sizeof(cSub2), dispCpuTempT_ > 0 ? "%dC" : "--C", dispCpuTempT_);

        if (gpuPowerW_ > 0) snprintf(gSub1, sizeof(gSub1), "%uW", static_cast<unsigned>(gpuPowerW_));
        else snprintf(gSub1, sizeof(gSub1), "%d%%", dispGpuPctT_);
        if (hasV2Ext_ && vramUsedMB_ > 0) snprintf(gSub2, sizeof(gSub2), "%.1fG", static_cast<float>(vramUsedMB_) / 1024.0f);
        else if (gpuFreq100MHz_ > 0) snprintf(gSub2, sizeof(gSub2), "%.1fG", static_cast<float>(gpuFreq100MHz_) / 10.0f);
        else snprintf(gSub2, sizeof(gSub2), "--G");

        if (dispFanPctT_ <= 100) snprintf(fSub1, sizeof(fSub1), "%d%%", dispFanPctT_);
        else snprintf(fSub1, sizeof(fSub1), "F--");
        if (dispCpuTempT_ > 0) snprintf(fSub2, sizeof(fSub2), "%dC", dispCpuTempT_);
        else snprintf(fSub2, sizeof(fSub2), "--C");

        struct ModSpec { int x; const char* tag; const char* v1; const char* v2; };
        const ModSpec mods[3] = {
            {27,  "CPU", cSub1, cSub2},
            {103, "GPU", gSub1, gSub2},
            {179, "FAN", fSub1, fSub2},
        };
        for (int m = 0; m < 3; ++m) {
            LoneTrailKit::drawInvertedBadge(gfx, mods[m].x, 14, 24, 9, mods[m].tag, nullptr, true);
            gfx.drawText(mods[m].x + 27, 15, mods[m].v1, 1, true);
            const int w2 = gfx.measureTextWidth(mods[m].v2, 1);
            if (g4) gfx.drawTextGray(mods[m].x + 70 - w2, 26, mods[m].v2, 1, GfxCanvas::GRAY_2);
            else    gfx.drawText(mods[m].x + 70 - w2, 26, mods[m].v2, 1, true);
            if (g4) gfx.drawHLineGray(mods[m].x, 35, 71, GfxCanvas::GRAY_1);
            else    gfx.drawHLine(mods[m].x, 35, 71, true);
        }

        // Bottom dual-track network Sparklines (FW-36: DL = bright L3 vs UL = softer L2!)
        char dlTxt[14], ulTxt[14];
        fmtRate(netRxKbps_, dlTxt, sizeof(dlTxt));
        fmtRate(netTxKbps_, ulTxt, sizeof(ulTxt));

        auto drawNetLane = [&](int yBase, const char* lbl, const uint16_t* hist, uint16_t maxK, const char* valTxt, uint8_t lineLevel) {
            if (g4 && lineLevel == GfxCanvas::GRAY_2) {
                gfx.fillRectGray(27, yBase - 8, 16, 9, GfxCanvas::GRAY_2);
                const int lw = gfx.measureTextWidth(lbl, 1);
                gfx.drawText(27 + (16 - lw) / 2, yBase - 7, lbl, 1, false);
            } else {
                LoneTrailKit::drawInvertedBadge(gfx, 27, yBase - 8, 16, 9, lbl, nullptr, true);
            }
            constexpr int gx = 46, gw = 160, gh = 9;
            if (g4) gfx.drawHLineGray(gx, yBase, gw, GfxCanvas::GRAY_1);
            else    gfx.drawHLine(gx, yBase, gw, true);
            const uint16_t scale = (maxK > 64) ? maxK : 64;
            int pxPrev = -1, pyPrev = -1;
            for (int s = 0; s < SPARK_N; ++s) {
                const uint8_t idx = static_cast<uint8_t>((sparkHead_ + 1 + s) % SPARK_N);
                const uint16_t v = hist[idx];
                const int px = gx + (s * (gw - 1)) / (SPARK_N - 1);
                const int hPx = constrain(static_cast<int>((static_cast<uint32_t>(v) * (gh - 1)) / scale), 0, gh - 1);
                const int py = yBase - hPx;
                if (g4) {
                    if (pxPrev >= 0) {
                        const int spanX = px - pxPrev;
                        for (int xx = pxPrev; xx <= px; ++xx) {
                            const int interpY = (spanX > 0) ? (pyPrev + ((py - pyPrev) * (xx - pxPrev)) / spanX) : py;
                            if (interpY + 1 < yBase) {
                                gfx.drawVLineGray(xx, interpY + 1, yBase - (interpY + 1), GfxCanvas::GRAY_1);
                            }
                        }
                        gfx.drawLineGray(pxPrev, pyPrev, px, py, lineLevel);
                    } else {
                        gfx.setPixelGray(px, py, lineLevel);
                    }
                } else {
                    for (int yy = py + 1; yy < yBase; ++yy) {
                        if (((px + yy) & 1) == 0) gfx.setPixel(px, yy, true);
                    }
                    if (pxPrev >= 0) gfx.drawLine(pxPrev, pyPrev, px, py, true);
                    else gfx.setPixel(px, py, true);
                }
                pxPrev = px; pyPrev = py;
            }
            const int vw = gfx.measureTextWidth(valTxt, 1);
            if (g4) gfx.drawTextGray(250 - vw, yBase - 7, valTxt, 1, lineLevel);
            else    gfx.drawText(250 - vw, yBase - 7, valTxt, 1, true);
        };
        drawNetLane(47, "DL", netRxSpark_, netRxMaxKbps_, dlTxt, GfxCanvas::GRAY_3);
        drawNetLane(60, "UL", netTxSpark_, netTxMaxKbps_, ulTxt, GfxCanvas::GRAY_2);
    }
}
void AppPcMon::render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    pollPackets(nowMs);

    if (hasRawFrame_ && (nowMs - lastRawMs_) < 2000) {
        memcpy(gfx.raw(), rawFrame_, BoardPins::VFD_FB_BYTES);
        if (gfx.rawLsb()) memcpy(gfx.rawLsb(), rawFrame_, BoardPins::VFD_FB_BYTES); // #FW-38A: sync LSB!
        return;
    }

    const bool connected = isHostConnected(nowMs);

    // Synthesize lively demo curves when no host is streaming yet
    if (!connected && demoWhenIdle_) {
        if ((nowMs - lastScopeSampleMs_) >= 200) {
            lastScopeSampleMs_ = nowMs;
            const float st = nowMs * 0.001f;
            cpuPct_ = static_cast<uint8_t>(38 + 30 * sinf(st * 0.9f) + 12 * sinf(st * 2.7f));
            gpuPct_ = static_cast<uint8_t>(44 + 28 * cosf(st * 0.7f) + 10 * sinf(st * 2.1f));
            ramPct_ = 61;
            cpuTemp_ = static_cast<uint8_t>(52 + cpuPct_ / 5);
            gpuTemp_ = static_cast<uint8_t>(48 + gpuPct_ / 5);
            fanPct_  = static_cast<uint8_t>(35 + gpuPct_ / 2);
            hasV2Ext_ = true;
            cpuFreq100MHz_ = static_cast<uint8_t>(42 + 8 * sinf(st * 0.5f));
            gpuFreq100MHz_ = static_cast<uint8_t>(17 + 4 * cosf(st * 0.4f));
            cpuPowerW_ = static_cast<uint16_t>(48 + cpuPct_);
            gpuPowerW_ = static_cast<uint16_t>(90 + gpuPct_);
            vramTotalMB_ = 8192;
            vramUsedMB_ = static_cast<uint16_t>(3900 + 600 * sinf(st * 0.33f) + 180 * sinf(st * 1.3f));
            netRxKbps_ = static_cast<uint16_t>(420 + 360 * fabsf(sinf(st * 0.8f)) + 80 * fabsf(sinf(st * 2.9f)));
            netTxKbps_ = static_cast<uint16_t>(120 + 150 * fabsf(cosf(st * 0.6f)) + 40 * fabsf(sinf(st * 2.2f)));
            pushScopeSample(cpuPct_, gpuPct_);
        }
    }

    // V3.8.30 P1-1: Advance critically damped gauge physics for all 5 views
    stepDampedMetrics(nowMs);

    gfx.clear(false);
    if (cfg.uiTheme == 1) {
        if (viewMode_ < 1 || viewMode_ > 3) viewMode_ = 1;
        renderLoneTrail(gfx, connected, nowMs);
        return;
    }
    const uint8_t vm = static_cast<uint8_t>(viewMode_ % 4);
    if (vm == 1) renderM3eRings(gfx, connected, nowMs);
    else if (vm == 2) renderM3eCards(gfx, connected, nowMs);
    else if (vm == 3) renderM3eBars(gfx, connected, nowMs);
    else renderM3eScope(gfx, connected, nowMs);
}

// ============================================================================
// FW-20 M3E 1/4 WAVEFORM (#UI-05 frame 09): header + (VSYNC 60) outlined pill,
// two big filled inverse CPU/GPU half-capsules, full-width dual-trace scope.
// ============================================================================
void AppPcMon::renderM3eScope(GfxCanvas& gfx, bool connected, uint32_t nowMs) {
    const float cpu = dispPrimed_ ? dCpuPct_.val : static_cast<float>(cpuPct_);
    const float gpu = dispPrimed_ ? dGpuPct_.val : static_cast<float>(gpuPct_);
    const float cpuT = dispPrimed_ ? dCpuTemp_.val : static_cast<float>(cpuTemp_);
    const float gpuT = dispPrimed_ ? dGpuTemp_.val : static_cast<float>(gpuTemp_);

    // Header: [1/4 WAVEFORM] filled + right outlined (VSYNC 60) / (UDP 4210)
    M3eKit::drawPillText(gfx, 4, 2, 14, "1/4 WAVEFORM", true, true, 6);
    const char* rightTxt = connected ? "(VSYNC 60)" : "(UDP 4210)";
    const int rtw = gfx.measureTextWidth(rightTxt, 1);
    const int rpw = rtw + 12;
    const int rpx = 248 - rpw;
    M3eKit::drawSquircleOutlined(gfx, rpx, 2, rpw, 14, 7, true, false);
    gfx.drawText(rpx + 6, 5, rightTxt, 1, true);

    // Two big filled inverse half-capsules: CPU/GPU load + temperature
    char buf[32];
    snprintf(buf, sizeof(buf), "CPU %.0f%%  %.0f°C", static_cast<double>(cpu), static_cast<double>(cpuT));
    M3eKit::drawPillFilled(gfx, 4, 17, 118, 16, true, true);
    {
        int tw = gfx.measureTextMix(buf);
        if (tw <= 106) gfx.drawTextMix(4 + (118 - tw) / 2, 20, buf, false);
        else           gfx.drawTextMixClipped(10, 20, 106, buf, false);
    }
    snprintf(buf, sizeof(buf), "GPU %.0f%%  %.0f°C", static_cast<double>(gpu), static_cast<double>(gpuT));
    M3eKit::drawPillFilled(gfx, 131, 17, 118, 16, true, true);
    {
        int tw = gfx.measureTextMix(buf);
        if (tw <= 106) gfx.drawTextMix(131 + (118 - tw) / 2, 20, buf, false);
        else           gfx.drawTextMixClipped(137, 20, 106, buf, false);
    }

    // Full-width dual-trace oscilloscope (FW-38A: L0 subtle grid inside L1 tonal card + L2 GPU + L3 CPU!)
    M3eKit::drawSquircleOutlined(gfx, 4, 36, 245, 19, 6, true, false);
    const int gx0 = 8, gw = 237, gy0 = 39, gh = 13;
    const bool g4 = gfx.grayEnabled();
    for (int x = gx0 + 16; x < gx0 + gw; x += 24) {
        for (int y = gy0; y < gy0 + gh; y += 3) {
            if (g4) gfx.setPixelGray(x, y, GfxCanvas::GRAY_0);
            else    gfx.setPixel(x, y, true);
        }
    }
    for (int x = gx0; x < gx0 + gw; x += 3) {
        if (g4) gfx.setPixelGray(x, gy0 + gh / 2, GfxCanvas::GRAY_0);
        else    gfx.setPixel(x, gy0 + gh / 2, true);
    }
    int prevCpuY = -1, prevGpuY = -1;
    for (int i = 0; i < gw; ++i) {
        const int idx = (sweepX_ + (i * SCOPE_W) / gw) % SCOPE_W;
        const int yc = gy0 + gh - 1 - static_cast<int>((static_cast<float>(cpuHist_[idx]) / 100.0f) * (gh - 1));
        const int yg = gy0 + gh - 1 - static_cast<int>((static_cast<float>(gpuHist_[idx]) / 100.0f) * (gh - 1));
        if (g4) {
            if (prevGpuY >= 0) gfx.drawLineGray(gx0 + i - 1, prevGpuY, gx0 + i, yg, GfxCanvas::GRAY_2);
            else               gfx.setPixelGray(gx0 + i, yg, GfxCanvas::GRAY_2);
            if (prevCpuY >= 0) gfx.drawLineGray(gx0 + i - 1, prevCpuY, gx0 + i, yc, GfxCanvas::GRAY_3);
            else               gfx.setPixelGray(gx0 + i, yc, GfxCanvas::GRAY_3);
        } else {
            gfx.setPixel(gx0 + i, yc, true);
            if (prevCpuY >= 0) gfx.drawLine(gx0 + i - 1, prevCpuY, gx0 + i, yc, true);
            if (((i >> 1) & 1) == 0) gfx.setPixel(gx0 + i, yg, true);
        }
        prevCpuY = yc;
        prevGpuY = yg;
    }

    // Bottom footer (3x5 ASCII only)
    if (connected) {
        snprintf(buf, sizeof(buf), "CPU %.0fC  GPU %.0fC", static_cast<double>(cpuT), static_cast<double>(gpuT));
        M3eKit::drawText35Halo(gfx, buf, 6, 58, true, 4);
        snprintf(buf, sizeof(buf), "NET %u/%uK", static_cast<unsigned>(netRxKbps_), static_cast<unsigned>(netTxKbps_));
        M3eKit::drawText35RightHalo(gfx, buf, 247, 58, true, 4);
    } else {
        M3eKit::drawText35Halo(gfx, "WAIT HOST UDP 4210", 6, 58, true, 4);
        M3eKit::drawText35RightHalo(gfx, "DEMO CURVE", 247, 58, true, 4);
    }
    (void)nowMs;
}

static void formatNetShort(uint16_t kbps, char* out, size_t sz) {
    if (kbps >= 1000) {
        snprintf(out, sz, "%.1fM", static_cast<float>(kbps) / 1000.0f);
    } else {
        snprintf(out, sz, "%uK", static_cast<unsigned>(kbps));
    }
}

// ============================================================================
// FW-12 View 1 — DUAL RINGS: two Ø44px thick M3 gap arcs (CPU/GPU) + right info
// ============================================================================
void AppPcMon::renderM3eRings(GfxCanvas& gfx, bool connected, uint32_t nowMs) {
    (void)nowMs;
    const float cpu  = dispPrimed_ ? dCpuPct_.val : static_cast<float>(cpuPct_);
    const float gpu  = dispPrimed_ ? dGpuPct_.val : static_cast<float>(gpuPct_);
    const float ram  = dispPrimed_ ? dRamPct_.val : static_cast<float>(ramPct_);
    const float cpuT = dispPrimed_ ? dCpuTemp_.val : static_cast<float>(cpuTemp_);
    const float gpuT = dispPrimed_ ? dGpuTemp_.val : static_cast<float>(gpuTemp_);
    const float cpuF = dispPrimed_ ? dCpuFreq_.val : static_cast<float>(cpuFreq100MHz_);
    const float gpuF = dispPrimed_ ? dGpuFreq_.val : static_cast<float>(gpuFreq100MHz_);
    const bool hasFan = (fanPct_ <= 100);
    const float fan  = dispPrimed_ ? dFanPct_.val : static_cast<float>(fanPct_);
    const float vramUsed = dispPrimed_ ? dVramUsedMB_.val : static_cast<float>(vramUsedMB_);

    auto drawRing = [&](int cx, const char* label, float pct, float temp, float freq100) {
        const float frac = constrain(pct, 0.0f, 100.0f) / 100.0f;
        M3eKit::drawM3CircularArc(gfx, cx, 31, 22, 6, frac, true);
        char pb[8];
        const int pctInt = static_cast<int>(lroundf(constrain(pct, 0.0f, 100.0f)));
        snprintf(pb, sizeof(pb), "%d", pctInt);
        // FW-13 P1: 100% uses compact 13px hero + centered % (>=2px black gap to Ø44 inner wall);
        // two-digit values use comfortable 16px hero at y=20.
        const bool threeDigit = (pctInt >= 100);
        const int heroH = threeDigit ? 13 : 16;
        const int heroY = threeDigit ? 21 : 19;
        const int hw = M3eKit::heroMeasure(pb, heroH);
        const int totalW = hw + 2 + 3;
        const int tx = cx - totalW / 2;
        M3eKit::drawHeroText(gfx, pb, tx, heroY, heroH, true, true);
        gfx.drawText35(tx + hw + 2, heroY + (heroH - 5) / 2, "%", true, 4);
        const int lw = gfx.measureText35Width(label, 4);
        gfx.drawText35(cx - lw / 2, 37, label, true, 4);
        // Bottom sub-line: single temperature only, centered at y=43 (rows 43..47 keep >=2px gap to arc)
        char det[10];
        const int tm = static_cast<int>(constrain(lroundf(temp), 0.0f, 99.0f));
        snprintf(det, sizeof(det), "%dC", tm);
        const int dw = gfx.measureText35Width(det, 4);
        gfx.drawText35(cx - dw / 2, 43, det, true, 4);
        (void)freq100;
    };
    drawRing(44, "CPU", cpu, cpuT, cpuF);
    drawRing(126, "GPU", gpu, gpuT, gpuF);

    // FW-20: in-page view code (M3E 2/4 DUAL RINGS) above CPU ring (row 9+ free)
    gfx.drawText(4, 0, "2/4 DUAL RINGS", 1, true);
    // Right compact vertical info column (x=157..249)
    char buf[48];
    snprintf(buf, sizeof(buf), "RAM %d%%", static_cast<int>(lroundf(constrain(ram, 0.0f, 100.0f))));
    gfx.drawText(157, 2, buf, 1, true);
    M3eKit::drawSquircleOutlined(gfx, 157, 10, 91, 7, 3, true, false);
    int rw = static_cast<int>(lroundf(constrain(ram, 0.0f, 100.0f) * 0.87f));
    if (rw > 87) rw = 87;
    if (rw >= 3) gfx.fillRoundRect(159, 12, rw, 3, 1, true);
    else if (rw > 0) gfx.fillRect(159, 12, rw, 3, true);
    if (vramTotalMB_ > 0) snprintf(buf, sizeof(buf), "VRAM %.1f/%.0fG", static_cast<double>(vramUsed / 1024.0f), static_cast<double>(vramTotalMB_ / 1024.0f));
    else                  snprintf(buf, sizeof(buf), "VRAM --");
    gfx.drawText(157, 19, buf, 1, true);
    if (hasFan) snprintf(buf, sizeof(buf), "FAN %d%%", static_cast<int>(lroundf(constrain(fan, 0.0f, 100.0f))));
    else        snprintf(buf, sizeof(buf), "FAN --");
    gfx.drawText(157, 28, buf, 1, true);
    char rx[12], tx[12];
    formatNetShort(netRxKbps_, rx, sizeof(rx));
    formatNetShort(netTxKbps_, tx, sizeof(tx));
    snprintf(buf, sizeof(buf), "RX %s", rx);
    gfx.drawText(157, 37, buf, 1, true);
    snprintf(buf, sizeof(buf), "TX %s", tx);
    gfx.drawText(157, 46, buf, 1, true);
    // 3 rows pure black gap between TX (ends y=52) and status line (starts y=56)
    M3eKit::drawText35Halo(gfx, connected ? "UDP 4210 LIVE" : "DEMO RINGS", 157, 56, true, 4);
}

// ============================================================================
// FW-20 M3E 3/4 TRI-PANEL: CPU / GPU / SYS big M3E cards.
// Alert: title capsule auto inverts (filled/high-contrast) when temp > 80C or load > 90%.
// ============================================================================
void AppPcMon::renderM3eCards(GfxCanvas& gfx, bool connected, uint32_t nowMs) {
    (void)nowMs;
    const float cpu  = dispPrimed_ ? dCpuPct_.val : static_cast<float>(cpuPct_);
    const float gpu  = dispPrimed_ ? dGpuPct_.val : static_cast<float>(gpuPct_);
    const float ram  = dispPrimed_ ? dRamPct_.val : static_cast<float>(ramPct_);
    const float cpuT = dispPrimed_ ? dCpuTemp_.val : static_cast<float>(cpuTemp_);
    const float gpuT = dispPrimed_ ? dGpuTemp_.val : static_cast<float>(gpuTemp_);
    const float cPow = dispPrimed_ ? dCpuPowerW_.val : static_cast<float>(cpuPowerW_);
    const float gPow = dispPrimed_ ? dGpuPowerW_.val : static_cast<float>(gpuPowerW_);
    const float cFreq = dispPrimed_ ? dCpuFreq_.val : static_cast<float>(cpuFreq100MHz_);
    const bool hasFan = (fanPct_ <= 100);
    const float fan  = dispPrimed_ ? dFanPct_.val : static_cast<float>(fanPct_);
    const float vramUsed = dispPrimed_ ? dVramUsedMB_.val : static_cast<float>(vramUsedMB_);
    const bool cpuAlert = (cpu > 90.0f) || (cpuT > 80.0f);
    const bool gpuAlert = (gpu > 90.0f) || (gpuT > 80.0f);
    const bool sysAlert = (ram > 90.0f) || (hasFan && fan > 90.0f);

    auto drawCard = [&](int x, const char* title, bool alert, float pct, const char* l1, const char* l2) {
        M3eKit::drawSquircleOutlined(gfx, x, 3, 79, 54, 8, true, true);
        M3eKit::drawPillText(gfx, x + 5, 4, 13, title, alert, true, 4);
        char pb[8];
        snprintf(pb, sizeof(pb), "%d", static_cast<int>(lroundf(constrain(pct, 0.0f, 100.0f))));
        // FW-13 P1: hero 22px at y=20 -> rows 20..41; title halo ends row17 => rows18-19 pure black gap
        const int hw = M3eKit::heroMeasure(pb, 22);
        const int totalW = hw + 2 + 10;
        int tx = x + (79 - totalW) / 2;
        if (tx < x + 4) tx = x + 4;
        M3eKit::drawHeroText(gfx, pb, tx, 20, 22, true, true);
        gfx.drawText(tx + hw + 2, 25, "%", 2, true);
        const int w1 = gfx.measureText35Width(l1, 4);
        gfx.drawText35(x + (79 - w1) / 2, 43, l1, true, 4);
        const int w2 = gfx.measureText35Width(l2, 4);
        gfx.drawText35(x + (79 - w2) / 2, 50, l2, true, 4);
    };

    char l1[32], l2[32];
    snprintf(l1, sizeof(l1), "%uC %uW", static_cast<unsigned>(constrain(lroundf(cpuT), 0L, 999L)), static_cast<unsigned>(constrain(lroundf(cPow), 0L, 999L)));
    snprintf(l2, sizeof(l2), "%.1fGHZ", static_cast<double>(constrain(cFreq, 0.0f, 99.0f) * 0.1f));
    drawCard(4, "CPU", cpuAlert, cpu, l1, l2);

    snprintf(l1, sizeof(l1), "%uC %uW", static_cast<unsigned>(constrain(lroundf(gpuT), 0L, 999L)), static_cast<unsigned>(constrain(lroundf(gPow), 0L, 999L)));
    if (vramTotalMB_ > 0) snprintf(l2, sizeof(l2), "VRAM %.1f/%.0fG", static_cast<double>(vramUsed / 1024.0f), static_cast<double>(vramTotalMB_ / 1024.0f));
    else                  snprintf(l2, sizeof(l2), "VRAM --");
    drawCard(87, "GPU", gpuAlert, gpu, l1, l2);

    if (hasFan) snprintf(l1, sizeof(l1), "FAN %u%%", static_cast<unsigned>(constrain(lroundf(fan), 0L, 100L)));
    else        snprintf(l1, sizeof(l1), "FAN --");
    char rx[12], tx[12];
    formatNetShort(netRxKbps_, rx, sizeof(rx));
    formatNetShort(netTxKbps_, tx, sizeof(tx));
    snprintf(l2, sizeof(l2), "NET %s/%s", rx, tx);
    drawCard(170, "SYS", sysAlert, ram, l1, l2);

    // FW-20: M3E 3/4 TRI-PANEL in-page view code + live status + right hint
    M3eKit::drawText35Halo(gfx, "3/4 TRI-PANEL", 6, 58, true, 4);
    M3eKit::drawText35Halo(gfx, connected ? "UDP LIVE" : "DEMO", 96, 58, true, 4);
    M3eKit::drawText35RightHalo(gfx, "OK>NEXT VIEW", 247, 58, true, 4);
}

// ============================================================================
// FW-20 M3E 4/4 QUAD BARS: 4 thick full-width rounded gap progress bars
// (CPU / GPU / RAM / FAN|VRAM) + right aligned % / temp-power / net readings.
// ============================================================================
void AppPcMon::renderM3eBars(GfxCanvas& gfx, bool connected, uint32_t nowMs) {
    (void)nowMs;
    const float cpu  = dispPrimed_ ? dCpuPct_.val : static_cast<float>(cpuPct_);
    const float gpu  = dispPrimed_ ? dGpuPct_.val : static_cast<float>(gpuPct_);
    const float ram  = dispPrimed_ ? dRamPct_.val : static_cast<float>(ramPct_);
    const float cpuT = dispPrimed_ ? dCpuTemp_.val : static_cast<float>(cpuTemp_);
    const float gpuT = dispPrimed_ ? dGpuTemp_.val : static_cast<float>(gpuTemp_);
    const float cPow = dispPrimed_ ? dCpuPowerW_.val : static_cast<float>(cpuPowerW_);
    const float gPow = dispPrimed_ ? dGpuPowerW_.val : static_cast<float>(gpuPowerW_);
    const bool hasFan = (fanPct_ <= 100);
    const float fan  = dispPrimed_ ? dFanPct_.val : static_cast<float>(fanPct_);
    const float vramUsed = dispPrimed_ ? dVramUsedMB_.val : static_cast<float>(vramUsedMB_);
    const float vramPct = (vramTotalMB_ > 0) ? constrain(vramUsed * 100.0f / static_cast<float>(vramTotalMB_), 0.0f, 100.0f) : 0.0f;

    auto net4 = [](uint16_t kbps, char* out, size_t sz) {
        if (kbps >= 10000)      snprintf(out, sz, "%.0fM", static_cast<double>(kbps) / 1000.0);
        else if (kbps >= 1000)  snprintf(out, sz, "%.1fM", static_cast<double>(kbps) / 1000.0);
        else                    snprintf(out, sz, "%uK", static_cast<unsigned>(kbps));
    };
    char d0[28], d1[28], d2[28], d3[32], rx[12], tx[12];
    snprintf(d0, sizeof(d0), "%uC %uW", static_cast<unsigned>(constrain(lroundf(cpuT), 0L, 999L)), static_cast<unsigned>(constrain(lroundf(cPow), 0L, 999L)));
    snprintf(d1, sizeof(d1), "%uC %uW", static_cast<unsigned>(constrain(lroundf(gpuT), 0L, 999L)), static_cast<unsigned>(constrain(lroundf(gPow), 0L, 999L)));
    if (vramTotalMB_ > 0) snprintf(d2, sizeof(d2), "%.1f/%.0fG", static_cast<double>(vramUsed / 1024.0f), static_cast<double>(vramTotalMB_ / 1024.0f));
    else                  snprintf(d2, sizeof(d2), "VRAM --");
    net4(netRxKbps_, rx, sizeof(rx));
    net4(netTxKbps_, tx, sizeof(tx));
    snprintf(d3, sizeof(d3), "NET %s/%s", rx, tx);

    struct Row { const char* label; float pct; const char* detail; };
    const Row rows[4] = {
        { "CPU", cpu, d0 },
        { "GPU", gpu, d1 },
        { "RAM", ram, d2 },
        { hasFan ? "FAN" : "VRM", hasFan ? fan : vramPct, d3 }
    };
    for (int i = 0; i < 4; ++i) {
        const int ry = 2 + i * 15;
        gfx.drawText(4, ry + 4, rows[i].label, 1, true);
        M3eKit::drawSquircleOutlined(gfx, 24, ry + 3, 136, 9, 4, true, false);
        const int fw = static_cast<int>(lroundf(constrain(rows[i].pct, 0.0f, 100.0f) * 1.32f));
        if (fw >= 3) gfx.fillRoundRect(26, ry + 5, (fw > 132) ? 132 : fw, 5, 2, true);
        else if (fw > 0) gfx.fillRect(26, ry + 5, fw, 5, true);
        char pb[12];
        snprintf(pb, sizeof(pb), "%d%%", static_cast<int>(lroundf(constrain(rows[i].pct, 0.0f, 100.0f))));
        // FW-13 P1: 100% (23px wide) ends at x=188, leaving 7px gap before x=195 detail
        gfx.drawText(166, ry + 4, pb, 1, true);
        gfx.drawText35(195, ry + 5, rows[i].detail, true, 4);
    }
    (void)connected;
}

static void drawPcDonut(GfxCanvas& gfx, int cx, int cy, float pctF, const char* label) {
    const float p = constrain(pctF, 0.0f, 100.0f);
    gfx.drawSegmentedDonut(cx, cy, 22.0f, 16.0f, p, 0.0f, 100.0f - p);
    char pstr[8];
    snprintf(pstr, sizeof(pstr), "%u%%", static_cast<unsigned>(lroundf(p)));
    const int pw = gfx.measureTextWidth(pstr, 1);
    gfx.drawText(cx - pw / 2, cy - 6, pstr, 1, true);
    const int lw = gfx.measureText35Width(label, 4);
    gfx.drawText35(cx - lw / 2, cy + 3, label, true, 4);
}

// V3.8.19 Option A: Dual Donut (CPU + GPU) + Segmented RAM Bar + Live Load Sparkline
void AppPcMon::renderDonutDualSpark(GfxCanvas& gfx, bool connected) {
    char buf[24];

    const unsigned cTemp = static_cast<unsigned>(constrain(lroundf(dCpuTemp_.val), 0L, 199L));
    const unsigned gTemp = static_cast<unsigned>(constrain(lroundf(dGpuTemp_.val), 0L, 199L));
    const unsigned cPow  = static_cast<unsigned>(constrain(lroundf(dCpuPowerW_.val), 0L, 999L));
    const unsigned gPow  = static_cast<unsigned>(constrain(lroundf(dGpuPowerW_.val), 0L, 999L));
    const float    cFreqG = constrain(dCpuFreq_.val, 0.0f, 255.0f) * 0.1f;
    const float    gFreqG = constrain(dGpuFreq_.val, 0.0f, 255.0f) * 0.1f;
    const float    rPctF  = constrain(dRamPct_.val, 0.0f, 100.0f);
    const unsigned rPct   = static_cast<unsigned>(lroundf(rPctF));
    const unsigned fPct   = static_cast<unsigned>(constrain(lroundf(dFanPct_.val), 0L, 100L));
    const float    vUsedF = constrain(dVramUsedMB_.val, 0.0f, static_cast<float>(vramTotalMB_ > 0 ? vramTotalMB_ : 65535u));

    // Left CPU segmented donut + its temp/power/frequency readout
    drawPcDonut(gfx, 28, 25, dCpuPct_.val, "CPU");
    if (cpuPowerW_ > 0) snprintf(buf, sizeof(buf), "%uC %uW", cTemp, cPow);
    else                snprintf(buf, sizeof(buf), "%uC %.1fG", cTemp, cFreqG);
    gfx.drawText35(6, 51, buf, true, 4);
    snprintf(buf, sizeof(buf), "%.1fGHZ", cFreqG);
    gfx.drawText35(10, 58, buf, true, 4);

    // Right GPU segmented donut + its temp/power + VRAM/FAN readout
    drawPcDonut(gfx, 84, 25, dGpuPct_.val, "GPU");
    if (gpuPowerW_ > 0) snprintf(buf, sizeof(buf), "%uC %uW", gTemp, gPow);
    else                snprintf(buf, sizeof(buf), "%uC %.1fG", gTemp, gFreqG);
    gfx.drawText35(64, 51, buf, true, 4);
    if (vramTotalMB_ > 0) {
        const unsigned vp = static_cast<unsigned>(lroundf((vUsedF * 100.0f) / static_cast<float>(vramTotalMB_)));
        snprintf(buf, sizeof(buf), "VRAM %u%%", vp > 100u ? 100u : vp);
    } else {
        snprintf(buf, sizeof(buf), "FAN %u%%", (fanPct_ <= 100) ? fPct : 0u);
    }
    gfx.drawText35(66, 58, buf, true, 4);

    // Center divider + right-column chrome (header, LIVE/DEMO badge, RAM bar, sparkline frame)
    gfx.drawVLine(115, 3, 58, true);

    // Right Column (x=121..252)
    gfx.drawText35(121, 3, "PC MONITOR", true, 4);
    gfx.fillRect(225, 2, 27, 7, true);
    gfx.drawText35(228, 3, connected ? "LIVE" : "DEMO", false, 4);
    gfx.drawHLine(121, 10, 131, true);

    snprintf(buf, sizeof(buf), "RAM %u%%", rPct);
    gfx.drawText35(121, 13, buf, true, 4);
    if (vramTotalMB_ > 0) {
        snprintf(buf, sizeof(buf), "V %.1f/%.0fG", vUsedF / 1024.0f, vramTotalMB_ / 1024.0f);
    } else {
        snprintf(buf, sizeof(buf), "CPU %.1fG", cFreqG);
    }
    gfx.drawText35(188, 13, buf, true, 4);

    // Sleek segmented RAM progress bar (21 segments)
    gfx.drawRect(121, 20, 131, 6, true);
    const int litRam = static_cast<int>(lroundf((rPctF * 21.0f) * 0.01f));
    for (int seg = 0; seg < 21; ++seg) {
        if (seg < litRam) gfx.fillRect(123 + seg * 6, 22, 4, 2, true);
    }

    gfx.drawText35(121, 28, "LOAD HIST", true, 4);
    gfx.drawText35(188, 28, "CPU- GPU:", true, 4);
    gfx.drawRect(121, 34, 131, 20, true);

    // Dual-curve live load history sparkline (CPU solid + GPU dashed/shaded!)
    int prevCx = -1, prevCy = -1, prevGx = -1, prevGy = -1;
    for (int i = 0; i < 25; ++i) {
        const int hIdx = (static_cast<int>(sweepX_) - 25 + i + SCOPE_W * 2) % SCOPE_W;
        const int tx = 123 + (i * 126) / 24;
        const int cy = 52 - (static_cast<int>(cpuHist_[hIdx]) * 16) / 100;
        const int gy = 52 - (static_cast<int>(gpuHist_[hIdx]) * 16) / 100;
        for (int yy = gy + 2; yy <= 52; ++yy) {
            if (((tx + yy) & 3) == 0 && (yy & 1) == 0) gfx.setPixel(tx, yy, true);
        }
        if (prevGx >= 0 && (i & 1) == 0) gfx.drawLine(prevGx, prevGy, tx, gy, true);
        if (prevCx >= 0) gfx.drawLine(prevCx, prevCy, tx, cy, true);
        prevCx = tx; prevCy = cy; prevGx = tx; prevGy = gy;
    }

    // Footer fan + down/up network numbers
    char rxS[10], txS[10];
    formatNetShort(netRxKbps_, rxS, sizeof(rxS));
    formatNetShort(netTxKbps_, txS, sizeof(txS));
    if (fanPct_ <= 100) snprintf(buf, sizeof(buf), "FAN %u%%", fPct);
    else                snprintf(buf, sizeof(buf), "FAN --");
    gfx.drawText35(121, 57, buf, true, 4);
    snprintf(buf, sizeof(buf), "DN %s", rxS);
    gfx.drawText35(168, 57, buf, true, 4);
    snprintf(buf, sizeof(buf), "UP %s", txS);
    gfx.drawText35(214, 57, buf, true, 4);
}

// V3.8.19 Option B: Triple Car-Gauge Donut Rings (CPU + GPU + RAM) + Right PC Vitals List
void AppPcMon::renderDonutTriple(GfxCanvas& gfx, const SensorSnapshot& snap, bool connected) {
    char buf[24];

    const unsigned cTemp = static_cast<unsigned>(constrain(lroundf(dCpuTemp_.val), 0L, 199L));
    const unsigned gTemp = static_cast<unsigned>(constrain(lroundf(dGpuTemp_.val), 0L, 199L));
    const unsigned gPow  = static_cast<unsigned>(constrain(lroundf(dGpuPowerW_.val), 0L, 999L));
    const float    cFreqG = constrain(dCpuFreq_.val, 0.0f, 255.0f) * 0.1f;
    const float    gFreqG = constrain(dGpuFreq_.val, 0.0f, 255.0f) * 0.1f;
    const unsigned fPct   = static_cast<unsigned>(constrain(lroundf(dFanPct_.val), 0L, 100L));
    const float    vUsedF = constrain(dVramUsedMB_.val, 0.0f, static_cast<float>(vramTotalMB_ > 0 ? vramTotalMB_ : 65535u));

    // Ring 1 (CPU) + temp/frequency readout
    drawPcDonut(gfx, 29, 27, dCpuPct_.val, "CPU");
    snprintf(buf, sizeof(buf), "%uC %.1fG", cTemp, cFreqG);
    gfx.drawText35(10, 55, buf, true, 4);

    // Ring 2 (GPU) + temp/power readout
    drawPcDonut(gfx, 84, 27, dGpuPct_.val, "GPU");
    if (gpuPowerW_ > 0) snprintf(buf, sizeof(buf), "%uC %uW", gTemp, gPow);
    else                snprintf(buf, sizeof(buf), "%uC %.1fG", gTemp, gFreqG);
    gfx.drawText35(66, 55, buf, true, 4);

    // Ring 3 (RAM) + VRAM legible + panel divider
    drawPcDonut(gfx, 139, 27, dRamPct_.val, "RAM");
    if (vramTotalMB_ > 0) snprintf(buf, sizeof(buf), "V%.1f/%.0fG", vUsedF / 1024.0f, vramTotalMB_ / 1024.0f);
    else                  snprintf(buf, sizeof(buf), "SYS RAM");
    gfx.drawText35(121, 55, buf, true, 4);

    gfx.drawVLine(170, 4, 56, true);

    // Right PC Vitals panel (header, badge, 4 rows, left/right clock prompt)
    gfx.drawText35(176, 4, "PC VITALS", true, 4);
    gfx.fillRect(226, 3, 25, 7, true);
    gfx.drawText35(229, 4, connected ? "UDP" : "SIM", false, 4);
    gfx.drawHLine(176, 12, 75, true);

    char rxS[10], txS[10];
    formatNetShort(netRxKbps_, rxS, sizeof(rxS));
    formatNetShort(netTxKbps_, txS, sizeof(txS));

    gfx.fillRect(177, 17, 3, 3, true);
    gfx.drawText35(183, 16, "FAN", true, 4);
    if (fanPct_ <= 100) snprintf(buf, sizeof(buf), "%u%%", fPct);
    else                snprintf(buf, sizeof(buf), "N/A");
    gfx.drawText35(216, 16, buf, true, 4);

    gfx.fillRect(177, 26, 3, 3, true);
    gfx.drawText35(183, 25, "DN", true, 4);
    gfx.drawText35(216, 25, rxS, true, 4);

    gfx.drawRect(177, 35, 3, 3, true);
    gfx.drawText35(183, 34, "UP", true, 4);
    gfx.drawText35(216, 34, txS, true, 4);

    gfx.drawRect(177, 44, 3, 3, true);
    gfx.drawText35(183, 43, "VRM", true, 4);
    if (vramTotalMB_ > 0) {
        const unsigned vp = static_cast<unsigned>(lroundf((vUsedF * 100.0f) / static_cast<float>(vramTotalMB_)));
        snprintf(buf, sizeof(buf), "%u%% %.0fG", vp > 100u ? 100u : vp, vramTotalMB_ / 1024.0f);
    } else {
        snprintf(buf, sizeof(buf), "N/A");
    }
    gfx.drawText35(216, 43, buf, true, 4);

    gfx.drawHLine(176, 52, 75, true);
    gfx.drawText35(176, 56, "OK:VIEW", true, 4);
    snprintf(buf, sizeof(buf), "%02u:%02u", snap.hour, snap.minute);
    gfx.drawText35(220, 56, buf, true, 4);
}

// ============================================================================
// V3.8 view 2: 2 columns x 4 rows = 8 live metrics, no header/chrome/marquee.
//   left  : CPU temp / CPU load / RAM / CPU clk+watts
//   right : GPU temp / GPU load / VRAM  / GPU clk+watts
// ============================================================================
void AppPcMon::renderQuadDash(GfxCanvas& gfx, bool connected) {
    static const int ROW_Y[4] = {0, 16, 32, 48};

    // center divider rail (the only chrome in this view)
    gfx.drawVLine(127, 0, 64, true);

    char val[20];
    auto cell = [&](int cx, int w, int y, const char* label, const char* value, float pctF) {
        if (connected) gfx.drawText(cx + 2, y + 2, label, 1, true);
        else           gfx.drawText(cx + 2, y + 2, "----", 1, true);
        const int vw = gfx.measureTextWidth(value, 1);
        gfx.drawText(cx + w - 2 - vw, y + 2, value, 1, true);
        if (pctF >= 0.0f) {
            const int bw = w - 4;
            gfx.drawRect(cx + 2, y + 11, bw, 3, true);
            const float clamped = constrain(pctF, 0.0f, 100.0f);
            const int fill = static_cast<int>(lroundf(static_cast<float>(bw - 2) * clamped * 0.01f));
            if (fill > 0) gfx.fillRect(cx + 3, y + 12, fill, 1, true);
        }
    };

    const unsigned cTemp = static_cast<unsigned>(constrain(lroundf(dCpuTemp_.val), 0L, 199L));
    const unsigned gTemp = static_cast<unsigned>(constrain(lroundf(dGpuTemp_.val), 0L, 199L));
    const unsigned cPct  = static_cast<unsigned>(constrain(lroundf(dCpuPct_.val), 0L, 100L));
    const unsigned gPct  = static_cast<unsigned>(constrain(lroundf(dGpuPct_.val), 0L, 100L));
    const unsigned rPct  = static_cast<unsigned>(constrain(lroundf(dRamPct_.val), 0L, 100L));
    const unsigned cPow  = static_cast<unsigned>(constrain(lroundf(dCpuPowerW_.val), 0L, 999L));
    const unsigned gPow  = static_cast<unsigned>(constrain(lroundf(dGpuPowerW_.val), 0L, 999L));
    const float    cFreqG = constrain(dCpuFreq_.val, 0.0f, 255.0f) * 0.1f;
    const float    gFreqG = constrain(dGpuFreq_.val, 0.0f, 255.0f) * 0.1f;
    const float    vUsedF = constrain(dVramUsedMB_.val, 0.0f, static_cast<float>(vramTotalMB_ > 0 ? vramTotalMB_ : 65535u));

    // ---- left column: CPU / RAM -------------------------------------------
    if (cpuTemp_ > 0) snprintf(val, sizeof(val), "%uC", cTemp);
    else              snprintf(val, sizeof(val), "--");
    cell(0, 127, ROW_Y[0], "CPU", val, -1.0f);

    snprintf(val, sizeof(val), "%u%%", cPct);
    cell(0, 127, ROW_Y[1], "USE", val, dCpuPct_.val);

    snprintf(val, sizeof(val), "%u%%", rPct);
    cell(0, 127, ROW_Y[2], "RAM", val, dRamPct_.val);

    if (cpuPowerW_ > 0) snprintf(val, sizeof(val), "%.1fG/%uW", cFreqG, cPow);
    else                snprintf(val, sizeof(val), "%.1fG", cFreqG);
    cell(0, 127, ROW_Y[3], "CLK", val, -1.0f);

    // ---- right column: GPU / VRAM -----------------------------------------
    if (gpuTemp_ > 0) snprintf(val, sizeof(val), "%uC", gTemp);
    else              snprintf(val, sizeof(val), "--");
    cell(128, 128, ROW_Y[0], "GPU", val, -1.0f);

    snprintf(val, sizeof(val), "%u%%", gPct);
    cell(128, 128, ROW_Y[1], "USE", val, dGpuPct_.val);

    float vramPctF = -1.0f;
    if (vramTotalMB_ > 0) {
        vramPctF = (vUsedF * 100.0f) / static_cast<float>(vramTotalMB_);
        snprintf(val, sizeof(val), "%.1f/%.0fG", vUsedF / 1024.0f, vramTotalMB_ / 1024.0f);
    } else {
        snprintf(val, sizeof(val), "N/A");
    }
    cell(128, 128, ROW_Y[2], "VRAM", val, vramPctF);

    if (gpuPowerW_ > 0) snprintf(val, sizeof(val), "%.1fG/%uW", gFreqG, gPow);
    else                snprintf(val, sizeof(val), "%.1fG", gFreqG);
    cell(128, 128, ROW_Y[3], "CLK", val, -1.0f);
}

// ============================================================================
// V3.8.30-R2: spatial ignition zones for the PC monitor views.
//   The oscillograph / gauge pages charge like a lab instrument: structural frames
//   first, then each gauge, then the traces, with the footer as the stubborn tail.
// ============================================================================
uint8_t AppPcMon::getWakeZones(const SensorSnapshot&, const DeviceSettings& cfg,
                              WakeZone* outZones, uint8_t maxZones) const {
    if (!outZones || maxZones == 0) return 0;
    uint8_t n = 0;
    auto add = [&](int x, int y, int w, int h, uint8_t s, uint8_t l, uint8_t f, uint8_t g) {
        if (n >= maxZones) return;
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x > 252) x = 252;
        if (y > 62) y = 62;
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        if (w > 253 - x) w = 253 - x;
        if (h > 63 - y) h = 63 - y;
        outZones[n].x = static_cast<uint16_t>(x);
        outZones[n].y = static_cast<uint8_t>(y);
        outZones[n].w = static_cast<uint16_t>(w);
        outZones[n].h = static_cast<uint8_t>(h);
        outZones[n].startPct = s;
        outZones[n].lockPct = l;
        outZones[n].flags = f;
        outZones[n].group = g;
        ++n;
    };
    const uint8_t vm = (cfg.uiTheme == 1)
        ? ((viewMode_ >= 1 && viewMode_ <= 3) ? static_cast<uint8_t>(viewMode_) : 1)
        : static_cast<uint8_t>(viewMode_ % 4);
    if (cfg.uiTheme == 1) {
        if (vm == 1) {
    add(4, 0, 132, 63, 5, 34, WZ_FAST, 0);                // CPU/GPU dual rings
            add(144, 0, 109, 63, 22, 62, 0, 1);                   // telemetry column + axis
            return n;
        }
        if (vm == 2) {
            add(0, 0, 253, 13, 5, 24, WZ_FAST | WZ_NO_JITTER, 0); // header
            add(4, 15, 79, 45, 14, 44, 0, 0);                     // CPU card
            add(87, 15, 79, 45, 24, 54, 0, 1);                    // GPU card
            add(170, 15, 79, 45, 34, 64, 0, 2);                   // SYS card
            return n;
        }
        add(0, 0, 253, 13, 5, 24, WZ_FAST | WZ_NO_JITTER, 0);     // FW-21 header + 3 nodes
        for (uint8_t i = 0; i < 4; ++i) {
            const int y = 17 + i * 11;
            const uint8_t sp = static_cast<uint8_t>(10 + i * 12);
            add(4, y, 36, 8, sp, static_cast<uint8_t>(sp + 24), 0, i);            // label
            add(32, y, 110, 8, static_cast<uint8_t>(sp + 6), static_cast<uint8_t>(sp + 30), 0, i); // 16-block track
            add(150, y, 99, 8, static_cast<uint8_t>(sp + 14), static_cast<uint8_t>(sp + 38), 0, i); // % + data
        }
        return n;
    }
    if (vm == 1) {
        // FW-13 view 1: 2 ring dials + 3 right blocks with explicit 2px gaps
        add(17, 4, 54, 54, 6, 28, WZ_FAST, 0);         // left Ø44 ring (CPU) +2px margin
        add(99, 4, 54, 54, 14, 38, 0, 1);              // middle Ø44 ring (GPU) +2px margin
        add(155, 2, 96, 15, 24, 52, 0, 2);             // RAM label (y2..8) + bar (y10..16)
        add(155, 18, 96, 18, 34, 62, 0, 2);            // VRAM y19..25 + FAN y28..34 (2px row gaps)
        add(155, 37, 96, 24, 46, 78, WZ_NO_JITTER, 3); // RX y37..43 + TX y46..52 + status y56..60
        return n;
    }
    if (vm == 2) {
    // FW-12 View 2: 3/4 TRI-PANEL — three big M3E cards + footer
        add(3, 2, 81, 56, 6, 30, WZ_FAST, 0);          // CPU card
        add(86, 2, 81, 56, 16, 42, 0, 1);              // GPU card
        add(169, 2, 81, 56, 26, 52, 0, 2);             // SYS card
        add(4, 57, 245, 6, 58, 94, WZ_NO_JITTER, 3);   // footer
        return n;
    }
    if (vm == 3) {
    // FW-12 View 3: 4/4 QUAD BARS — 4 rows x (label+bar | right readings)
        for (int i = 0; i < 4; ++i) {
            const uint8_t g = static_cast<uint8_t>(i);
            const uint8_t sp = static_cast<uint8_t>(6 + i * 12);
            const uint8_t lk = static_cast<uint8_t>(30 + i * 14);
            // FW-13 view 3: bar zone x4..159, 2px black gap x160..161, readings zone x162..249
            add(4, 2 + i * 15 + 2, 156, 11, sp, lk, (i == 3) ? WZ_STUBBORN : 0, g);
            add(162, 2 + i * 15 + 2, 88, 11, static_cast<uint8_t>(sp + 4), static_cast<uint8_t>(lk + 8), WZ_NO_JITTER, g);
        }
        return n;
    }
    // FW-07 / FW-12 View 0: Dual Scope — header pills, two big filled metric capsules, scope, footer
    add(4, 2, 100, 14, 5, 24, WZ_FAST, 0);          // 1/4 WAVEFORM pill
    add(160, 2, 88, 14, 12, 36, WZ_NO_JITTER, 0);   // (VSYNC 60) outlined pill
    add(4, 17, 118, 16, 18, 46, 0, 1);              // CPU filled half-capsule
    add(131, 17, 118, 16, 30, 58, 0, 1);            // GPU filled half-capsule
    add(4, 36, 120, 19, 42, 72, 0, 2);              // scope left half
    add(128, 36, 121, 19, 52, 82, 0, 2);            // scope right half
    add(6, 58, 120, 5, 74, 94, 0, 3);               // footer left
    add(130, 58, 117, 5, 82, 98, WZ_STUBBORN, 3);   // footer right
    return n;
}
