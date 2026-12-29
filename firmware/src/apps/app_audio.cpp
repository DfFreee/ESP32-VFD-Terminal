#include "apps/app_audio.h"
#include "ui/lone_trail_kit.h"
#include "ui/m3e_kit.h"
#include "board_pins.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {
constexpr int W = 256;
constexpr int H = 64;
// Everything above this line stays black: the top-left corner (x<44, y<18) is the
// burn-in protected zone, so no page content is ever drawn there.

}

uint8_t AppAudio::crc8(const uint8_t* data, size_t len) {
    uint8_t crc = 0x00;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x07) : static_cast<uint8_t>(crc << 1);
        }
    }
    return crc;
}

void AppAudio::beginNetwork() {
    if (!udpStarted_) {
        udpStarted_ = udp_.begin(UDP_PORT);
    }
}

void AppAudio::onEnter(const SensorSnapshot&, const DeviceSettings&) {
    beginNetwork();
    lyricMs_ = millis();
    deckBallast_.reset();
    deckBallast_.seed(0x80DEC412UL ^ lyricMs_);
}

bool AppAudio::onWheel(WheelEvent ev, const SensorSnapshot&, DeviceSettings& cfg) {
    if (ev == WheelEvent::OK_SHORT) {
        // FW-34: Rhine streamlined to 3 views = 1/3 LYRIC WAVE (词谱监测) / 2/3 VINYL TRACK (精密卷盘) / 3/3 ACOUSTIC DECK (声学分析台);
        // M3E keeps 3 views untouched.
        const uint8_t count = 3;
        if (view_ >= count) view_ = 0;
        else view_ = static_cast<uint8_t>((view_ + 1) % count);
        viewSwitchMs_ = millis();
        return true;
    }
    // LEFT/RIGHT intentionally NOT consumed -> main.cpp flips to the previous/next page.
    return false;
}

bool AppAudio::decodePackBits(const uint8_t* src, uint16_t srcLen, uint8_t* dst, uint16_t dstLen) {
    uint16_t si = 0, di = 0;
    while (si < srcLen && di < dstLen) {
        const uint8_t ctrl = src[si++];
        if (ctrl < 128u) {
            const uint16_t n = static_cast<uint16_t>(ctrl + 1u);
            if (si + n > srcLen || di + n > dstLen) return false;
            memcpy(dst + di, src + si, n);
            si = static_cast<uint16_t>(si + n);
            di = static_cast<uint16_t>(di + n);
        } else if (ctrl > 128u) {
            const uint16_t n = static_cast<uint16_t>(257u - ctrl);
            if (si >= srcLen || di + n > dstLen) return false;
            const uint8_t v = src[si++];
            memset(dst + di, v, n);
            di = static_cast<uint16_t>(di + n);
        }
    }
    return di == dstLen;
}

void AppAudio::pollPackets(uint32_t nowMs) {
    if (!udpStarted_) return;
    int packets = 0;
    while (packets++ < 32) {
        const int pktSize = udp_.parsePacket();
        if (pktSize <= 0) break;
        const int n = udp_.read(udpBuf_, sizeof(udpBuf_));
        if (n >= 6 && udpBuf_[0] == 0xAA && udpBuf_[1] == 0x55) {
            const uint8_t type = udpBuf_[2];
            const uint16_t plen = static_cast<uint16_t>(udpBuf_[3] | (udpBuf_[4] << 8));
            if (plen + 6 == n && crc8(udpBuf_ + 2, plen + 3) == udpBuf_[5 + plen]) {
                handlePacket(type, udpBuf_ + 5, plen, nowMs, true);
            }
        }
    }
}

void AppAudio::drainPackets() {
    if (!udpStarted_) return;
    int packets = 0;
    while (packets++ < 16) {
        if (udp_.parsePacket() <= 0) break;
        udp_.read(udpBuf_, sizeof(udpBuf_));
    }
}

void AppAudio::handlePacket(uint8_t type, const uint8_t* p, uint16_t len, uint32_t nowMs, bool fromUdp) {
    if (type == 0x02) {
        if (len >= BANDS) {                   // native 128-band packet
            memcpy(spectrum_, p, BANDS);
            // V3.8.31: optional 2-byte true-stereo tail -> real L/R VU meters
            if (len >= BANDS + 2) {
                rxVuL_ = static_cast<float>(p[BANDS]) / 255.0f;
                rxVuR_ = static_cast<float>(p[BANDS + 1]) / 255.0f;
                hasStereoVu_ = true;
            } else {
                hasStereoVu_ = false;
            }
        } else if (len >= 32) {               // legacy 32-band packet -> upsample 4x
            for (int i = 0; i < BANDS; ++i) spectrum_[i] = p[(i * 32) / BANDS];
            hasStereoVu_ = false;             // no stereo data in the legacy layout
        } else {
            return;
        }
        lastPktMs_ = nowMs;
        lastSpecMs_ = nowMs;      // only real spectrum packets feed the bars
    } else if (type == 0x03) {                // ASCII/UTF-8 lyric fallback
        if (len == 0) return;
        const uint16_t n = (len > sizeof(lyricText_) - 1) ? static_cast<uint16_t>(sizeof(lyricText_) - 1) : len;
        memcpy(lyricText_, p, n);
        lyricText_[n] = '\0';
        hasText_ = (n > 0);
        hasLyric_ = false;
        lyricScroll_ = 0;
        lyricScrollF_ = 0.0f;
        lastPktMs_ = nowMs;
    } else if (type == 0x05) {                // pre-rasterized 1-bit lyric strip
        if (len < 5) return;
        lyricFlags_ = p[0];
        scrollPps_ = p[1];
        const uint16_t w = static_cast<uint16_t>(p[2] | (p[3] << 8));
        const uint8_t h = p[4];
        if (lyricFlags_ & 0x02) {             // clear
            hasLyric_ = false;
            lyricW_ = 0;
            lyricH_ = 0;
            lastPktMs_ = nowMs;
            return;
        }
        if (w == 0 || h == 0 || w > LYR_MAX_W || h > LYR_MAX_H) return;
        const uint16_t rowBytes = static_cast<uint16_t>((w + 7) / 8);
        const uint16_t need = static_cast<uint16_t>(rowBytes * h);
        if (5u + static_cast<uint32_t>(need) > static_cast<uint32_t>(len)) return;
        memcpy(lyricBmp_, p + 5, need);
        lyricW_ = w;
        lyricH_ = h;
        lyricScroll_ = 0;
        lyricScrollF_ = 0.0f;
        marqueePhase_ = 0;
        marqueeStateMs_ = nowMs;
        lyricMs_ = nowMs;
        hasLyric_ = true;
        hasText_ = false;
        lastPktMs_ = nowMs;
    } else if (type == 0x07) {                // V3.8.21 PC SMTC Media Now-Playing Metadata
        if (len < 9) return;
        const uint8_t flags = p[0];
        const uint16_t posSec = static_cast<uint16_t>(p[1] | (p[2] << 8));
        const uint16_t durSec = static_cast<uint16_t>(p[3] | (p[4] << 8));
        const uint16_t replyPort = static_cast<uint16_t>(p[5] | (p[6] << 8));
        const uint8_t tLen = p[7];
        const uint8_t aLen = p[8];
        if (tLen >= sizeof(mediaTitle_) || aLen >= sizeof(mediaArtist_)) return;
        if (9u + static_cast<uint32_t>(tLen) + static_cast<uint32_t>(aLen) > static_cast<uint32_t>(len)) return;

        if (fromUdp && replyPort >= 1024) {
            mediaPeerIp_ = udp_.remoteIP();
            mediaReplyPort_ = replyPort;
        }
        mediaLastRxMs_ = nowMs;
        mediaDemo_ = false;
        if (flags & 0x02u) {
            mediaValid_ = false;
            mediaPlaying_ = false;
            mediaTitle_[0] = '\0';
            mediaArtist_[0] = '\0';
            mediaPosBaseSec_ = 0;
            mediaDurSec_ = 0;
            return;
        }
        memcpy(mediaTitle_, p + 9, tLen);
        mediaTitle_[tLen] = '\0';
        memcpy(mediaArtist_, p + 9 + tLen, aLen);
        mediaArtist_[aLen] = '\0';
        mediaPlaying_ = (flags & 0x01u) != 0;
        mediaPosBaseSec_ = posSec;
        mediaDurSec_ = durSec;
        mediaAnchorMs_ = nowMs;
        mediaValid_ = (tLen > 0 || aLen > 0);
        if (mediaValid_) lastPktMs_ = nowMs;
    } else if (type == 0x08) {                // V3.8.24 Vinyl 3-slot PackBits-RLE Scrolling Lyrics
        if (len < 7) return;
        const uint8_t flags = p[0];
        if (flags & 0x02u) {                  // clear
            hasVinyl_ = false;
            vinylPrevH_ = vinylCurH_ = vinylNextH_ = 0;
            vinylSlideActive_ = false;
            lastPktMs_ = nowMs;
            return;
        }
        const uint8_t w = p[1];
        const uint8_t ph = p[2];
        const uint8_t ch = p[3];
        const uint8_t nh = p[4];
        const uint16_t rleLen = static_cast<uint16_t>(p[5] | (p[6] << 8));
        const uint16_t totH = static_cast<uint16_t>(ph) + static_cast<uint16_t>(ch) + static_cast<uint16_t>(nh);
        if (w == 0 || w > VINYL_MAX_W || ph > 12 || ch > 36 || nh > 12 || totH == 0 || totH > VINYL_MAX_TOTAL_H) return;
        if (static_cast<uint32_t>(rleLen) + 7u > static_cast<uint32_t>(len)) return;
        const uint16_t rowBytes = static_cast<uint16_t>((w + 7u) / 8u);
        const uint16_t need = static_cast<uint16_t>(rowBytes * totH);
        if (need > VINYL_BUF_BYTES) return;
        if (!decodePackBits(p + 7, rleLen, vinylBmp_, need)) return;

        const bool wasLive = hasVinyl_;
        vinylFlags_ = flags;
        vinylW_ = w;
        vinylPrevH_ = ph;
        vinylCurH_ = ch;
        vinylNextH_ = nh;
        hasVinyl_ = true;
        if ((flags & 0x01u) && wasLive) {
            vinylSlideStartMs_ = nowMs;
            vinylSlideActive_ = true;
        } else {
            vinylSlideActive_ = false;
        }
        lastPktMs_ = nowMs;
    }
}

void AppAudio::injectDemoMedia(const char* title, const char* artist, bool playing,
                               uint16_t posSec, uint16_t durSec, uint32_t nowMs) {
    strncpy(mediaTitle_, title ? title : "", sizeof(mediaTitle_) - 1);
    mediaTitle_[sizeof(mediaTitle_) - 1] = '\0';
    strncpy(mediaArtist_, artist ? artist : "", sizeof(mediaArtist_) - 1);
    mediaArtist_[sizeof(mediaArtist_) - 1] = '\0';
    mediaPlaying_ = playing;
    mediaPosBaseSec_ = posSec;
    mediaDurSec_ = durSec;
    mediaAnchorMs_ = nowMs;
    mediaLastRxMs_ = nowMs;
    mediaDemo_ = true;
    mediaValid_ = (mediaTitle_[0] != '\0');
}

void AppAudio::syncMediaTo(SensorSnapshot& snap, uint32_t nowMs) {
    // V3.8.31 #5: signed delta -- a WebUI callback may stamp mediaLastRxMs_ with a newer
    // millis() than the nowMs captured at the top of loop(), which would underflow uint32.
    if (mediaValid_ && !mediaDemo_ && mediaLastRxMs_ != 0) {
        const int32_t rxEl = static_cast<int32_t>(nowMs - mediaLastRxMs_);
        if (rxEl > 15000L) {
            mediaValid_ = false;
            mediaPlaying_ = false;
            mediaLastRxMs_ = 0; // P2: prevent 49.7-day wrap revival
        }
    }
    snap.mediaValid = mediaValid_;
    snap.mediaPlaying = mediaPlaying_;
    snap.mediaDurSec = mediaDurSec_;
    snap.mediaLastRxMs = mediaLastRxMs_;
    if (mediaValid_) {
        uint32_t pos = mediaPosBaseSec_;
        if (mediaPlaying_) {
            const int32_t playEl = static_cast<int32_t>(nowMs - mediaAnchorMs_);
            if (playEl > 0) pos += static_cast<uint32_t>(playEl) / 1000UL;
            if (mediaDurSec_ > 0 && pos > mediaDurSec_) pos = mediaDurSec_;
        }
        snap.mediaPosSec = static_cast<uint16_t>(pos > 65535UL ? 65535UL : pos);
        strncpy(snap.mediaTitle, mediaTitle_, sizeof(snap.mediaTitle) - 1);
        snap.mediaTitle[sizeof(snap.mediaTitle) - 1] = '\0';
        strncpy(snap.mediaArtist, mediaArtist_, sizeof(snap.mediaArtist) - 1);
        snap.mediaArtist[sizeof(snap.mediaArtist) - 1] = '\0';
        strncpy(snap.mediaSource, mediaDemo_ ? "DEMO" : "PC SMTC", sizeof(snap.mediaSource) - 1);
        snap.mediaSource[sizeof(snap.mediaSource) - 1] = '\0';
    } else {
        snap.mediaPosSec = 0;
        snap.mediaTitle[0] = '\0';
        snap.mediaArtist[0] = '\0';
        strncpy(snap.mediaSource, "PC SMTC", sizeof(snap.mediaSource) - 1);
        snap.mediaSource[sizeof(snap.mediaSource) - 1] = '\0';
    }
}

