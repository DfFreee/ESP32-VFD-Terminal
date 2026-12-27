#include "drivers/radar_ld2410.h"
#include "board_pins.h"
#include <math.h>
#include <string.h>

namespace {
struct RadarProbeCfg {
    int rxPin;
    uint32_t baud;
};

static constexpr uint8_t PROBE_COUNT = 6;
static constexpr RadarProbeCfg PROBES[PROBE_COUNT] = {
    { BoardPins::LD2410_RX, 115200UL }, // 0: LD2410D default 115.2k, full duplex IO4 RX / IO5 TX
    { BoardPins::LD2410_RX, 256000UL }, // 1: legacy LD2410B/C 256k
    { BoardPins::LD2410_TX, 115200UL }, // 2: swapped wiring IO5 as RX, 115.2k
    { BoardPins::LD2410_TX, 256000UL }, // 3: swapped wiring IO5 as RX, 256k
    { BoardPins::LD2410_RX,   9600UL }, // 4: default wiring 9.6k
    { BoardPins::LD2410_TX,   9600UL }, // 5: swapped wiring 9.6k
};

static constexpr uint8_t FRAME_HDR[4]  = {0xF4, 0xF3, 0xF2, 0xF1};
static constexpr uint8_t FRAME_TAIL[4] = {0xF8, 0xF7, 0xF6, 0xF5};
static constexpr uint8_t CMD_HDR[4]    = {0xFD, 0xFC, 0xFB, 0xFA};
static constexpr uint8_t CMD_TAIL[4]   = {0x04, 0x03, 0x02, 0x01};

static inline char asciiLower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

static bool asciiEqI(const char* s, size_t n, const char* lit) {
    size_t i = 0;
    while (i < n && lit[i] != '\0') {
        if (asciiLower(s[i]) != asciiLower(lit[i])) return false;
        ++i;
    }
    return (i == n && lit[i] == '\0');
}

static bool asciiStartsWithI(const char* s, size_t n, const char* lit) {
    size_t i = 0;
    while (lit[i] != '\0') {
        if (i >= n || asciiLower(s[i]) != asciiLower(lit[i])) return false;
        ++i;
    }
    return true;
}

static const char* asciiFindI(const char* s, size_t n, const char* needle) {
    const size_t nl = strlen(needle);
    if (nl == 0 || nl > n) return nullptr;
    for (size_t i = 0; i + nl <= n; ++i) {
        bool ok = true;
        for (size_t j = 0; j < nl; ++j) {
            if (asciiLower(s[i + j]) != asciiLower(needle[j])) {
                ok = false;
                break;
            }
        }
        if (ok) return s + i;
    }
    return nullptr;
}

static bool parseDistTokenCm(const char* d, const char* end, uint16_t& outCm) {
    while (d < end && (*d == ':' || *d == '=' || *d == ' ' || *d == '\t')) ++d;
    if (d >= end) return false;

    uint32_t intPart = 0;
    bool hasDigit = false;
    while (d < end && *d >= '0' && *d <= '9') {
        hasDigit = true;
        if (intPart <= 20000u) {
            intPart = intPart * 10u + static_cast<uint32_t>(*d - '0');
        }
        ++d;
    }
    if (!hasDigit) return false;

    bool hasDot = false;
    uint32_t fracMilli = 0;
    uint32_t fracScale = 100u;
    if (d < end && *d == '.') {
        hasDot = true;
        ++d;
        while (d < end && *d >= '0' && *d <= '9') {
            if (fracScale > 0u) {
                fracMilli += static_cast<uint32_t>(*d - '0') * fracScale;
                fracScale /= 10u;
            }
            ++d;
        }
    }

    const char* numEnd = d;
    while (d < end && (*d == ' ' || *d == '\t')) ++d;
    auto isDelim = [](char c) -> bool {
        return c == ' ' || c == '\t' || c == ',' || c == ';';
    };
    bool unitCm = false;
    bool unitM = false;
    if ((end - d) >= 2 && asciiLower(d[0]) == 'c' && asciiLower(d[1]) == 'm' &&
        ((end - d) == 2 || isDelim(d[2]))) {
        unitCm = true;
        d += 2;
    } else if (d < end && asciiLower(d[0]) == 'm' &&
               ((end - d) == 1 || isDelim(d[1]))) {
        unitM = true;
        d += 1;
    } else if (d == numEnd && d < end && !isDelim(*d)) {
        return false;
    }

    uint32_t valCm = 0;
    if (unitCm) {
        valCm = intPart + (hasDot ? ((fracMilli + 500u) / 1000u) : 0u);
    } else if (unitM || hasDot) {
        valCm = intPart * 100u + ((fracMilli + 5u) / 10u);
    } else {
        valCm = intPart;
    }
    if (valCm > 2000u) return false;

    outCm = static_cast<uint16_t>(valCm);
    return true;
}

static inline float gateRawToDb(uint32_t raw) {
    if (raw == 0) return 0.0f;
    float db = 10.0f * log10f(static_cast<float>(raw));
    if (db < 0.0f) db = 0.0f;
    if (db > 95.0f) db = 95.0f;
    return db;
}
} // namespace

