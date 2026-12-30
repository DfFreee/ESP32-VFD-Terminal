#include "apps/app_badapple.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(ESP32)
#include <esp_heap_caps.h>
#endif

namespace {
static uint8_t* allocVfdvPsram(size_t bytes) {
#if defined(ESP32)
    uint8_t* p = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (p) return p;
#endif
    return static_cast<uint8_t*>(malloc(bytes));
}
} // namespace

bool AppBadApple::ensureBuffers() {
    if (!curFb_) curFb_ = allocVfdvPsram(VFDV_GRAY_FB_BYTES);
    if (!pktBuf_) pktBuf_ = allocVfdvPsram(VFDV_PKT_BUF_BYTES);
    if (!curFb_ || !pktBuf_) return false;
    return true;
}

void AppBadApple::onEnter(const SensorSnapshot&, const DeviceSettings& cfg) {
    paused_ = false;
    osdUntilMs_ = millis() + 1800;

    playlist_ = sd_.listVideoFiles();
    if (cfg.videoFile[0] && sd_.isMounted() && LittleFS.exists(cfg.videoFile)) {
        if (openClip(cfg.videoFile)) return;
    }
    if (!playlist_.empty()) {
        playlistIdx_ = 0;
        openClip(playlist_[0].c_str());
    } else {
        fileOpen_ = false;
        activePath_ = "";
    }
}

void AppBadApple::onExit() {
    if (fileOpen_) {
        file_.close();
        fileOpen_ = false;
    }
}

bool AppBadApple::openClip(const char* path) {
    if (fileOpen_) {
        file_.close();
        fileOpen_ = false;
    }
    if (!sd_.isMounted() || !path || !*path) return false;
    if (!ensureBuffers()) return false;
    // P0-1 defense-in-depth: strictly restrict SD reads to /video/<name>.vfdv (no traversal)
    const size_t plen = strlen(path);
    if (plen < 13 || plen >= 64 || strncmp(path, "/video/", 7) != 0 ||
        strcmp(path + plen - 5, ".vfdv") != 0 || strstr(path, "..") != nullptr ||
        strchr(path + 7, '/') != nullptr || strchr(path + 7, '\\') != nullptr) {
        return false;
    }

    file_ = LittleFS.open(path, FILE_READ);
    if (!file_) return false;

    if (file_.read(reinterpret_cast<uint8_t*>(&hdr_), sizeof(hdr_)) != sizeof(hdr_)) {
        file_.close();
        return false;
    }
    const bool verOk = (hdr_.version == 1) ||
                       (hdr_.version == 2 && (hdr_.flags & VFDV_FLAG_GRAY4) != 0);
    if (memcmp(hdr_.magic, "VFDV", 4) != 0 || !verOk ||
        hdr_.width != BoardPins::VFD_WIDTH || hdr_.height != BoardPins::VFD_HEIGHT ||
        hdr_.fpsNum == 0 || hdr_.fpsDen == 0 || hdr_.frameCount == 0) {
        file_.close();
        return false;
    }

    isGray4_ = (hdr_.version == 2);
    frameBytes_ = isGray4_ ? VFDV_GRAY_FB_BYTES : BoardPins::VFD_FB_BYTES;
    activePath_ = path;
    fileOpen_ = true;
    dataStartOffset_ = sizeof(VfdvHeader);
    seekToStart(millis());
    osdUntilMs_ = millis() + 2000;
    return true;
}

void AppBadApple::seekToStart(uint32_t nowMs) {
    if (!fileOpen_) return;
    file_.seek(dataStartOffset_);
    if (curFb_) memset(curFb_, 0, VFDV_GRAY_FB_BYTES);
    curFrameIdx_ = 0;
    playStartMs_ = nowMs;
    paused_ = false;
}

void AppBadApple::togglePause() {
    if (!fileOpen_) return;
    if (!paused_) {
        paused_ = true;
        pauseStartedMs_ = millis();
    } else {
        paused_ = false;
        playStartMs_ += (millis() - pauseStartedMs_);
    }
    osdUntilMs_ = millis() + 1800;
}

