#pragma once
#include <Arduino.h>
#include <WiFiUdp.h>
#include <math.h>
#include "apps/app_base.h"

// ============================================================================
// Compact Binary Protocol (UDP 4210 & USB-CDC Serial):
//   [0]=0xAA, [1]=0x55, [2]=type, [3]=lenL, [4]=lenH, [5..5+len-1]=payload, [5+len]=crc8
// Types:
//   0x01 TELEMETRY (Legacy 8B OR V2 16B — fully backward-compatible!):
//        [0] cpuPct(u8), [1] ramPct(u8), [2] gpuPct(u8), [3] cpuTempC(u8),
//        [4..5] netRxKbps(u16LE), [6..7] netTxKbps(u16LE)
//        --- V2 optional extension (when len >= 16) ---
//        [8] gpuTempC(u8), [9] cpuFreq100MHz(u8), [10] gpuFreq100MHz(u8),
//        [11..12] cpuPowerW(u16LE), [13..14] gpuPowerW(u16LE), [15] fanPct(u8, 255=N/A)
//   0x02 SPECTRUM  : 32 bytes (0..255 magnitude per band)
//   0x03 LYRICS    : ASCII string (up to 96 bytes)
//   0x04 RAW_FRAME : 2024 bytes (8x253 band framebuffer)
// ============================================================================
class AppPcMon : public AppBase {
public:
    AppId id() const override { return AppId::PCMON; }
    uint32_t targetFrameMs() const override { return 16; }   // FW-26: 60 FPS

    void beginNetwork();
    void pollPackets(uint32_t nowMs);
    void drainPackets();

    // V3.8: optional sink so 0x02/0x03/0x05 packets seen on 4210 can also drive AppAudio.
    typedef void (*AudioInjectFn)(uint8_t type, const uint8_t* payload, uint16_t len, uint32_t nowMs);
    static AudioInjectFn audioInject;

    void onEnter(const SensorSnapshot& snap, const DeviceSettings& cfg) override;
    bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) override;
    void render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) override;
    // V3.8.30-R2: semantic spatial ignition zones for the physical micro-arc engine
    uint8_t getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                         WakeZone* outZones, uint8_t maxZones) const override;

    bool isHostConnected(uint32_t nowMs) const { return lastPktMs_ != 0 && (nowMs - lastPktMs_) < 5000; }
    uint8_t viewMode() const { return static_cast<uint8_t>(viewMode_ % 4); }
    // FW-12: public telemetry injection (host C++ audit renderer / tests)
    void injectPacket(uint8_t type, const uint8_t* payload, uint16_t len, uint32_t nowMs) {
        handlePacket(type, payload, len, nowMs);
    }

    // FW-43: lightweight read-only snapshot for dual-theme 3/3 desk dashboards
    struct DashSnapshot {
        bool connected = false;
        uint8_t cpuPct = 0;
        uint8_t gpuPct = 0;
        uint8_t gpuTempC = 0;
        uint8_t cpuTempC = 0;
        uint8_t ramPct = 0;
        uint8_t cpuSpark[32]{};
        uint8_t gpuSpark[32]{};
        uint8_t sparkCount = 0;
    };
    void getDashSnapshot(uint32_t nowMs, DashSnapshot& out) const {
        out.connected = isHostConnected(nowMs);
        out.cpuPct = cpuPct_;
        out.gpuPct = gpuPct_;
        out.gpuTempC = gpuTemp_;
        out.cpuTempC = cpuTemp_;
        out.ramPct = ramPct_;
        if (sparkPrimed_) {
            for (uint8_t i = 0; i < SPARK_N; ++i) {
                const uint8_t idx = static_cast<uint8_t>((sparkHead_ + i) % SPARK_N);
                out.cpuSpark[i] = cpuSpark_[idx];
                out.gpuSpark[i] = gpuSpark_[idx];
            }
            out.sparkCount = SPARK_N;
        } else {
            out.sparkCount = 0;
        }
    }