bool AppAudio::sendMediaCmd(uint8_t cmd) {
    if (cmd < CMD_PLAY_PAUSE || cmd > CMD_NEXT) return false;
    const uint32_t nowMs = millis();

    auto flipLocalPlayPause = [&]() {
        if (!mediaValid_) return;
        if (mediaPlaying_) {
            uint32_t pos = static_cast<uint32_t>(mediaPosBaseSec_) + (nowMs - mediaAnchorMs_) / 1000UL;
            if (mediaDurSec_ > 0 && pos > mediaDurSec_) pos = mediaDurSec_;
            mediaPosBaseSec_ = static_cast<uint16_t>(pos > 65535UL ? 65535UL : pos);
            mediaPlaying_ = false;
        } else {
            mediaAnchorMs_ = nowMs;
            mediaPlaying_ = true;
        }
    };

    // P1-5: Demo mode handles play/pause locally and NEVER leaks UDP to a stale PC IP
    if (mediaDemo_ && mediaValid_) {
        if (cmd == CMD_PLAY_PAUSE) flipLocalPlayPause();
        return true;
    }

    // P1-5: Verify active PC peer BEFORE mutating local playback state!
    if (!udpStarted_ || !hasMediaPeer(nowMs)) {
        return false;
    }

    mediaCtrlSeq_ = static_cast<uint8_t>(mediaCtrlSeq_ + 1u);
    if (mediaCtrlSeq_ == 0) mediaCtrlSeq_ = 1;

    uint8_t pkt[8];
    pkt[0] = 0xAA;
    pkt[1] = 0x55;
    pkt[2] = 0x22; // MEDIA_CTRL
    pkt[3] = 2;    // payload len L
    pkt[4] = 0;    // payload len H
    pkt[5] = cmd;
    pkt[6] = mediaCtrlSeq_;
    pkt[7] = crc8(pkt + 2, 5);

    if (udp_.beginPacket(mediaPeerIp_, mediaReplyPort_) != 1) return false;
    const size_t written = udp_.write(pkt, sizeof(pkt));
    const int ended = udp_.endPacket();
    const bool ok = (written == sizeof(pkt) && ended == 1);
    if (ok && cmd == CMD_PLAY_PAUSE) flipLocalPlayPause();
    Serial.printf("[MEDIA-CTRL] TX cmd=%u seq=%u -> %s:%u (%s)\n",
                  static_cast<unsigned>(cmd), static_cast<unsigned>(mediaCtrlSeq_),
                  mediaPeerIp_.toString().c_str(), static_cast<unsigned>(mediaReplyPort_),
                  ok ? "OK" : "ERR");
    return ok;
}

void AppAudio::advanceMarquee(uint32_t nowMs, int availW) {
    const uint32_t dtMs = nowMs - lyricMs_;
    lyricMs_ = nowMs;
    if (!hasLyric_ || availW <= 0 || static_cast<int>(lyricW_) <= availW) {
        lyricScroll_ = 0;
        lyricScrollF_ = 0.0f;
        marqueePhase_ = 0;
        marqueeStateMs_ = nowMs;
        return;
    }
    // #FW-34C: fast start (250ms) + adaptive one-way scroll to tail (full 1..255 px/s,
    // default 48 px/s) + steady tail hold (3.0s loop fallback for persistent title/last line).
    constexpr uint32_t PAUSE_START_MS = 250UL;
    constexpr uint32_t HOLD_END_MS    = 3000UL;
    const float effPps = (scrollPps_ > 0) ? static_cast<float>(scrollPps_) : 48.0f;
    const float maxOff = static_cast<float>(static_cast<int>(lyricW_) - availW);
    const uint32_t clampedDt = (dtMs > 250U) ? 250U : dtMs;
    const float dtSec = static_cast<float>(clampedDt) * 0.001f;

    switch (marqueePhase_) {
        case 0: // short start pause so eye locks onto first character
            lyricScrollF_ = 0.0f;
            if ((nowMs - marqueeStateMs_) >= PAUSE_START_MS) {
                marqueePhase_ = 1;
                marqueeStateMs_ = nowMs;
            }
            break;
        case 1: // smooth one-way scroll to maxOff
            lyricScrollF_ += effPps * dtSec;
            if (lyricScrollF_ >= maxOff) {
                lyricScrollF_ = maxOff;
                marqueePhase_ = 2;
                marqueeStateMs_ = nowMs;
            }
            break;
        default: // steady hold at tail; smoothly loop after 3.0s if no new lyric arrives
            lyricScrollF_ = maxOff;
            if ((nowMs - marqueeStateMs_) >= HOLD_END_MS) {
                lyricScrollF_ = 0.0f;
                marqueePhase_ = 0;
                marqueeStateMs_ = nowMs;
            }
            break;
    }
    lyricScroll_ = static_cast<int16_t>(lroundf(constrain(lyricScrollF_, 0.0f, maxOff)));
}

void AppAudio::drawLyricStrip(GfxCanvas& gfx, int yTop, int h) {
    if (hasLyric_ && lyricW_ > 0 && lyricH_ > 0) {
        const int rowBytes = (lyricW_ + 7) / 8;
        const int hh = (lyricH_ > h) ? h : lyricH_;
        const int yStart = yTop + (h - hh) / 2;
        const int off = (static_cast<int>(lyricW_) <= W) ? ((W - static_cast<int>(lyricW_)) / 2) : -lyricScroll_;
        for (int yy = 0; yy < hh; ++yy) {
            const uint8_t* row = lyricBmp_ + yy * rowBytes;
            const int dy = yStart + yy;
            for (int xx = 0; xx < static_cast<int>(lyricW_); ++xx) {
                const int dx = off + xx;
                if (dx < 0 || dx >= W) continue;
                if (row[xx >> 3] & (0x80u >> (xx & 7))) gfx.setPixel(dx, dy, true);
            }
        }
        return;
    }
    if (hasText_) {
        const int tw = gfx.measureTextWidth(lyricText_, 1);
        int tx = (W - tw) / 2;
        if (tx < 2) tx = 2;
        gfx.drawText(tx, yTop + (h - 7) / 2, lyricText_, 1, true);
    }
}

void AppAudio::drawSpectrum(GfxCanvas& gfx, int yTop, int h, uint32_t nowMs) {
    (void)nowMs;
    const int bw = (W / BANDS) > 1 ? (W / BANDS) : 1;   // 128 bands -> 2 px each
    for (int i = 0; i < BANDS; ++i) {
        const int x = (i * W) / BANDS;
        int bh = (static_cast<int>(lroundf(specSmooth_[i])) * h) / 255;
        if (bh > h) bh = h;
        if (bh > 0) gfx.fillRect(x, yTop + h - bh, bw, bh, true);
        int ph = static_cast<int>(peak_[i] * h / 255.0f);
        if (ph > 0) {
            const int py = yTop + h - ph;
            if (py >= yTop && py < yTop + h) gfx.drawHLine(x, py, bw, true);
        }
    }
}

void AppAudio::renderLyricsPlusSpectrum(GfxCanvas& gfx, bool live, uint32_t nowMs) {
    (void)live;
    advanceMarquee(nowMs, W);
    // V3.8.24: Generous 32 px top lyric zone (y=6..37) natively fits 1-line OR 2-line wrapped lyrics
    // cleanly above the full 23 px (y=40..62) 128-band spectrum!
    if (hasLyric_ || hasText_) {
        drawLyricStrip(gfx, 6, 32);
    }
    if (specLive_) drawSpectrum(gfx, 40, 23, nowMs);
}

void AppAudio::drawVinylDisc(GfxCanvas& gfx, int cx, int cy, bool spinning, const SensorSnapshot& snap) {
    // Crisp outer vinyl rim + rotating grooves + center record label
    gfx.drawCircle(cx, cy, 23, true);

    static constexpr int GROOVE_R[3] = {19, 16, 13};
    for (int gi = 0; gi < 3; ++gi) {
        const int r = GROOVE_R[gi];
        const int steps = r * 5;
        for (int s = 0; s < steps; ++s) {
            const float ang = (static_cast<float>(s) * 6.283185f) / static_cast<float>(steps);
            float d1 = fmodf(ang - vinylAngle_ + 6.283185f * 4.0f, 3.1415926f);
            if (d1 > 1.5707963f) d1 = 3.1415926f - d1;
            const bool inSheen = (d1 < 0.36f);
            if (inSheen || ((s + gi * 2) % 4 == 0)) {
                const int px = cx + static_cast<int>(lroundf(cosf(ang) * static_cast<float>(r)));
                const int py = cy + static_cast<int>(lroundf(sinf(ang) * static_cast<float>(r)));
                gfx.setPixel(px, py, true);
            }
        }
    }
    for (int side = 0; side < 2; ++side) {
        const float baseA = vinylAngle_ + static_cast<float>(side) * 3.1415926f;
        for (int k = -2; k <= 2; ++k) {
            const float a = baseA + static_cast<float>(k) * 0.11f;
            const int px = cx + static_cast<int>(lroundf(cosf(a) * 21.0f));
            const int py = cy + static_cast<int>(lroundf(sinf(a) * 21.0f));
            gfx.setPixel(px, py, true);
        }
    }

    gfx.fillCircle(cx, cy, 8, true);
    gfx.fillCircle(cx, cy, 4, false);
    gfx.setPixel(cx, cy, true);
    const int mx = cx + static_cast<int>(lroundf(cosf(vinylAngle_) * 6.0f));
    const int my = cy + static_cast<int>(lroundf(sinf(vinylAngle_) * 6.0f));
    gfx.fillRect(mx - 1, my - 1, 2, 2, false);

    // Pivoting tonearm + bottom timestamp readout + dotted separator
    const int pivX = 50, pivY = 7;
    gfx.fillCircle(pivX, pivY, 3, true);
    gfx.setPixel(pivX, pivY, false);
    const float t = tonearmLerp_;
    const int elbX = static_cast<int>(lroundf(52.0f + (48.0f - 52.0f) * t));
    const int elbY = static_cast<int>(lroundf(26.0f + (28.0f - 26.0f) * t));
    const int tipX = static_cast<int>(lroundf(51.0f + (40.0f - 51.0f) * t));
    const int tipY = static_cast<int>(lroundf(37.0f + (39.0f - 37.0f) * t));
    gfx.drawLine(pivX - 1, pivY + 2, elbX - 1, elbY, false);
    gfx.drawLine(elbX - 1, elbY, tipX - 1, tipY, false);
    gfx.drawLine(pivX, pivY + 2, elbX, elbY, true);
    gfx.drawLine(elbX, elbY, tipX, tipY, true);
    gfx.fillRect(tipX - 1, tipY - 1, 3, 3, true);

    char buf[12];
    if (snap.mediaValid) {
        snprintf(buf, sizeof(buf), "%u:%02u",
                 static_cast<unsigned>(snap.mediaPosSec / 60u),
                 static_cast<unsigned>(snap.mediaPosSec % 60u));
    } else {
        snprintf(buf, sizeof(buf), spinning ? "PLAY" : "VINYL");
    }
    const int bw = gfx.measureText35Width(buf, 4);
    gfx.drawText35(cx - bw / 2, 58, buf, true, 4);

    for (int y = 3; y <= 60; y += 3) gfx.setPixel(57, y, true);
}

