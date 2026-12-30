#include "net/ws_mirror.h"
#include "net/ext_canvas.h"
#include <mbedtls/sha1.h>
#include <mbedtls/base64.h>
#include <lwip/sockets.h>
#include <esp_heap_caps.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static constexpr char WS_GUID[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

// ============================================================================
// Pure lossless XOR + skip/lit RLE codec
//   ctrl 0x00..0x7F -> skip (ctrl + 1) unchanged zero XOR bytes (1..128)
//   ctrl 0x80..0xFF -> copy next (ctrl - 127) diff bytes verbatim (1..128)
// ============================================================================
size_t WsMirror::encodeXorRle(const uint8_t* prev, const uint8_t* cur,
                              size_t len, uint8_t* out, size_t outCap) {
    if (!prev || !cur || !out || len == 0 || outCap < 4) return 0;
    size_t i = 0;
    size_t o = 0;
    while (i < len) {
        // Count consecutive zero (unchanged) XOR bytes
        size_t z = 0;
        while ((i + z) < len && z < 128 && (cur[i + z] ^ prev[i + z]) == 0) {
            ++z;
        }
        if (z > 0) {
            if (o >= outCap || (o + 1) >= len) return 0; // not smaller than raw
            out[o++] = static_cast<uint8_t>(z - 1);
            i += z;
            continue;
        }
        // Literal run: stop at 128 bytes or when >= 3 consecutive zeros start
        // (avoids paying 2B overhead to break a literal run for 1-2 zeros)
        const size_t litStart = i;
        while (i < len && (i - litStart) < 128) {
            if ((cur[i] ^ prev[i]) == 0) {
                size_t tz = 1;
                while ((i + tz) < len && tz < 3 && (cur[i + tz] ^ prev[i + tz]) == 0) ++tz;
                if (tz >= 3 || (i + tz) == len) break;
            }
            ++i;
        }
        const size_t litLen = i - litStart;
        if ((o + 1 + litLen) >= outCap || (o + 1 + litLen) >= len) return 0;
        out[o++] = static_cast<uint8_t>(0x80u | (litLen - 1));
        for (size_t k = 0; k < litLen; ++k) {
            out[o++] = static_cast<uint8_t>(cur[litStart + k] ^ prev[litStart + k]);
        }
    }
    return (o < len) ? o : 0;
}

bool WsMirror::decodeXorRle(const uint8_t* prev, const uint8_t* enc,
                            size_t encLen, uint8_t* out, size_t len) {
    if (!prev || !enc || !out) return false;
    size_t i = 0;
    size_t o = 0;
    while (i < encLen && o < len) {
        const uint8_t ctrl = enc[i++];
        if (ctrl < 0x80u) {
            const size_t skip = static_cast<size_t>(ctrl) + 1;
            if (o + skip > len) return false;
            memcpy(out + o, prev + o, skip);
            o += skip;
        } else {
            const size_t lit = static_cast<size_t>(ctrl & 0x7Fu) + 1;
            if (i + lit > encLen || o + lit > len) return false;
            for (size_t k = 0; k < lit; ++k) {
                out[o + k] = static_cast<uint8_t>(prev[o + k] ^ enc[i + k]);
            }
            i += lit;
            o += lit;
        }
    }
    return (o == len && i == encLen);
}

bool WsMirror::computeAcceptKey(const char* key, char outB64[40]) {
    if (!key || !*key) return false;
    char concat[128];
    const int clen = snprintf(concat, sizeof(concat), "%s%s", key, WS_GUID);
    if (clen <= 0 || clen >= static_cast<int>(sizeof(concat))) return false;

    uint8_t sha[20];
    mbedtls_sha1(reinterpret_cast<const uint8_t*>(concat),
                 static_cast<size_t>(clen), sha);
    size_t outLen = 0;
    if (mbedtls_base64_encode(reinterpret_cast<uint8_t*>(outB64), 39,
                              &outLen, sha, sizeof(sha)) != 0) {
        return false;
    }
    outB64[outLen] = '\0';
    return true;
}

static uint8_t* allocPsramOrDram(size_t sz) {
    uint8_t* p = static_cast<uint8_t*>(heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!p) p = static_cast<uint8_t*>(malloc(sz));
    if (p) memset(p, 0, sz);
    return p;
}