bool AppBadApple::unpackPackBits(const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstLen, bool xorMode) {
    size_t si = 0;
    size_t di = 0;
    while (si < srcLen && di < dstLen) {
        const int8_t n = static_cast<int8_t>(src[si++]);
        if (n >= 0) {
            const size_t cnt = static_cast<size_t>(n) + 1;
            if (si + cnt > srcLen || di + cnt > dstLen) return false;
            if (xorMode) {
                for (size_t k = 0; k < cnt; ++k) dst[di++] ^= src[si++];
            } else {
                memcpy(dst + di, src + si, cnt);
                di += cnt;
                si += cnt;
            }
        } else if (n != -128) {
            const size_t cnt = static_cast<size_t>(1 - n);
            if (si >= srcLen || di + cnt > dstLen) return false;
            const uint8_t val = src[si++];
            if (xorMode) {
                if (val == 0) {
                    di += cnt; // Fast path: unchanged run of zero XOR bytes!
                } else {
                    for (size_t k = 0; k < cnt; ++k) dst[di++] ^= val;
                }
            } else {
                memset(dst + di, val, cnt);
                di += cnt;
            }
        }
    }
    return di == dstLen;
}

bool AppBadApple::decodePacket(VfdvFrameType ftype, const uint8_t* payload, size_t payloadLen,
                               uint8_t* curFb, size_t frameBytes) {
    if (!curFb || (payloadLen > 0 && !payload)) return false;
    switch (ftype) {
        case VfdvFrameType::RAW_2048:
            if (payloadLen == frameBytes) {
                memcpy(curFb, payload, frameBytes);
                return true;
            }
            return false;
        case VfdvFrameType::KEY_RLE:
            return unpackPackBits(payload, payloadLen, curFb, frameBytes, false);
        case VfdvFrameType::DELTA_XOR_RLE:
            return unpackPackBits(payload, payloadLen, curFb, frameBytes, true);
        case VfdvFrameType::NOOP:
            return true;
        default:
            return false;
    }
}

AppBadApple::DecodeStatus AppBadApple::decodeNextFrame(uint32_t nowMs) {
    if (!fileOpen_ || !curFb_ || !pktBuf_) return DecodeStatus::ERR;
    bool wrapped = false;
    if (curFrameIdx_ >= hdr_.frameCount) {
        seekToStart(nowMs); // Loop playback smoothly and realign wall-clock anchor
        wrapped = true;
    }

    uint8_t pktHdr[4];
    if (file_.read(pktHdr, 4) != 4) {
        seekToStart(nowMs);
        return DecodeStatus::WRAPPED;
    }

    const auto ftype = static_cast<VfdvFrameType>(pktHdr[0]);
    const uint16_t payloadLen = static_cast<uint16_t>(pktHdr[2] | (pktHdr[3] << 8));
    if (payloadLen > VFDV_PKT_BUF_BYTES) {
        seekToStart(nowMs);
        return DecodeStatus::ERR;
    }
    if (payloadLen > 0 && file_.read(pktBuf_, payloadLen) != payloadLen) {
        seekToStart(nowMs);
        return DecodeStatus::ERR;
    }

    const bool ok = decodePacket(ftype, pktBuf_, payloadLen, curFb_, frameBytes_);
    curFrameIdx_++;
    if (!ok) return DecodeStatus::ERR;
    return wrapped ? DecodeStatus::WRAPPED : DecodeStatus::OK;
}

