#include "net/offload_link.h"
#include <WiFi.h>
#include <string.h>
#include <stdio.h>

uint8_t OffloadLink::crc8(const uint8_t* data, size_t len) {
    uint8_t crc = 0x00;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x07) : static_cast<uint8_t>(crc << 1);
        }
    }
    return crc;
}

void OffloadLink::decodePackBits(const uint8_t* src, size_t srcLen, uint8_t* dst, bool xorMode) {
    size_t si = 0;
    size_t di = 0;
    constexpr size_t FB_LEN = BoardPins::VFD_FB_BYTES;
    while (si < srcLen && di < FB_LEN) {
        const int8_t n = static_cast<int8_t>(src[si++]);
        if (n >= 0) {
            size_t count = static_cast<size_t>(n) + 1;
            if (si + count > srcLen) count = srcLen - si;
            if (di + count > FB_LEN) count = FB_LEN - di;
            if (xorMode) {
                for (size_t k = 0; k < count; ++k) dst[di++] ^= src[si++];
            } else {
                memcpy(dst + di, src + si, count);
                si += count;
                di += count;
            }
        } else if (n != -128) {
            if (si >= srcLen) break;
            size_t count = static_cast<size_t>(1 - n);
            const uint8_t val = src[si++];
            if (di + count > FB_LEN) count = FB_LEN - di;
            if (xorMode) {
                if (val == 0) di += count;
                else {
                    for (size_t k = 0; k < count; ++k) dst[di++] ^= val;
                }
            } else {
                memset(dst + di, val, count);
                di += count;
            }
        }
    }
}

void OffloadLink::begin() {
    if (!started_) {
        started_ = udp_.begin(UDP_PORT);
        fpsWinStartMs_ = millis();
        if (started_) {
            Serial.printf("[OFFLOAD] UDP port %u listening (failover=%ums)\n",
                          static_cast<unsigned>(UDP_PORT), static_cast<unsigned>(TIMEOUT_MS));
        }
    }
}

void OffloadLink::resetTargetCache() {
    taskENTER_CRITICAL(&ipMux_);
    hasCachedIp_ = false;
    cachedIp_ = IPAddress(0, 0, 0, 0);
    resolveGen_++;
    peerIpStr_[0] = '\0';
    taskEXIT_CRITICAL(&ipMux_);
    lastResolveAttemptMs_ = 0;
    hasKeyFrame_ = false;
}

void OffloadLink::dnsTaskEntry(void* arg) {
    auto* self = static_cast<OffloadLink*>(arg);
    char hostCopy[sizeof(self->resolveHostBuf_)]{}; // FW-13 P2: match full resolveHostBuf_ size
    uint32_t gen = 0;
    taskENTER_CRITICAL(&self->ipMux_);
    strncpy(hostCopy, self->resolveHostBuf_, sizeof(hostCopy) - 1);
    gen = self->resolveGen_;
    taskEXIT_CRITICAL(&self->ipMux_);

    // V3.8.16: keep the resolver state in its own scope so every destructor runs
    // before vTaskDelete() (same pattern as the weather HTTP task).
    {
    IPAddress resolved;
    const bool ok = (hostCopy[0] != '\0' &&
                     WiFi.hostByName(hostCopy, resolved) == 1 &&
                     resolved != IPAddress(0, 0, 0, 0));
    if (ok) {
        char ipTxt[24];
        snprintf(ipTxt, sizeof(ipTxt), "%u.%u.%u.%u", resolved[0], resolved[1], resolved[2], resolved[3]);
        bool stored = false;
        taskENTER_CRITICAL(&self->ipMux_);
        if (!self->hasCachedIp_ && self->resolveGen_ == gen) {
            self->cachedIp_ = resolved;
            self->hasCachedIp_ = true;
            strncpy(self->peerIpStr_, ipTxt, sizeof(self->peerIpStr_) - 1);
            self->peerIpStr_[sizeof(self->peerIpStr_) - 1] = '\0';
            stored = true;
        }
        taskEXIT_CRITICAL(&self->ipMux_);
        if (stored) {
            Serial.printf("[OFFLOAD] Async DNS '%s' -> %s\n", hostCopy, ipTxt);
        }
    }
    }   // V3.8.16: scope ends here, all destructors done
    self->resolving_ = false;
    vTaskDelete(nullptr);
}