bool WsMirror::ensureSlotBuffers(ClientSlot& s) {
    if (!s.prev) s.prev = allocPsramOrDram(FB2_SIZE);
    if (!s.txBuf) s.txBuf = allocPsramOrDram(TX_MAX_SIZE);
    return (s.prev != nullptr && s.txBuf != nullptr);
}

bool WsMirror::ensureScratchBuffers() {
    if (!curFrame_) curFrame_ = allocPsramOrDram(FB2_SIZE);
    if (!encTmp_) encTmp_ = allocPsramOrDram(FB2_SIZE);
    return (curFrame_ != nullptr && encTmp_ != nullptr);
}

void WsMirror::begin() {
    if (started_) return;
    ensureScratchBuffers();
    server_.begin();
    server_.setNoDelay(true);
    started_ = true;
    Serial.printf("[WS] Native RFC6455 mirror server ready on :%u/ws/screen (max=%d, PSRAM buffers)\n",
                  static_cast<unsigned>(WS_PORT), MAX_CLIENTS);
}

uint8_t WsMirror::activeClientCount() const {
    uint8_t n = 0;
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        if (slots_[i].state == SlotState::OPEN) ++n;
    }
    return n;
}

void WsMirror::closeSlot(ClientSlot& s) {
    if (s.state != SlotState::EMPTY) {
        s.client.stop();
    }
    s.state = SlotState::EMPTY;
    s.connectedMs = 0;
    s.lastTxMs = 0;
    s.lastFrameTxMs = 0;
    s.lastRxMs = 0;
    s.lastSentSeq = 0;
    s.hasPrev = false;
    s.txLen = 0;
    s.txOff = 0;
    s.hsLineLen = 0;
    s.hsLineOverflow = false;
    s.hsFirstLine = true;
    s.hsGotGet = false;
    s.hsKey[0] = '\0';
    s.hsTotalBytes = 0;
    s.rxLen = 0;
    s.lastPingMs = 0;
}

void WsMirror::acceptNewClients(uint32_t nowMs) {
    while (server_.hasClient()) {
        WiFiClient incoming = server_.available();
        if (!incoming) break;
        incoming.setNoDelay(true);
        // Pick an empty slot first; if all full, evict a stalled handshake slot
        int idx = -1;
        for (int i = 0; i < MAX_CLIENTS; ++i) {
            if (slots_[i].state == SlotState::EMPTY) { idx = i; break; }
        }
        if (idx < 0) {
            for (int i = 0; i < MAX_CLIENTS; ++i) {
                if (slots_[i].state == SlotState::HANDSHAKE) { idx = i; break; }
            }
        }
        if (idx < 0) {
            // All MAX_CLIENTS OPEN: gracefully evict the stalest slot (earliest lastRxMs) instead of 503!
            int oldestIdx = 0;
            uint32_t maxAge = nowMs - slots_[0].lastRxMs;
            for (int i = 1; i < MAX_CLIENTS; ++i) {
                const uint32_t age = nowMs - slots_[i].lastRxMs;
                if (age >= maxAge) {
                    maxAge = age;
                    oldestIdx = i;
                }
            }
            Serial.printf("[WS] All %d slots full; evicting oldest slot %d (idle=%lums)\n",
                          MAX_CLIENTS, oldestIdx, static_cast<unsigned long>(maxAge));
            idx = oldestIdx;
        }
        ClientSlot& s = slots_[idx];
        closeSlot(s);
        if (!ensureSlotBuffers(s)) {
            static const char OOM[] = "HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\n\r\n";
            incoming.write(reinterpret_cast<const uint8_t*>(OOM), sizeof(OOM) - 1);
            incoming.stop();
            break;
        }
        s.client = incoming;
        s.client.setNoDelay(true);
        s.state = SlotState::HANDSHAKE;
        s.connectedMs = nowMs;
        s.lastRxMs = nowMs;
        s.lastTxMs = nowMs;
        s.lastPingMs = nowMs;
    }
}