bool RadarLd2410::decodeLd2410DPayload(const uint8_t* payload, uint16_t len,
                                       uint8_t& stateOut, uint16_t& distCmOut,
                                       float moveDb[16], float statDb[16]) {
    if (!payload || len != 131) return false;
    if (payload[0] > 2) return false;
    stateOut = payload[0];
    distCmOut = static_cast<uint16_t>(payload[1] | (static_cast<uint16_t>(payload[2]) << 8));
    for (int i = 0; i < 16; ++i) {
        const uint16_t mo = static_cast<uint16_t>(3 + i * 4);
        const uint16_t so = static_cast<uint16_t>(67 + i * 4);
        const uint32_t rawM = static_cast<uint32_t>(payload[mo]) |
                              (static_cast<uint32_t>(payload[mo + 1]) << 8) |
                              (static_cast<uint32_t>(payload[mo + 2]) << 16) |
                              (static_cast<uint32_t>(payload[mo + 3]) << 24);
        const uint32_t rawS = static_cast<uint32_t>(payload[so]) |
                              (static_cast<uint32_t>(payload[so + 1]) << 8) |
                              (static_cast<uint32_t>(payload[so + 2]) << 16) |
                              (static_cast<uint32_t>(payload[so + 3]) << 24);
        if (moveDb) moveDb[i] = gateRawToDb(rawM);
        if (statDb) statDb[i] = gateRawToDb(rawS);
    }
    return true;
}

void RadarLd2410::resetDistFilter() {
    distHistCount_ = 0;
    distHistPos_ = 0;
    distEmaCm_ = 0;
}

uint16_t RadarLd2410::filterDistance(uint16_t rawCm) {
    if (rawCm == 0) {
        resetDistFilter();
        return 0;
    }
    distHist_[distHistPos_] = rawCm;
    distHistPos_ = static_cast<uint8_t>((distHistPos_ + 1u) % 7u);
    if (distHistCount_ < 7u) distHistCount_++;

    uint16_t sorted[7];
    const uint8_t n = distHistCount_;
    for (uint8_t i = 0; i < n; ++i) {
        sorted[i] = distHist_[i];
    }
    for (uint8_t i = 1; i < n; ++i) {
        const uint16_t key = sorted[i];
        int j = static_cast<int>(i) - 1;
        while (j >= 0 && sorted[j] > key) {
            sorted[j + 1] = sorted[j];
            --j;
        }
        sorted[j + 1] = key;
    }
    const uint16_t med = sorted[n >> 1];
    distEmaCm_ = (distEmaCm_ == 0)
               ? med
               : static_cast<uint16_t>((static_cast<uint32_t>(distEmaCm_) * 3u + static_cast<uint32_t>(med) + 2u) / 4u);
    return distEmaCm_;
}

void RadarLd2410::resetParsers() {
    headerMatch_ = 0;
    state_ = 0;
    expectedLen_ = 0;
    payloadPos_ = 0;
    tailMatch_ = 0;

    ackHeaderMatch_ = 0;
    ackState_ = 0;
    ackExpectedLen_ = 0;
    ackPos_ = 0;
    ackTailMatch_ = 0;

    sBufLen_ = 0;
    sHits_ = 0;
    sLastHitMs_ = 0;

    asciiLen_ = 0;
    asciiOverflow_ = false;
    asciiHits_ = 0;
    asciiLastHitMs_ = 0;
    asciiPendingState_ = 0;
    asciiPendingDistCm_ = 0;

    resetDistFilter();
}

void RadarLd2410::resetCommandState() {
    cmdQHead_ = 0;
    cmdQTail_ = 0;
    cmdQCount_ = 0;
    cmdActive_ = false;
    cmdWaitAck_ = false;
    cmdCurWord_ = 0;
    cmdSentMs_ = 0;
    cmdRetries_ = 0;
    cmdQuietUntilMs_ = 0;
    cmdGotAck_ = false;
    cmdAckStatus_ = 1;
    lastCmdOk_ = true;
    lastAckStatus_ = 0;
    autoThresholdPct_ = 0;
    autoEngTried_ = false;
    ackHeaderMatch_ = 0;
    ackState_ = 0;
    ackExpectedLen_ = 0;
    ackPos_ = 0;
    ackTailMatch_ = 0;
}

void RadarLd2410::startProbe(uint8_t idx, uint32_t nowMs) {
    if (idx >= PROBE_COUNT) idx = 0;
    const RadarProbeCfg& p = PROBES[idx];
    const int txPin = (p.rxPin == BoardPins::LD2410_RX) ? BoardPins::LD2410_TX : BoardPins::LD2410_RX;

    serial_.end();
    pinMode(BoardPins::LD2410_RX, INPUT);
    pinMode(BoardPins::LD2410_TX, INPUT);

    serial_.setRxBufferSize(512);
    // FW-13 P0: PROBES[2] (swapped wiring) first listens RX-only to avoid bus contention;
    // TX is enabled only after a valid frame confirms the swapped pinout.
    const bool rxOnlyProbe = (idx == 2);
    probeTxOn_ = !rxOnlyProbe;
    serial_.begin(p.baud, SERIAL_8N1, p.rxPin, rxOnlyProbe ? -1 : txPin);

    resetParsers();
    resetCommandState();
    probeIdx_ = idx;
    probeStartMs_ = nowMs;
    probeRxBytes_ = 0;
    probeGotAnyByte_ = false;
    lockedEver_ = false;
    wasLocked_ = false;
}