bool AppBadApple::onWheel(WheelEvent ev, const SensorSnapshot&, DeviceSettings&) {
    if (ev == WheelEvent::OK_SHORT) {
        togglePause();
        return true;
    }
    if (fileOpen_ && paused_ && (ev == WheelEvent::LEFT || ev == WheelEvent::RIGHT) && playlist_.size() > 1) {
        if (ev == WheelEvent::RIGHT) playlistIdx_ = (playlistIdx_ + 1) % static_cast<int>(playlist_.size());
        else playlistIdx_ = (playlistIdx_ - 1 + static_cast<int>(playlist_.size())) % static_cast<int>(playlist_.size());
        openClip(playlist_[playlistIdx_].c_str());
        return true;
    }
    return false;
}

void AppBadApple::renderProceduralDemo(GfxCanvas& gfx, const DeviceSettings& cfg, uint32_t nowMs) {
    // Built-in high-contrast Bad-Apple-inspired Yin-Yang silhouette animation when SD clip is absent
    const float t = nowMs * 0.001f;
    const float angle = t * 1.4f;
    const float cs = cosf(angle);
    const float sn = sinf(angle);
    const int cx = 148; // Center-right balance
    const int cy = 32;
    const float R = 25.0f;

    gfx.clear(false);

    // Rotating Yin-Yang solid silhouette
    for (int y = cy - 26; y <= cy + 26; ++y) {
        for (int x = cx - 26; x <= cx + 26; ++x) {
            const float dx = static_cast<float>(x - cx);
            const float dy = static_cast<float>(y - cy);
            const float r2 = dx * dx + dy * dy;
            if (r2 > R * R) continue;
            const float rx = dx * cs - dy * sn;
            const float ry = dx * sn + dy * cs;
            const float dTop2 = rx * rx + (ry + R * 0.5f) * (ry + R * 0.5f);
            const float dBot2 = rx * rx + (ry - R * 0.5f) * (ry - R * 0.5f);

            bool lit = (rx > 0.0f);
            if (dTop2 < (R * 0.5f) * (R * 0.5f)) lit = true;
            if (dBot2 < (R * 0.5f) * (R * 0.5f)) lit = false;
            if (dTop2 < 14.0f) lit = false;
            if (dBot2 < 14.0f) lit = true;
            gfx.setPixel(x, y, lit);
        }
    }

    // Outer Yin-Yang circle outline
    gfx.drawCircle(cx, cy, static_cast<int>(R), true);

    // Title & SD notice, upload hint & URL
    if (cfg.language == 1) {
        gfx.drawTextMix(12, 18, "复古视频", true);
        gfx.drawTextMix(12, 30, "SD暂无片源", true);
        gfx.drawTextMix(12, 42, "请网页上传", true);
        gfx.drawText(12, 54, "vfd.local", 1, true);
    } else {
        gfx.drawText(14, 18, "BAD APPLE", 1, true);
        gfx.drawText(14, 30, "NO .VFDV ON SD", 1, true);
        gfx.drawText(14, 42, "UPLOAD VIA WEB", 1, true);
        gfx.drawText(14, 52, "http://vfd.local", 1, true);
    }
}

void AppBadApple::updateStageVu(int stageL, int stageR) {
    // FW-13 P0: clamp stage bounds to valid framebuffer columns (0..W)
    if (stageL < 0) stageL = 0;
    if (stageR > GfxCanvas::W) stageR = GfxCanvas::W;
    if (!curFb_) return;
    const int stageW = stageR - stageL;
    if (stageW < 16) return;
    const int segW = stageW / 4;
    for (int s = 0; s < 4; ++s) {
        const int x0 = stageL + s * segW;
        const int x1 = (s == 3) ? stageR : (x0 + segW);
        uint32_t lit = 0;
        const uint32_t totalBits = static_cast<uint32_t>(x1 - x0) * 64u;
        for (int b = 0; b < GfxCanvas::BANDS; ++b) {
            const uint8_t* row = curFb_ + b * GfxCanvas::W;
            for (int x = x0; x < x1; ++x) {
                lit += static_cast<uint32_t>(__builtin_popcount(row[x]));
            }
        }
        const float target = totalBits ? (static_cast<float>(lit) / static_cast<float>(totalBits)) : 0.0f;
        vuSmooth_[s] = (target > vuSmooth_[s]) ? (vuSmooth_[s] * 0.45f + target * 0.55f)
                                               : (vuSmooth_[s] * 0.80f + target * 0.20f);
    }
}