private:
    static constexpr int SCOPE_W = 76;

    // V3.8.30 P1-1: Zero-heap 2nd-order critically damped spring for analog-gauge inertia
    // (smooth S-curve acceleration + soft braking, unconditionally stable, zero overshoot).
    struct DampedMetric {
        float val = 0.0f;
        float vel = 0.0f;
        void snap(float target) { val = target; vel = 0.0f; }
        void step(float target, float dt, float omega = 10.5f, float snapEps = 0.12f) {
            const float diff = val - target;
            if (fabsf(diff) < snapEps && fabsf(vel) < snapEps * 2.0f) {
                val = target;
                vel = 0.0f;
                return;
            }
            const float e  = expf(-omega * dt);
            const float c1 = diff;
            const float c2 = vel + omega * diff;
            val = target + (c1 + c2 * dt) * e;
            vel = (vel - (c2 * omega * dt)) * e;
        }
    };

    static uint8_t crc8(const uint8_t* data, size_t len);
    void handlePacket(uint8_t type, const uint8_t* payload, uint16_t len, uint32_t nowMs);
    void pollSerialStream(uint32_t nowMs);
    void pushScopeSample(uint8_t cpu, uint8_t gpu);
    void stepDampedMetrics(uint32_t nowMs);

    // V3.8.19 Option A (Dual Donut + Load Sparkline) & Option B (Triple Gauge Donut)
    void renderDonutDualSpark(GfxCanvas& gfx, bool connected);
    void renderDonutTriple(GfxCanvas& gfx, const SensorSnapshot& snap, bool connected);
    void renderCrtDualScope(GfxCanvas& gfx, bool connected, uint32_t nowMs);
    void renderCrtQuadArcs(GfxCanvas& gfx);
    // V3.8: clean 2-column x 4-row dashboard (8 live metrics, no scrolling text)
    void renderQuadDash(GfxCanvas& gfx, bool connected);
    // FW-05/FW-12 M3E 1-bit 4-view dashboards (253x63, UDP 4210 compatible)
    void renderLoneTrail(GfxCanvas& gfx, bool connected, uint32_t nowMs);
    void renderM3eScope(GfxCanvas& gfx, bool connected, uint32_t nowMs);
    void renderM3eRings(GfxCanvas& gfx, bool connected, uint32_t nowMs);
    void renderM3eCards(GfxCanvas& gfx, bool connected, uint32_t nowMs);
    void renderM3eBars(GfxCanvas& gfx, bool connected, uint32_t nowMs);

    WiFiUDP udp_;
    bool udpStarted_ = false;
    uint8_t udpBuf_[2100]{};

    // Serial binary parser state
    uint8_t serState_ = 0;
    uint8_t serType_ = 0;
    uint16_t serLen_ = 0;
    uint16_t serPos_ = 0;
    uint8_t serBuf_[2100]{};

    // Telemetry state (V1 8B + V2 16B extension)
    uint8_t cpuPct_ = 32;
    uint8_t ramPct_ = 58;
    uint8_t gpuPct_ = 44;
    uint8_t cpuTemp_ = 54;
    uint16_t netRxKbps_ = 0;
    uint16_t netTxKbps_ = 0;

    bool hasV2Ext_ = false;
    uint8_t gpuTemp_ = 49;
    uint8_t cpuFreq100MHz_ = 45; // 4.5 GHz
    uint8_t gpuFreq100MHz_ = 18; // 1.8 GHz
    uint16_t cpuPowerW_ = 52;
    uint16_t gpuPowerW_ = 115;
    uint8_t fanPct_ = 48;        // 255 = N/A (auto-falls back to TMP C)
    uint16_t vramUsedMB_ = 0;    // V3 extension (payload >= 20 B)
    uint16_t vramTotalMB_ = 0;

    // CRT Sweep Oscilloscope circular sample history (stationary trace + moving cursor!)
    uint8_t cpuHist_[SCOPE_W]{};
    uint8_t gpuHist_[SCOPE_W]{};
    uint8_t sweepX_ = 0;
    bool scopePrimed_ = false;
    uint32_t lastScopeSampleMs_ = 0;

    // #FW-30 [修-10]: compact 32-sample sparkline history for Rhine 2/3 graphical cards
    static constexpr uint8_t SPARK_N = 32;
    uint8_t cpuSpark_[SPARK_N]{};
    uint8_t gpuSpark_[SPARK_N]{};
    uint8_t ramSpark_[SPARK_N]{};
    uint8_t sparkHead_ = 0;
    bool sparkPrimed_ = false;
    uint32_t lastSparkMs_ = 0;
    uint32_t lastTxtThrottleMs_ = 0;
    int dispCpuPctT_ = 0, dispGpuPctT_ = 0, dispRamPctT_ = 0;
    int dispCpuTempT_ = 0, dispGpuTempT_ = 0, dispFanPctT_ = 255;
    // #FW-34 [修-04/05]: 60FPS EMA bar ratios + dual-track net speed sparklines for 3/3 POWER & NET
    float barEmaPct_[3]{};
    bool  barEmaPrimed_ = false;
    uint16_t netRxSpark_[SPARK_N]{};
    uint16_t netTxSpark_[SPARK_N]{};
    uint16_t netRxMaxKbps_ = 1024;
    uint16_t netTxMaxKbps_ = 512;

    // Raw frame buffer (supports 0x04 full 2048B over Serial OR 0x06 sub-MTU 1024B halves over UDP)
    uint8_t rawFrame_[BoardPins::VFD_FB_BYTES]{};
    uint8_t rawHalfMask_ = 0;
    bool hasRawFrame_ = false;
    uint32_t lastRawMs_ = 0;

    uint32_t lastPktMs_ = 0;
    uint8_t viewMode_ = 0; // FW-20: M3E 4 views (0=1/4 WAVEFORM,1=2/4 DUAL RINGS,2=3/4 TRI-PANEL,3=4/4 QUAD BARS); Rhine 3 views (1/3 DUAL RINGS,2/3 TRI-TELEMETRY,3/3 QUAD LOAD)
    bool demoWhenIdle_ = true;

    // FW-22 Rhine telemetry motion state (rings / cards / alert bars / quad load)
    char     ringOldStr_[2][6]{};
    char     ringCurStr_[2][6]{};
    uint32_t ringStartMs_[2]{};
    uint32_t ringLastStartMs_[2]{};
    int8_t   ringDir_[2]{1, 1};
    bool     ringRollPrimed_ = false;
    char     cardOldStr_[3][6]{};
    char     cardCurStr_[3][6]{};
    uint32_t cardStartMs_[3]{};
    uint32_t cardLastStartMs_[3]{};
    int8_t   cardDir_[3]{1, 1, 1};
    bool     cardRollPrimed_ = false;
    bool     alertPrev_[3]{};
    uint32_t alertStartMs_[3]{};
    float    quadSegPos_[4]{};
    float    quadPeakPos_[4]{};
    uint32_t quadPeakHoldMs_[4]{};
    bool     quadPrimed_ = false;
    uint32_t quadLastMs_ = 0;
    uint8_t  wormPrevView_ = 255;      // FW-33: 3-dot Worm liquid bridge across 1/3..3/3
    uint8_t  wormFromView_ = 0;
    uint32_t wormViewStartMs_ = 0;

    // V3.8.30 P1-1: Critically damped display values shared across all 5 PC Monitor views
    bool dispPrimed_ = false;
    uint32_t lastAnimMs_ = 0;
    DampedMetric dCpuPct_{};
    DampedMetric dGpuPct_{};
    DampedMetric dRamPct_{};
    DampedMetric dFanPct_{};
    DampedMetric dCpuTemp_{};
    DampedMetric dGpuTemp_{};
    DampedMetric dCpuPowerW_{};
    DampedMetric dGpuPowerW_{};
    DampedMetric dCpuFreq_{};
    DampedMetric dGpuFreq_{};
    DampedMetric dVramUsedMB_{};
};