void RadarLd2410::begin() {
    pinMode(BoardPins::LD2410_OUT, INPUT_PULLDOWN);

    // Boot-time transient pull-down idle-level check on IO4 / IO5
    pinMode(BoardPins::LD2410_RX, INPUT_PULLDOWN);
    delayMicroseconds(250);
    io4IdleLevel_ = (digitalRead(BoardPins::LD2410_RX) == HIGH) ? 1 : 0;
    pinMode(BoardPins::LD2410_RX, INPUT);

    pinMode(BoardPins::LD2410_TX, INPUT_PULLDOWN);
    delayMicroseconds(250);
    io5IdleLevel_ = (digitalRead(BoardPins::LD2410_TX) == HIGH) ? 1 : 0;
    pinMode(BoardPins::LD2410_TX, INPUT);

    const uint32_t nowMs = millis();
    lastPresentMs_ = nowMs;
    Serial.printf("[RADAR] Idle levels: IO%d=%u IO%d=%u (LD2410D 115200 full-duplex probe first)\n",
                  BoardPins::LD2410_RX, static_cast<unsigned>(io4IdleLevel_),
                  BoardPins::LD2410_TX, static_cast<unsigned>(io5IdleLevel_));
    startProbe(0, nowMs);
}

void RadarLd2410::notifyUserActivity(uint32_t nowMs) {
    lastPresentMs_ = nowMs;
    lastInRangeMs_ = (nowMs != 0) ? nowMs : 1UL;
    wantsSleep_ = false;
}

void RadarLd2410::onValidFrame(uint8_t proto, SensorSnapshot& snap, uint32_t nowMs) {
    const bool newlyLocked = (!wasLocked_) || (proto_ != proto);
    proto_ = proto;
    lastUartFrameMs_ = nowMs;
    snap.radarUartAlive = true;
    everDetectedRadar_ = true;
    lockedEver_ = true;
    wasLocked_ = true;

    if (newlyLocked) {
        const RadarProbeCfg& p = PROBES[probeIdx_];
        const bool swapped = (p.rxPin == BoardPins::LD2410_TX);
        if (probeIdx_ == 2 && !probeTxOn_) {
            // FW-13 P0: valid frame confirmed swapped pinout -> enable paired TX for config commands
            const int txPin = (p.rxPin == BoardPins::LD2410_RX) ? BoardPins::LD2410_TX : BoardPins::LD2410_RX;
            serial_.begin(p.baud, SERIAL_8N1, p.rxPin, txPin);
            probeTxOn_ = true;
            Serial.println("[RADAR] Swapped probe locked -> enabling TX for config");
        }
        Serial.printf("[RADAR] Locked proto=%u rx=IO%u tx=IO%u baud=%lu swapped=%u\n",
                      static_cast<unsigned>(proto_),
                      static_cast<unsigned>(p.rxPin),
                      static_cast<unsigned>(swapped ? BoardPins::LD2410_RX : BoardPins::LD2410_TX),
                      static_cast<unsigned long>(p.baud),
                      swapped ? 1u : 0u);

        // FW-03: on a lock at 115200 that is not yet LD2410D engineering mode
        // (e.g. factory ASCII "OFF"/"distance:XX"), automatically send the
        // enable-config -> 0x0012 engineering -> exit-config sequence once.
        // If the radar is an older/other ASCII model, commands simply time out
        // harmlessly and existing parsing continues.
        if (!autoEngTried_ && p.baud == 115200UL &&
            proto_ != PROTO_LD2410D && proto_ != PROTO_NONE) {
            autoEngTried_ = true;
            const uint8_t engVal[6] = {0x00, 0x00, 0x04, 0x00, 0x00, 0x00}; // cmd value 0x0000, param 0x04 = engineering
            if (enqueueEnableExit(0x0012, engVal, 6, false)) {
                Serial.println("[RADAR] Auto-request LD2410D engineering mode (0x0012=0x04)...");
            }
        }
    }
}