void AppAudio::renderVinylLyrics(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, bool live, uint32_t nowMs) {
    const bool spinning = snap.mediaValid ? snap.mediaPlaying : specLive_;
    drawVinylDisc(gfx, 26, 31, spinning, snap);

    // Right lyric stage: x = 60..251 (192 px wide), y = 0..59 (60 px tall), progress bar at y = 62..63
    static constexpr int STAGE_X = 60;
    static constexpr int STAGE_W = 192;
    static constexpr int STAGE_H = 60;
    static const uint8_t BAYER4[4][4] = {
        { 0,  8,  2, 10},
        {12,  4, 14,  6},
        { 3, 11,  1,  9},
        {15,  7, 13,  5}
    };

    // Ease-Out cubic vertical scroll animation over 350 ms on line change
    int slideOffY = 0;
    if (vinylSlideActive_) {
        const uint32_t el = nowMs - vinylSlideStartMs_;
        if (el >= 350UL) {
            vinylSlideActive_ = false;
            slideOffY = 0;
        } else {
            const float u = 1.0f - (static_cast<float>(el) / 350.0f);
            slideOffY = static_cast<int>(lroundf(u * u * u * 15.0f));
        }
    }

    if (hasVinyl_ && vinylW_ > 0 && (vinylCurH_ > 0 || vinylPrevH_ > 0 || vinylNextH_ > 0)) {
        const int rowBytes = (static_cast<int>(vinylW_) + 7) / 8;
        const int xOff = STAGE_X + (STAGE_W - static_cast<int>(vinylW_)) / 2;

        auto blitSlot = [&](int srcRowStart, int slotH, int dstY, bool faded) {
            if (slotH <= 0) return;
            for (int r = 0; r < slotH; ++r) {
                const int dy = dstY + r;
                if (dy < 0 || dy >= STAGE_H) continue;
                // Compute 4x4 Bayer dissolve threshold (0..16): 16 = 100% solid, 12 = crisp dim, 7..11 = edge fade
                uint8_t thresh = faded ? 12u : 16u;
                const int distEdge = (dy < (STAGE_H - 1 - dy)) ? dy : (STAGE_H - 1 - dy);
                if (distEdge < 4) {
                    static const uint8_t EDGE_T[4] = {7, 9, 11, 12};
                    if (EDGE_T[distEdge] < thresh) thresh = EDGE_T[distEdge];
                }
                const uint8_t* row = vinylBmp_ + (srcRowStart + r) * rowBytes;
                for (int xx = 0; xx < static_cast<int>(vinylW_); ++xx) {
                    if (!(row[xx >> 3] & (0x80u >> (xx & 7)))) continue;
                    const int dx = xOff + xx;
                    if (dx < STAGE_X || dx >= STAGE_X + STAGE_W) continue;
                    if (thresh >= 16u || BAYER4[dy & 3][dx & 3] < thresh) {
                        gfx.setPixel(dx, dy, true);
                    }
                }
            }
        };

        int curY = (STAGE_H - static_cast<int>(vinylCurH_)) / 2;
        if (curY < 13) curY = 13;
        if (curY + static_cast<int>(vinylCurH_) > 48) curY = 48 - static_cast<int>(vinylCurH_);
        const int prevY = curY - static_cast<int>(vinylPrevH_) - 2;
        const int nextY = curY + static_cast<int>(vinylCurH_) + 2;

        // Main active lyric line (solid) + surrounding prev/next faded lines
        blitSlot(0, vinylPrevH_, prevY + slideOffY, true);
        blitSlot(vinylPrevH_, vinylCurH_, curY + slideOffY, false);
        blitSlot(vinylPrevH_ + vinylCurH_, vinylNextH_, nextY + slideOffY, true);
    } else if (hasLyric_ && lyricW_ > 0 && lyricH_ > 0) {
        // Fallback: blit 0x05 lyric bitmap cleanly clipped inside the right stage
        const int rowBytes = (lyricW_ + 7) / 8;
        const int hh = (lyricH_ > 34) ? 34 : lyricH_;
        const int yStart = (STAGE_H - hh) / 2;
        const int off = (static_cast<int>(lyricW_) <= STAGE_W)
            ? (STAGE_X + (STAGE_W - static_cast<int>(lyricW_)) / 2)
            : (STAGE_X - lyricScroll_);
        for (int yy = 0; yy < hh; ++yy) {
            const uint8_t* row = lyricBmp_ + yy * rowBytes;
            for (int xx = 0; xx < static_cast<int>(lyricW_); ++xx) {
                const int dx = off + xx;
                if (dx < STAGE_X || dx >= STAGE_X + STAGE_W) continue;
                if (row[xx >> 3] & (0x80u >> (xx & 7))) gfx.setPixel(dx, yStart + yy, true);
            }
        }
    } else if (snap.mediaValid && (snap.mediaTitle[0] != '\0' || snap.mediaArtist[0] != '\0')) {
        const char* mainTxt = (snap.mediaTitle[0] != '\0') ? snap.mediaTitle : snap.mediaArtist;
        gfx.drawTextMixMarquee(62, 18, 188, mainTxt, nowMs, true);
        if (snap.mediaArtist[0] != '\0') {
            gfx.drawTextMixMarquee(62, 33, 188, snap.mediaArtist, nowMs, true);
        }
    } else {
        const char* hint = (cfg.language == 1) ? "黑胶歌词待机" : "VINYL STANDBY";
        const int tw = gfx.measureTextMix(hint);
        gfx.drawTextMix(STAGE_X + (STAGE_W - tw) / 2, 20, hint, true);
        const int sw = gfx.measureText35Width("UDP 4214 - SMTC", 4);
        gfx.drawText35(STAGE_X + (STAGE_W - sw) / 2, 36, "UDP 4214 - SMTC", true, 4);
    }

    // Bottom 2px slim progress bar under lyric stage (x=60..251, y=62..63)
    for (int x = STAGE_X; x < STAGE_X + STAGE_W; x += 2) gfx.setPixel(x, 62, true);
    if (snap.mediaValid && snap.mediaDurSec > 0) {
        float frac = static_cast<float>(snap.mediaPosSec) / static_cast<float>(snap.mediaDurSec);
        if (frac > 1.0f) frac = 1.0f;
        const int fillW = static_cast<int>(lroundf(frac * static_cast<float>(STAGE_W)));
        if (fillW > 0) gfx.fillRect(STAGE_X, 62, fillW, 2, true);
    }
    (void)live;
}

void AppAudio::renderRetroCarDeck(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, bool live, uint32_t nowMs) {
    // Top DECK badge + live clock + L/R Peak Level Meter + [0VU]/[NR]/STEREO + top rail
    gfx.fillRect(4, 2, 19, 7, true);
    gfx.drawText35(6, 3, "DECK", false, 4);
    char tbuf[12];
    snprintf(tbuf, sizeof(tbuf), "%02u:%02u", snap.hour, snap.minute);
    gfx.drawText35(4, 11, tbuf, true, 4);

    gfx.drawText35(48, 2, "L", true, 4);
    gfx.drawText35(48, 12, "R", true, 4);
    gfx.drawText35(55, 7, "-20", true, 4);
    gfx.drawText35(79, 7, "-12", true, 4);
    gfx.drawText35(105, 7, "-6", true, 4);
    gfx.drawText35(128, 7, "-3", true, 4);
    gfx.drawText35(152, 7, "0", true, 4);
    gfx.drawText35(169, 7, "+3", true, 4);
    gfx.drawText35(192, 7, "+6", true, 4);

    const bool g4 = gfx.grayEnabled();
    const int segL = static_cast<int>(vuL_ * 22.0f + 0.5f);
    const int segR = static_cast<int>(vuR_ * 22.0f + 0.5f);
    const int pkL  = static_cast<int>(vuPeakL_ * 21.0f + 0.5f);
    const int pkR  = static_cast<int>(vuPeakR_ * 21.0f + 0.5f);
    for (int seg = 0; seg < 22; ++seg) {
        const int sx = 55 + seg * 7;
        // #FW-38A: true 4-level VU meter (L1 empty track, L2 lit body, L3 peak/hot zone)
        if (g4) {
            const bool isPkL = (pkL > 0 && vuPeakL_ > 0.02f && seg == pkL);
            const bool isPkR = (pkR > 0 && vuPeakR_ > 0.02f && seg == pkR);
            gfx.fillRectGray(sx, 2, 5, 3, isPkL ? GfxCanvas::GRAY_3 : (seg < segL ? (seg >= 16 ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_2) : GfxCanvas::GRAY_1));
            gfx.fillRectGray(sx, 13, 5, 3, isPkR ? GfxCanvas::GRAY_3 : (seg < segR ? (seg >= 16 ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_2) : GfxCanvas::GRAY_1));
        } else {
            if (seg < segL || (pkL > 0 && vuPeakL_ > 0.02f && seg == pkL)) gfx.fillRect(sx, 2, 5, 3, true);
            else                                                          gfx.setPixel(sx + 2, 3, true);
            if (seg < segR || (pkR > 0 && vuPeakR_ > 0.02f && seg == pkR)) gfx.fillRect(sx, 13, 5, 3, true);
            else                                                          gfx.setPixel(sx + 2, 14, true);
        }
    }

    gfx.fillRect(215, 2, 17, 7, true);
    gfx.drawText35(217, 3, "0VU", false, 4);
    if (g4) {
        gfx.drawRectGray(235, 2, 16, 7, GfxCanvas::GRAY_2);
        gfx.drawText35Gray(239, 3, "NR", GfxCanvas::GRAY_2, 4);
        gfx.drawText35Gray(215, 11, live ? "STEREO" : "STDBY", live ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_1, 4);
        gfx.drawHLineGray(4, 18, 249, GfxCanvas::GRAY_1);
    } else {
        gfx.drawRect(235, 2, 16, 7, true);
        gfx.drawText35(239, 3, "NR", true, 4);
        gfx.drawText35(215, 11, live ? "STEREO" : "STDBY", true, 4);
        gfx.drawHLine(4, 18, 249, true);
    }

    // Lower-left 20-Band Horizontally-Sliced VFD Graphic EQ
    for (int i = 0; i < 20; ++i) {
        const int b0 = (i * BANDS) / 20;
        const int b1 = ((i + 1) * BANDS) / 20;
        float acc = 0.0f;
        int cnt = 0;
        for (int b = b0; b < b1 && b < BANDS; ++b) { acc += specSmooth_[b]; cnt++; }
        const int mag = (cnt > 0) ? static_cast<int>(lroundf(acc / static_cast<float>(cnt))) : 0;
        int hPx = (mag * 35) / 255;
        if (hPx > 35) hPx = 35;

        const int bx = 7 + i * 8;
        for (int y = 54; y >= 55 - hPx && y >= 21; y -= 3) {
            if (g4) gfx.fillRectGray(bx, y - 1, 6, 2, (y <= 30) ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_2);
            else    gfx.fillRect(bx, y - 1, 6, 2, true);
        }
        const int pPx = static_cast<int>(eqPeak20_[i] * 35.0f / 255.0f);
        if (pPx > 0) {
            const int py = 55 - pPx;
            if (py >= 20 && py <= 54) {
                if (g4) gfx.drawHLineGray(bx, py, 6, GfxCanvas::GRAY_3);
                else    gfx.drawHLine(bx, py, 6, true);
            }
        }
    }
    for (int y = 22; y < 55; y += 4) {
        if (g4) {
            gfx.setPixelGray(3, y, GfxCanvas::GRAY_1);
            gfx.setPixelGray(169, y, GfxCanvas::GRAY_1);
        } else {
            gfx.setPixel(3, y, true);
            gfx.setPixel(169, y, true);
        }
    }
    if (g4) {
        gfx.drawText35Gray(7,   58, "63",   GfxCanvas::GRAY_1, 4);
        gfx.drawText35Gray(31,  58, "160",  GfxCanvas::GRAY_1, 4);
        gfx.drawText35Gray(58,  58, "400",  GfxCanvas::GRAY_1, 4);
        gfx.drawText35Gray(88,  58, "1K",   GfxCanvas::GRAY_1, 4);
        gfx.drawText35Gray(110, 58, "2.5K", GfxCanvas::GRAY_1, 4);
        gfx.drawText35Gray(139, 58, "6K",   GfxCanvas::GRAY_1, 4);
        gfx.drawText35Gray(157, 58, "16K",  GfxCanvas::GRAY_1, 4);
    } else {
        gfx.drawText35(7,   58, "63",   true, 4);
        gfx.drawText35(31,  58, "160",  true, 4);
        gfx.drawText35(58,  58, "400",  true, 4);
        gfx.drawText35(88,  58, "1K",   true, 4);
        gfx.drawText35(110, 58, "2.5K", true, 4);
        gfx.drawText35(139, 58, "6K",   true, 4);
        gfx.drawText35(157, 58, "16K",  true, 4);
    }

    // Lower-right slanted dominant-frequency readout + [EQ ON]
    static const char* const DOM_LABELS[7] = {"63HZ", "160HZ", "400HZ", "1KHZ", "2.5K", "6KHZ", "16KHZ"};
    const int domIdx = (domBand_ * 7) / 20;
    const char* domStr = specLive_ ? DOM_LABELS[domIdx < 7 ? domIdx : 6] : "16KHZ";
    const int nChars = static_cast<int>(strlen(domStr));
    const bool ageEn = (cfg.tubeFxEnabled != 0) && (cfg.tubeAgedBallast > 0);
    deckBallast_.update(nowMs, ageEn ? cfg.tubeAgedBallast : 0,
                        static_cast<uint8_t>(nChars > 0 ? nChars : 1), !ageEn);
    int cx = 179 + ((5 - nChars) * 5);
    for (int i = 0; i < nChars; ++i) {
        const int cw = (domStr[i] == '.' || domStr[i] == '1') ? 6 : 8;
        const bool isAged = deckBallast_.active() && (deckBallast_.slot() == static_cast<uint8_t>(i));
        if (!(isAged && deckBallast_.dropOff())) {
            gfx.drawSlantedDeckChar(cx, 22, cw, 13, domStr[i], 2, isAged && deckBallast_.coreOnly());
        }
        cx += (domStr[i] == '.') ? 6 : 11;
    }
    gfx.fillRect(238, 22, 15, 7, true);
    gfx.drawText35(241, 23, "EQ", false, 4);
    gfx.drawText35(241, 31, specLive_ ? "ON" : "--", true, 4);

    // Chamfered parallelogram cassette deck box with beat-synced spinning twin reels
    if (g4) {
        gfx.drawLineGray(180, 40, 253, 40, GfxCanvas::GRAY_1);
        gfx.drawLineGray(176, 55, 249, 55, GfxCanvas::GRAY_1);
        gfx.drawLineGray(180, 40, 176, 55, GfxCanvas::GRAY_1);
        gfx.drawLineGray(253, 40, 249, 55, GfxCanvas::GRAY_1);
    } else {
        gfx.drawLine(180, 40, 253, 40, true);
        gfx.drawLine(176, 55, 249, 55, true);
        gfx.drawLine(180, 40, 176, 55, true);
        gfx.drawLine(253, 40, 249, 55, true);
    }
    const int reelCx[2] = {192, 214};
    for (int ri = 0; ri < 2; ++ri) {
        const int rcx = reelCx[ri];
        if (g4) gfx.drawCircleGray(rcx, 47, 5, GfxCanvas::GRAY_2);
        else    gfx.drawCircle(rcx, 47, 5, true);
        for (int s = 0; s < 3; ++s) {
            const float a = tapeAngle_ + static_cast<float>(s) * 2.094395f + static_cast<float>(ri) * 0.4f;
            const int sx = rcx + static_cast<int>(roundf(cosf(a) * 3.5f));
            const int sy = 47  + static_cast<int>(roundf(sinf(a) * 3.2f));
            if (g4) gfx.drawLineGray(rcx, 47, sx, sy, (s == 0) ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_1);
            else    gfx.drawLine(rcx, 47, sx, sy, true);
        }
    }
    if (g4) {
        gfx.drawHLineGray(196, 43, 15, GfxCanvas::GRAY_1);
        gfx.drawHLineGray(196, 52, 15, GfxCanvas::GRAY_1);
        gfx.drawText35Gray(224, 43, "TAPE", GfxCanvas::GRAY_2, 4);
        gfx.drawText35Gray(224, 49, "48K",  GfxCanvas::GRAY_2, 4);
        gfx.drawHLineGray(175, 60, 14, GfxCanvas::GRAY_1);
        gfx.drawText35Gray(191, 58, "AMP", GfxCanvas::GRAY_1, 4);
        gfx.drawHLineGray(205, 60, 12, GfxCanvas::GRAY_1);
        gfx.drawText35Gray(219, 58, "TONE", GfxCanvas::GRAY_1, 4);
        gfx.drawHLineGray(237, 60, 16, GfxCanvas::GRAY_1);
    } else {
        gfx.drawHLine(196, 43, 15, true);
        gfx.drawHLine(196, 52, 15, true);
        gfx.drawText35(224, 43, "TAPE", true, 4);
        gfx.drawText35(224, 49, "48K",  true, 4);
        gfx.drawHLine(175, 60, 14, true);
        gfx.drawText35(191, 58, "AMP", true, 4);
        gfx.drawHLine(205, 60, 12, true);
        gfx.drawText35(219, 58, "TONE", true, 4);
        gfx.drawHLine(237, 60, 16, true);
    }
}

