#pragma once
#include <Arduino.h>
#include <stdint.h>
#include <stddef.h>
#include "board_pins.h"
#include "drivers/vfd_gp1247.h"

// ============================================================================
// #STUDIO-02: Native ESP32-S3 USB-CDC 60FPS zero-jitter binary bridge
//
// Wire frame format (zero heap, CRC-8/MAXIM protected, coexists with text logs):
//   [0]=0xAA  [1]=0x55  [2]=type  [3]=lenLo  [4]=lenHi  [5..5+len-1]=payload
//   [5+len]=crc8  (CRC-8/MAXIM poly 0x8C reflected, init 0x00 over type..payload)
//   len <= MAX_PAYLOAD (4096 bytes)
//
// Host -> ESP32 types:
//   0x01 PING         : activate/renew session -> replies 0x11 PONG ("V4.0-FW28")
//   0x02 MIRROR_CTRL  : payload[0]=1 enable 60FPS mirror (forces keyframe), 0 disable
//   0x03 CMD          : ASCII cmd ("K:ok", "A:10", "T:1", ...) -> reuses handleWsCommand()
//   0x04 GET_STATUS   : -> replies 0x12 STATUS_JSON (reuses formatStatusJson())
//   0x05 SET_KV       : "key=val&key2=val2" -> applies settings + NVS save -> 0x13 ACK
//
// ESP32 -> Host types:
//   0x10 VM_FRAME     : exact 8B 'VM' header + raw/XOR-RLE payload (reuses WsMirror codec)
//   0x11 PONG         : firmware tag string
//   0x12 STATUS_JSON  : full device status JSON
//   0x13 ACK          : "OK" / "REBOOTING" / error description
//
// Coexistence & safety:
//   - Emits ZERO binary bytes until a valid 0x01 PING frame arrives.
//   - Auto-expires session after SESSION_TIMEOUT_MS (6000 ms) of host silence.
//   - Resizes HWCDC TX ring buffer to 8192 B with 2 ms timeout and checks
//     Serial.availableForWrite() before emitting 0x10 VM_FRAME -> never stalls loop().
// ============================================================================
class UsbBridge {
public:
    static constexpr uint8_t SYNC_0 = 0xAAu;
    static constexpr uint8_t SYNC_1 = 0x55u;
    static constexpr size_t FB_SIZE = BoardPins::VFD_FB_BYTES; // 2024
    static constexpr size_t FB2_SIZE = FB_SIZE * 2u;           // 4048 (FW-36: 2-bit gray)
    static constexpr size_t VM_HDR_SIZE = 8u;
    static constexpr size_t MAX_RX_PAYLOAD = 4052u; // #V12-A: supports 4048B 2-bit external canvas push
    static constexpr size_t MAX_TX_FRAME = 6u + 5120u; // status JSON worst-case & 2-bit full frame (4062B)
    static constexpr uint32_t SESSION_TIMEOUT_MS = 6000UL;
    static constexpr size_t HWCDC_TX_RING_BYTES = 8192u;
    static constexpr uint32_t HWCDC_TX_TIMEOUT_MS = 2UL;

    static constexpr uint8_t TYPE_PING          = 0x01u;
    static constexpr uint8_t TYPE_MIRROR_CTRL   = 0x02u;
    static constexpr uint8_t TYPE_CMD           = 0x03u;
    static constexpr uint8_t TYPE_GET_STATUS    = 0x04u;
    static constexpr uint8_t TYPE_SET_KV        = 0x05u;
    static constexpr uint8_t TYPE_CANVAS_FRAME  = 0x06u; // #V12-A: 4048B 2-bit or 2024B 1-bit
    static constexpr uint8_t TYPE_CANVAS_REL    = 0x07u; // #V12-A: release external canvas
    static constexpr uint8_t TYPE_GET_INPUT     = 0x08u; // #V12-A: payload u32 LE sinceSeq

    static constexpr uint8_t TYPE_VM_FRAME      = 0x10u;
    static constexpr uint8_t TYPE_PONG          = 0x11u;
    static constexpr uint8_t TYPE_STATUS_JSON   = 0x12u;
    static constexpr uint8_t TYPE_ACK           = 0x13u;
    static constexpr uint8_t TYPE_INPUT_JSON    = 0x14u; // #V12-A: unread wheel/SW2 events JSON

    typedef void (*CmdCallback)(const char* cmd, void* ctx);
    typedef size_t (*StatusCallback)(char* dst, size_t cap, void* ctx);
    typedef void (*SetKvCallback)(const char* kv, char* ackOut, size_t ackCap, void* ctx);

    static uint8_t crc8Maxim(const uint8_t* data, size_t len, uint8_t init = 0x00u);

    void setCallbacks(CmdCallback cmdCb, StatusCallback statusCb, SetKvCallback kvCb, void* ctx) {
        cmdCb_ = cmdCb;
        statusCb_ = statusCb;
        kvCb_ = kvCb;
        ctx_ = ctx;
    }

    void begin();
    void loop(const VfdGp1247& vfd, uint32_t nowMs);
    void pushIfChanged(const VfdGp1247& vfd, uint32_t nowMs);

    bool isSessionActive() const { return sessionActive_; }
    bool isMirrorEnabled() const { return sessionActive_ && mirrorEnabled_; }
    uint32_t framesSent() const { return totalFramesSent_; }
    uint32_t framesDropped() const { return totalFramesDropped_; }

private:
    enum class RxStage : uint8_t { IDLE = 0, SYNC1, TYPE, LEN_L, LEN_H, PAYLOAD, CRC };

    void handleRxFrame(uint8_t type, const uint8_t* payload, uint16_t len, uint32_t nowMs);
    bool sendPacket(uint8_t type, const uint8_t* payload, uint16_t len, bool dropIfTight);
    void sendAck(const char* text);

    bool started_ = false;
    bool sessionActive_ = false;
    bool mirrorEnabled_ = false;
    uint32_t lastHostRxMs_ = 0;

    bool hasPrev_ = false;
    bool prevGray2_ = false;
    uint32_t lastSentSeq_ = 0xFFFFFFFFUL;
    uint32_t lastFrameTxMs_ = 0;

    uint8_t prev_[FB2_SIZE]{};
    uint8_t curFrame_[FB2_SIZE]{};
    uint8_t encTmp_[FB2_SIZE]{};
    uint8_t vmTxTmp_[VM_HDR_SIZE + FB2_SIZE]{};
    uint8_t txBuf_[MAX_TX_FRAME]{};

    RxStage rxStage_ = RxStage::IDLE;
    uint8_t rxType_ = 0;
    uint16_t rxLen_ = 0;
    uint16_t rxPos_ = 0;
    uint8_t* rxPayload_ = nullptr; // #V12-A: PSRAM-allocated 4052B (zero static SRAM growth!)

    uint32_t totalFramesSent_ = 0;
    uint32_t totalFramesDropped_ = 0;

    CmdCallback cmdCb_ = nullptr;
    StatusCallback statusCb_ = nullptr;
    SetKvCallback kvCb_ = nullptr;
    void* ctx_ = nullptr;
};