void WsMirror::serviceHandshake(ClientSlot& s, uint32_t nowMs) {
    if (!s.client.connected()) { closeSlot(s); return; }
    if ((nowMs - s.connectedMs) > HANDSHAKE_TIMEOUT_MS) { closeSlot(s); return; }

    while (s.client.available() > 0) {
        const int ch = s.client.read();
        if (ch < 0) break;
        if (s.hsTotalBytes >= HANDSHAKE_MAX_BYTES) {
            static const char TOO_BIG[] = "HTTP/1.1 431 Request Header Fields Too Large\r\nConnection: close\r\n\r\n";
            s.client.write(reinterpret_cast<const uint8_t*>(TOO_BIG), sizeof(TOO_BIG) - 1);
            closeSlot(s);
            return;
        }
        s.hsTotalBytes++;
        s.lastRxMs = nowMs;

        if (ch == '\r') continue;
        if (ch != '\n') {
            if (!s.hsLineOverflow && s.hsLineLen + 1 < sizeof(s.hsLine)) {
                s.hsLine[s.hsLineLen++] = static_cast<char>(ch);
            } else {
                // Overlong header line (e.g. huge User-Agent / Cookie): safely discard tail until '\n'.
                s.hsLineOverflow = true;
            }
            continue;
        }

        // End of one header line
        s.hsLine[s.hsLineLen] = '\0';
        const bool wasOverflow = s.hsLineOverflow;
        const size_t lineLen = s.hsLineLen;
        s.hsLineLen = 0;
        s.hsLineOverflow = false;

        if (lineLen == 0 && !wasOverflow) {
            // Blank line -> end of HTTP Upgrade request headers
            if (!s.hsGotGet || s.hsKey[0] == '\0') {
                static const char BAD[] = "HTTP/1.1 400 Bad Request\r\nConnection: close\r\n\r\n";
                s.client.write(reinterpret_cast<const uint8_t*>(BAD), sizeof(BAD) - 1);
                closeSlot(s);
                return;
            }
            char acceptB64[40]{};
            if (!computeAcceptKey(s.hsKey, acceptB64)) {
                closeSlot(s);
                return;
            }
            if (!ensureSlotBuffers(s)) {
                closeSlot(s);
                return;
            }
            const int rlen = snprintf(reinterpret_cast<char*>(s.txBuf), TX_MAX_SIZE,
                "HTTP/1.1 101 Switching Protocols\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Accept: %s\r\n\r\n", acceptB64);
            if (rlen <= 0 || static_cast<size_t>(rlen) >= TX_MAX_SIZE) {
                closeSlot(s);
                return;
            }
            s.client.setNoDelay(true);
            const int fd = s.client.fd();
            if (fd >= 0) {
                const int one = 1;
                lwip_setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
            }
            // Queue 101 response atomically via txBuf + flushTx() (never drops on transient EAGAIN!)
            s.txLen = static_cast<size_t>(rlen);
            s.txOff = 0;
            s.state = SlotState::OPEN;
            s.hasPrev = false;
            s.lastSentSeq = 0xFFFFFFFFUL;
            s.lastRxMs = nowMs;
            s.lastTxMs = nowMs;
            s.lastFrameTxMs = 0;
            s.lastPingMs = nowMs;
            s.rxLen = 0;
            flushTx(s, nowMs);
            return;
        }

        if (s.hsFirstLine) {
            s.hsFirstLine = false;
            if (strncmp(s.hsLine, "GET ", 4) == 0) s.hsGotGet = true;
            continue;
        }

        if (!wasOverflow && strncasecmp(s.hsLine, "sec-websocket-key:", 18) == 0) {
            const char* v = s.hsLine + 18;
            while (*v == ' ' || *v == '\t') ++v;
            size_t kl = 0;
            while (*v && *v != ' ' && *v != '\t' && kl + 1 < sizeof(s.hsKey)) {
                s.hsKey[kl++] = *v++;
            }
            s.hsKey[kl] = '\0';
        }
    }
}