// ============================================================================
// FW-19 shared 3-slot vinyl lyric stage: 350ms easeOutCubic upward slide,
// active line 100% solid, neighbor rows 50% Bayer-soft, 3px viewport edge fade.
// Adapts to COMP-07 payloads: prev/cur/next may be 10/17/10, 10/24/10, or 0/32/0.
// ============================================================================
bool AppAudio::drawVinylLyricStage(GfxCanvas& gfx, int vx, int vy, int vw, int vh, uint32_t nowMs) {
    if (!hasVinyl_ || vinylW_ == 0) return false;
    const int totalH = static_cast<int>(vinylPrevH_) + static_cast<int>(vinylCurH_) + static_cast<int>(vinylNextH_);
    if (totalH <= 0) return false;
    int slideOff = 0;
    if (vinylSlideActive_ && (vinylFlags_ & 0x01u) && !(vinylFlags_ & 0x04u)) {
        const uint32_t el = nowMs - vinylSlideStartMs_;
        if (el >= 350UL) {
            vinylSlideActive_ = false;
            slideOff = 0;
        } else {
            const float u = 1.0f - static_cast<float>(el) / 350.0f;
            slideOff = static_cast<int>(lroundf(u * u * u * 13.0f));
        }
    } else if (vinylSlideActive_) {
        vinylSlideActive_ = false; // banner / non-animated payload
    }
    static const uint8_t BAYER4[4][4] = {
        { 0,  8,  2, 10},
        {12,  4, 14,  6},
        { 3, 11,  1,  9},
        {15,  7, 13,  5}
    };
    const bool g4 = gfx.grayEnabled();
    const int rowBytes = (static_cast<int>(vinylW_) + 7) / 8;
    int baseY = vy;
    if (totalH <= vh) baseY = vy + (vh - totalH) / 2;
    const int w = constrain(static_cast<int>(vinylW_), 1, vw);
    const int x0 = vx + (vw - w) / 2;
    auto blitSlot = [&](int srcRowStart, int slotH, int dstY, bool faded) {
        if (slotH <= 0) return;
        for (int r = 0; r < slotH; ++r) {
            const int dy = dstY + r;
            if (dy < vy || dy >= vy + vh) continue;
            if (dy < 0 || dy >= GfxCanvas::H) continue;
            const uint8_t* row = vinylBmp_ + (srcRowStart + r) * rowBytes; // #FW-38A: real rowBytes stride!
            if (g4) {
                // #FW-38A: ZERO Bayer mosaic in 4-gray mode! prev/next = solid L1, active = L3 (bilingual L3/L2).
                uint8_t lv = faded ? GfxCanvas::GRAY_1 : GfxCanvas::GRAY_3;
                if (!faded && slotH >= 24 && r >= slotH / 2) lv = GfxCanvas::GRAY_2;
                for (int xx = 0; xx < w; ++xx) {
                    if (!(row[xx >> 3] & (0x80u >> (xx & 7)))) continue;
                    const int dx = x0 + xx;
                    if (dx >= vx && dx < vx + vw) gfx.setPixelGray(dx, dy, lv);
                }
                continue;
            }
            const int ey0 = dy - vy;
            const int ey1 = (vy + vh - 1) - dy;
            const int distEdge = (ey0 < ey1) ? ey0 : ey1;
            uint8_t thresh = faded ? 8u : 16u;
            if (distEdge < 3) {
                static const uint8_t EDGE_T[3] = {4, 8, 12};
                if (EDGE_T[distEdge] < thresh) thresh = EDGE_T[distEdge];
            }
            if (thresh == 0) continue;
            for (int xx = 0; xx < w; ++xx) {
                if (!(row[xx >> 3] & (0x80u >> (xx & 7)))) continue;
                const int dx = x0 + xx;
                if (dx < vx || dx >= vx + vw) continue;
                if (thresh >= 16u || BAYER4[dy & 3][dx & 3] < thresh) {
                    gfx.setPixel(dx, dy, true);
                }
            }
        }
    };
    blitSlot(0, static_cast<int>(vinylPrevH_), baseY + slideOff, true);
    blitSlot(static_cast<int>(vinylPrevH_), static_cast<int>(vinylCurH_),
             baseY + static_cast<int>(vinylPrevH_) + slideOff, false);
    blitSlot(static_cast<int>(vinylPrevH_) + static_cast<int>(vinylCurH_), static_cast<int>(vinylNextH_),
             baseY + static_cast<int>(vinylPrevH_) + static_cast<int>(vinylCurH_) + slideOff, true);
    return true;
}

// ============================================================================
// FW-19 Rhine RL-08 bottom acoustic curve monitor (y=46..61, baseY=54).
// Symmetric smoothed polyline + micro peak dots; silent -> lab baseline + STBY.
// ============================================================================
void AppAudio::drawAcousticCurve(GfxCanvas& gfx, int x0, int x1, int baseY, int maxAmp) {
    static constexpr int NB = 48;
    float binMag[NB];
    float binPeak[NB];
    for (int i = 0; i < NB; ++i) {
        const int b0 = (i * BANDS) / NB;
        const int b1 = ((i + 1) * BANDS) / NB;
        float acc = 0.0f, pacc = 0.0f;
        int cnt = 0;
        for (int b = b0; b < b1 && b < BANDS; ++b) { acc += specSmooth_[b]; pacc += peak_[b]; ++cnt; }
        binMag[i] = (cnt > 0) ? (acc / static_cast<float>(cnt)) : 0.0f;
        binPeak[i] = (cnt > 0) ? (pacc / static_cast<float>(cnt)) : 0.0f;
    }
    bool any = false;
    for (int i = 0; i < NB; ++i) if (binMag[i] > 2.0f || binPeak[i] > 2.0f) any = true;
    if (!any) {
        for (int x = x0; x <= x1; x += 4) {
            gfx.setPixel(x, baseY, true);
            if (x + 1 <= x1) gfx.setPixel(x + 1, baseY, true);
        }
        gfx.drawText35(x1 - 17, baseY + 2, "STBY", true, 4);
        return;
    }
    int prevTop = baseY, prevBot = baseY;
    for (int x = x0; x <= x1; ++x) {
        const float u = static_cast<float>(x - x0) / static_cast<float>(x1 - x0);
        const float fi = u * static_cast<float>(NB - 1);
        int b = static_cast<int>(lroundf(fi));
        if (b < 0) b = 0;
        if (b > NB - 1) b = NB - 1;
        int amp = static_cast<int>(lroundf(binMag[b] * static_cast<float>(maxAmp) / 255.0f));
        if (binMag[b] > 8.0f && amp < 1) amp = 1;
        if (amp > maxAmp) amp = maxAmp;
        const int top = baseY - amp;
        const int bot = baseY + amp;
        if (x == x0) {
            gfx.setPixel(x, top, true);
            gfx.setPixel(x, bot, true);
        } else {
            gfx.drawLine(x - 1, prevTop, x, top, true);
            gfx.drawLine(x - 1, prevBot, x, bot, true);
        }
        prevTop = top;
        prevBot = bot;
        int pk = static_cast<int>(lroundf(binPeak[b] * static_cast<float>(maxAmp) / 255.0f));
        if (pk > amp + 1 && pk > maxAmp) pk = maxAmp;
        if (pk > amp + 1) {
            const int py = baseY - pk;
            if ((x & 3) == 0) gfx.setPixel(x, py, true);
        }
    }
    for (int x = x0; x <= x1; x += 6) gfx.setPixel(x, baseY, true);
}