void AppBadApple::renderCinemaSidebars(GfxCanvas& gfx, const SensorSnapshot& snap, int stageL, int stageR) {
    // Thin vertical cinema stage dividers + Left Cinema Deck Margin
    if (stageL >= 4) gfx.drawVLine(stageL - 2, 0, GfxCanvas::H, true);
    if (stageR <= GfxCanvas::W - 4) gfx.drawVLine(stageR + 1, 0, GfxCanvas::H, true);

    updateStageVu(stageL, stageR);

    // ---- Left Cinema Deck Margin (strictly y >= 20 so top-left x<44,y<18 burn-in stays dark!) ----
    const int leftW = stageL - 4;
    if (leftW >= 54) {
        char buf[16];
        const uint32_t curSec = (hdr_.fpsNum > 0) ? ((curFrameIdx_ * hdr_.fpsDen) / hdr_.fpsNum) : 0;
        const uint32_t totSec = hdr_.durationMs / 1000u;

        snprintf(buf, sizeof(buf), "%s %uF", paused_ ? "HOLD" : "VFDV",
                 static_cast<unsigned>(hdr_.fpsNum / (hdr_.fpsDen ? hdr_.fpsDen : 1)));
        gfx.drawText(4, 21, buf, 1, true);

        snprintf(buf, sizeof(buf), "%02lu:%02lu", static_cast<unsigned long>(curSec / 60),
                 static_cast<unsigned long>(curSec % 60));
        gfx.drawText(4, 31, buf, 1, true);
        snprintf(buf, sizeof(buf), "/%02lu:%02lu", static_cast<unsigned long>(totSec / 60),
                 static_cast<unsigned long>(totSec % 60));
        gfx.drawText(16, 40, buf, 1, true);

        // 4 reactive segmented visual-energy bars along bottom-left (y=50..62)
        for (int s = 0; s < 4; ++s) {
            const int bx = 6 + s * 12;
            const int bars = static_cast<int>(vuSmooth_[s] * 5.0f + 0.35f);
            for (int k = 0; k < 5; ++k) {
                const int by = 60 - k * 2;
                if (k < bars) gfx.fillRect(bx, by, 8, 1, true);
                else if (k == 0) gfx.setPixel(bx + 3, by, true);
            }
        }
    }

    // Right Cinema Deck Margin (top-right clock, title, progress bar, frame counter)
    {
        const int rx = stageR + 5;
        const int rightW = GfxCanvas::W - rx - 2;
        if (rightW >= 52) {
            char buf[16];
            snprintf(buf, sizeof(buf), "%02u:%02u", snap.hour, snap.minute);
            gfx.drawText(GfxCanvas::W - 33, 2, buf, 1, true);

            gfx.drawText(rx, 15, "BAD", 1, true);
            gfx.drawText(rx, 24, "APPLE!!", 1, true);

            const float frac = hdr_.frameCount ? (static_cast<float>(curFrameIdx_) / static_cast<float>(hdr_.frameCount)) : 0.0f;
            gfx.drawProgressBar(rx, 36, rightW, 6, frac);

            snprintf(buf, sizeof(buf), "#%lu", static_cast<unsigned long>(curFrameIdx_));
            gfx.drawText(rx, 46, buf, 1, true);
            gfx.drawText(rx, 55, paused_ ? "PAUSED" : "PLAY >", 1, true);
        }
    }
}