bool OffloadLink::resolveHostCached(const char* host, uint32_t nowMs, IPAddress& outIp) {
    bool hit = false;
    taskENTER_CRITICAL(&ipMux_);
    if (hasCachedIp_) {
        outIp = cachedIp_;
        hit = true;
    }
    taskEXIT_CRITICAL(&ipMux_);
    if (hit) return true;
    if (!host || host[0] == '\0') return false;

    // Fast path: literal IPv4 (zero network blocking!)
    IPAddress lit;
    if (lit.fromString(host)) {
        char ipTxt[24];
        snprintf(ipTxt, sizeof(ipTxt), "%u.%u.%u.%u", lit[0], lit[1], lit[2], lit[3]);
        taskENTER_CRITICAL(&ipMux_);
        cachedIp_ = lit;
        hasCachedIp_ = true;
        strncpy(peerIpStr_, ipTxt, sizeof(peerIpStr_) - 1);
        peerIpStr_[sizeof(peerIpStr_) - 1] = '\0';
        taskEXIT_CRITICAL(&ipMux_);
        outIp = lit;
        return true;
    }

    // Hostname path (e.g. LAN host): run DNS off-core on Core 0 so Core 1 VFD stays 30 FPS!
    if (resolving_) return false;
    if (lastResolveAttemptMs_ != 0 && (nowMs - lastResolveAttemptMs_) < 60000) {
        return false;
    }
    lastResolveAttemptMs_ = nowMs;

    taskENTER_CRITICAL(&ipMux_);
    strncpy(resolveHostBuf_, host, sizeof(resolveHostBuf_) - 1);
    resolveHostBuf_[sizeof(resolveHostBuf_) - 1] = '\0';
    taskEXIT_CRITICAL(&ipMux_);

    resolving_ = true;
    if (xTaskCreatePinnedToCore(dnsTaskEntry, "off_dns", 4096, this, 1, nullptr, 0) != pdPASS) {
        resolving_ = false;
    }
    return false;
}

void OffloadLink::handlePacket(const uint8_t* pkt, int len, IPAddress fromIp, uint16_t fromPort, uint32_t nowMs, bool offloadEnabled) {
    if (len < 10 || pkt[0] != 0xAA || pkt[1] != 0x55) return;
    const uint8_t type = pkt[2];
    const uint16_t plen = static_cast<uint16_t>(pkt[3] | (pkt[4] << 8));
    if (static_cast<int>(plen) + 6 != len) return;
    if (crc8(pkt + 2, plen + 3) != pkt[5 + plen]) return;

    // V3.5/V3.6 Companion Agent Heartbeat (plen=10 legacy or plen=14 with 4B LE Unix epoch)
    if (type == PKT_AGENT_HB && (plen == 10 || plen == 14)) {
        const uint8_t svcId = pkt[5];
        if (svcId < SVC_COUNT) {
            AgentSlot& a = agents_[svcId];
            a.ip = fromIp;
            const uint16_t repPort = static_cast<uint16_t>(pkt[7] | (pkt[8] << 8));
            a.port = (repPort != 0) ? repPort : fromPort;
            a.running = (pkt[6] != 0);
            a.childPid = static_cast<uint32_t>(pkt[9]) |
                         (static_cast<uint32_t>(pkt[10]) << 8) |
                         (static_cast<uint32_t>(pkt[11]) << 16) |
                         (static_cast<uint32_t>(pkt[12]) << 24);
            a.lastSeenMs = nowMs;
            snprintf(a.ipStr, sizeof(a.ipStr), "%u.%u.%u.%u", fromIp[0], fromIp[1], fromIp[2], fromIp[3]);
        }
        if (plen == 14) {
            const uint32_t ep = static_cast<uint32_t>(pkt[15]) |
                                (static_cast<uint32_t>(pkt[16]) << 8) |
                                (static_cast<uint32_t>(pkt[17]) << 16) |
                                (static_cast<uint32_t>(pkt[18]) << 24);
            if (ep >= 1704067200UL) { // >= 2024-01-01 UTC
                latestAgentEpoch_ = ep;
                hasNewAgentEpoch_ = true;
            }
        }
        return;
    }

    if (!offloadEnabled || type != PKT_OFFLOAD_FRAME || plen < 4) return;

    // Latch sender IP immediately under ipMux_ so Core 0 async DNS cannot race with Core 1!
    taskENTER_CRITICAL(&ipMux_);
    const bool needUpdate = !hasCachedIp_ || (cachedIp_ != fromIp);
    taskEXIT_CRITICAL(&ipMux_);
    if (needUpdate) {
        char ipTxt[24];
        snprintf(ipTxt, sizeof(ipTxt), "%u.%u.%u.%u", fromIp[0], fromIp[1], fromIp[2], fromIp[3]);
        taskENTER_CRITICAL(&ipMux_);
        cachedIp_ = fromIp;
        hasCachedIp_ = true;
        strncpy(peerIpStr_, ipTxt, sizeof(peerIpStr_) - 1);
        peerIpStr_[sizeof(peerIpStr_) - 1] = '\0';
        taskEXIT_CRITICAL(&ipMux_);
    }

    const uint8_t targetApp = pkt[5];
    const uint8_t encType   = pkt[6];
    const uint8_t* data     = pkt + 9;
    const size_t dataLen    = plen - 4;
    constexpr size_t HALF_BYTES = BoardPins::VFD_FB_BYTES / 2;

    if (encType == 0 && dataLen == BoardPins::VFD_FB_BYTES) {
        memcpy(remoteFb_, data, BoardPins::VFD_FB_BYTES);
        hasKeyFrame_ = true;
        halfFrameMask_ = 0x03;
    } else if (encType == 1) {
        decodePackBits(data, dataLen, remoteFb_, false);
        hasKeyFrame_ = true;
        halfFrameMask_ = 0x03;
    } else if (encType == 2 && hasKeyFrame_) {
        decodePackBits(data, dataLen, remoteFb_, true);
    } else if (encType == 3 && hasKeyFrame_) {
        // Identical frame / keepalive (water calm at rest): refresh watchdog with 0 work!
    } else if (encType == 4 && dataLen == HALF_BYTES) {
        // V3.8.17 sub-MTU keyframe top half (bands 0..3, 1024 B -> never IPv4-fragmented!)
        memcpy(remoteFb_, data, HALF_BYTES);
        halfFrameMask_ |= 0x01;
        if (halfFrameMask_ == 0x03) hasKeyFrame_ = true;
    } else if (encType == 5 && dataLen == HALF_BYTES) {
        // V3.8.17 sub-MTU keyframe bottom half (bands 4..7, 1024 B -> never IPv4-fragmented!)
        memcpy(remoteFb_ + HALF_BYTES, data, HALF_BYTES);
        halfFrameMask_ |= 0x02;
        if (halfFrameMask_ == 0x03) hasKeyFrame_ = true;
    } else {
        return; // Wait for next keyframe if delta arrived before first keyframe
    }

    hostAppId_ = targetApp;
    lastRxMs_ = nowMs;
    fpsWinCount_++;
    if ((nowMs - fpsWinStartMs_) >= 1000) {
        hostFps_ = (fpsWinCount_ * 1000.0f) / static_cast<float>(nowMs - fpsWinStartMs_);
        fpsWinCount_ = 0;
        fpsWinStartMs_ = nowMs;
    }
}