// ============================================================================
// FW-34 Rhine Acoustic Monitoring (3 views, real UDP 4214 data):
//   1/3 LYRIC WAVE (词谱监测)     28px bilingual lyric box + 16-bar Bayer spectrum
//   2/3 PRECISION REEL (精密卷盘) NAB reel + 2-line wrapped bilingual lyric window
//   3/3 ACOUSTIC DECK (声学分析台) precision laboratory meter + 20-band sliced EQ
// ============================================================================
void AppAudio::renderLoneTrail(GfxCanvas& gfx, const SensorSnapshot& snap,
                               const DeviceSettings& cfg, bool live, uint32_t nowMs) {
    const bool g4 = (cfg.grayMode != 0);
    gfx.clear(false);
    const uint8_t v = (view_ < 3) ? view_ : 0;
    // #FW-34C: single authoritative marquee tick per frame with exact viewport width
    // (1/3: x=3..249 -> 247px full-width; 2/3 fallback: x=43..249 -> 207px).
    advanceMarquee(nowMs, (v == 0) ? 247 : 207);
    const bool hasMedia = snap.mediaValid;
    const char* title = "--";
    if (hasMedia && snap.mediaTitle[0]) title = snap.mediaTitle;
    else if (hasMedia && mediaTitle_[0]) title = mediaTitle_;
    else if (live) title = "AUDIO LIVE";
    else title = "STANDBY";
    const char* artist = snap.mediaArtist[0] ? snap.mediaArtist : (hasMedia && mediaArtist_[0] ? mediaArtist_ : "");
    // ASCII top-bar title: only use title/artist when the whole string is ASCII;
    // mixed CN+digits titles fall back to MUSIC instead of showing a random "2022" fragment.
    char titleAscii[28];
    int tn = 0;
    auto isAsciiVisible = [](const char* src) {
        if (!src) return false;
        bool vis = false;
        for (const char* p = src; *p; ++p) {
            const unsigned char c = static_cast<unsigned char>(*p);
            if (c >= 0x80) return false;
            if (c > 0x20 && c < 0x7F) vis = true;
        }
        return vis;
    };
    auto appendTitleAscii = [&](const char* src) {
        if (!src) return;
        for (const char* p = src; *p && tn < 20; ++p) {
            const unsigned char c = static_cast<unsigned char>(*p);
            if (c >= 0x20 && c < 0x7F) titleAscii[tn++] = static_cast<char>(c);
        }
    };
    if (isAsciiVisible(title)) appendTitleAscii(title);
    else if (isAsciiVisible(artist)) appendTitleAscii(artist);
    else snprintf(titleAscii, sizeof(titleAscii), "MUSIC");
    if (!isAsciiVisible(title) && !isAsciiVisible(artist)) tn = static_cast<int>(strlen(titleAscii));
    while (tn > 0 && titleAscii[tn - 1] == ' ') --tn;
    titleAscii[tn] = '\0';
    if (!titleAscii[0]) snprintf(titleAscii, sizeof(titleAscii), "MUSIC");
    char timeBuf[24];
    if (hasMedia && snap.mediaDurSec > 0) {
        snprintf(timeBuf, sizeof(timeBuf), "%02u:%02u/%02u:%02u",
                 static_cast<unsigned>(snap.mediaPosSec / 60), static_cast<unsigned>(snap.mediaPosSec % 60),
                 static_cast<unsigned>(snap.mediaDurSec / 60), static_cast<unsigned>(snap.mediaDurSec % 60));
    } else {
        // FW-21: never fabricate a placeholder timecode while mediaValid is false.
        snprintf(timeBuf, sizeof(timeBuf), "--:--/--:--");
    }
    // FW-21: real media state for Rhine view 0/1/2 top bar (STANDBY when no mediaValid).
    const char* topState = hasMedia ? (snap.mediaPlaying ? "PLAYING" : "PAUSED") : "STANDBY";
    const int timeW = gfx.measureTextWidth(timeBuf, 1);

    // FW-33: track Rhine 4-view transitions for 260ms inverted Worm liquid dots
    if (wormPrevView_ == 255) {
        wormPrevView_ = v;
        wormFromView_ = v;
        wormViewStartMs_ = 0;
    } else if (v != wormPrevView_) {
        wormFromView_ = wormPrevView_;
        wormPrevView_ = v;
        wormViewStartMs_ = nowMs;
    }
    float wormProg = 1.0f;
    if (wormViewStartMs_ != 0) {
        const uint32_t el = nowMs - wormViewStartMs_;
        wormProg = (el >= 260UL) ? 1.0f : (static_cast<float>(el) / 260.0f);
    }

    auto drawTopBar = [&](const char* tag) {
        // #FW-29 Direction A3: full-width solid inverse poster header banner
        gfx.fillRect(0, 0, GfxCanvas::W, 12, true);
        gfx.drawText(5, 3, tag, 1, false);
        gfx.fillRect(50, 3, 2, 6, false);
        gfx.drawText(56, 3, "ACOUSTIC 03", 1, false);
        // #FW-33 / #FW-34: inverted black 3-dot Worm indicator centered in teal moat
        LoneTrailKit::drawWormDots(gfx, 153, 6, 3, static_cast<int>(wormFromView_), static_cast<int>(v),
                                   wormProg, 9, 1, 3, false, false);
        gfx.drawText(249 - timeW, 3, timeBuf, 1, false);
    };
    const float trackRatio = (hasMedia && snap.mediaDurSec > 0)
        ? constrain(static_cast<float>(snap.mediaPosSec) / static_cast<float>(snap.mediaDurSec), 0.0f, 1.0f)
        : 0.0f;
    auto drawLyricStrip = [&](int y0, int y1, int xL = 2, int xR = 251) {
        const int areaW = xR - xL + 1;
        if (areaW < 8) return;
        if (hasLyric_ && lyricW_ > 0 && lyricH_ > 0) {
            // FW-18 fix: 0x05 rows are packed by (width+7)/8, NOT the 512px buffer stride.
            const int fullW = static_cast<int>(lyricW_);
            const int rowBytes = (fullW + 7) / 8;
            int srcH = static_cast<int>(lyricH_);
            // Companion repeats title as line2 when SMTC artist is empty: detect identical
            // 14px halves and render a single centered line instead of duplicate text.
            if (srcH == 28) {
                bool sameHalves = true;
                for (int yy = 0; yy < 14 && sameHalves; ++yy) {
                    const uint8_t* r0 = lyricBmp_ + yy * rowBytes;
                    const uint8_t* r1 = lyricBmp_ + (yy + 14) * rowBytes;
                    for (int bx = 0; bx < rowBytes; ++bx) {
                        if (r0[bx] != r1[bx]) { sameHalves = false; break; }
                    }
                }
                if (sameHalves) srcH = 14;
            }
            const int bandH = y1 - y0;
            const int hh = constrain(srcH, 1, bandH);
            const int yStart = y0 + (bandH - hh) / 2;
            int dw, dx, srcX;
            if (fullW <= areaW) {
                dw = fullW;
                dx = xL + (areaW - dw) / 2;
                srcX = 0;
            } else {
                dw = areaW;
                dx = xL;
                srcX = constrain(static_cast<int>(lyricScroll_), 0, fullW - dw);
            }
            for (int yy = 0; yy < hh; ++yy) {
                const int dy = yStart + yy;
                if (dy < 0 || dy >= GfxCanvas::H) continue;
                const uint8_t* row = lyricBmp_ + yy * rowBytes;
                for (int xx = 0; xx < dw; ++xx) {
                    const int sx = srcX + xx;
                    if (sx >= fullW) break;
                    if (!(row[sx >> 3] & (0x80 >> (sx & 7)))) continue;
                    const int px = dx + xx;
                    if (px >= xL && px <= xR) gfx.setPixel(px, dy, true);
                }
            }
            return;
        }
        if (hasVinyl_ && vinylW_ > 0 && vinylCurH_ > 0) {
            const int bandH = y1 - y0;
            const int hh = constrain(static_cast<int>(vinylCurH_), 1, bandH);
            const int yStart = y0 + (bandH - hh) / 2;
            const int w = constrain(static_cast<int>(vinylW_), 1, areaW - 4);
            const int dx = xL + (areaW - w) / 2;
            const int srcRow0 = static_cast<int>(vinylPrevH_);
            for (int yy = 0; yy < hh; ++yy) {
                const int sy = srcRow0 + yy;
                const int dy = yStart + yy;
                if (dy < 0 || dy >= GfxCanvas::H) continue;
                const uint8_t* row = vinylBmp_ + sy * VINYL_ROW_BYTES;
                for (int xx = 0; xx < w; ++xx) {
                    if (!(row[xx >> 3] & (0x80 >> (xx & 7)))) continue;
                    const int px = dx + xx;
                    if (px >= xL && px <= xR) gfx.setPixel(px, dy, true);
                }
            }
            return;
        }
        const char* l1 = hasText_ && lyricText_[0] ? lyricText_ : title;
        const char* l2 = artist;
        const bool showL2 = (l2 && l2[0] && strcmp(l2, l1) != 0);
        const int bandH = y1 - y0;
        const int blockH = showL2 ? 23 : 10;
        int ly1 = y0 + (bandH - blockH) / 2;
        if (ly1 < y0) ly1 = y0;
        const int w1 = gfx.measureTextMix(l1);
        if (w1 <= areaW) gfx.drawTextMix(xL + (areaW - w1) / 2, ly1, l1, true);
        else gfx.drawTextMixClipped(xL, ly1, areaW, l1, true);
        if (showL2) {
            const int w2 = gfx.measureTextMix(l2);
            if (w2 <= areaW) gfx.drawTextMix(xL + (areaW - w2) / 2, ly1 + 13, l2, true);
            else gfx.drawTextMixClipped(xL, ly1 + 13, areaW, l2, true);
        }
    };

    if (v == 0) {
        // #FW-34C: full-width 247px bilingual lyric stage (left 48KHZ square removed!)
        //   y=0..11 top banner | y=12 black | y=13..40 full 247x28px bilingual lyrics
        //   y=41..42 2px BLACK MOAT | y=43..55 32-bar full-width EQ (13px max) | y=59..61 progress
        drawTopBar(topState);

        // Full-width SMTC bilingual lyrics (x=3..249 -> 247px, y=13..40 -> 28px)
        drawLyricStrip(13, 41, 3, 249);

        // Strict 2px pure-black moat across full width (y=41..42)
        gfx.fillRect(3, 41, 247, 2, false);

        // Full-width 32-bar two-layer stepped spectrum (x=3..249, hard-clamped inside y=43..55!)
        // FW-35: in 4-GRAY mode -> L1 subtle base grid, L2 smooth glowing bar bodies, L3 bright peak-hold caps!
        const int eqYTop = 43;
        const int eqYBot = 55;
        const int eqHMax = eqYBot - eqYTop + 1; // 13px max
        if (g4) {
            gfx.fillRectGray(3, eqYBot - 8, 247, 1, GfxCanvas::GRAY_1);
            gfx.fillRectGray(3, eqYBot - 4, 247, 1, GfxCanvas::GRAY_1);
            gfx.fillRectGray(3, eqYBot,     247, 1, GfxCanvas::GRAY_1);
        } else {
            LoneTrailKit::drawBayer25Rect(gfx, 3, eqYBot - 8, 247, 9, true);
        }
        for (int i = 0; i < 32; ++i) {
            const int b0 = (i * BANDS) / 32;
            const int b1 = ((i + 1) * BANDS) / 32;
            float acc = 0.0f;
            int cnt = 0;
            for (int b = b0; b < b1 && b < BANDS; ++b) { acc += specSmooth_[b]; ++cnt; }
            const float mag = (cnt > 0) ? (acc / static_cast<float>(cnt)) : 0.0f;
            int bh = static_cast<int>(lroundf((mag * static_cast<float>(eqHMax)) / 255.0f));
            if (bh > eqHMax) bh = eqHMax;
            if (bh < 2 && live) bh = 2;
            const int bx = 3 + (i * 247) / 32;
            const int bw = 6;
            if (bh > 0) {
                const int yTop = constrain(eqYBot - bh + 1, eqYTop, eqYBot);
                const int hClamped = eqYBot - yTop + 1;
                if (g4) {
                    gfx.fillRectGray(bx, yTop, bw, hClamped, GfxCanvas::GRAY_2);
                    gfx.drawHLineGray(bx, yTop, bw, GfxCanvas::GRAY_3);
                } else {
                    gfx.fillRect(bx, yTop, bw, hClamped, true);
                    if (hClamped >= 5) gfx.drawHLine(bx, yTop + 2, bw, false);
                }
            }
            const int pk = static_cast<int>(lroundf((peak_[b0] * static_cast<float>(eqHMax)) / 255.0f));
            const int py = constrain(eqYBot - pk + 1, eqYTop, eqYBot);
            if (pk > bh + 1 && py >= eqYTop && py <= eqYBot) {
                if (g4) gfx.drawHLineGray(bx, py, bw, GfxCanvas::GRAY_3);
                else    gfx.drawHLine(bx, py, bw, true);
            }
        }
        // Bottom progress rail at y=59..61 (3px black gap above, 1px black margin at y=62!)
        if (g4) gfx.drawSwissProgressBarGray(3, 59, 247, 3, trackRatio, false);
        else    LoneTrailKit::drawSwissProgressBar(gfx, 3, 59, 247, 3, trackRatio, false);
    } else if (v == 1) {
        // #FW-34 / #FW-36 2/3 PRECISION REEL (L1/L2 rings & spokes, L3 highlight & hub!)
        drawTopBar(topState);
        const int cx = 20, cy = 36, r = 15;
        const float slowAng = reelAngle_;
        if (g4) {
            gfx.drawCircleGray(cx, cy, r, GfxCanvas::GRAY_2);
            gfx.drawCircleGray(cx, cy, r - 2, GfxCanvas::GRAY_1);
        } else {
            gfx.drawCircle(cx, cy, r, true);
            gfx.drawCircle(cx, cy, r - 2, true);
        }
        for (int k = 0; k < 12; ++k) {
            const float a = slowAng + k * (6.2831853f / 12.0f);
            const int tx = cx + static_cast<int>(lroundf(cosf(a) * (r - 1)));
            const int ty = cy + static_cast<int>(lroundf(sinf(a) * (r - 1)));
            if (g4) gfx.setPixelGray(tx, ty, (k % 3 == 0) ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_1);
            else    gfx.setPixel(tx, ty, (k % 3 == 0));
        }
        for (int k = 0; k < 3; ++k) {
            const float a = slowAng + k * 2.0943951f;
            const int hx = cx + static_cast<int>(lroundf(cosf(a) * 8.0f));
            const int hy = cy + static_cast<int>(lroundf(sinf(a) * 8.0f));
            if (g4) {
                gfx.drawLineGray(cx + static_cast<int>(lroundf(cosf(a) * 4.0f)),
                                 cy + static_cast<int>(lroundf(sinf(a) * 4.0f)),
                                 cx + static_cast<int>(lroundf(cosf(a) * 12.0f)),
                                 cy + static_cast<int>(lroundf(sinf(a) * 12.0f)),
                                 (k == 0) ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_2);
                gfx.drawCircleGray(hx, hy, 2, (k == 0) ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_1);
            } else {
                gfx.drawLine(cx + static_cast<int>(lroundf(cosf(a) * 4.0f)),
                             cy + static_cast<int>(lroundf(sinf(a) * 4.0f)),
                             cx + static_cast<int>(lroundf(cosf(a) * 12.0f)),
                             cy + static_cast<int>(lroundf(sinf(a) * 12.0f)), true);
                gfx.drawCircle(hx, hy, 2, true);
            }
        }
        gfx.fillCircle(cx, cy, 3, true);
        gfx.fillCircle(cx, cy, 1, false);
        if (g4) {
            gfx.drawLineGray(34, 21, 37, 29, GfxCanvas::GRAY_2);
            gfx.fillRectGray(36, 28, 2, 2, GfxCanvas::GRAY_3);
            gfx.drawVLineGray(39, 15, 41, GfxCanvas::GRAY_1);
        } else {
            gfx.drawLine(34, 21, 37, 29, true);
            gfx.fillRect(36, 28, 2, 2, true);
            gfx.drawVLine(39, 15, 41, true);
        }
        if (!drawVinylLyricStage(gfx, 43, 14, 206, 43, nowMs)) drawLyricStrip(14, 57, 43, 249);
        LoneTrailKit::drawSwissProgressBar(gfx, 3, 59, 247, 3, trackRatio, false);
    } else {
        // View 2: 3/3 RHINE ACOUSTIC DECK (FW-36: L1 VU slots, L2 bars, L3 peaks & reel highlight!)
        static const char* const DOM_LABELS[7] = {"63HZ", "160HZ", "400HZ", "1KHZ", "2.5K", "6KHZ", "16KHZ"};
        const int domIdx = constrain((domBand_ * 7) / 20, 0, 6);
        const char* domStr = specLive_ ? DOM_LABELS[domIdx] : "STBY";
        gfx.fillRect(0, 0, GfxCanvas::W, 12, true);
        gfx.drawText(5, 3, "3/3 ACOUSTIC DECK", 1, false);
        // #FW-33 / #FW-34: inverted black 3-dot Worm indicator centered in teal moat
        LoneTrailKit::drawWormDots(gfx, 162, 6, 3, static_cast<int>(wormFromView_), static_cast<int>(v),
                                   wormProg, 9, 1, 3, false, false);
        const int fw = gfx.measureTextWidth(domStr, 1);
        gfx.drawText(248 - fw, 3, domStr, 1, false);

        // Left column x=4..98: dB marks + dual lab level meters + minimal twin-reel tape + LIVE
        if (g4) {
            gfx.drawText35Gray(16, 14, "-20", GfxCanvas::GRAY_1, 4);
            gfx.drawText35Gray(38, 14, "-6",  GfxCanvas::GRAY_1, 4);
            gfx.drawText35Gray(56, 14, "0",   GfxCanvas::GRAY_2, 4);
            gfx.drawText35Gray(76, 14, "+3",  GfxCanvas::GRAY_2, 4);
        } else {
            gfx.drawText35(16, 14, "-20", true, 4);
            gfx.drawText35(38, 14, "-6", true, 4);
            gfx.drawText35(56, 14, "0", true, 4);
            gfx.drawText35(76, 14, "+3", true, 4);
        }
        auto drawLabMeter = [&](int y, const char* label, float val, float pk) {
            gfx.drawText35(4, y + 1, label, true, 4);
            const int bx = 16, bw = 80;
            const int lit = constrain(static_cast<int>(lroundf(val * 20.0f)), 0, 20);
            for (int i = 0; i < 20; ++i) {
                const int sx = bx + i * 4;
                if (g4) {
                    if (i < lit) gfx.fillRectGray(sx, y + 1, 3, 6, (i >= 15) ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_2);
                    else         gfx.fillRectGray(sx, y + 1, 3, 6, GfxCanvas::GRAY_1);
                } else {
                    if (i < lit) gfx.fillRect(sx, y + 1, 3, 6, true);
                    else gfx.setPixel(sx + 1, y + 4, true);
                }
            }
            const int px = bx + constrain(static_cast<int>(lroundf(pk * (bw - 1))), 0, bw - 1);
            if (g4) gfx.drawVLineGray(px, y, 8, GfxCanvas::GRAY_3);
            else    gfx.drawVLine(px, y, 8, true);
        };
        drawLabMeter(21, "L", vuL_, vuPeakL_);
        drawLabMeter(33, "R", vuR_, vuPeakR_);

        // #FW-30 [修-08]: twin reels BOTH rotate clockwise at graceful ~0.8 rad/s
        const float slowReel = deckReelAngle_;
        for (int rr = 0; rr < 2; ++rr) {
            const int rcx = 14 + rr * 22, rcy = 52;
            if (g4) {
                gfx.drawCircleGray(rcx, rcy, 5, GfxCanvas::GRAY_2);
                gfx.drawCircleGray(rcx, rcy, 1, GfxCanvas::GRAY_3);
            } else {
                gfx.drawCircle(rcx, rcy, 5, true);
                gfx.drawCircle(rcx, rcy, 1, true);
            }
            for (int k = 0; k < 3; ++k) {
                const float a = slowReel + k * 2.0943951f;
                const int ex = rcx + static_cast<int>(lroundf(cosf(a) * 4.0f));
                const int ey = rcy + static_cast<int>(lroundf(sinf(a) * 4.0f));
                if (g4) gfx.drawLineGray(rcx, rcy, ex, ey, (k == 0) ? GfxCanvas::GRAY_3 : GfxCanvas::GRAY_1);
                else    gfx.drawLine(rcx, rcy, ex, ey, true);
            }
        }
        if (g4) {
            gfx.drawLineGray(19, 49, 31, 49, GfxCanvas::GRAY_1);
            gfx.drawLineGray(19, 55, 31, 55, GfxCanvas::GRAY_1);
        } else {
            gfx.drawLine(19, 49, 31, 49, true);
            gfx.drawLine(19, 55, 31, 55, true);
        }
        const int tx = 58, ty = 51;
        if (live) {
            gfx.fillRect(tx, ty + 1, 1, 3, true);
            gfx.fillRect(tx + 1, ty + 2, 1, 1, true);
            gfx.setPixel(tx + 2, ty + 2, true);
        }
        if (g4 && !live) gfx.drawText35Gray(tx + 6, ty, "STBY", GfxCanvas::GRAY_1, 4);
        else             gfx.drawText35(tx + 6, ty, live ? "LIVE" : "STBY", true, 4);

        // Swiss 1px vertical axis x=103 + 3x7 dynamic slider
        if (g4) gfx.drawVLineGray(103, 13, 49, GfxCanvas::GRAY_1);
        else    gfx.drawVLine(103, 13, 49, true);
        const float avgV = constrain((vuL_ + vuR_) * 0.5f, 0.0f, 1.0f);
        const int sliderY = 14 + static_cast<int>(lroundf((1.0f - avgV) * 34.0f));
        gfx.fillRect(102, constrain(sliderY, 13, 54), 3, 7, true);

        // Right column x=110..249: 20-band Rhine horizontal-sliced EQ + L3 peak caps
        for (int i = 0; i < 20; ++i) {
            const int b0 = (i * BANDS) / 20;
            const int b1 = ((i + 1) * BANDS) / 20;
            float acc = 0.0f;
            int cnt = 0;
            for (int b = b0; b < b1 && b < BANDS; ++b) { acc += specSmooth_[b]; ++cnt; }
            const float mag = (cnt > 0) ? (acc / static_cast<float>(cnt)) : 0.0f;
            int hPx = static_cast<int>(lroundf(mag * 37.0f / 255.0f));
            if (mag > 6.0f && hPx < 1) hPx = 1;
            if (hPx > 37) hPx = 37;
            const int bx = 110 + i * 7;
            for (int y = 52; y >= 52 - hPx + 1; y -= 3) {
                if (g4) gfx.fillRectGray(bx, y - 1, 5, 2, GfxCanvas::GRAY_2);
                else    gfx.fillRect(bx, y - 1, 5, 2, true);
            }
            const int pk = static_cast<int>(lroundf(eqPeak20_[i] * 37.0f / 255.0f));
            if (pk > 0) {
                const int py = 52 - pk;
                if (py >= 14 && py <= 52) {
                    if (g4) gfx.drawHLineGray(bx, py, 5, GfxCanvas::GRAY_3);
                    else    gfx.drawHLine(bx, py, 5, true);
                }
            }
        }
        if (g4) {
            gfx.drawText35Gray(111, 56, "63",  GfxCanvas::GRAY_1, 4);
            gfx.drawText35Gray(139, 56, "250", GfxCanvas::GRAY_1, 4);
            gfx.drawText35Gray(171, 56, "1K",  GfxCanvas::GRAY_1, 4);
            gfx.drawText35Gray(203, 56, "4K",  GfxCanvas::GRAY_1, 4);
            gfx.drawText35Gray(232, 56, "16K", GfxCanvas::GRAY_1, 4);
        } else {
            gfx.drawText35(111, 56, "63", true, 4);
            gfx.drawText35(139, 56, "250", true, 4);
            gfx.drawText35(171, 56, "1K", true, 4);
            gfx.drawText35(203, 56, "4K", true, 4);
            gfx.drawText35(232, 56, "16K", true, 4);
        }
    }
}
void AppAudio::render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    if (frameAtMs_ == 0) frameAtMs_ = nowMs;
    const float dt = constrain((nowMs - frameAtMs_) / 1000.0f, 0.0f, 0.1f);
    frameAtMs_ = nowMs;

    gfx.clear(false);
    const bool live = isHostConnected(nowMs);
    // V3.8.6: once the PC side is gone, drop the lyric layer as well - a stale
    // line used to sit on top of the "waiting" hint.
    if (!live) {
        hasLyric_ = false;
        hasText_ = false;
        hasVinyl_ = false;
        // V3.8.31: drop the true-stereo VU source with the stream so both needles fall
        rxVuL_ = 0.0f;
        rxVuR_ = 0.0f;
        hasStereoVu_ = false;
    }

    // V3.8.6: decay AND draw in the same pass. Before, the decay ran only after the
    // 1.2 s timeout while every view skipped drawing on !specLive_, so the bars froze
    // on screen instead of falling.
    // FW-19: paired with COMP-07 async DNS, allow 320ms packet jitter without bar collapse.
    const bool streamFresh = (lastSpecMs_ != 0) && ((nowMs - lastSpecMs_) < 320);
    bool anyVisible = false;
    for (int i = 0; i < BANDS; ++i) {
        if (!streamFresh && spectrum_[i] > 0) {
            spectrum_[i] = static_cast<uint8_t>((spectrum_[i] * 7u) / 8u);
        }
        const float v = static_cast<float>(spectrum_[i]);
        // FW-19/FW-26: dt-normalized first-order damped rise/fall smoothing (33ms baseline equivalent).
        const float baseCoef = (v > specSmooth_[i]) ? 0.50f : 0.20f;
        const float coef = (dt > 0.0f) ? (1.0f - powf(1.0f - baseCoef, dt / 0.033f)) : 0.0f;
        specSmooth_[i] += (v - specSmooth_[i]) * coef;
        if (v >= peak_[i]) peak_[i] = v;
        else peak_[i] -= 240.0f * dt;
        if (peak_[i] < 0.0f) peak_[i] = 0.0f;

        if (spectrum_[i] > 0 || peak_[i] > 0.5f) anyVisible = true;
    }
    specLive_ = anyVisible;   // keep painting until the last bar and cap are gone

    // Update 80s Car-Deck L/R VU meters, 20-band peaks, dominant band & tape reel spin
    float tgtL = 0.0f, tgtR = 0.0f;
    if (hasStereoVu_) {
        // Real per-channel levels from the PC (post-A-weighting-free RMS -> shared AGC)
        tgtL = streamFresh ? rxVuL_ : 0.0f;
        tgtR = streamFresh ? rxVuR_ : 0.0f;
    } else {
        // Legacy fallback: fake L/R from the low / high halves of the mono spectrum
        float sumL = 0.0f, sumR = 0.0f;
        for (int i = 0; i < 64; ++i) sumL += spectrum_[i];
        for (int i = 40; i < 128; ++i) sumR += spectrum_[i];
        tgtL = constrain((sumL / (64.0f * 155.0f)), 0.0f, 1.0f);
        tgtR = constrain((sumR / (88.0f * 135.0f)), 0.0f, 1.0f);
    }
    // FW-26: dt-normalized L/R VU needle attack/release (matches legacy 33ms pace at 60 FPS).
    const float vuAtk = (dt > 0.0f) ? (1.0f - powf(1.0f - 0.55f, dt / 0.033f)) : 0.0f;
    const float vuRel = (dt > 0.0f) ? (1.0f - powf(1.0f - 0.22f, dt / 0.033f)) : 0.0f;
    vuL_ += (tgtL - vuL_) * ((tgtL > vuL_) ? vuAtk : vuRel);
    vuR_ += (tgtR - vuR_) * ((tgtR > vuR_) ? vuAtk : vuRel);
    if (vuL_ >= vuPeakL_) vuPeakL_ = vuL_; else vuPeakL_ = fmaxf(0.0f, vuPeakL_ - 0.45f * dt);
    if (vuR_ >= vuPeakR_) vuPeakR_ = vuR_; else vuPeakR_ = fmaxf(0.0f, vuPeakR_ - 0.45f * dt);

    float bestMag = 0.0f;
    for (int i = 0; i < 20; ++i) {
        const int b0 = (i * BANDS) / 20;
        const int b1 = ((i + 1) * BANDS) / 20;
        float acc = 0.0f; int cnt = 0;
        for (int b = b0; b < b1 && b < BANDS; ++b) { acc += specSmooth_[b]; cnt++; }
        const float mag = (cnt > 0) ? (acc / static_cast<float>(cnt)) : 0.0f;
        if (mag >= eqPeak20_[i]) eqPeak20_[i] = mag;
        else eqPeak20_[i] = fmaxf(0.0f, eqPeak20_[i] - 210.0f * dt);
        if (mag > bestMag) {
            bestMag = mag;
            domBand_ = static_cast<uint8_t>(i);
        }
    }
    if (specLive_) {
        tapeAngle_ += dt * (2.4f + (vuL_ + vuR_) * 4.5f);
        if (tapeAngle_ > 6.283185f) tapeAngle_ -= 6.283185f;
    }

    // V3.8.24 Vinyl turntable smooth spin & pivoting tonearm interpolation
    const bool vinylSpinning = snap.mediaValid ? snap.mediaPlaying : specLive_;
    if (vinylSpinning) {
        vinylAngle_ += dt * 1.45f; // smooth ~14 RPM visual rotation
        if (vinylAngle_ > 6.283185f) vinylAngle_ -= 6.283185f;
        reelAngle_ += dt * 0.65f;
        while (reelAngle_ >= 6.2831853f) reelAngle_ -= 6.2831853f;
        deckReelAngle_ += dt * 0.80f;
        while (deckReelAngle_ >= 6.2831853f) deckReelAngle_ -= 6.2831853f;
    }
    const float armTarget = vinylSpinning ? 1.0f : 0.0f;
    tonearmLerp_ += (armTarget - tonearmLerp_) * constrain(dt * 8.0f, 0.0f, 1.0f);

    // FW-34 view routing: both Rhine and M3E now use 3 views (0..2).
    if (view_ >= 3) view_ = 0;
    if (cfg.uiTheme == 1) {
        renderLoneTrail(gfx, snap, cfg, live, nowMs);
    } else {
        switch (view_) {
            case 1:  renderM3eView1(gfx, snap, cfg, live, nowMs); break;
            case 2:  renderM3eView2(gfx, snap, cfg, live, nowMs); break;
            default: renderM3eView0(gfx, snap, cfg, live, nowMs); break;
        }
    }
    // FW-19 180ms lightweight Bayer dot-matrix reveal on audio sub-view switch.
    if (viewSwitchMs_ != 0) {
        const uint32_t el = nowMs - viewSwitchMs_;
        if (el >= 180UL) {
            viewSwitchMs_ = 0;
        } else {
            static const uint8_t BAYER_T[4][4] = {
                { 0,  8,  2, 10},
                {12,  4, 14,  6},
                { 3, 11,  1,  9},
                {15,  7, 13,  5}
            };
            if (gfx.grayEnabled()) {
                const int keepLv = (el < 60UL) ? 1 : ((el < 120UL) ? 2 : 3);
                for (int y = 0; y < GfxCanvas::H; ++y) {
                    for (int x = 0; x < GfxCanvas::W; ++x) {
                        const uint8_t lv = gfx.getPixelGray(x, y);
                        if (lv > keepLv) gfx.setPixelGray(x, y, static_cast<uint8_t>(keepLv));
                    }
                }
            } else {
                const int thresh = static_cast<int>((el * 17UL) / 180UL);
                for (int y = 0; y < GfxCanvas::H; ++y) {
                    for (int x = 0; x < GfxCanvas::W; ++x) {
                        if (!gfx.getPixel(x, y)) continue;
                        if (BAYER_T[y & 3][x & 3] >= thresh) gfx.setPixel(x, y, false);
                    }
                }
            }
        }
    }
}