// ============================================================================
// Template 3: 1970s NASA / Apollo Left Mission Telemetry + Right 180x64 Stage
// Ideal for 16:9 / 21:9 widescreen 4K clips! Top-left x<44,y<18 stays dark.
// ============================================================================
void AppBadApple::renderNasaLeftDeck(GfxCanvas& gfx, const SensorSnapshot& snap) {
    updateStageVu(74, GfxCanvas::W);

    // Clear left telemetry deck cleanly so stray edge pixels never bleed in
    gfx.fillRect(0, 0, 73, GfxCanvas::H, false);

    // Center NASA calibration divider rail + CAM1 + mission timecode/frame
    gfx.drawVLine(72, 0, GfxCanvas::H, true);
    gfx.drawHLine(70, 15, 2, true);
    gfx.drawHLine(70, 31, 2, true);
    gfx.drawHLine(70, 47, 2, true);

    gfx.drawText(46, 2, paused_ ? "HOLD" : "CAM1", 1, true);
    gfx.drawHLine(46, 11, 24, true);
    gfx.drawHLine(2, 18, 69, true);

    {
        char buf[18];
        const uint32_t curSec = (hdr_.fpsNum > 0) ? ((curFrameIdx_ * hdr_.fpsDen) / hdr_.fpsNum) : 0;
        const uint32_t totSec = hdr_.durationMs / 1000u;
        const unsigned fpsInt = static_cast<unsigned>(hdr_.fpsNum / (hdr_.fpsDen ? hdr_.fpsDen : 1));

        snprintf(buf, sizeof(buf), "%02lu:%02lu/%02lu:%02lu",
                 static_cast<unsigned long>(curSec / 60), static_cast<unsigned long>(curSec % 60),
                 static_cast<unsigned long>(totSec / 60), static_cast<unsigned long>(totSec % 60));
        gfx.drawText(4, 21, buf, 1, true);

        snprintf(buf, sizeof(buf), "#%04lu", static_cast<unsigned long>(curFrameIdx_ % 100000u));
        gfx.drawText(4, 31, buf, 1, true);
        snprintf(buf, sizeof(buf), "%2uF", fpsInt);
        gfx.drawText(51, 31, buf, 1, true);
    }

    // Progress bar + 4 micro VU columns + wall clock
    {
        char buf[18];
        const float frac = hdr_.frameCount ? (static_cast<float>(curFrameIdx_) / static_cast<float>(hdr_.frameCount)) : 0.0f;
        gfx.drawProgressBar(4, 40, 66, 6, frac);
        for (int q = 1; q <= 3; ++q) gfx.setPixel(4 + (q * 66) / 4, 47, true);

        for (int s = 0; s < 4; ++s) {
            const int bx = 4 + s * 8;
            const int bars = static_cast<int>(vuSmooth_[s] * 5.0f + 0.35f);
            for (int k = 0; k < 5; ++k) {
                const int by = 60 - k * 2;
                if (k < bars) gfx.fillRect(bx, by, 6, 1, true);
                else if (k == 0) gfx.setPixel(bx + 2, by, true);
            }
        }
        snprintf(buf, sizeof(buf), "%02u:%02u", snap.hour, snap.minute);
        gfx.drawText(39, 54, buf, 1, true);
    }

    // Right 180x64 viewport fiducial brackets (FW-13 P2: clamp <=252 / <=62)
    for (int k = 0; k < 4; ++k) {
        gfx.xorPixel(74 + k, 0);   gfx.xorPixel(74, k);
        gfx.xorPixel(252 - k, 0);  gfx.xorPixel(252, k);
        gfx.xorPixel(74 + k, 62);  gfx.xorPixel(74, 62 - k);
        gfx.xorPixel(252 - k, 62); gfx.xorPixel(252, 62 - k);
    }
}

