#include "net/usb_bridge.h"
#include "net/ws_mirror.h"
#include "net/ext_canvas.h"
#include <esp_heap_caps.h>
#include <string.h>

static constexpr char FW_BRIDGE_VER[] = "V4.0-FW28";

uint8_t UsbBridge::crc8Maxim(const uint8_t* data, size_t len, uint8_t init) {
    uint8_t crc = init;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8; ++b) {
            if (crc & 0x01u) crc = static_cast<uint8_t>((crc >> 1) ^ 0x8Cu);
            else crc >>= 1;
        }
    }
    return crc;
}

void UsbBridge::begin() {
    if (started_) return;
    if (!rxPayload_) {
        rxPayload_ = static_cast<uint8_t*>(heap_caps_malloc(MAX_RX_PAYLOAD, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!rxPayload_) rxPayload_ = static_cast<uint8_t*>(malloc(MAX_RX_PAYLOAD));
    }
#if ARDUINO_USB_MODE == 1 && ARDUINO_USB_CDC_ON_BOOT == 1
    // Expand HWCDC TX ring buffer (default 256B!) so a full 3.4KB STATUS_JSON or 2KB VM_FRAME
    // transfers atomically without stalling loop(). Short 2ms timeout protects against unplugged hosts.
    Serial.setTxBufferSize(HWCDC_TX_RING_BYTES);
    Serial.setTxTimeoutMs(HWCDC_TX_TIMEOUT_MS);
#endif
    started_ = true;
}

bool UsbBridge::sendPacket(uint8_t type, const uint8_t* payload, uint16_t len, bool dropIfTight) {
    const size_t total = 6u + static_cast<size_t>(len);
    if (total > sizeof(txBuf_)) return false;
    if (dropIfTight) {
        const int avail = Serial.availableForWrite();
        if (avail < static_cast<int>(total)) {
            totalFramesDropped_++;
            return false;
        }
    }
    txBuf_[0] = SYNC_0;
    txBuf_[1] = SYNC_1;
    txBuf_[2] = type;
    txBuf_[3] = static_cast<uint8_t>(len & 0xFFu);
    txBuf_[4] = static_cast<uint8_t>((len >> 8) & 0xFFu);
    if (len > 0 && payload) {
        memcpy(txBuf_ + 5, payload, len);
    }
    txBuf_[5 + len] = crc8Maxim(txBuf_ + 2, 3u + static_cast<size_t>(len), 0x00u);

    const size_t written = Serial.write(txBuf_, total);
    return (written == total);
}

void UsbBridge::sendAck(const char* text) {
    if (!text) text = "OK";
    const size_t n = strlen(text);
    const uint16_t len = (n > 120u) ? 120u : static_cast<uint16_t>(n);
    sendPacket(TYPE_ACK, reinterpret_cast<const uint8_t*>(text), len, false);
}

void UsbBridge::handleRxFrame(uint8_t type, const uint8_t* payload, uint16_t len, uint32_t nowMs) {
    // Only a valid CRC8-verified frame can activate/renew the binary USB session.
    lastHostRxMs_ = nowMs;
    if (!sessionActive_ && type == TYPE_PING) {
        sessionActive_ = true;
        hasPrev_ = false;
        lastSentSeq_ = 0xFFFFFFFFUL;
        lastFrameTxMs_ = 0;
    }

    switch (type) {
        case TYPE_PING:
            sessionActive_ = true;
            sendPacket(TYPE_PONG,
                       reinterpret_cast<const uint8_t*>(FW_BRIDGE_VER),
                       static_cast<uint16_t>(sizeof(FW_BRIDGE_VER) - 1),
                       false);
            break;

        case TYPE_MIRROR_CTRL: {
            if (!sessionActive_) sessionActive_ = true;
            const bool en = (len >= 1 && payload[0] != 0);
            mirrorEnabled_ = en;
            if (en) {
                hasPrev_ = false;
                lastSentSeq_ = 0xFFFFFFFFUL;
                lastFrameTxMs_ = 0;
            }
            sendAck(en ? "MIRROR_ON" : "MIRROR_OFF");
            break;
        }

        case TYPE_CMD: {
            if (!sessionActive_) sessionActive_ = true;
            char cmdBuf[65]{};
            const size_t cp = (len <= 64u) ? static_cast<size_t>(len) : 64u;
            if (cp > 0 && payload) memcpy(cmdBuf, payload, cp);
            cmdBuf[cp] = '\0';
            if (len <= 64u && cp > 0 && cmdCb_) {
                cmdCb_(cmdBuf, ctx_);
                sendAck("OK");
            } else {
                sendAck("ERR_CMD");
            }
            break;
        }

        case TYPE_GET_STATUS: {
            if (!sessionActive_) sessionActive_ = true;
            if (!statusCb_) {
                sendAck("ERR_NO_STATUS");
                break;
            }
            char* dst = reinterpret_cast<char*>(txBuf_ + 5);
            const size_t cap = sizeof(txBuf_) - 6u;
            const size_t n = statusCb_(dst, cap, ctx_);
            if (n > 0 && n <= cap) {
                txBuf_[0] = SYNC_0;
                txBuf_[1] = SYNC_1;
                txBuf_[2] = TYPE_STATUS_JSON;
                txBuf_[3] = static_cast<uint8_t>(n & 0xFFu);
                txBuf_[4] = static_cast<uint8_t>((n >> 8) & 0xFFu);
                txBuf_[5 + n] = crc8Maxim(txBuf_ + 2, 3u + n, 0x00u);
                Serial.write(txBuf_, 6u + n);
            } else {
                sendAck("ERR_STATUS_LEN");
            }
            break;
        }

        case TYPE_SET_KV: {
            if (!sessionActive_) sessionActive_ = true;
            if (!kvCb_) {
                sendAck("ERR_NO_KV");
                break;
            }
            char kvBuf[513]{};
            const size_t cp = (len <= 512u) ? static_cast<size_t>(len) : 512u;
            if (cp > 0 && payload) memcpy(kvBuf, payload, cp);
            kvBuf[cp] = '\0';
            char ackBuf[96]{};
            kvCb_(kvBuf, ackBuf, sizeof(ackBuf), ctx_);
            sendAck(ackBuf[0] ? ackBuf : "OK");
            break;
        }

        case TYPE_CANVAS_FRAME: {
            if (!sessionActive_) sessionActive_ = true;
            if (len == ExtCanvasManager::GRAY2_BYTES && extCanvas().pushFrameGray2(payload, len, nowMs)) {
                sendAck("CANVAS_OK");
            } else if (len == ExtCanvasManager::PLANE_BYTES && extCanvas().pushFrameMono1(payload, len, nowMs)) {
                sendAck("CANVAS_OK");
            } else {
                sendAck("ERR_CANVAS_LEN");
            }
            break;
        }

        case TYPE_CANVAS_REL: {
            if (!sessionActive_) sessionActive_ = true;
            extCanvas().release();
            sendAck("CANVAS_RELEASED");
            break;
        }

        case TYPE_GET_INPUT: {
            if (!sessionActive_) sessionActive_ = true;
            uint32_t sinceSeq = 0;
            if (len >= 4 && payload) {
                sinceSeq = static_cast<uint32_t>(payload[0])
                         | (static_cast<uint32_t>(payload[1]) << 8)
                         | (static_cast<uint32_t>(payload[2]) << 16)
                         | (static_cast<uint32_t>(payload[3]) << 24);
            }
            char* dst = reinterpret_cast<char*>(txBuf_ + 5);
            const size_t cap = sizeof(txBuf_) - 6u;
            const size_t n = extCanvas().formatEventsJson(sinceSeq, nowMs, dst, cap);
            if (n > 0 && n <= cap) {
                txBuf_[0] = SYNC_0;
                txBuf_[1] = SYNC_1;
                txBuf_[2] = TYPE_INPUT_JSON;
                txBuf_[3] = static_cast<uint8_t>(n & 0xFFu);
                txBuf_[4] = static_cast<uint8_t>((n >> 8) & 0xFFu);
                txBuf_[5 + n] = crc8Maxim(txBuf_ + 2, 3u + n, 0x00u);
                Serial.write(txBuf_, 6u + n);
            } else {
                sendAck("ERR_INPUT_LEN");
            }
            break;
        }

        default:
            break;
    }
}

void UsbBridge::pushIfChanged(const VfdGp1247& vfd, uint32_t nowMs) {
    if (!started_ || !sessionActive_ || !mirrorEnabled_) return;
    const uint32_t seq = vfd.frameSeq();
    const bool grayNow = vfd.grayMode();
    if (hasPrev_ && lastSentSeq_ == seq && prevGray2_ == grayNow) return;

    uint32_t copiedSeq = seq;
    bool gray2 = false;
    vfd.copyCommittedPlanes(curFrame_, curFrame_ + FB_SIZE, &copiedSeq, &gray2);
    if (hasPrev_ && lastSentSeq_ == copiedSeq && prevGray2_ == gray2) return;

    const size_t rawLen = gray2 ? FB2_SIZE : FB_SIZE;
    uint8_t flags = gray2 ? WsMirror::VM_FLAG_GRAY2 : 0u;
    const uint8_t* payload = curFrame_;
    size_t payloadLen = rawLen;

    if (hasPrev_ && prevGray2_ == gray2) {
        const size_t diffLen = WsMirror::encodeXorRle(prev_, curFrame_, rawLen, encTmp_, sizeof(encTmp_));
        if (diffLen > 0 && diffLen < rawLen) {
            flags = static_cast<uint8_t>(flags | WsMirror::VM_FLAG_DIFF);
            payload = encTmp_;
            payloadLen = diffLen;
        }
    }

    const uint32_t rawDt = (lastFrameTxMs_ == 0) ? 0UL : (nowMs - lastFrameTxMs_);
    const uint8_t frameDeltaMs = (rawDt > 255UL) ? 255u : static_cast<uint8_t>(rawDt);
    vmTxTmp_[0] = 'V';
    vmTxTmp_[1] = 'M';
    vmTxTmp_[2] = flags;
    vmTxTmp_[3] = frameDeltaMs;
    vmTxTmp_[4] = static_cast<uint8_t>(copiedSeq & 0xFFu);
    vmTxTmp_[5] = static_cast<uint8_t>((copiedSeq >> 8) & 0xFFu);
    vmTxTmp_[6] = static_cast<uint8_t>((copiedSeq >> 16) & 0xFFu);
    vmTxTmp_[7] = static_cast<uint8_t>((copiedSeq >> 24) & 0xFFu);
    memcpy(vmTxTmp_ + VM_HDR_SIZE, payload, payloadLen);

    const uint16_t vmLen = static_cast<uint16_t>(VM_HDR_SIZE + payloadLen);
    if (!sendPacket(TYPE_VM_FRAME, vmTxTmp_, vmLen, true)) {
        // TX buffer tight or host stalled -> drop cleanly without advancing prev_ or blocking loop()
        return;
    }

    memcpy(prev_, curFrame_, rawLen);
    hasPrev_ = true;
    prevGray2_ = gray2;
    lastSentSeq_ = copiedSeq;
    lastFrameTxMs_ = nowMs;
    totalFramesSent_++;
}

void UsbBridge::loop(const VfdGp1247& vfd, uint32_t nowMs) {
    if (!started_) return;

    // Drain incoming USB-CDC bytes through strict SYNC+LEN+CRC8 state machine
    int avail = Serial.available();
    uint16_t budget = 1024u;
    while (avail > 0 && budget > 0) {
        const int ch = Serial.read();
        if (ch < 0) break;
        avail--;
        budget--;
        const uint8_t b = static_cast<uint8_t>(ch);

        switch (rxStage_) {
            case RxStage::IDLE:
                if (b == SYNC_0) rxStage_ = RxStage::SYNC1;
                break;
            case RxStage::SYNC1:
                if (b == SYNC_1) rxStage_ = RxStage::TYPE;
                else if (b == SYNC_0) rxStage_ = RxStage::SYNC1;
                else rxStage_ = RxStage::IDLE;
                break;
            case RxStage::TYPE:
                rxType_ = b;
                rxStage_ = RxStage::LEN_L;
                break;
            case RxStage::LEN_L:
                rxLen_ = b;
                rxStage_ = RxStage::LEN_H;
                break;
            case RxStage::LEN_H:
                rxLen_ |= static_cast<uint16_t>(b) << 8;
                rxPos_ = 0;
                if (rxLen_ > MAX_RX_PAYLOAD) {
                    rxStage_ = RxStage::IDLE;
                } else if (rxLen_ == 0) {
                    rxStage_ = RxStage::CRC;
                } else {
                    rxStage_ = RxStage::PAYLOAD;
                }
                break;
            case RxStage::PAYLOAD:
                if (rxPayload_) rxPayload_[rxPos_] = b;
                rxPos_++;
                if (rxPos_ >= rxLen_) rxStage_ = RxStage::CRC;
                break;
            case RxStage::CRC: {
                uint8_t hdr[3] = { rxType_, static_cast<uint8_t>(rxLen_ & 0xFFu), static_cast<uint8_t>((rxLen_ >> 8) & 0xFFu) };
                uint8_t crc = crc8Maxim(hdr, 3u, 0x00u);
                if (rxLen_ > 0 && rxPayload_) crc = crc8Maxim(rxPayload_, rxLen_, crc);
                if (crc == b && (rxLen_ == 0 || rxPayload_)) {
                    handleRxFrame(rxType_, rxPayload_, rxLen_, nowMs);
                }
                rxStage_ = RxStage::IDLE;
                break;
            }
        }
    }

    if (sessionActive_ && (nowMs - lastHostRxMs_) >= SESSION_TIMEOUT_MS) {
        sessionActive_ = false;
        mirrorEnabled_ = false;
        hasPrev_ = false;
    }

    if (sessionActive_ && mirrorEnabled_) {
        pushIfChanged(vfd, nowMs);
    }
}