// ============================================================================
// FW-07 M3E 3-view renderers (pure 1-bit, 253x63, aligned to #UI-05 frames 06-08)
// ============================================================================
static void audioFmtTime(uint16_t sec, char* out, size_t cap) {
    snprintf(out, cap, "%02u:%02u", static_cast<unsigned>(sec / 60u), static_cast<unsigned>(sec % 60u));
}

void AppAudio::renderM3eView0(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, bool live, uint32_t nowMs) {
    const bool zh = (cfg.language == 1);
    // Header: [LIVE] filled capsule + title + right outlined (03:42 / 04:58)
    const int pillW = M3eKit::drawPillText(gfx, 4, 2, 14, live ? "LIVE" : "VU", live, true, 5);
    char timeTxt[24];
    if (snap.mediaValid) {
        char p[8], d[8];
        audioFmtTime(snap.mediaPosSec, p, sizeof(p));
        audioFmtTime(snap.mediaDurSec, d, sizeof(d));
        snprintf(timeTxt, sizeof(timeTxt), "(%s/%s)", p, d);
    } else {
        snprintf(timeTxt, sizeof(timeTxt), live ? "(UDP 4214)" : "(STANDBY)");
    }
    const int ttw = gfx.measureTextWidth(timeTxt, 1);
    const int tpw = ttw + 12;
    const int tpx = 248 - tpw;
    M3eKit::drawSquircleOutlined(gfx, tpx, 2, tpw, 14, 7, true, false);
    gfx.drawText(tpx + 6, 5, timeTxt, 1, true);
    const char* title = (snap.mediaValid && snap.mediaTitle[0]) ? snap.mediaTitle
                      : ((hasText_ && lyricText_[0]) ? lyricText_
                      : (live ? (zh ? "音频监测" : "AUDIO MONITOR") : (zh ? "等待桌面音频" : "AUDIO STANDBY")));
    gfx.drawTextMixClipped(pillW + 10, 4, tpx - (pillW + 12), title, true);

    // FW-19: native 1:1 lyric rendering inside y=16..43 (28px); no 28->20 squash.
    advanceMarquee(nowMs, 240);
    constexpr int bandTop = 16;
    constexpr int bandH = 28;
    if (hasLyric_ && lyricW_ > 0 && lyricH_ > 0) {
        const int fullW = static_cast<int>(lyricW_);
        const int rowBytes = (fullW + 7) / 8;
        const int srcH = static_cast<int>(lyricH_);
        const int hh = (srcH > bandH) ? bandH : srcH;
        const int sy0 = (srcH > bandH) ? ((srcH - bandH) / 2) : 0;
        const int yStart = bandTop + (bandH - hh) / 2;
        const int off = (fullW <= W) ? ((W - fullW) / 2) : -lyricScroll_;
        for (int yy = 0; yy < hh; ++yy) {
            const int dy = yStart + yy;
            if (dy < bandTop || dy >= bandTop + bandH) continue;
            const uint8_t* row = lyricBmp_ + (sy0 + yy) * rowBytes;
            for (int xx = 0; xx < fullW; ++xx) {
                const int dx = off + xx;
                if (dx < 0 || dx >= W) continue;
                if (row[xx >> 3] & (0x80u >> (xx & 7))) gfx.setPixel(dx, dy, true);
            }
        }
    } else {
        char l1[64], l2[64];
        if (snap.mediaValid) {
            snprintf(l1, sizeof(l1), "%.63s", snap.mediaTitle[0] ? snap.mediaTitle : "--");
            snprintf(l2, sizeof(l2), "%.63s", snap.mediaArtist[0] ? snap.mediaArtist : (live ? "--" : "--"));
        } else if (hasText_ && lyricText_[0]) {
            snprintf(l1, sizeof(l1), "%.63s", lyricText_);
            snprintf(l2, sizeof(l2), "%s", live ? (zh ? "实时歌词" : "LIVE LYRIC") : "UDP 4214 - SMTC");
        } else {
            snprintf(l1, sizeof(l1), "%s", live ? (zh ? "音频监测" : "AUDIO MONITOR") : (zh ? "等待桌面音频" : "AUDIO STANDBY"));
            snprintf(l2, sizeof(l2), "%s", "UDP 4214 - SMTC");
        }
        int w1 = gfx.measureTextMix(l1);
        int w2 = gfx.measureTextMix(l2);
        if (w1 <= 241) gfx.drawTextMix((W - w1) / 2, 17, l1, true);
        else gfx.drawTextMixEllipsis(6, 17, 241, l1, true);
        if (w2 <= 241) gfx.drawTextMix((W - w2) / 2, 29, l2, true);
        else gfx.drawTextMixEllipsis(6, 29, 241, l2, true);
    }

    // #FW-38B Snowflake-style full-height L1 rounded slot spectrum + L2/L3 rounded bar + detached L3 peak cap!
    constexpr int NB = 48;
    constexpr int specBaseY = 60;
    constexpr int maxH = 16;
    const bool g4 = gfx.grayEnabled();
    for (int i = 0; i < NB; ++i) {
        const int b0 = (i * BANDS) / NB;
        const int b1 = ((i + 1) * BANDS) / NB;
        float acc = 0.0f; int cnt = 0;
        for (int b = b0; b < b1 && b < BANDS; ++b) { acc += specSmooth_[b]; cnt++; }
        const int mag = (cnt > 0) ? static_cast<int>(lroundf(acc / static_cast<float>(cnt))) : 0;
        int bh = (mag * maxH) / 255;
        if (mag > 10 && bh < 1) bh = 1;
        if (bh > maxH) bh = maxH;
        const int x = 6 + i * 5;
        if (g4) {
            const int slotTop = specBaseY - maxH + 1;
            gfx.fillRoundRectGray(x, slotTop, 4, maxH, 1, GfxCanvas::GRAY_1);
            if (bh > 0) {
                const int yTop = specBaseY - bh + 1;
                if (bh >= 3) {
                    gfx.fillRoundRectGray(x, yTop, 4, bh, 1, GfxCanvas::GRAY_2);
                    gfx.fillRoundRectGray(x, yTop, 4, 2, 1, GfxCanvas::GRAY_3);
                } else {
                    gfx.fillRectGray(x, yTop, 4, bh, GfxCanvas::GRAY_3);
                }
            }
            const int pk = (static_cast<int>(lroundf(peak_[b0])) * maxH) / 255;
            const int pkY = specBaseY - pk + 1;
            if (pk > bh + 1 && pkY >= slotTop && pkY + 1 <= specBaseY) {
                gfx.fillRoundRectGray(x, pkY, 4, 2, 1, GfxCanvas::GRAY_3);
            }
        } else if (bh > 0) {
            gfx.fillRect(x, specBaseY - bh + 1, 4, bh, true);
        } else {
            gfx.setPixel(x + 1, specBaseY, true);
        }
    }
}