// ============================================================================
// Template 4: Seamless Looping Video Wallpaper + Floating NASA CRT Clock Card
// Turns ANY looping .vfdv clip into a living VFD desktop wallpaper clock!
// ============================================================================
void AppBadApple::renderWallpaperClock(GfxCanvas& gfx, const SensorSnapshot& snap, uint32_t nowMs) {
    // FW-13 P2: keep card + moat strictly within x<=252 / y<=62
    constexpr int cx = 164;
    constexpr int cy = 33;
    constexpr int cw = 88;
    constexpr int ch = 29;

    // Floating rounded CRT card + top telemetry strip (Date + Temp + beacon)
    gfx.fillRoundRect(cx - 1, cy - 1, cw + 2, ch + 2, 2, false);
    gfx.drawRoundRect(cx, cy, cw, ch, 2, true);

    {
        char top[16];
        if (snap.ahtOk) {
            snprintf(top, sizeof(top), "%02u/%02u %4.1fC", snap.month, snap.day, snap.tempC);
        } else {
            snprintf(top, sizeof(top), "%02u/%02u  VFD", snap.month, snap.day);
        }
        gfx.drawText(cx + 4, cy + 2, top, 1, true);
        if (((nowMs / 500) % 2) == 0) {
            gfx.fillRect(cx + cw - 7, cy + 4, 3, 3, true);
        }

        gfx.drawHLine(cx + 2, cy + 10, cw - 4, true);
    }

    // Crisp 2x HH:MM numerals + small SS seconds
    {
        char hm[8];
        const char sep = (((nowMs / 500) % 2) == 0) ? ':' : ' ';
        snprintf(hm, sizeof(hm), "%02u%c%02u", snap.hour, sep, snap.minute);
        gfx.drawText(cx + 5, cy + 13, hm, 2, true);

        char ss[4];
        snprintf(ss, sizeof(ss), "%02u", snap.second);
        gfx.drawText(cx + 71, cy + 19, ss, 1, true);
    }
}

void AppBadApple::render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    if (!fileOpen_) {
        renderProceduralDemo(gfx, cfg, nowMs);
        return;
    }

    if (!paused_) {
        const uint64_t elapsedMs = nowMs - playStartMs_;
        const uint32_t targetIdx = static_cast<uint32_t>(
            (elapsedMs * hdr_.fpsNum) / (static_cast<uint64_t>(hdr_.fpsDen) * 1000ULL)
        );
        // F4 fix: decode catch-up frames, but break immediately on loop wrap so frames 0..6 are never skipped!
        int catchup = 0;
        bool wrapped = false;
        while (curFrameIdx_ <= targetIdx && catchup < 8) {
            const DecodeStatus st = decodeNextFrame(nowMs);
            catchup++;
            if (st == DecodeStatus::WRAPPED) {
                wrapped = true;
                break;
            }
            if (st == DecodeStatus::ERR) {
                break;
            }
        }
        if (!wrapped && curFrameIdx_ < targetIdx) {
            // If playback fell far behind (e.g. heavy SD pause), resync wall-clock anchor
            playStartMs_ = nowMs - static_cast<uint32_t>(
                (static_cast<uint64_t>(curFrameIdx_) * hdr_.fpsDen * 1000ULL) / hdr_.fpsNum
            );
        }
    }

    // Dispatch one of 5 VFD templates encoded in VfdvHeader.flags bits 1..3 (or WebUI wallpaper override)
    const uint8_t tpl = forceWallpaper_ ? 4u : static_cast<uint8_t>((hdr_.flags >> 1) & 0x07u);

    // Copy decoded video plane(s):
    //   VFDV v2 (4-GRAY): MSB at curFb_[0..2023], LSB at curFb_[2024..4047].
    //   In 1-BIT mode only MSB is displayed so fallback stays crisp without corruption.
    //   VFDV v1 (1-BIT): mirror MSB into LSB so 4-gray panel renders pure L3 white without ghosts.
    if (curFb_) {
        memcpy(gfx.raw(), curFb_, BoardPins::VFD_FB_BYTES);
        if (gfx.rawLsb()) {
            const uint8_t* lsbSrc = (isGray4_ && gfx.grayEnabled())
                ? (curFb_ + BoardPins::VFD_FB_BYTES)
                : curFb_;
            memcpy(*gfx.rawLsb(), lsbSrc, BoardPins::VFD_FB_BYTES);
        }
    }

    if (tpl == 1) {
        renderCinemaSidebars(gfx, snap, 64, 192);
    } else if (tpl == 2) {
        renderCinemaSidebars(gfx, snap, 85, 171);
    } else if (tpl == 3) {
        renderNasaLeftDeck(gfx, snap);
    } else if (tpl == 4) {
        renderWallpaperClock(gfx, snap, nowMs);
    } else if (paused_ || static_cast<int32_t>(osdUntilMs_ - nowMs) > 0) {
        // Brief auto-hiding bottom progress bar for full-width 256x64 clips
        gfx.fillRect(0, 54, GfxCanvas::W, 10, false);
        gfx.drawHLine(0, 54, GfxCanvas::W, true);
        char osd[44];
        snprintf(osd, sizeof(osd), "%s %lu/%lu",
                 paused_ ? "PAUSED" : "PLAY",
                 static_cast<unsigned long>(curFrameIdx_),
                 static_cast<unsigned long>(hdr_.frameCount));
        gfx.drawText(4, 56, osd, 1, true);
        const float frac = hdr_.frameCount ? (static_cast<float>(curFrameIdx_) / hdr_.frameCount) : 0.0f;
        gfx.drawProgressBar(130, 56, 122, 7, frac);
    }
}