bool RadarLd2410::decodeFrame(const uint8_t* payload, uint16_t len, SensorSnapshot& snap, uint32_t nowMs) {
    // ---- FW-03: HLK-LD2410D engineering-mode 131-byte frame ----
    // payload: [0]=state(0/1/2), [1..2]=distance cm LE,
    //          [3..66]=16 x u32 moving gate energy,
    //          [67..130]=16 x u32 micro-motion/static gate energy
    if (len == 131) {
        uint8_t st = 0;
        uint16_t rawDist = 0;
        float moveDb[16];
        float statDb[16];
        if (!decodeLd2410DPayload(payload, len, st, rawDist, moveDb, statDb)) return false;

        const uint16_t filtCm = filterDistance((st != 0) ? rawDist : 0);
        snap.radarState     = st;
        snap.radarRawDistCm = rawDist;
        snap.detectDistCm   = filtCm;
        snap.moveDistCm     = (st == 1) ? filtCm : 0;
        snap.statDistCm     = (st == 2) ? filtCm : 0;

        float maxMoveDb = 0.0f;
        float maxStatDb = 0.0f;
        for (int i = 0; i < 16; ++i) {
            snap.radarMoveGateDb[i] = moveDb[i];
            snap.radarStatGateDb[i] = statDb[i];
            if (moveDb[i] > maxMoveDb) maxMoveDb = moveDb[i];
            if (statDb[i] > maxStatDb) maxStatDb = statDb[i];
        }
        snap.moveEnergy = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(maxMoveDb)), 0, 95));
        snap.statEnergy = static_cast<uint8_t>(constrain(static_cast<int>(lroundf(maxStatDb)), 0, 95));
        onValidFrame(PROTO_LD2410D, snap, nowMs);
        return true;
    }

    // ---- legacy HLK-LD2410B/C normal mode payload (len >= 13) ----
    // [0]=dataType (0x02 basic / 0x01 engineering), [1]=0xAA,
    // [2]=targetState (0=none,1=move,2=stat,3=both),
    // [3..4]=moveDistCm, [5]=moveEnergy,
    // [6..7]=statDistCm, [8]=statEnergy,
    // [9..10]=detectDistCm, ... [len-2]=0x55, [len-1]=0x00
    if (len < 13) return false;
    if ((payload[0] != 0x02 && payload[0] != 0x01) || payload[1] != 0xAA) return false;

    const uint16_t rawMove   = static_cast<uint16_t>(payload[3] | (static_cast<uint16_t>(payload[4]) << 8));
    const uint16_t rawStat   = static_cast<uint16_t>(payload[6] | (static_cast<uint16_t>(payload[7]) << 8));
    const uint16_t rawDetect = static_cast<uint16_t>(payload[9] | (static_cast<uint16_t>(payload[10]) << 8));
    const uint16_t rawPrimary = (rawDetect > 0) ? rawDetect : ((rawMove > 0) ? rawMove : rawStat);
    const uint16_t filtCm = filterDistance((payload[2] != 0) ? rawPrimary : 0);

    snap.radarState     = payload[2];
    snap.radarRawDistCm = rawPrimary;
    snap.detectDistCm   = filtCm;
    if (payload[2] == 1) {
        snap.moveDistCm = filtCm;
        snap.statDistCm = rawStat;
    } else if (payload[2] == 2) {
        snap.moveDistCm = rawMove;
        snap.statDistCm = filtCm;
    } else if (payload[2] != 0) {
        snap.moveDistCm = filtCm;
        snap.statDistCm = filtCm;
    } else {
        snap.moveDistCm = 0;
        snap.statDistCm = 0;
    }
    snap.moveEnergy = payload[5];
    snap.statEnergy = payload[8];

    onValidFrame(PROTO_LD2410B, snap, nowMs);
    return true;
}

void RadarLd2410::parseLd2410B(uint8_t b, SensorSnapshot& snap, uint32_t nowMs) {
    // Accept LD2410B/C and LD2410D frames even while ASCII-locked (protocol upgrade
    // after auto engineering-mode switch); only skip when locked to LD2410S.
    if (proto_ == PROTO_LD2410S) return;

    switch (state_) {
        case 0: // Sync header F4 F3 F2 F1
            if (b == FRAME_HDR[headerMatch_]) {
                headerMatch_++;
                if (headerMatch_ == 4) {
                    headerMatch_ = 0;
                    state_ = 1;
                }
            } else {
                headerMatch_ = (b == FRAME_HDR[0]) ? 1 : 0;
            }
            break;
        case 1: // Length low byte
            expectedLen_ = b;
            state_ = 2;
            break;
        case 2: // Length high byte
            expectedLen_ |= static_cast<uint16_t>(b) << 8;
            if (expectedLen_ == 0 || expectedLen_ > sizeof(rxBuf_)) {
                state_ = 0;
                headerMatch_ = (b == FRAME_HDR[0]) ? 1 : 0;
            } else {
                payloadPos_ = 0;
                state_ = 3;
            }
            break;
        case 3: // Payload bytes
            rxBuf_[payloadPos_++] = b;
            if (payloadPos_ >= expectedLen_) {
                tailMatch_ = 0;
                state_ = 4;
            }
            break;
        case 4: // Tail F8 F7 F6 F5
            if (b == FRAME_TAIL[tailMatch_]) {
                tailMatch_++;
                if (tailMatch_ == 4) {
                    decodeFrame(rxBuf_, expectedLen_, snap, nowMs);
                    state_ = 0;
                    headerMatch_ = 0;
                }
            } else {
                state_ = 0;
                headerMatch_ = (b == FRAME_HDR[0]) ? 1 : 0;
            }
            break;
    }
}

void RadarLd2410::parseAck(uint8_t b, uint32_t nowMs) {
    switch (ackState_) {
        case 0:
            if (b == CMD_HDR[ackHeaderMatch_]) {
                ackHeaderMatch_++;
                if (ackHeaderMatch_ == 4) {
                    ackHeaderMatch_ = 0;
                    ackState_ = 1;
                }
            } else {
                ackHeaderMatch_ = (b == CMD_HDR[0]) ? 1 : 0;
            }
            break;
        case 1:
            ackExpectedLen_ = b;
            ackState_ = 2;
            break;
        case 2:
            ackExpectedLen_ |= static_cast<uint16_t>(b) << 8;
            if (ackExpectedLen_ < 2 || ackExpectedLen_ > ACK_PAYLOAD_MAX) {
                ackState_ = 0;
                ackHeaderMatch_ = (b == CMD_HDR[0]) ? 1 : 0;
            } else {
                ackPos_ = 0;
                ackState_ = 3;
            }
            break;
        case 3:
            ackPayload_[ackPos_++] = b;
            if (ackPos_ >= ackExpectedLen_) {
                ackTailMatch_ = 0;
                ackState_ = 4;
            }
            break;
        case 4:
            if (b == CMD_TAIL[ackTailMatch_]) {
                ackTailMatch_++;
                if (ackTailMatch_ == 4) {
                    onAckFrame(ackPayload_, ackExpectedLen_, nowMs);
                    ackState_ = 0;
                    ackHeaderMatch_ = 0;
                }
            } else {
                ackState_ = 0;
                ackHeaderMatch_ = (b == CMD_HDR[0]) ? 1 : 0;
            }
            break;
    }
}