void AppAudio::renderM3eView1(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, bool live, uint32_t nowMs) {
    const bool zh = (cfg.language == 1);
    const bool spinning = snap.mediaValid ? snap.mediaPlaying : specLive_;
    // Header
    const int pillW = M3eKit::drawPillText(gfx, 4, 2, 14, live ? "LIVE" : "VU", live, true, 5);
    char timeTxt[24];
    if (snap.mediaValid) {
        char p[8], d[8];
        audioFmtTime(snap.mediaPosSec, p, sizeof(p));
        audioFmtTime(snap.mediaDurSec, d, sizeof(d));
        snprintf(timeTxt, sizeof(timeTxt), "(%s/%s)", p, d);
    } else {
        snprintf(timeTxt, sizeof(timeTxt), live ? "(UDP 4214)" : "(STANDBY)");
    }
    const int ttw = gfx.measureTextWidth(timeTxt, 1);
    const int tpw = ttw + 12;
    const int tpx = 248 - tpw;
    M3eKit::drawSquircleOutlined(gfx, tpx, 2, tpw, 14, 7, true, false);
    gfx.drawText(tpx + 6, 5, timeTxt, 1, true);
    const char* title = (snap.mediaValid && snap.mediaTitle[0]) ? snap.mediaTitle
                      : (zh ? "舒展黑胶" : "VINYL");
    gfx.drawTextMixClipped(pillW + 10, 4, tpx - (pillW + 12), title, true);

    // Ø42 sprawling vinyl at left (R=21, cx=28, cy=39) — #FW-38A: true 4-level L1 disc + L2 grooves + L3 hub!
    const bool g4 = gfx.grayEnabled();
    const int cx = 28, cy = 39;
    const float R = 21.0f;
    if (g4) {
        for (int dy = -21; dy <= 21; ++dy) {
            for (int dx = -21; dx <= 21; ++dx) {
                if (dx * dx + dy * dy <= 441) gfx.setPixelGray(cx + dx, cy + dy, GfxCanvas::GRAY_1);
            }
        }
        gfx.drawCircleGray(cx, cy, 21, GfxCanvas::GRAY_2);
        gfx.drawCircleGray(cx, cy, 17, GfxCanvas::GRAY_2);
        gfx.drawCircleGray(cx, cy, 13, GfxCanvas::GRAY_2);
        // Rotating specular glint arcs
        for (int k = 0; k < 2; ++k) {
            const float a0 = vinylAngle_ + k * 3.1415926f;
            for (int d = 0; d < 18; ++d) {
                const float a = a0 + d * 0.032f;
                gfx.setPixelGray(cx + static_cast<int>(lroundf(cosf(a) * 15.0f)),
                                 cy + static_cast<int>(lroundf(sinf(a) * 15.0f)), GfxCanvas::GRAY_3);
            }
        }
        for (int dy = -6; dy <= 6; ++dy) {
            for (int dx = -6; dx <= 6; ++dx) {
                if (dx * dx + dy * dy <= 36) gfx.setPixelGray(cx + dx, cy + dy, GfxCanvas::GRAY_3);
            }
        }
        M3eKit::drawCircleFill(gfx, cx, cy, 1.8f, false);
        const float armA = 2.35f - tonearmLerp_ * 0.28f;
        const int ax = cx + 22 + static_cast<int>(lroundf(cosf(armA) * 22.0f));
        const int ay = cy - 22 + static_cast<int>(lroundf(sinf(armA) * 22.0f));
        gfx.drawLineGray(cx + 22, cy - 23, ax, ay, GfxCanvas::GRAY_3);
        M3eKit::drawCircleFill(gfx, cx + 22, cy - 23, 2.4f, true);
        M3eKit::drawCircleFill(gfx, ax, ay, 1.6f, true);
    } else {
        M3eKit::drawCircleFill(gfx, cx, cy, R + 1.6f, false);
        M3eKit::drawCircleFill(gfx, cx, cy, R, true);
        gfx.drawCircle(cx, cy, 19, false);
        gfx.drawCircle(cx, cy, 16, false);
        gfx.drawCircle(cx, cy, 13, false);
        for (int k = 0; k < 4; ++k) {
            const float a0 = vinylAngle_ + k * 1.5707963f;
            for (int s = 0; s < 4; ++s) {
                const float rr = 11.5f + s * 2.0f;
                for (int d = 0; d < 26; d += 2) {
                    const float a = a0 + d * 0.02f;
                    gfx.setPixel(cx + static_cast<int>(lroundf(cosf(a) * rr)),
                                 cy + static_cast<int>(lroundf(sinf(a) * rr)),
                                 (s & 1) == 0);
                }
            }
        }
        M3eKit::drawCircleFill(gfx, cx, cy, 7.0f, true);
        gfx.drawCircle(cx, cy, 7, true);
        M3eKit::drawCircleFill(gfx, cx, cy, 1.8f, false);
        const float armA = 2.35f - tonearmLerp_ * 0.28f;
        const int ax = cx + 22 + static_cast<int>(lroundf(cosf(armA) * 22.0f));
        const int ay = cy - 22 + static_cast<int>(lroundf(sinf(armA) * 22.0f));
        gfx.drawLine(cx + 22, cy - 23, ax, ay, true);
        M3eKit::drawCircleFill(gfx, cx + 22, cy - 23, 2.4f, true);
        M3eKit::drawCircleFill(gfx, ax, ay, 1.6f, true);
    }

    // FW-19 shared 3-slot lyric stage (true 4-level gray in 4-GRAY, Bayer in 1-bit)
    if (drawVinylLyricStage(gfx, 58, 16, 190, 47, nowMs)) return;

    // #FW-38B Snowflake ThreeDotsAnimation: during instrumental interlude / no active lyric line,
    // render 3 elegant breathing dots cycling L1 -> L2 -> L3 -> L1 in the center of the right lyric stage!
    if (g4 && !hasText_ && !hasLyric_) {
        const char* trk = (snap.mediaValid && snap.mediaTitle[0]) ? snap.mediaTitle
                        : (live ? (zh ? "纯音乐 · 间奏" : "INSTRUMENTAL") : (zh ? "等待桌面音频" : "AUDIO STANDBY"));
        const int tw = gfx.measureTextMix(trk);
        if (tw <= 182) gfx.drawTextMixGray(62 + (182 - tw) / 2, 22, trk, GfxCanvas::GRAY_2);
        else           gfx.drawTextMixEllipsisGray(62, 22, 182, trk, GfxCanvas::GRAY_2);
        const float phase = fmodf(static_cast<float>(nowMs) * 0.0024f, 3.0f);
        const int cxDots = 153;
        const int cyDots = 43;
        for (int i = 0; i < 3; ++i) {
            float d = fabsf(phase - static_cast<float>(i));
            if (d > 1.5f) d = 3.0f - d;
            const uint8_t lv = (d < 0.45f) ? GfxCanvas::GRAY_3
                             : ((d < 0.95f) ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_1);
            const int rDot = (d < 0.45f) ? 3 : 2;
            gfx.fillRoundRectGray(cxDots + (i - 1) * 14 - rDot, cyDots - rDot, rDot * 2 + 1, rDot * 2 + 1, rDot, lv);
        }
        M3eKit::drawText35RightHalo(gfx, "OK:NEXT VIEW", 247, 58, true, 4);
        return;
    }
    // Right 3-slot lyrics: prev line, current inverse capsule, next line
    char l0[64], l1[64], l2[64];
    if (snap.mediaValid) {
        snprintf(l0, sizeof(l0), "%.63s", snap.mediaArtist[0] ? snap.mediaArtist : "PC SMTC");
        snprintf(l1, sizeof(l1), "%.63s", snap.mediaTitle[0] ? snap.mediaTitle : "--");
        snprintf(l2, sizeof(l2), "%.63s", snap.mediaSource[0] ? snap.mediaSource : "PC SMTC");
    } else if (hasText_ && lyricText_[0]) {
        snprintf(l0, sizeof(l0), "%s", zh ? "实时歌词" : "LIVE LYRIC");
        snprintf(l1, sizeof(l1), "%.63s", lyricText_);
        snprintf(l2, sizeof(l2), "%s", spinning ? (zh ? "播放中" : "PLAYING") : (zh ? "已暂停" : "PAUSED"));
    } else {
        snprintf(l0, sizeof(l0), "%s", "UDP 4214 - SMTC");
        snprintf(l1, sizeof(l1), "%s", live ? (zh ? "音频监测" : "AUDIO") : (zh ? "等待桌面音频" : "AUDIO STANDBY"));
        snprintf(l2, sizeof(l2), "%s", spinning ? (zh ? "播放中" : "PLAYING") : (zh ? "已暂停" : "PAUSED"));
    }
    {
        int w0 = gfx.measureTextMix(l0);
        if (w0 <= 186) gfx.drawTextMix(64 + (186 - w0) / 2, 18, l0, true);
        else gfx.drawTextMixClipped(64, 18, 186, l0, true);
        // current line inverse capsule (x=62..248, y=30..46, h=16)
        M3eKit::drawPillFilled(gfx, 64, 30, 184, 16, true, true);
        int w1 = gfx.measureTextMix(l1);
        if (w1 <= 176) gfx.drawTextMix(64 + (184 - w1) / 2, 33, l1, false); // #FW-38A: true centered fix!
        else           gfx.drawTextMixEllipsis(68, 33, 176, l1, false);
        // next line
        int w2 = gfx.measureTextMix(l2);
        if (w2 <= 186) gfx.drawTextMix(64 + (186 - w2) / 2, 49, l2, true);
        else gfx.drawTextMixClipped(64, 49, 186, l2, true);
    }
    M3eKit::drawText35RightHalo(gfx, "OK:NEXT VIEW", 247, 58, true, 4);
}