// FW-11: deprecated app removed. No local page is mapped to the N100 offload wire id (always 0xFF).
static uint8_t wireAppId(AppId id) {
    (void)id;
    return 0xFF;
}

void OffloadLink::sendUplinkState(uint32_t nowMs,
                                  AppId activeApp,
                                  uint8_t subMode,
                                  bool menuOpen,
                                  const SensorSnapshot& snap,
                                  const DeviceSettings& cfg) {
    IPAddress dst;
    if (!resolveHostCached(cfg.offloadHost, nowMs, dst)) return;

    uint8_t pkt[24]{};
    pkt[0] = 0xAA;
    pkt[1] = 0x55;
    pkt[2] = PKT_VFD_STATE;
    pkt[3] = 18;
    pkt[4] = 0;

    uint8_t flags = 0;
    if (menuOpen)            flags |= 0x01;
    if (snap.displaySleeping) flags |= 0x02;
    if (cfg.oceanAutoWave)   flags |= 0x04;
    if (cfg.oceanRealTide)   flags |= 0x08;
    if (cfg.language == 1)   flags |= 0x40;

    // V4.0: IMU removed -> tilt fields are always 0 (wire format kept for compatibility).
    const int16_t txM = 0;
    const int16_t tyM = 0;
    const int16_t tOff = cfg.oceanTideOffsetMin;

    pkt[5]  = wireAppId(activeApp);
    pkt[6]  = subMode;
    pkt[7]  = flags;
    pkt[8]  = snap.oceanTidePct;
    pkt[9]  = static_cast<uint8_t>(txM & 0xFF);
    pkt[10] = static_cast<uint8_t>((txM >> 8) & 0xFF);
    pkt[11] = static_cast<uint8_t>(tyM & 0xFF);
    pkt[12] = static_cast<uint8_t>((tyM >> 8) & 0xFF);
    pkt[13] = static_cast<uint8_t>(tOff & 0xFF);
    pkt[14] = static_cast<uint8_t>((tOff >> 8) & 0xFF);
    pkt[15] = snap.hour;
    pkt[16] = snap.minute;
    pkt[17] = snap.second;
    pkt[18] = snap.oceanTideRising ? 1 : 0;
    pkt[19] = static_cast<uint8_t>(txSeq_ & 0xFF);
    pkt[20] = static_cast<uint8_t>((txSeq_ >> 8) & 0xFF);
    pkt[21] = static_cast<uint8_t>(UDP_PORT & 0xFF);
    pkt[22] = static_cast<uint8_t>((UDP_PORT >> 8) & 0xFF);
    pkt[23] = crc8(pkt + 2, 21);
    txSeq_++;

    udp_.beginPacket(dst, UDP_PORT);
    udp_.write(pkt, sizeof(pkt));
    udp_.endPacket();
}