void WsMirror::serviceOpenRx(ClientSlot& s, uint32_t nowMs) {
    // Non-blocking drain of incoming WS control frames (ping / pong / close).
    int avail = s.client.available();
    while (avail > 0) {
        const int b0 = s.client.read();
        if (b0 < 0) break;
        avail--;
        s.lastRxMs = nowMs;
        const uint8_t opcode = static_cast<uint8_t>(b0 & 0x0F);
        if (avail <= 0) break;
        const int b1 = s.client.read();
        if (b1 < 0) break;
        avail--;
        const bool masked = (b1 & 0x80) != 0;
        size_t plen = static_cast<size_t>(b1 & 0x7F);
        if (plen == 126) {
            uint8_t ext[2];
            if (s.client.readBytes(ext, 2) != 2) break;
            plen = (static_cast<size_t>(ext[0]) << 8) | ext[1];
        } else if (plen == 127) {
            uint8_t ext[8];
            if (s.client.readBytes(ext, 8) != 8) break;
            plen = 0; // drop huge unexpected client frame cleanly
            closeSlot(s);
            return;
        }
        uint8_t mask[4]{};
        if (masked && s.client.readBytes(mask, 4) != 4) break;
        // FW-27: short text command frame (opcode 0x1, <= 64B, zero-heap stack buffer)
        if (opcode == 0x1) {
            char cmdBuf[65]{};
            const size_t copyLen = (plen <= 64u) ? plen : 64u;
            for (size_t i = 0; i < plen; ++i) {
                const int d = s.client.read();
                if (d < 0) break;
                if (i < copyLen) {
                    cmdBuf[i] = static_cast<char>(masked ? (static_cast<uint8_t>(d) ^ mask[i & 3]) : static_cast<uint8_t>(d));
                }
            }
            cmdBuf[copyLen] = '\0';
            if (plen <= 64u && copyLen > 0) {
                if (strcmp(cmdBuf, "CANVAS:RELEASE") == 0) {
                    extCanvas().release();
                } else if (cmdCb_) {
                    totalCmdsRx_++;
                    cmdCb_(cmdBuf, cmdCtx_);
                }
            }
            avail = s.client.available();
            continue;
        }
        // #V12-A: binary external canvas push (opcode 0x2, 0xCA + 4048B 2-bit gray frame)
        if (opcode == 0x2) {
            if (plen == ExtCanvasManager::GRAY2_BYTES + 1u) {
                static uint8_t* sWsCanvasBuf = nullptr;
                if (!sWsCanvasBuf) {
                    sWsCanvasBuf = static_cast<uint8_t*>(heap_caps_malloc(ExtCanvasManager::GRAY2_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
                    if (!sWsCanvasBuf) sWsCanvasBuf = static_cast<uint8_t*>(malloc(ExtCanvasManager::GRAY2_BYTES));
                }
                const int magicRaw = s.client.read();
                if (magicRaw < 0) {
                    closeSlot(s);
                    return;
                }
                const uint8_t magic = masked ? static_cast<uint8_t>(magicRaw ^ mask[0]) : static_cast<uint8_t>(magicRaw);
                if (magic == 0xCAu && sWsCanvasBuf) {
                    size_t got = 0;
                    const uint32_t waitStart = millis();
                    while (got < ExtCanvasManager::GRAY2_BYTES && (millis() - waitStart) < 120UL) {
                        const int chunk = s.client.read(sWsCanvasBuf + got, ExtCanvasManager::GRAY2_BYTES - got);
                        if (chunk > 0) {
                            if (masked) {
                                for (int i = 0; i < chunk; ++i) {
                                    sWsCanvasBuf[got + static_cast<size_t>(i)] ^= mask[(got + static_cast<size_t>(i) + 1u) & 3u];
                                }
                            }
                            got += static_cast<size_t>(chunk);
                        } else {
                            delay(0);
                        }
                    }
                    if (got != ExtCanvasManager::GRAY2_BYTES) {
                        // Incomplete binary payload would desync WS frame boundary -> close cleanly
                        closeSlot(s);
                        return;
                    }
                    extCanvas().pushFrameGray2(sWsCanvasBuf, got, nowMs);
                } else {
                    // Drain remaining unknown payload or close on short read
                    size_t rem = plen - 1u;
                    uint8_t drain[128];
                    const uint32_t waitStart = millis();
                    while (rem > 0 && (millis() - waitStart) < 80UL) {
                        const size_t want = (rem > sizeof(drain)) ? sizeof(drain) : rem;
                        const int chunk = s.client.read(drain, want);
                        if (chunk > 0) rem -= static_cast<size_t>(chunk);
                        else delay(0);
                    }
                    if (rem > 0) {
                        closeSlot(s);
                        return;
                    }
                }
            } else {
                size_t rem = plen;
                uint8_t drain[128];
                const uint32_t waitStart = millis();
                while (rem > 0 && (millis() - waitStart) < 80UL) {
                    const size_t want = (rem > sizeof(drain)) ? sizeof(drain) : rem;
                    const int chunk = s.client.read(drain, want);
                    if (chunk > 0) rem -= static_cast<size_t>(chunk);
                    else delay(0);
                }
                if (rem > 0) {
                    closeSlot(s);
                    return;
                }
            }
            avail = s.client.available();
            continue;
        }
        uint8_t ctrlPayload[16]{};
        size_t copyLen = (plen <= sizeof(ctrlPayload)) ? plen : sizeof(ctrlPayload);
        for (size_t i = 0; i < plen; ++i) {
            const int d = s.client.read();
            if (d < 0) break;
            if (i < copyLen) {
                ctrlPayload[i] = masked ? static_cast<uint8_t>(d ^ mask[i & 3]) : static_cast<uint8_t>(d);
            }
        }
        if (opcode == 0x8) {
            // Client Close frame
            queueControl(s, 0x8, nullptr, 0);
            flushTx(s, nowMs);
            closeSlot(s);
            return;
        } else if (opcode == 0x9) {
            // Client Ping -> Pong echo
            queueControl(s, 0xA, ctrlPayload, static_cast<uint8_t>(copyLen));
        }
        avail = s.client.available();
    }
}

bool WsMirror::flushTx(ClientSlot& s, uint32_t nowMs) {
    if (s.txOff >= s.txLen) { s.txLen = 0; s.txOff = 0; return true; }
    const int fd = s.client.fd();
    if (fd < 0) { closeSlot(s); return false; }

    while (s.txOff < s.txLen) {
        const ssize_t n = ::send(fd, s.txBuf + s.txOff, s.txLen - s.txOff, MSG_DONTWAIT);
        if (n > 0) {
            s.txOff += static_cast<size_t>(n);
            s.lastTxMs = nowMs;
            totalBytesSent_ += static_cast<uint32_t>(n);
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return false; // socket buffer full; resume next tick without blocking loop()
        } else {
            closeSlot(s);
            return false;
        }
    }
    s.txLen = 0;
    s.txOff = 0;
    return true;
}

bool WsMirror::queueControl(ClientSlot& s, uint8_t opcode, const uint8_t* payload, uint8_t len) {
    if (!s.txBuf || s.txOff < s.txLen) return false; // do not interleave mid-frame
    if (len > 16) len = 16;
    s.txBuf[0] = static_cast<uint8_t>(0x80u | (opcode & 0x0Fu));
    s.txBuf[1] = len;
    if (len > 0 && payload) memcpy(s.txBuf + 2, payload, len);
    s.txLen = 2u + len;
    s.txOff = 0;
    return true;
}

bool WsMirror::queueFrame(ClientSlot& s, const uint8_t* frame, bool gray2, uint32_t seq, uint32_t nowMs) {
    if (!s.txBuf || !s.prev || !encTmp_ || s.txOff < s.txLen) return false; // backpressure: drop to latest next tick

    const size_t rawLen = gray2 ? FB2_SIZE : FB_SIZE;
    uint8_t flags = gray2 ? VM_FLAG_GRAY2 : 0u;
    const uint8_t* payload = frame;
    size_t payloadLen = rawLen;

    if (s.hasPrev && s.prevGray2 == gray2) {
        const size_t diffLen = encodeXorRle(s.prev, frame, rawLen, encTmp_, FB2_SIZE);
        if (diffLen > 0 && diffLen < rawLen) {
            flags = static_cast<uint8_t>(flags | VM_FLAG_DIFF);
            payload = encTmp_;
            payloadLen = diffLen;
        }
    }

    const size_t vmLen = VM_HDR_SIZE + payloadLen;
    size_t hdrLen = 0;
    s.txBuf[0] = 0x82u; // FIN + binary frame
    if (vmLen <= 125) {
        s.txBuf[1] = static_cast<uint8_t>(vmLen);
        hdrLen = 2;
    } else {
        s.txBuf[1] = 126u;
        s.txBuf[2] = static_cast<uint8_t>((vmLen >> 8) & 0xFFu);
        s.txBuf[3] = static_cast<uint8_t>(vmLen & 0xFFu);
        hdrLen = 4;
    }
    uint8_t* vm = s.txBuf + hdrLen;
    const uint32_t rawDt = (s.lastFrameTxMs == 0) ? 0UL : (nowMs - s.lastFrameTxMs);
    const uint8_t frameDeltaMs = (rawDt > 255UL) ? 255u : static_cast<uint8_t>(rawDt);
    s.lastFrameTxMs = nowMs;
    vm[0] = 'V';
    vm[1] = 'M';
    vm[2] = flags;
    vm[3] = frameDeltaMs;
    vm[4] = static_cast<uint8_t>(seq & 0xFFu);
    vm[5] = static_cast<uint8_t>((seq >> 8) & 0xFFu);
    vm[6] = static_cast<uint8_t>((seq >> 16) & 0xFFu);
    vm[7] = static_cast<uint8_t>((seq >> 24) & 0xFFu);
    memcpy(vm + VM_HDR_SIZE, payload, payloadLen);

    s.txLen = hdrLen + vmLen;
    s.txOff = 0;
    // Only advance prev/seq once encoded atomically into txBuf; txBuf finishes sending before next encode.
    memcpy(s.prev, frame, rawLen);
    s.hasPrev = true;
    s.prevGray2 = gray2;
    s.lastSentSeq = seq;
    s.lastPingMs = nowMs;
    totalFramesSent_++;
    if (flags & VM_FLAG_DIFF) totalDiffFrames_++;
    return flushTx(s, nowMs);
}

void WsMirror::pushIfChanged(const VfdGp1247& vfd, uint32_t nowMs) {
    if (!started_) return;
    const uint32_t seq = vfd.frameSeq();
    bool anyNeed = false;
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        ClientSlot& s = slots_[i];
        if (s.state == SlotState::OPEN && s.txLen == 0 && (!s.hasPrev || s.lastSentSeq != seq)) {
            anyNeed = true;
            break;
        }
    }
    if (!anyNeed || !ensureScratchBuffers()) return;
    uint32_t copiedSeq = seq;
    bool gray2 = false;
    vfd.copyCommittedPlanes(curFrame_, curFrame_ + FB_SIZE, &copiedSeq, &gray2);
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        ClientSlot& s = slots_[i];
        if (s.state == SlotState::OPEN && s.txLen == 0 && (!s.hasPrev || s.lastSentSeq != copiedSeq || s.prevGray2 != gray2)) {
            queueFrame(s, curFrame_, gray2, copiedSeq, nowMs);
        }
    }
}

