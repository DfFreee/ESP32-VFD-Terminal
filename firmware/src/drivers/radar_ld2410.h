#pragma once
#include <Arduino.h>
#include "app_config.h"

// ============================================================================
// HLK-LD2410D native dual-duplex 115200 radar driver (FW-03)
//   - Probes IO4 RX / IO5 TX @115200 first (LD2410D default, full duplex),
//     retains legacy LD2410B/C 256k, swapped wiring and 9600 fallbacks.
//   - Parses LD2410D engineering-mode 131-byte binary frames (state 0/1/2,
//     distance cm, 16 moving + 16 static 32-bit gate energies -> dB).
//   - Keeps legacy LD2410B/C, LD2410S and ASCII ("OFF" / "distance:XX") support.
//   - Non-blocking LD2410D configuration sequencer: 0x00FF enable -> command ->
//     optional 0x00FD save -> 0x00FE exit, with ACK matching (ACK cmd | 0x0100)
//     and per-command timeout so a missing/mismatched radar never blocks.
// ============================================================================
class RadarLd2410 {
public:
    enum Proto : uint8_t {
        PROTO_NONE = 0,
        PROTO_LD2410B = 1,   // legacy LD2410B/C normal frames
        PROTO_LD2410S = 2,
        PROTO_ASCII = 3,     // LD2420 / LD2410D factory normal ASCII
        PROTO_LD2410D = 4    // LD2410D engineering-mode 131-byte binary frames
    };

    void begin();
    void poll(SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);
    void notifyUserActivity(uint32_t nowMs);

    bool wantsSleep() const { return wantsSleep_; }
    bool isLd2410D() const { return proto_ == PROTO_LD2410D; }
    uint8_t currentProto() const { return proto_; }
    bool configBusy() const { return cmdActive_ || cmdQCount_ > 0; }
    bool lastConfigOk() const { return lastCmdOk_; }
    uint8_t lastAckStatus() const { return lastAckStatus_; }
    uint8_t autoThresholdPct() const { return autoThresholdPct_; }

    // FW-03 HLK-LD2410D configuration API (non-blocking queue; ACK + timeout guarded)
    bool setEngineeringMode(bool on);
    bool setMaxDistanceDm(uint8_t dm, uint16_t disappearSec = 0, bool save = false);
    bool runAutoGain();
    bool startAutoThreshold();
    bool queryAutoThresholdProgress();
    bool saveParams();
    bool applyConfigFromSettings(const DeviceSettings& cfg);

    // Pure protocol helper (offline self-check): decode a LD2410D 131-byte payload.
    // payload: state(1) + distCm(u16 LE) + 16*u32 moveEnergy + 16*u32 statEnergy.
    static bool decodeLd2410DPayload(const uint8_t* payload, uint16_t len,
                                     uint8_t& stateOut, uint16_t& distCmOut,
                                     float moveDb[16], float statDb[16]);

private:
    struct CmdStep {
        uint16_t cmd;
        uint8_t valLen;
        uint8_t val[12];
    };
    static constexpr uint8_t CMD_QUEUE_MAX = 8;
    static constexpr uint8_t ACK_PAYLOAD_MAX = 40;

    void startProbe(uint8_t idx, uint32_t nowMs);
    void resetParsers();
    void resetDistFilter();
    void resetCommandState();
    uint16_t filterDistance(uint16_t rawCm);
    void onValidFrame(uint8_t proto, SensorSnapshot& snap, uint32_t nowMs);
    void parseByte(uint8_t b, SensorSnapshot& snap, uint32_t nowMs);
    void parseLd2410B(uint8_t b, SensorSnapshot& snap, uint32_t nowMs);
    bool decodeFrame(const uint8_t* payload, uint16_t len, SensorSnapshot& snap, uint32_t nowMs);
    void parseLd2410S(uint8_t b, SensorSnapshot& snap, uint32_t nowMs);
    void parseAscii(uint8_t b, SensorSnapshot& snap, uint32_t nowMs);
    void parseAck(uint8_t b, uint32_t nowMs);
    void onAckFrame(const uint8_t* payload, uint16_t len, uint32_t nowMs);