void RadarLd2410::onAckFrame(const uint8_t* payload, uint16_t len, uint32_t nowMs) {
    (void)nowMs;
    if (!payload || len < 4) return;
    const uint16_t ackCode = static_cast<uint16_t>(payload[0] | (static_cast<uint16_t>(payload[1]) << 8));
    const uint16_t status  = static_cast<uint16_t>(payload[2] | (static_cast<uint16_t>(payload[3]) << 8));
    if (cmdWaitAck_ && ackCode == static_cast<uint16_t>(cmdCurWord_ | 0x0100)) {
        if (cmdCurWord_ == 0x000A && len >= 6) {
            uint16_t pct = static_cast<uint16_t>(payload[4] | (static_cast<uint16_t>(payload[5]) << 8));
            if (pct > 100) pct = 100;
            autoThresholdPct_ = static_cast<uint8_t>(pct);
        }
        cmdAckStatus_ = status;
        cmdGotAck_ = true;
    }
}

void RadarLd2410::parseLd2410S(uint8_t b, SensorSnapshot& snap, uint32_t nowMs) {
    if (snap.radarUartAlive && proto_ != PROTO_NONE && proto_ != PROTO_LD2410S) return;

    // 5-byte sliding window: 0x6E + state(0..3) + distL + distH + 0x62
    if (sBufLen_ < 5) {
        sBuf_[sBufLen_++] = b;
    } else {
        sBuf_[0] = sBuf_[1];
        sBuf_[1] = sBuf_[2];
        sBuf_[2] = sBuf_[3];
        sBuf_[3] = sBuf_[4];
        sBuf_[4] = b;
    }
    if (sBufLen_ == 5 && sBuf_[0] == 0x6E && sBuf_[4] == 0x62) {
        const uint8_t st = sBuf_[1];
        const uint16_t distCm = static_cast<uint16_t>(sBuf_[2] | (static_cast<uint16_t>(sBuf_[3]) << 8));
        if (st <= 3 && distCm <= 1000) {
            sBufLen_ = 0;
            if (sHits_ > 0 && static_cast<uint32_t>(nowMs - sLastHitMs_) <= 1500UL) {
                if (sHits_ < 255) sHits_++;
            } else {
                sHits_ = 1;
            }
            sLastHitMs_ = nowMs;

            if ((snap.radarUartAlive && proto_ == PROTO_LD2410S) || sHits_ >= 2) {
                const uint16_t filtCm = filterDistance((st != 0) ? distCm : 0);
                snap.radarState     = st;
                snap.radarRawDistCm = distCm;
                snap.moveDistCm     = filtCm;
                snap.statDistCm     = filtCm;
                snap.detectDistCm   = filtCm;
                snap.moveEnergy     = st ? 80 : 0;
                snap.statEnergy     = st ? 80 : 0;
                onValidFrame(PROTO_LD2410S, snap, nowMs);
            }
        }
    }
}

void RadarLd2410::parseAscii(uint8_t b, SensorSnapshot& snap, uint32_t nowMs) {
    if (snap.radarUartAlive && proto_ != PROTO_NONE && proto_ != PROTO_ASCII) return;

    if (b == '\r' || b == '\n') {
        if (!asciiOverflow_ && asciiLen_ > 0) {
            asciiBuf_[asciiLen_] = '\0';
            const char* p = asciiBuf_;
            while (*p == ' ' || *p == '\t') ++p;
            size_t n = strlen(p);
            while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t')) --n;
            const char* end = p + n;

            bool matched = false;
            bool hasDistUpdate = false;
            if (asciiEqI(p, n, "on")) {
                asciiPendingState_ = 1;
                matched = true;
            } else if (asciiEqI(p, n, "off")) {
                asciiPendingState_ = 0;
                asciiPendingDistCm_ = 0;
                hasDistUpdate = true;
                matched = true;
            } else if (n > 6 && asciiStartsWithI(p, n, "range") &&
                       (p[5] == ' ' || p[5] == ':' || p[5] == '=' || p[5] == '\t')) {
                uint16_t distCm = 0;
                if (parseDistTokenCm(p + 5, end, distCm)) {
                    asciiPendingDistCm_ = distCm;
                    if (distCm > 0u) asciiPendingState_ = 1;
                    hasDistUpdate = true;
                    matched = true;
                }
            } else {
                const char* dp = asciiFindI(p, n, "distance");
                if (dp != nullptr) {
                    const char* afterKey = dp + 8;
                    if (afterKey < end && (*afterKey == ':' || *afterKey == '=' || *afterKey == ' ' || *afterKey == '\t')) {
                        uint16_t distCm = 0;
                        if (parseDistTokenCm(afterKey, end, distCm)) {
                            asciiPendingDistCm_ = distCm;
                            if (asciiFindI(p, n, "occ") != nullptr || asciiFindI(p, n, "stat") != nullptr) {
                                asciiPendingState_ = (distCm > 0u) ? 2 : 0;
                            } else if (asciiFindI(p, n, "mov") != nullptr) {
                                asciiPendingState_ = (distCm > 0u) ? 1 : 0;
                            } else {
                                asciiPendingState_ = (distCm > 0u) ? 1 : 0;
                            }
                            hasDistUpdate = true;
                            matched = true;
                        }
                    }
                }
            }

            if (matched) {
                if (asciiHits_ > 0 && static_cast<uint32_t>(nowMs - asciiLastHitMs_) <= 2500UL) {
                    if (asciiHits_ < 255) asciiHits_++;
                } else {
                    asciiHits_ = 1;
                }
                asciiLastHitMs_ = nowMs;

                if ((snap.radarUartAlive && proto_ == PROTO_ASCII) || asciiHits_ >= 2) {
                    uint16_t filtCm = distEmaCm_;
                    if (hasDistUpdate) {
                        snap.radarRawDistCm = asciiPendingDistCm_;
                        filtCm = filterDistance((asciiPendingState_ != 0) ? asciiPendingDistCm_ : 0);
                    } else if (asciiPendingState_ != 0 && filtCm == 0 && asciiPendingDistCm_ > 0) {
                        snap.radarRawDistCm = asciiPendingDistCm_;
                        filtCm = filterDistance(asciiPendingDistCm_);
                    }
                    snap.radarState   = asciiPendingState_;
                    snap.detectDistCm = filtCm;
                    if (asciiPendingState_ == 2) {
                        snap.statDistCm = filtCm;
                        snap.moveDistCm = 0;
                        snap.moveEnergy = 0;
                        snap.statEnergy = 80;
                    } else if (asciiPendingState_ == 1) {
                        snap.moveDistCm = filtCm;
                        snap.statDistCm = 0;
                        snap.moveEnergy = 80;
                        snap.statEnergy = 0;
                    } else {
                        snap.moveDistCm = 0;
                        snap.statDistCm = 0;
                        snap.moveEnergy = 0;
                        snap.statEnergy = 0;
                    }
                    onValidFrame(PROTO_ASCII, snap, nowMs);
                }
            }
        }
        asciiLen_ = 0;
        asciiOverflow_ = false;
        return;
    }

    if ((b >= 0x20 && b <= 0x7E) || b == '\t') {
        if (!asciiOverflow_) {
            if (asciiLen_ < sizeof(asciiBuf_) - 1) {
                asciiBuf_[asciiLen_++] = static_cast<char>(b);
            } else {
                asciiOverflow_ = true;
            }
        }
    } else {
        asciiLen_ = 0;
        asciiOverflow_ = true;
    }
}

