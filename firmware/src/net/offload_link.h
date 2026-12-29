#pragma once
#include <Arduino.h>
#include <WiFiUdp.h>
#include <stdint.h>
#include "app_config.h"
#include "board_pins.h"
#include "drivers/gfx_canvas.h"

// ============================================================================
// V3.4 LAN Edge-Offload & Zero-Glitch Automatic Failover Engine (Zero Heap!)
// Dedicated UDP Port 4211 (zero collision with AppPcMon UDP 4210):
//   - Uplink  (ESP32 -> LAN host:4211, 30Hz, 24B):
//       [0xAA, 0x55, 0x10, 18, 0, payload(18B), crc8]
//       Carries appId, subMode, flags(wave/tide/lang), tiltX/Y(=0), tide, time, seq
//   - Downlink (LAN host -> ESP32:4211, 25-30Hz, ~300-600B single UDP packet):
//       [0xAA, 0x55, 0x05, lenL, lenH, targetApp, encType, seqL, seqH, data..., crc8]
//       encType: 0=RAW(2048B), 1=PackBits Key, 2=PackBits XOR-Delta, 3=KeepAlive/Identical
//   - Failover Watchdog:
//       If no valid host frame arrives within 1500ms, ESP32 seamlessly falls back
//       on the very next frame (0 black frames, 0 reboot) to local MCU rendering!
// ============================================================================
class OffloadLink {
public:
    static constexpr uint16_t UDP_PORT = 4211;
    static constexpr uint32_t TIMEOUT_MS = 1500;
// FW-19: 2s UDP 4211 heartbeat now tolerates ~6 missed beats (paired with COMP-07 async DNS).
static constexpr uint32_t AGENT_TIMEOUT_MS = 12000;
    static constexpr uint8_t  PKT_OFFLOAD_FRAME = 0x05;
    static constexpr uint8_t  PKT_VFD_STATE     = 0x10;
    static constexpr uint8_t  PKT_AGENT_HB      = 0x20;
    static constexpr uint8_t  PKT_AGENT_CMD     = 0x21;
    static constexpr uint8_t  SVC_OFFLOAD       = 0;
    static constexpr uint8_t  SVC_PCMON         = 1;
    static constexpr uint8_t  SVC_AUDIO         = 2;
    static constexpr uint8_t  SVC_NOTIFY        = 3; // FW-11: PC notification bridge service
    static constexpr uint8_t  SVC_COUNT         = 4;

    void begin();
    void resetTargetCache();

    // Non-blocking UDP receive + 30Hz state uplink + failover transition detection.
    // Returns +1 on entering host-offload mode, -1 on failover back to local ESP32, 0 otherwise.
    int8_t loop(uint32_t nowMs,
                AppId activeApp,
                uint8_t subMode,
                bool menuOpen,
                const SensorSnapshot& snap,
                const DeviceSettings& cfg);

    // True when a fresh host-rendered frame is ready for `activeApp`
    bool isActiveFor(AppId activeApp, uint32_t nowMs) const;

    // Copy host-rendered 2024B 8x253 band framebuffer into canvas (<40us)
    void blitToCanvas(GfxCanvas& gfx) const;

    // V3.5 Remote Companion Agent Control (one-click Start/Stop from WebUI!)
    bool isAgentOnline(uint8_t svcId, uint32_t nowMs) const;
    bool isAgentRunning(uint8_t svcId, uint32_t nowMs) const;
    bool sendServiceCommand(uint8_t svcId, bool start, uint32_t nowMs);
    void fillAgentSnapshot(SensorSnapshot& snap, uint32_t nowMs) const;
    // V3.6 LAN Companion Auto-Time Sync (extracts Unix epoch carried in PKT_AGENT_HB)
    bool consumeAgentEpoch(uint32_t& outEpoch);

    float measuredFps() const { return hostFps_; }
    void copyPeerIpStr(char* dst, size_t maxLen) const;

private:
    struct AgentSlot {
        IPAddress ip{0, 0, 0, 0};
        uint16_t port = 0;
        uint32_t lastSeenMs = 0;
        uint32_t childPid = 0;
        bool running = false;
        char ipStr[24] = "";
    };

    static uint8_t crc8(const uint8_t* data, size_t len);
    static void decodePackBits(const uint8_t* src, size_t srcLen, uint8_t* dst, bool xorMode);
    void handlePacket(const uint8_t* pkt, int len, IPAddress fromIp, uint16_t fromPort, uint32_t nowMs, bool offloadEnabled);
    void sendUplinkState(uint32_t nowMs,
                         AppId activeApp,
                         uint8_t subMode,
                         bool menuOpen,
                         const SensorSnapshot& snap,
                         const DeviceSettings& cfg);
    bool resolveHostCached(const char* host, uint32_t nowMs, IPAddress& outIp);

    WiFiUDP udp_;
    bool started_ = false;

    uint8_t rxBuf_[2120]{};
    uint8_t remoteFb_[BoardPins::VFD_FB_BYTES]{};
    bool hasKeyFrame_ = false;
    uint8_t halfFrameMask_ = 0; // Sub-MTU half-frame reassembly mask (bit0=top, bit1=bottom)
    uint8_t hostAppId_ = 0xFF;
    uint32_t lastRxMs_ = 0;
    uint32_t lastTxMs_ = 0;
    AppId    lastTxApp_ = static_cast<AppId>(0xFF);  // forces an immediate uplink on page change
    uint16_t txSeq_ = 0;
    bool prevActive_ = false;

    // Host IP cache (latches immediately from incoming packets OR Core-0 async DNS)
    static void dnsTaskEntry(void* arg);
    mutable portMUX_TYPE ipMux_ = portMUX_INITIALIZER_UNLOCKED;
    IPAddress cachedIp_{0, 0, 0, 0};
    volatile bool hasCachedIp_ = false;
    volatile bool resolving_ = false;
    uint32_t resolveGen_ = 0;
    uint32_t lastResolveAttemptMs_ = 0;
    char resolveHostBuf_[48]{};
    char peerIpStr_[24] = "";

    // Rolling host FPS counter
    uint32_t fpsWinStartMs_ = 0;
    uint16_t fpsWinCount_ = 0;
    float hostFps_ = 0.0f;

    // Remote Companion Agent slots (0=Offload N100, 1=PC Monitor, 2=Audio, 3=Notify bridge)
    AgentSlot agents_[SVC_COUNT]{};
    uint16_t cmdSeq_ = 0;
    uint32_t latestAgentEpoch_ = 0;
    bool hasNewAgentEpoch_ = false;
};