int8_t OffloadLink::loop(uint32_t nowMs,
                         AppId activeApp,
                         uint8_t subMode,
                         bool menuOpen,
                         const SensorSnapshot& snap,
                         const DeviceSettings& cfg) {
    if (!started_) return 0;

    // Always drain incoming packets non-blockingly (cap to 4/loop so UI never stalls)
    int budget = 4;
    while (budget-- > 0) {
        const int sz = udp_.parsePacket();
        if (sz <= 0) break;
        const int n = udp_.read(rxBuf_, sizeof(rxBuf_));
        if (n > 0) {
            handlePacket(rxBuf_, n, udp_.remoteIP(), udp_.remotePort(), nowMs, cfg.offloadEnabled);
        }
    }

    // Send lightweight 24B state uplink to LAN offload host at 30Hz (or immediately on shake!).
    // FW-11: no offloaded page remains -> always idle at 2 Hz.
    const bool netReady = snap.wifiConnected || snap.apMode;
    (void)menuOpen;
    const bool fastPath = false;
    const uint32_t txIntervalMs = fastPath ? 33U : 500U;
    const bool appChanged = (activeApp != lastTxApp_);
    if (cfg.offloadEnabled && netReady &&
        (appChanged || (nowMs - lastTxMs_) >= txIntervalMs)) {
        lastTxMs_ = nowMs;
        lastTxApp_ = activeApp;
        sendUplinkState(nowMs, activeApp, subMode, menuOpen, snap, cfg);
    }

    const bool curActive = cfg.offloadEnabled && isActiveFor(activeApp, nowMs);
    if (!curActive && lastRxMs_ != 0 && (nowMs - lastRxMs_) >= TIMEOUT_MS) {
        hostFps_ = 0.0f;
        lastRxMs_ = 0; // Zero stale timestamp to prevent false revival on 49.7-day millis() wrap
        hasKeyFrame_ = false;
        halfFrameMask_ = 0;
    }
    for (uint8_t i = 0; i < SVC_COUNT; ++i) {
        if (agents_[i].lastSeenMs != 0 && (nowMs - agents_[i].lastSeenMs) >= AGENT_TIMEOUT_MS) {
            agents_[i].lastSeenMs = 0;
            agents_[i].running = false;
        }
    }

    int8_t transition = 0;
    if (curActive && !prevActive_) {
        transition = 1;  // Local -> Host offload active
    } else if (!curActive && prevActive_) {
        transition = -1; // Host timed out / disabled -> Local ESP32 failover
    }
    prevActive_ = curActive;
    return transition;
}

void OffloadLink::copyPeerIpStr(char* dst, size_t maxLen) const {
    if (!dst || maxLen == 0) return;
    taskENTER_CRITICAL(&ipMux_);
    strncpy(dst, peerIpStr_, maxLen - 1);
    dst[maxLen - 1] = '\0';
    taskEXIT_CRITICAL(&ipMux_);
}

bool OffloadLink::isActiveFor(AppId activeApp, uint32_t nowMs) const {
    const uint8_t wired = wireAppId(activeApp);
    if (wired == 0xFFu) return false; // FW-13 P1: no offload frame for reserved/unknown app id
    return hasKeyFrame_ &&
           (hostAppId_ == wired) &&
           (lastRxMs_ != 0) &&
           ((nowMs - lastRxMs_) < TIMEOUT_MS);
}

void OffloadLink::blitToCanvas(GfxCanvas& gfx) const {
    memcpy(gfx.raw(), remoteFb_, BoardPins::VFD_FB_BYTES);
    if (gfx.rawLsb()) memcpy(gfx.rawLsb(), remoteFb_, BoardPins::VFD_FB_BYTES);
}

bool OffloadLink::isAgentOnline(uint8_t svcId, uint32_t nowMs) const {
    if (svcId >= SVC_COUNT) return false;
    const AgentSlot& a = agents_[svcId];
    return (a.lastSeenMs != 0) && ((nowMs - a.lastSeenMs) < AGENT_TIMEOUT_MS);
}

