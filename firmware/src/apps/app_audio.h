#pragma once
#include <Arduino.h>
#include <WiFiUdp.h>
#include "apps/app_base.h"
#include "ui/vfd_tube_fx.h"

// ============================================================================
// V3.8 AppAudio — desktop audio visualizer + scrolling lyrics page.
//
// Dedicated UDP port 4214 (independent from 4210 PC-monitor / 4211 N100 offload),
// same framing as AppPcMon so one sender library fits both:
//   [0]=0xAA [1]=0x55 [2]=type [3]=lenL [4]=lenH [5..]payload [5+len]=crc8
// Types:
//   0x02 SPECTRUM    : 32/128 bytes, 0..255 magnitude per log-spaced band
//                       (+ optional 2-byte true stereo [vuL, vuR] when len >= 130)
//   0x03 LYRICS      : ASCII/UTF-8 text (<=96 B) — lightweight fallback
//   0x05 LYRIC_BITMAP: [0]flags(bit0 title, bit1 clear) [1]scrollPxPerSec
//                      [2..3]=widthPx LE [4]=heightPx(<=32) [5..]=1-bit rows, MSB-left
//   0x07 MEDIA_META  : [0]flags(bit0 playing, bit1 clear) [1..2]posSec [3..4]durSec
//                      [5..6]replyPort [7]titleLen [8]artistLen + UTF-8 title + artist
//   0x08 LYRIC_VINYL : [0]flags(bit0 slideAnim, bit1 clear, bit2 banner) [1]widthPx(<=192)
//                      [2]prevH(<=12) [3]curH(<=36) [4]nextH(<=12) [5..6]rleLen LE + PackBits RLE
//   0x22 MEDIA_CTRL  : (VFD->PC on replyPort) [0]cmd(1=PLAY/PAUSE,2=PREV,3=NEXT) [1]seq
// ============================================================================
class AppAudio : public AppBase {
public:
    static constexpr uint16_t UDP_PORT = 4214;
    static constexpr uint8_t  CMD_PLAY_PAUSE = 1;
    static constexpr uint8_t  CMD_PREV       = 2;
    static constexpr uint8_t  CMD_NEXT       = 3;
    static constexpr int LYR_MAX_W = 640;
    static constexpr int LYR_MAX_H = 32;
    static constexpr int LYR_ROW_BYTES = LYR_MAX_W / 8;
    static constexpr int VINYL_MAX_W = 192;
    static constexpr int VINYL_ROW_BYTES = VINYL_MAX_W / 8;
    static constexpr int VINYL_MAX_TOTAL_H = 60;
    static constexpr int VINYL_BUF_BYTES = VINYL_ROW_BYTES * VINYL_MAX_TOTAL_H;

    AppId id() const override { return AppId::AUDIO; }
    uint32_t targetFrameMs() const override { return 16; }   // FW-26: 60 FPS

    void beginNetwork();
    void pollPackets(uint32_t nowMs);
    void drainPackets();

    // Backward compatibility: AppPcMon relays 0x02/0x03/0x05 received on UDP 4210,
    // so the legacy pc_monitor_sender.py also drives this page without a second port.
    void injectPacket(uint8_t type, const uint8_t* payload, uint16_t len, uint32_t nowMs) {
        handlePacket(type, payload, len, nowMs);
    }

    void onEnter(const SensorSnapshot& snap, const DeviceSettings& cfg) override;
    void onExit() override {}
    bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) override;
    void render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) override;

    // V3.8.30-R2: per-view spatial ignition zones (vinyl 13 / car-deck 17 / lyric+spectrum 7)
    uint8_t getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                         WakeZone* outZones, uint8_t maxZones) const override;

    bool isHostConnected(uint32_t nowMs) const { return lastPktMs_ != 0 && (nowMs - lastPktMs_) < 3000; }
    uint8_t view() const { return view_; }

    // V3.8.21 Bidirectional PC Media Control (Minus-One Card 3 <-> smtc_lyrics.py)
    void syncMediaTo(SensorSnapshot& snap, uint32_t nowMs);
    bool sendMediaCmd(uint8_t cmd);
    bool hasMediaPeer(uint32_t nowMs) const {
        return !mediaDemo_ && mediaReplyPort_ >= 1024 && mediaPeerIp_ != IPAddress(0, 0, 0, 0) &&
               mediaLastRxMs_ != 0 && (nowMs - mediaLastRxMs_) < 20000UL;
    }
    void injectDemoMedia(const char* title, const char* artist, bool playing,
                         uint16_t posSec, uint16_t durSec, uint32_t nowMs);

private:
    static uint8_t crc8(const uint8_t* data, size_t len);
    void handlePacket(uint8_t type, const uint8_t* payload, uint16_t len, uint32_t nowMs, bool fromUdp = false);

    void renderLyricsPlusSpectrum(GfxCanvas& gfx, bool live, uint32_t nowMs);
    void renderVinylLyrics(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, bool live, uint32_t nowMs);
    void renderRetroCarDeck(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, bool live, uint32_t nowMs);