void RadarLd2410::parseByte(uint8_t b, SensorSnapshot& snap, uint32_t nowMs) {
    parseAck(b, nowMs);
    parseLd2410B(b, snap, nowMs);
    parseLd2410S(b, snap, nowMs);
    parseAscii(b, snap, nowMs);
}

// ----------------------------------------------------------------------------
// FW-03 HLK-LD2410D non-blocking configuration sequencer
// ----------------------------------------------------------------------------
bool RadarLd2410::canConfigure() const {
    if (proto_ == PROTO_LD2410D) return true;
    if (proto_ == PROTO_ASCII && PROBES[probeIdx_].baud == 115200UL) return true;
    return false;
}

bool RadarLd2410::enqueueCmd(uint16_t cmd, const uint8_t* val, uint8_t valLen) {
    if (valLen > sizeof(CmdStep::val) || cmdQCount_ >= CMD_QUEUE_MAX) return false;
    CmdStep& s = cmdQ_[cmdQTail_];
    s.cmd = cmd;
    s.valLen = valLen;
    if (valLen > 0 && val) memcpy(s.val, val, valLen);
    cmdQTail_ = static_cast<uint8_t>((cmdQTail_ + 1u) % CMD_QUEUE_MAX);
    cmdQCount_++;
    return true;
}

bool RadarLd2410::enqueueEnableExit(uint16_t cmd, const uint8_t* val, uint8_t valLen, bool save) {
    const uint8_t steps = static_cast<uint8_t>(3 + (save ? 1 : 0)); // 0x00FF + cmd + [0x00FD] + 0x00FE
    if (cmdQCount_ + steps > CMD_QUEUE_MAX) return false;
    const uint8_t enableVal[2] = {0x01, 0x00};
    if (!enqueueCmd(0x00FF, enableVal, 2)) return false;
    if (!enqueueCmd(cmd, val, valLen)) return false;
    if (save && !enqueueCmd(0x00FD, nullptr, 0)) return false;
    if (!enqueueCmd(0x00FE, nullptr, 0)) return false;
    return true;
}

void RadarLd2410::sendCmdFrame(const CmdStep& step) {
    uint8_t frame[32];
    uint8_t i = 0;
    frame[i++] = CMD_HDR[0];
    frame[i++] = CMD_HDR[1];
    frame[i++] = CMD_HDR[2];
    frame[i++] = CMD_HDR[3];
    const uint16_t plen = static_cast<uint16_t>(2 + step.valLen);
    frame[i++] = static_cast<uint8_t>(plen & 0xFF);
    frame[i++] = static_cast<uint8_t>((plen >> 8) & 0xFF);
    frame[i++] = static_cast<uint8_t>(step.cmd & 0xFF);
    frame[i++] = static_cast<uint8_t>((step.cmd >> 8) & 0xFF);
    for (uint8_t j = 0; j < step.valLen; ++j) frame[i++] = step.val[j];
    frame[i++] = CMD_TAIL[0];
    frame[i++] = CMD_TAIL[1];
    frame[i++] = CMD_TAIL[2];
    frame[i++] = CMD_TAIL[3];
    serial_.write(frame, i);
}