void WsMirror::loop(const VfdGp1247& vfd, uint32_t nowMs) {
    if (!started_) return;
    acceptNewClients(nowMs);

    for (int i = 0; i < MAX_CLIENTS; ++i) {
        ClientSlot& s = slots_[i];
        if (s.state == SlotState::EMPTY) continue;
        if (!s.client.connected()) { closeSlot(s); continue; }
        if (s.state == SlotState::HANDSHAKE) {
            serviceHandshake(s, nowMs);
            continue;
        }
        serviceOpenRx(s, nowMs);
        if (s.state != SlotState::OPEN) continue;
        if (s.txLen > 0) flushTx(s, nowMs);
        if (s.state != SlotState::OPEN) continue;
        if ((nowMs - s.lastRxMs) > DEAD_TIMEOUT_MS && (nowMs - s.lastTxMs) > DEAD_TIMEOUT_MS) {
            closeSlot(s);
            continue;
        }
    }

    pushIfChanged(vfd, nowMs);

    // Keepalive ping every 5s when idle
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        ClientSlot& s = slots_[i];
        if (s.state != SlotState::OPEN || s.txLen > 0) continue;
        if ((nowMs - s.lastPingMs) >= PING_INTERVAL_MS) {
            s.lastPingMs = nowMs;
            if (queueControl(s, 0x9, nullptr, 0)) {
                flushTx(s, nowMs);
            }
        }
    }
}

void WsMirror::broadcastText(const char* text, uint32_t nowMs) {
    if (!started_ || !text || !text[0]) return;
    size_t len = strlen(text);
    if (len > 120u) len = 120u;
    uint8_t frame[124];
    frame[0] = 0x81u; // FIN + text frame
    frame[1] = static_cast<uint8_t>(len);
    memcpy(frame + 2, text, len);
    for (int i = 0; i < MAX_CLIENTS; ++i) {
        ClientSlot& s = slots_[i];
        if (s.state != SlotState::OPEN) continue;
        const int fd = s.client.fd();
        if (fd < 0) continue;
        if (s.txOff >= s.txLen) {
            const ssize_t n = ::send(fd, frame, 2u + len, MSG_DONTWAIT);
            if (n > 0) {
                s.lastTxMs = nowMs;
                totalBytesSent_ += static_cast<uint32_t>(n);
            }
        }
    }
}