bool OffloadLink::isAgentRunning(uint8_t svcId, uint32_t nowMs) const {
    return isAgentOnline(svcId, nowMs) && agents_[svcId].running;
}

bool OffloadLink::sendServiceCommand(uint8_t svcId, bool start, uint32_t nowMs) {
    if (!started_ || !isAgentOnline(svcId, nowMs)) return false;
    const AgentSlot& a = agents_[svcId];
    if (a.port == 0) return false;

    uint8_t pkt[11];
    pkt[0] = 0xAA;
    pkt[1] = 0x55;
    pkt[2] = PKT_AGENT_CMD;
    pkt[3] = 5;
    pkt[4] = 0;
    pkt[5] = svcId;
    pkt[6] = start ? 1 : 0;
    pkt[7] = static_cast<uint8_t>(cmdSeq_ & 0xFF);
    pkt[8] = static_cast<uint8_t>((cmdSeq_ >> 8) & 0xFF);
    pkt[9] = 0x5A;
    pkt[10] = crc8(pkt + 2, 8);
    cmdSeq_++;

    // Send 2 back-to-back UDP packets for high Wi-Fi delivery reliability
    for (int r = 0; r < 2; ++r) {
        udp_.beginPacket(a.ip, a.port);
        udp_.write(pkt, sizeof(pkt));
        udp_.endPacket();
    }

    // Immediate local snapback when user explicitly stops Offload
    if (svcId == SVC_OFFLOAD && !start) {
        lastRxMs_ = 0;
        hasKeyFrame_ = false;
        hostFps_ = 0.0f;
    }
    Serial.printf("[AGENT] CMD svc=%u act=%s -> %s:%u\n",
                  static_cast<unsigned>(svcId), start ? "START" : "STOP",
                  a.ipStr, static_cast<unsigned>(a.port));
    return true;
}

void OffloadLink::fillAgentSnapshot(SensorSnapshot& snap, uint32_t nowMs) const {
    snap.svcOffloadOnline = isAgentOnline(SVC_OFFLOAD, nowMs);
    snap.svcOffloadRunning = isAgentRunning(SVC_OFFLOAD, nowMs);
    snap.svcAudioOnline = isAgentOnline(SVC_AUDIO, nowMs);
    snap.svcAudioRunning = isAgentRunning(SVC_AUDIO, nowMs);
    if (snap.svcAudioOnline) {
        strncpy(snap.svcAudioIp, agents_[SVC_AUDIO].ipStr, sizeof(snap.svcAudioIp) - 1);
        snap.svcAudioIp[sizeof(snap.svcAudioIp) - 1] = '\0';
    } else {
        snap.svcAudioIp[0] = '\0';   // V3.8.6: no stale IP for an offline service
    }
    if (snap.svcOffloadOnline) {
        strncpy(snap.svcOffloadIp, agents_[SVC_OFFLOAD].ipStr, sizeof(snap.svcOffloadIp) - 1);
        snap.svcOffloadIp[sizeof(snap.svcOffloadIp) - 1] = '\0';
    } else {
        snap.svcOffloadIp[0] = '\0';
    }

    snap.svcPcmonOnline = isAgentOnline(SVC_PCMON, nowMs);
    snap.svcPcmonRunning = isAgentRunning(SVC_PCMON, nowMs);
    if (snap.svcPcmonOnline) {
        strncpy(snap.svcPcmonIp, agents_[SVC_PCMON].ipStr, sizeof(snap.svcPcmonIp) - 1);
        snap.svcPcmonIp[sizeof(snap.svcPcmonIp) - 1] = '\0';
    } else {
        snap.svcPcmonIp[0] = '\0';
    }

    // FW-11: SVC_NOTIFY = 3 status
    snap.svcNotifyOnline = isAgentOnline(SVC_NOTIFY, nowMs);
    snap.svcNotifyRunning = isAgentRunning(SVC_NOTIFY, nowMs);
    if (snap.svcNotifyOnline) {
        strncpy(snap.svcNotifyIp, agents_[SVC_NOTIFY].ipStr, sizeof(snap.svcNotifyIp) - 1);
        snap.svcNotifyIp[sizeof(snap.svcNotifyIp) - 1] = '\0';
    } else {
        snap.svcNotifyIp[0] = '\0';
    }
}

bool OffloadLink::consumeAgentEpoch(uint32_t& outEpoch) {
    if (!hasNewAgentEpoch_) return false;
    hasNewAgentEpoch_ = false;
    outEpoch = latestAgentEpoch_;
    return true;
}