void RadarLd2410::finishCommandQueue(uint32_t nowMs, bool ok) {
    // FW-13 P0: if config mode was entered and a later command failed/timed out, best-effort
    // send one 0x00FE exit frame before clearing the queue so the radar never locks in config mode.
    if (!ok && cmdConfigEntered_ && cmdCurWord_ != 0x00FE) {
        CmdStep exitStep{};
        exitStep.cmd = 0x00FE;
        exitStep.valLen = 0;
        sendCmdFrame(exitStep);
        Serial.println("[RADAR] cfg failure -> best-effort 0x00FE exit");
    }
    cmdConfigEntered_ = false;
    cmdQCount_ = 0;
    cmdQHead_ = 0;
    cmdQTail_ = 0;
    cmdActive_ = false;
    cmdWaitAck_ = false;
    cmdGotAck_ = false;
    lastCmdOk_ = ok;
    cmdQuietUntilMs_ = nowMs + 1200UL;
    // Config mode paused data frames; grant a grace window before UART-alive timeout.
    lastUartFrameMs_ = nowMs;
}

void RadarLd2410::serviceCommandQueue(uint32_t nowMs) {
    if (!cmdActive_) {
        if (cmdQCount_ == 0) return;
        cmdActive_ = true;
        cmdWaitAck_ = false;
        cmdGotAck_ = false;
    }

    if (cmdWaitAck_) {
        if (cmdGotAck_) {
            cmdGotAck_ = false;
            cmdWaitAck_ = false;
            if (cmdAckStatus_ != 0) {
                lastAckStatus_ = static_cast<uint8_t>(cmdAckStatus_);
                Serial.printf("[RADAR] cfg cmd 0x%04X failed (status=%u)\n",
                              static_cast<unsigned>(cmdCurWord_), static_cast<unsigned>(cmdAckStatus_));
                finishCommandQueue(nowMs, false);
                return;
            }
            lastAckStatus_ = 0;
            if (cmdCurWord_ == 0x00FF) cmdConfigEntered_ = true; // config mode entered
        } else if (static_cast<uint32_t>(nowMs - cmdSentMs_) > 400UL) {
            if (cmdRetries_ < 1) {
                cmdRetries_++;
                sendCmdFrame(cmdInFlight_);
                cmdSentMs_ = nowMs;
                return;
            }
            Serial.printf("[RADAR] cfg cmd 0x%04X timeout\n", static_cast<unsigned>(cmdCurWord_));
            finishCommandQueue(nowMs, false);
            return;
        } else {
            return;
        }
    }

    if (!cmdWaitAck_) {
        if (cmdQCount_ == 0) {
            finishCommandQueue(nowMs, true);
            return;
        }
        cmdInFlight_ = cmdQ_[cmdQHead_];
        cmdQHead_ = static_cast<uint8_t>((cmdQHead_ + 1u) % CMD_QUEUE_MAX);
        cmdQCount_--;
        cmdCurWord_ = cmdInFlight_.cmd;
        sendCmdFrame(cmdInFlight_);
        cmdWaitAck_ = true;
        cmdGotAck_ = false;
        cmdSentMs_ = nowMs;
        cmdRetries_ = 0;
        cmdAckStatus_ = 1;
    }
}

bool RadarLd2410::setEngineeringMode(bool on) {
    if (!canConfigure()) return false;
    const uint8_t val[6] = {0x00, 0x00, static_cast<uint8_t>(on ? 0x04 : 0x64), 0x00, 0x00, 0x00};
    return enqueueEnableExit(0x0012, val, 6, false);
}

bool RadarLd2410::setMaxDistanceDm(uint8_t dm, uint16_t disappearSec, bool save) {
    if (!canConfigure()) return false;
    if (dm < 7) dm = 7;
    if (dm > 100) dm = 100;
    uint8_t val[12];
    uint8_t n = 0;
    // Parameter 0x0001 (max distance, dm units) + u32 LE value
    val[n++] = 0x01; val[n++] = 0x00;
    val[n++] = dm; val[n++] = 0x00; val[n++] = 0x00; val[n++] = 0x00;
    if (disappearSec > 0) {
        // Parameter 0x0004 (target disappear delay, seconds) + u32 LE value
        val[n++] = 0x04; val[n++] = 0x00;
        val[n++] = static_cast<uint8_t>(disappearSec & 0xFF);
        val[n++] = static_cast<uint8_t>((disappearSec >> 8) & 0xFF);
        val[n++] = 0x00; val[n++] = 0x00;
    }
    return enqueueEnableExit(0x0007, val, n, save);
}

bool RadarLd2410::runAutoGain() {
    if (!canConfigure()) return false;
    return enqueueEnableExit(0x00EE, nullptr, 0, false);
}

bool RadarLd2410::startAutoThreshold() {
    if (!canConfigure()) return false;
    // Trigger/hold/micro coefficients 3.0 / 2.0 / 3.0 (10x scaled: 0x001E / 0x0014 / 0x001E)
    const uint8_t val[6] = {0x1E, 0x00, 0x14, 0x00, 0x1E, 0x00};
    return enqueueEnableExit(0x0009, val, 6, false);
}

bool RadarLd2410::queryAutoThresholdProgress() {
    if (!canConfigure()) return false;
    return enqueueEnableExit(0x000A, nullptr, 0, false);
}

bool RadarLd2410::saveParams() {
    if (!canConfigure()) return false;
    return enqueueEnableExit(0x00FD, nullptr, 0, false);
}

