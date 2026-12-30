#pragma once
#include <Arduino.h>
#include <WiFiServer.h>
#include <WiFiClient.h>
#include <stdint.h>
#include "board_pins.h"
#include "drivers/vfd_gp1247.h"

// ============================================================================
// FW-25: Zero-dependency native RFC6455 WebSocket binary differential mirror
//   - Dedicated port :81 (path /ws/screen), completely decoupled from :80 HTTP
//   - Uses only ESP32 Arduino built-in WiFiServer + mbedtls SHA1/Base64 + lwIP
//     TCP_NODELAY & MSG_DONTWAIT non-blocking sends (0 external libs)
//   - Binary wire frame (8-byte header + payload):
//       [0]='V' (0x56), [1]='M' (0x4D)
//       [2]=flags: 0=full 2024B raw framebuffer, 1=XOR + zero-skip/lit RLE diff
//       [3]=frameDeltaMs (uint8 clamped 0..255 ms since previous frame pushed to slot)
//       [4..7]=seq (uint32 LE)
//   - Skip+Lit RLE codec on XOR diff (cur[i] ^ prev[i]):
//       ctrl 0x00..0x7F -> skip (ctrl + 1) unchanged 0x00 bytes (up to 128B in 1B!)
//       ctrl 0x80..0xFF -> copy next (ctrl - 127) raw diff bytes verbatim
//   - Zero heap churn: static fixed buffers for up to 2 concurrent browser tabs
//   - Drop-to-latest non-blocking backpressure: slow tabs never stall loop()
// ============================================================================
class WsMirror {
public:
    static constexpr uint16_t WS_PORT = 81;
    static constexpr int MAX_CLIENTS = 4;
    static constexpr size_t FB_SIZE = BoardPins::VFD_FB_BYTES; // 2024
    static constexpr size_t FB2_SIZE = FB_SIZE * 2u;           // 4048 (FW-36: [MSB][LSB] 2-bit gray)
    static constexpr uint8_t VM_FLAG_DIFF  = 0x01u;
    static constexpr uint8_t VM_FLAG_GRAY2 = 0x10u;            // FW-36: 2-bit true grayscale payload
    static constexpr size_t VM_HDR_SIZE = 8;
    static constexpr size_t TX_MAX_SIZE = 4 + VM_HDR_SIZE + FB2_SIZE; // 4060 B
    static constexpr uint32_t HANDSHAKE_TIMEOUT_MS = 4000UL;
    static constexpr uint16_t HANDSHAKE_MAX_BYTES = 4096u;
    static constexpr uint32_t PING_INTERVAL_MS = 5000UL;
    static constexpr uint32_t DEAD_TIMEOUT_MS = 10000UL;

    // Pure lossless XOR + skip/lit RLE codec (also unit-tested on Host).
    // Returns encoded payload bytes (>=1), or 0 if diff would be >= FB_SIZE
    // (caller should then emit a flags=0 full 2024B frame).
    static size_t encodeXorRle(const uint8_t* prev, const uint8_t* cur,
                               size_t len, uint8_t* out, size_t outCap);
    static bool decodeXorRle(const uint8_t* prev, const uint8_t* enc,
                             size_t encLen, uint8_t* out, size_t len);

    // FW-27: zero-heap bidirectional WS text command callback (max 64B payload).
    typedef void (*CmdCallback)(const char* cmd, void* ctx);
    void setCommandCallback(CmdCallback cb, void* ctx = nullptr) { cmdCb_ = cb; cmdCtx_ = ctx; }

    // #V12-A: zero-latency WS binary external canvas push (0xCA + 4048B 2-bit gray frame)
    void broadcastText(const char* text, uint32_t nowMs);

    void begin();
    void loop(const VfdGp1247& vfd, uint32_t nowMs);
    void pushIfChanged(const VfdGp1247& vfd, uint32_t nowMs);

    uint8_t activeClientCount() const;
    bool hasActiveClients() const { return activeClientCount() > 0; }
    uint32_t framesSent() const { return totalFramesSent_; }
    uint32_t diffFramesSent() const { return totalDiffFrames_; }
    uint32_t bytesSent() const { return totalBytesSent_; }

private:
    enum class SlotState : uint8_t { EMPTY = 0, HANDSHAKE, OPEN };

    struct ClientSlot {
        WiFiClient client;
        SlotState state = SlotState::EMPTY;
        uint32_t connectedMs = 0;
        uint32_t lastTxMs = 0;
        uint32_t lastFrameTxMs = 0; // FW-26: per-slot frame delta ms for jitter buffer pacing
        uint32_t lastRxMs = 0;
        uint32_t lastSentSeq = 0;
        bool hasPrev = false;
        bool prevGray2 = false;
        // Allocated lazily in PSRAM (with DRAM fallback) to save ~32 KB internal SRAM!
        uint8_t* prev = nullptr;
        // Non-blocking partial-write buffer (guarantees atomic WS frames)
        uint8_t* txBuf = nullptr;
        size_t txLen = 0;
        size_t txOff = 0;
        // FW-25B: streaming line-by-line handshake parser (supports headers up to 4096B,
        // safe against 550-900B+ Edge/Chrome Upgrade requests & huge Cookie/UA lines).
        char hsLine[256]{};
        size_t hsLineLen = 0;
        bool hsLineOverflow = false;
        bool hsFirstLine = true;
        bool hsGotGet = false;
        char hsKey[64]{};
        uint16_t hsTotalBytes = 0;
        // Small RX state for client WS ping/pong/close
        uint8_t rxHdr[16]{};
        uint8_t rxLen = 0;
        uint32_t lastPingMs = 0;
    };

    void acceptNewClients(uint32_t nowMs);
    bool ensureSlotBuffers(ClientSlot& s);
    bool ensureScratchBuffers();
    void closeSlot(ClientSlot& s);
    void serviceHandshake(ClientSlot& s, uint32_t nowMs);
    void serviceOpenRx(ClientSlot& s, uint32_t nowMs);
    bool flushTx(ClientSlot& s, uint32_t nowMs);
    bool queueFrame(ClientSlot& s, const uint8_t* frame, bool gray2, uint32_t seq, uint32_t nowMs);
    bool queueControl(ClientSlot& s, uint8_t opcode, const uint8_t* payload, uint8_t len);
    static bool computeAcceptKey(const char* key, char outB64[40]);

    WiFiServer server_{WS_PORT};
    bool started_ = false;
    ClientSlot slots_[MAX_CLIENTS]{};
    uint8_t* curFrame_ = nullptr;
    uint8_t* encTmp_ = nullptr;

    uint32_t totalFramesSent_ = 0;
    uint32_t totalDiffFrames_ = 0;
    uint32_t totalBytesSent_ = 0;
    CmdCallback cmdCb_ = nullptr;
    void* cmdCtx_ = nullptr;
    uint32_t totalCmdsRx_ = 0;
};