// FW-20 Rhine 4-view renderer (1/4 LYRIC WAVE / 2/4 RIDGE WAVE / 3/4 VINYL TRACK / 4/4 ACOUSTIC DECK)
    void renderLoneTrail(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, bool live, uint32_t nowMs);
    // FW-19 dual-theme audio renderers (M3E 3 views / Rhine 4 views)
    void renderM3eView0(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, bool live, uint32_t nowMs);
    void renderM3eView1(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, bool live, uint32_t nowMs);
    void renderM3eView2(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, bool live, uint32_t nowMs);
    bool drawVinylLyricStage(GfxCanvas& gfx, int vx, int vy, int vw, int vh, uint32_t nowMs);
    void drawAcousticCurve(GfxCanvas& gfx, int x0, int x1, int baseY, int maxAmp);
    void drawVinylDisc(GfxCanvas& gfx, int cx, int cy, bool spinning, const SensorSnapshot& snap);
    void drawSpectrum(GfxCanvas& gfx, int yTop, int h, uint32_t nowMs);
    void drawLyricStrip(GfxCanvas& gfx, int yTop, int h);
    void advanceMarquee(uint32_t nowMs, int availW);
    static bool decodePackBits(const uint8_t* src, uint16_t srcLen, uint8_t* dst, uint16_t dstLen);

    WiFiUDP udp_;
    bool udpStarted_ = false;
    uint8_t udpBuf_[2200]{};
    uint32_t lastPktMs_ = 0;      // any packet (lyrics keep the page 'live')
    uint32_t lastSpecMs_ = 0;     // 0x02 only: drives the bar decay

    // Spectrum state: V3.8.1 uses 128 log-spaced bands (2 px each on a 256 px row).
    // A legacy 32-byte 0x02 packet is still accepted and upsampled 4x.
    static constexpr int BANDS = 128;
    uint8_t spectrum_[BANDS]{};
    float peak_[BANDS]{};
    float specSmooth_[BANDS]{};   // FW-19: first-order rise/fall damped spectrum for smooth widgets
    uint8_t view_ = 0;
    uint32_t viewSwitchMs_ = 0;   // FW-19: 180ms dot-matrix reveal when cycling audio sub-views
    // FW-33: 60FPS Worm liquid indicator state for Rhine 4-view top banner
    uint8_t  wormPrevView_ = 255;
    uint8_t  wormFromView_ = 0;
    uint32_t wormViewStartMs_ = 0;

    // Pre-rasterized lyric strip (static buffer, zero heap)
    uint8_t lyricBmp_[LYR_MAX_H * LYR_ROW_BYTES]{};
    uint16_t lyricW_ = 0;
    uint8_t lyricH_ = 0;
    uint8_t lyricFlags_ = 0;
    uint8_t scrollPps_ = 0;
    int16_t lyricScroll_ = 0;
    float lyricScrollF_ = 0.0f;
    uint8_t marqueePhase_ = 0;       // #FW-34C: 0=short pause(250ms), 1=one-way scroll, 2=tail hold(3s)
    uint32_t marqueeStateMs_ = 0;
    bool hasLyric_ = false;
    uint32_t lyricMs_ = 0;

    // ASCII fallback
    char lyricText_[97]{};
    bool hasText_ = false;
    bool specLive_ = false;   // spectrum stream still alive (drives the bar decay)

    // V3.8.24 View 1 Spinning Vinyl + NetEase Vertical-Scroll 3-Slot Lyrics (static, zero heap)
    uint8_t  vinylBmp_[VINYL_BUF_BYTES]{};
    uint8_t  vinylW_ = 0;
    uint8_t  vinylPrevH_ = 0;
    uint8_t  vinylCurH_ = 0;
    uint8_t  vinylNextH_ = 0;
    uint8_t  vinylFlags_ = 0;
    bool     hasVinyl_ = false;
    bool     vinylSlideActive_ = false;
    uint32_t vinylSlideStartMs_ = 0;
    float    vinylAngle_ = 0.0f;
    float    reelAngle_ = 0.0f;       // #FW-46: independent 0..2pi loop (no 162/198 deg snap!)
    float    deckReelAngle_ = 0.0f;   // #FW-46: independent 0..2pi loop for 3/3 acoustic deck
    float    tonearmLerp_ = 0.0f;

    // V3.8.19 80s Vintage Car-Deck Hi-Fi meter & cassette animation state
    float vuL_ = 0.0f;
    float vuR_ = 0.0f;
    float vuPeakL_ = 0.0f;
    float vuPeakR_ = 0.0f;
    // V3.8.31: true L/R VU tail of the 130-byte 0x02 packet. When absent we keep
    // synthesising L/R from the low/high spectrum halves for old senders.
    bool  hasStereoVu_ = false;
    float rxVuL_ = 0.0f;
    float rxVuR_ = 0.0f;
    float eqPeak20_[20]{};
    float tapeAngle_ = 0.0f;
    uint8_t domBand_ = 10;
    AgedBallastChannel deckBallast_{}; // V3.8.25: View 2 car-deck aged character twitch only

    uint32_t frameAtMs_ = 0;

    // V3.8.21 Live PC Media metadata + reverse UDP control peer (zero heap)
    bool mediaValid_ = false;
    bool mediaPlaying_ = false;
    bool mediaDemo_ = false;
    uint16_t mediaPosBaseSec_ = 0;
    uint16_t mediaDurSec_ = 0;
    uint32_t mediaLastRxMs_ = 0;
    uint32_t mediaAnchorMs_ = 0;
    char mediaTitle_[64]{};
    char mediaArtist_[48]{};
    IPAddress mediaPeerIp_{0, 0, 0, 0};
    uint16_t mediaReplyPort_ = 0;
    uint8_t mediaCtrlSeq_ = 0;
};