void AppAudio::renderM3eView2(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, bool live, uint32_t nowMs) {
    // FW-19: restore上一代 high-fidelity classic car deck (DECK/VU dB scale/20-band sliced EQ/
    // slanted dominant frequency/chamfered twin-reel cassette/AMP-TONE signal chain).
    renderRetroCarDeck(gfx, snap, cfg, live, nowMs);
}

// ============================================================================
// FW-07 M3E per-view spatial ignition zones (253x63 exact, matching new renders)
// ============================================================================
uint8_t AppAudio::getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                               WakeZone* outZones, uint8_t maxZones) const {
    (void)snap;
    (void)cfg;
    if (outZones == nullptr || maxZones == 0) return 0;
    uint8_t n = 0;
    auto add = [&](int x, int y, int w, int h, uint8_t startPct, uint8_t lockPct,
                   uint8_t flags, uint8_t group) {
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
        outZones[n].startPct = startPct;
        outZones[n].lockPct = lockPct;
        outZones[n].flags = flags;
        outZones[n].group = group;
        ++n;
    };
    const uint8_t v = (cfg.uiTheme == 1) ? ((view_ < 4) ? view_ : 0) : ((view_ < 3) ? view_ : 0);
    if (cfg.uiTheme == 1) {
        if (v == 0) {
            add(4, 1, 156, 12, 5, 24, WZ_FAST, 0);                  // LIVE + title
            add(163, 1, 86, 12, 10, 32, WZ_NO_JITTER, 0);           // time box
            add(4, 14, 245, 30, 16, 46, 0, 1);                      // native 1:1 lyric window
            add(4, 46, 245, 16, 44, 78, 0, 2);                      // bottom acoustic curve monitor
            return n;
        }
        if (v == 1) {
            add(4, 1, 156, 12, 5, 24, WZ_FAST, 0);                  // LIVE + title
            add(163, 1, 86, 12, 10, 32, WZ_NO_JITTER, 0);           // time box
            add(52, 13, 149, 23, 16, 44, 0, 1);                     // lyric zone
            add(4, 37, 245, 20, 34, 74, 0, 2);                      // pulsar ridge 3-layer
            add(4, 60, 246, 3, 78, 98, WZ_STUBBORN | WZ_NO_JITTER, 2); // progress
            return n;
        }
        if (v == 2) {
            add(4, 1, 156, 12, 5, 24, WZ_FAST, 0);                  // header
            add(163, 1, 86, 12, 10, 32, WZ_NO_JITTER, 0);           // time box
            add(6, 16, 30, 44, 20, 52, 0, 1);                       // mini reel + axis
            add(42, 15, 207, 47, 34, 82, 0, 2);                     // 0x08 3-slot stage
            return n;
        }
        // v == 3 ACOUSTIC DECK
        add(4, 1, 170, 11, 5, 24, WZ_FAST, 0);                      // ACOUSTIC DECK + freq
        add(180, 1, 69, 11, 10, 32, WZ_NO_JITTER, 0);               // node chain
        add(4, 13, 95, 48, 16, 46, 0, 1);                           // L/R meters + tape
        add(101, 13, 6, 49, 24, 54, WZ_NO_JITTER, 1);               // Swiss axis + slider
        add(110, 14, 140, 47, 32, 78, 0, 2);                        // 20-band EQ + peaks
        return n;
    }
    if (v == 0) {
        add(4, 2, 150, 14, 5, 26, WZ_FAST, 0);        // LIVE pill + title
        add(170, 2, 78, 14, 10, 34, WZ_NO_JITTER, 0); // time outlined pill
        add(6, 16, 241, 28, 14, 46, 0, 1);            // native 1:1 lyric window
        add(6, 45, 60, 17, 28, 66, 0, 2);             // spectrum left
        add(66, 45, 120, 17, 24, 60, 0, 2);           // spectrum centre
        add(186, 45, 60, 17, 30, 70, 0, 2);           // spectrum right
        return n;
    }
    if (v == 1) {
        add(4, 2, 150, 14, 5, 24, WZ_FAST, 0);        // header
        add(170, 2, 78, 14, 10, 32, WZ_NO_JITTER, 0);
        add(20, 31, 16, 16, 12, 34, 0, 1);            // vinyl label centre
        add(7, 18, 21, 21, 18, 40, 0, 1);             // disc UL
        add(28, 18, 21, 21, 22, 46, 0, 1);            // disc UR
        add(28, 39, 21, 21, 26, 52, 0, 1);            // disc LR
        add(7, 39, 21, 21, 30, 56, 0, 1);             // disc LL
        add(44, 16, 16, 30, 32, 62, 0, 2);            // tonearm
        add(58, 16, 190, 12, 38, 70, 0, 3);           // prev faded lyric
        add(58, 27, 190, 20, 22, 56, 0, 3);           // active solid lyric
        add(58, 46, 190, 16, 42, 78, 0, 3);           // next faded lyric
        return n;
    }
    add(4, 2, 150, 14, 5, 24, WZ_FAST, 0);            // header
    add(170, 2, 78, 14, 10, 32, WZ_NO_JITTER, 0);
    add(4, 1, 246, 17, 12, 40, WZ_FAST, 0);           // DECK badge + dB-scale VU meters
    add(4, 20, 166, 40, 28, 66, 0, 1);                // 20-band sliced VFD graphic EQ
    add(176, 20, 75, 19, 38, 74, 0, 2);               // slanted dominant frequency + EQ ON
    add(176, 39, 75, 17, 46, 82, 0, 3);               // chamfered cassette twin reels
    add(175, 57, 78, 6, 76, 96, WZ_STUBBORN | WZ_NO_JITTER, 3); // AMP/TONE signal path
    return n;
}