    bool canConfigure() const;
    bool enqueueCmd(uint16_t cmd, const uint8_t* val, uint8_t valLen);
    bool enqueueEnableExit(uint16_t cmd, const uint8_t* val, uint8_t valLen, bool save);
    void sendCmdFrame(const CmdStep& step);
    void serviceCommandQueue(uint32_t nowMs);
    void finishCommandQueue(uint32_t nowMs, bool ok);

    HardwareSerial serial_{1};

    // Parser 1: HLK-LD2410B/C & LD2410D binary protocol (payload up to 131 B)
    uint8_t rxBuf_[160]{};
    uint8_t headerMatch_ = 0;
    uint8_t state_ = 0; // 0=header, 1=lenL, 2=lenH, 3=payload, 4=tail
    uint16_t expectedLen_ = 0;
    uint16_t payloadPos_ = 0;
    uint8_t tailMatch_ = 0;

    // ACK frame parser: FD FC FB FA + len(u16) + payload + 04 03 02 01
    uint8_t ackHeaderMatch_ = 0;
    uint8_t ackState_ = 0;
    uint16_t ackExpectedLen_ = 0;
    uint16_t ackPos_ = 0;
    uint8_t ackTailMatch_ = 0;
    uint8_t ackPayload_[ACK_PAYLOAD_MAX]{};

    // Parser 2: HLK-LD2410S 5-byte minimal frame (0x6E state distL distH 0x62)
    uint8_t sBuf_[5]{};
    uint8_t sBufLen_ = 0;
    uint8_t sHits_ = 0;
    uint32_t sLastHitMs_ = 0;

    // Parser 3: ASCII line protocol ("ON", "OFF", "Range <cm>", "distance:...")
    char asciiBuf_[48]{};
    uint8_t asciiLen_ = 0;
    bool asciiOverflow_ = false;
    uint8_t asciiHits_ = 0;
    uint32_t asciiLastHitMs_ = 0;
    uint8_t asciiPendingState_ = 0;
    uint16_t asciiPendingDistCm_ = 0;

    // Auto-probe & diagnostic telemetry (zero heap)
    uint8_t probeIdx_ = 0;
    bool probeTxOn_ = true;      // FW-13 P0: PROBES[2] starts RX-only, enables TX after valid frame
    bool cmdConfigEntered_ = false; // FW-13 P0: 0x00FF ACK ok -> ensure 0x00FE exit on failure
    uint32_t probeStartMs_ = 0;
    uint32_t probeRxBytes_ = 0;
    uint32_t totalRxBytes_ = 0;
    uint32_t io4Bytes_ = 0;
    uint32_t io5Bytes_ = 0;
    uint8_t io4IdleLevel_ = 0;
    uint8_t io5IdleLevel_ = 0;
    uint8_t rawSample_[32]{};
    uint8_t rawSampleLen_ = 0;
    bool probeGotAnyByte_ = false;
    uint8_t proto_ = PROTO_NONE;
    bool lockedEver_ = false;
    bool wasLocked_ = false;

    uint32_t lastUartFrameMs_ = 0;
    uint32_t lastPresentMs_ = 0;
    bool everDetectedRadar_ = false;
    bool wantsSleep_ = false;

    // V3.8.27: 7-point median + EMA distance smoother & 4s in-range hysteresis (zero heap)
    uint16_t distHist_[7]{};
    uint8_t distHistCount_ = 0;
    uint8_t distHistPos_ = 0;
    uint16_t distEmaCm_ = 0;
    uint32_t lastInRangeMs_ = 0;

    // FW-03 command sequencer & LD2410D state
    CmdStep cmdQ_[CMD_QUEUE_MAX]{};
    uint8_t cmdQHead_ = 0;
    uint8_t cmdQTail_ = 0;
    uint8_t cmdQCount_ = 0;
    bool cmdActive_ = false;
    bool cmdWaitAck_ = false;
    CmdStep cmdInFlight_{};
    uint16_t cmdCurWord_ = 0;
    uint32_t cmdSentMs_ = 0;
    uint8_t cmdRetries_ = 0;
    uint32_t cmdQuietUntilMs_ = 0;
    bool cmdGotAck_ = false;
    uint16_t cmdAckStatus_ = 1;
    bool lastCmdOk_ = true;
    uint8_t lastAckStatus_ = 0;
    uint8_t autoThresholdPct_ = 0;
    bool autoEngTried_ = false;
};