// ============================================================================
// V3.8.30-R2: Semantic spatial ignition zones for the physical VFD micro-arc
// engine. Every VFDV template gets its own choreography:
//   No clip (procedural) : 8 zones = 4 text lines + yin-yang as 4 clockwise
//                          quadrants (dial then fills)
//   Template 1/2 cinema  : 10 zones = 4 left telemetry blocks + 2 video strips
//                          + 4 right telemetry blocks
//   Template 3 NASA      : 10 zones = CAM1 header + rail + rule + timecode
//                          + frame/fps + progress + VU + clock + 2 video strips
//   Template 4 wallpaper : 7 zones = 3 background video strips (sparse sparks)
//                          + date strip + HH + MM + SS
//   Template 0 (raw 256x64 clip): return 0 -> one clean whole-screen HV strike
// ============================================================================
uint8_t AppBadApple::getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                                  WakeZone* outZones, uint8_t maxZones) const {
    (void)snap;
    (void)cfg;
    if (!outZones || maxZones == 0) return 0;

    uint8_t n = 0;
    auto addZone = [&](uint16_t x, uint8_t y, uint16_t w, uint8_t h,
                       uint8_t startPct, uint8_t lockPct, uint8_t flags, uint8_t group) {
        if (n >= maxZones) return;
        WakeZone& z = outZones[n++];
        z.x = x;
        z.y = y;
        z.w = w;
        z.h = h;
        z.startPct = startPct;
        z.lockPct = lockPct;
        z.flags = flags;
        z.group = group;
    };

    if (!fileOpen_) {
        // Procedural demo: four left text lines + rotating yin-yang (cx=148, cy=32, R=25)
        addZone(10, 16, 100, 11, 8, 30, 0, 1);
        addZone(10, 28, 100, 11, 13, 36, 0, 1);
        addZone(10, 40, 100, 11, 18, 42, 0, 1);
        addZone(10, 51, 100, 13, 23, 48, 0, 1);
        addZone(123, 7, 26, 26, 14, 40, 0, 0);   // yin-yang top-left
        addZone(148, 7, 26, 26, 20, 46, 0, 0);   // top-right
        addZone(148, 32, 26, 26, 26, 52, 0, 0);  // bottom-right
        addZone(123, 32, 26, 26, 32, 58, 0, 0);  // bottom-left
        return n;
    }

    const uint8_t tpl = forceWallpaper_ ? 4u : static_cast<uint8_t>((hdr_.flags >> 1) & 0x07u);
    if (tpl == 0 || tpl >= 5) {
        // Undefined / full-screen raw 256x64 clip frames are opaque whole images:
        // let the engine fire one clean full-screen HV arc strike instead.
        return 0;
    }

    if (tpl == 1 || tpl == 2) {
        const int stageL = (tpl == 1) ? 64 : 85;
        const int stageR = (tpl == 1) ? 192 : 171;
        // Left cinema deck telemetry (drawn for both templates: leftW >= 54)
        addZone(4, 20, 56, 9, 8, 30, 0, 0);    // codec / HOLD tag
        addZone(4, 30, 56, 9, 12, 36, 0, 0);   // current timecode
        addZone(4, 39, 56, 9, 16, 42, 0, 0);   // total duration
        addZone(4, 48, 52, 15, 22, 52, 0, 0);  // four VU columns
        // Video viewport split into two strips so one frame never floods the link
        addZone(static_cast<uint16_t>(stageL), 0, static_cast<uint16_t>(stageR - stageL), 32, 26, 62, 0, 1);
        addZone(static_cast<uint16_t>(stageL), 32, static_cast<uint16_t>(stageR - stageL), 32, 30, 66, 0, 1);
        // Right cinema deck telemetry
        const int rx = stageR + 5;
        const int rightW = GfxCanvas::W - rx - 2;
        addZone(223, 0, 33, 11, 10, 32, 0, 2);                                                     // wall clock
        addZone(static_cast<uint16_t>(rx), 14, static_cast<uint16_t>(rightW), 18, 14, 40, 0, 2);   // BAD / APPLE!!
        addZone(static_cast<uint16_t>(rx), 34, static_cast<uint16_t>(rightW), 10, 18, 46, 0, 2);   // progress bar
        addZone(static_cast<uint16_t>(rx), 44, static_cast<uint16_t>(rightW), 18, 34, 92, WZ_STUBBORN, 2);
        return n;
    }

    if (tpl == 3) {
        // 1970s NASA / Apollo left mission deck + right 180x64 viewport
        addZone(44, 0, 28, 13, 8, 30, 0, 0);                       // CAM1 / HOLD header
        addZone(2, 17, 69, 3, 3, 18, WZ_FAST | WZ_NO_JITTER, 3);   // header rule
        addZone(71, 0, 3, 64, 4, 20, WZ_FAST | WZ_NO_JITTER, 3);   // calibration rail
        addZone(2, 20, 68, 9, 12, 38, 0, 0);                       // mission timecode
        addZone(2, 30, 68, 9, 16, 44, 0, 0);                       // frame counter + fps
        addZone(2, 39, 70, 10, 20, 48, 0, 0);                      // progress bar + ticks
        addZone(2, 49, 34, 14, 24, 54, 0, 0);                      // four micro VU columns
        addZone(37, 53, 33, 9, 28, 58, 0, 0);                      // wall clock
        addZone(74, 0, 180, 32, 30, 66, 0, 1);                     // viewport top strip
        addZone(74, 32, 180, 32, 34, 70, 0, 1);                    // viewport bottom strip
        return n;
    }

    // Template 4: looping video wallpaper + floating CRT clock card (cx=166, cy=34, 88x29)
    addZone(0, 0, 166, 32, 4, 30, WZ_SPARSE_SPARK | WZ_NO_JITTER, 0);
    addZone(0, 32, 166, 32, 8, 34, WZ_SPARSE_SPARK | WZ_NO_JITTER, 0);
    addZone(166, 0, 90, 34, 12, 40, WZ_SPARSE_SPARK | WZ_NO_JITTER, 0);
    addZone(166, 34, 88, 12, 18, 46, 0, 1);   // date + temp + beacon + rule
    addZone(170, 46, 36, 16, 26, 58, 0, 1);   // HH numerals + colon
    addZone(206, 46, 24, 16, 32, 68, 0, 1);   // MM numerals
    addZone(236, 52, 13, 8, 40, 92, WZ_STUBBORN, 1); // SS seconds
    return n;
}