bool RadarLd2410::applyConfigFromSettings(const DeviceSettings& cfg) {
    if (!isLd2410D()) return false;
    if (cfg.radarMaxDistCm == 0) return false;
    int dm = (static_cast<int>(cfg.radarMaxDistCm) + 5) / 10;
    if (dm < 7) dm = 7;
    if (dm > 100) dm = 100;
    return setMaxDistanceDm(static_cast<uint8_t>(dm), 0, false);
}

void RadarLd2410::poll(SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    // Drain UART1 non-blockingly (cap per poll so render stays locked at 30-60 FPS)
    const int curRxPin = PROBES[probeIdx_].rxPin;
    int budget = 256;
    while (serial_.available() && budget-- > 0) {
        const int r = serial_.read();
        if (r < 0) break;
        const uint8_t b = static_cast<uint8_t>(r);

        if (!probeGotAnyByte_) {
            probeGotAnyByte_ = true;
            rawSampleLen_ = 0;
            memset(rawSample_, 0, sizeof(rawSample_));
        }
        if (rawSampleLen_ < sizeof(rawSample_)) {
            rawSample_[rawSampleLen_++] = b;
        }

        probeRxBytes_++;
        totalRxBytes_++;
        if (curRxPin == BoardPins::LD2410_RX) {
            io4Bytes_++;
        } else {
            io5Bytes_++;
        }

        parseByte(b, snap, nowMs);
    }

    serviceCommandQueue(nowMs);

    const bool cfgQuiet = cmdActive_ || cmdQCount_ > 0 ||
                          (static_cast<int32_t>(cmdQuietUntilMs_ - nowMs) > 0);
    if (!cfgQuiet && snap.radarUartAlive && static_cast<uint32_t>(nowMs - lastUartFrameMs_) > 2500UL) {
        snap.radarUartAlive = false;
        wasLocked_ = false;
    }

    if (!snap.radarUartAlive && !cfgQuiet) {
        if (lockedEver_) {
            // Grace period on a previously locked channel before rescanning
            if (static_cast<uint32_t>(nowMs - lastUartFrameMs_) >= 6000UL) {
                startProbe(static_cast<uint8_t>((probeIdx_ + 1) % PROBE_COUNT), nowMs);
            }
        } else {
            const uint32_t elapsed = static_cast<uint32_t>(nowMs - probeStartMs_);
            const bool noBytesTimeout = (probeRxBytes_ == 0 && elapsed >= 1200UL);
            const bool noFrameTimeout = (elapsed >= 2400UL);
            if (noBytesTimeout || noFrameTimeout) {
                startProbe(static_cast<uint8_t>((probeIdx_ + 1) % PROBE_COUNT), nowMs);
            }
        }
    }

    // Sync full runtime diagnostic telemetry to SensorSnapshot
    const RadarProbeCfg& active = PROBES[probeIdx_];
    snap.radarRxPin        = static_cast<uint8_t>(active.rxPin);
    snap.radarBaud         = active.baud;
    snap.radarSwapped      = (active.rxPin == BoardPins::LD2410_TX);
    snap.radarProto        = proto_;
    snap.radarIo4Level     = io4IdleLevel_;
    snap.radarIo5Level     = io5IdleLevel_;
    snap.radarRxBytes      = probeRxBytes_;
    snap.radarIo4Bytes     = io4Bytes_;
    snap.radarIo5Bytes     = io5Bytes_;
    snap.radarRawSampleLen = rawSampleLen_;
    static_assert(sizeof(rawSample_) == sizeof(snap.radarRawSample), "radar raw sample size mismatch");
    memcpy(snap.radarRawSample, rawSample_, sizeof(rawSample_));

    const bool pinHigh = (digitalRead(BoardPins::LD2410_OUT) == HIGH);
    snap.radarPinPresent = pinHigh;
    if (pinHigh) {
        everDetectedRadar_ = true;
    }

    bool present = true;
    if (snap.radarUartAlive) {
        if (cfg.radarMaxDistCm == 0) {
            present = (snap.radarState != 0) || pinHigh;
            snap.radarInRange = present;
            if (present) {
                lastInRangeMs_ = (nowMs != 0) ? nowMs : 1UL;
            }
        } else {
            const bool inRangeNow = (snap.radarState != 0) &&
                                    (snap.detectDistCm > 0) &&
                                    (snap.detectDistCm <= cfg.radarMaxDistCm);
            if (inRangeNow) {
                lastInRangeMs_ = (nowMs != 0) ? nowMs : 1UL;
                present = true;
                snap.radarInRange = true;
            } else if (lastInRangeMs_ != 0 && static_cast<uint32_t>(nowMs - lastInRangeMs_) < 4000UL) {
                present = true;
                snap.radarInRange = true;
            } else {
                lastInRangeMs_ = 0;
                present = false;
                snap.radarInRange = false;
            }
        }
    } else if (everDetectedRadar_) {
        present = pinHigh;
        snap.radarInRange = present;
    } else {
        // Radar not yet plugged in (common during initial PCB bring-up) -> never false-sleep!
        present = true;
        snap.radarInRange = true;
    }

    snap.userPresent = present;
    if (present) {
        lastPresentMs_ = nowMs;
        snap.absenceSec = 0;
        wantsSleep_ = false;
    } else {
        snap.absenceSec = static_cast<uint32_t>(nowMs - lastPresentMs_) / 1000UL;
        if (cfg.radarSleepEnabled && cfg.radarTimeoutSec >= 10 && snap.absenceSec >= cfg.radarTimeoutSec) {
            wantsSleep_ = true;
        } else {
            wantsSleep_ = false;
        }
    }
}
