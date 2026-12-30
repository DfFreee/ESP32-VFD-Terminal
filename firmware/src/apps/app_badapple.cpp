#include "apps/app_badapple.h"
#include "utils/psram_alloc.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {
static uint8_t* allocVfdvPsram(size_t bytes) {
    return static_cast<uint8_t*>(allocPsramOrDram(bytes));
}

static void fmtByteSizeShort(uint32_t bytes, char* out, size_t cap) {
    if (bytes >= 1024UL * 1024UL) {
        snprintf(out, cap, "%.1fM", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else if (bytes >= 1024UL) {
        snprintf(out, cap, "%luK", static_cast<unsigned long>((bytes + 512UL) / 1024UL));
    } else {
        snprintf(out, cap, "%luB", static_cast<unsigned long>(bytes));
    }
}
} // namespace

bool AppBadApple::ensureBuffers() {
    if (!curFb_) curFb_ = allocVfdvPsram(VFDV_GRAY_FB_BYTES);
    if (!pktBuf_) pktBuf_ = allocVfdvPsram(VFDV_PKT_BUF_BYTES);
    return curFb_ && pktBuf_;
}

void AppBadApple::notifyToast(const char* msg, uint16_t ms) const {
    if (onToast_ && msg && msg[0]) {
        onToast_(msg, ms);
    }
}

String AppBadApple::clipShortName(const String& path) {
    int slash = path.lastIndexOf('/');
    String name = (slash >= 0) ? path.substring(slash + 1) : path;
    if (name.endsWith(".vfdv")) name = name.substring(0, name.length() - 5);
    return name;
}

void AppBadApple::refreshLibrary() {
    clipEntries_.clear();
    if (sd_.isMounted()) {
        lfsTotalBytes_ = static_cast<uint32_t>(LittleFS.totalBytes());
        const uint32_t used = static_cast<uint32_t>(LittleFS.usedBytes());
        lfsFreeBytes_ = (lfsTotalBytes_ > used) ? (lfsTotalBytes_ - used) : 0;

        const std::vector<String> files = sd_.listVideoFiles();
        for (const auto& p : files) {
            ClipEntry e;
            e.path = p;
            File f = LittleFS.open(p.c_str(), FILE_READ);
            if (f) {
                e.sizeBytes = static_cast<uint32_t>(f.size());
                VfdvHeader h{};
                if (f.read(reinterpret_cast<uint8_t*>(&h), sizeof(h)) == sizeof(h) &&
                    memcmp(h.magic, "VFDV", 4) == 0 && h.version == 2 &&
                    (h.flags & VFDV_FLAG_GRAY4) != 0) {
                    e.isV2Gray4 = true;
                }
                f.close();
            }
            clipEntries_.push_back(e);
        }
    } else {
        lfsTotalBytes_ = 0;
        lfsFreeBytes_ = 0;
    }

    const int maxIdx = static_cast<int>(clipEntries_.size()); // index N = <- BACK
    if (listIdx_ > maxIdx) listIdx_ = maxIdx;
    if (listIdx_ < 0) listIdx_ = 0;
    if (listIdx_ < listScroll_) listScroll_ = listIdx_;
    if (listIdx_ >= listScroll_ + 4) listScroll_ = listIdx_ - 3;
    if (listScroll_ < 0) listScroll_ = 0;
}

void AppBadApple::onEnter(const SensorSnapshot&, const DeviceSettings& cfg) {
    paused_ = false;
    actionIdx_ = 0;
    confirmIdx_ = 0;
    refreshLibrary();

    // Sync selection cursor to cfg.videoFile if present
    if (cfg.videoFile[0]) {
        for (size_t i = 0; i < clipEntries_.size(); ++i) {
            if (clipEntries_[i].path.equals(cfg.videoFile)) {
                listIdx_ = static_cast<int>(i);
                break;
            }
        }
    }
    if (listIdx_ < listScroll_) listScroll_ = listIdx_;
    if (listIdx_ >= listScroll_ + 4) listScroll_ = listIdx_ - 3;

    // v1.2.3: enter straight into the video library list submenu (when clips exist)
    uiMode_ = UiMode::LIST;
    osdUntilMs_ = millis() + 1800;
}

void AppBadApple::onExit() {
    if (fileOpen_) {
        file_.close();
        fileOpen_ = false;
    }
}

void AppBadApple::closeIfActive(const char* path) {
    if (!path || !*path) return;
    if (fileOpen_ && activePath_.equals(path)) {
        file_.close();
        fileOpen_ = false;
        activePath_ = "";
        if (uiMode_ == UiMode::PLAYING) uiMode_ = UiMode::LIST;
    }
}

bool AppBadApple::handleBack() {
    if (clipEntries_.empty() && !fileOpen_) return false;
    if (uiMode_ == UiMode::CONFIRM_DEL) {
        uiMode_ = UiMode::ACTION;
        return true;
    }
    if (uiMode_ == UiMode::ACTION) {
        uiMode_ = UiMode::LIST;
        return true;
    }
    if (uiMode_ == UiMode::PLAYING) {
        if (fileOpen_) {
            file_.close();
            fileOpen_ = false;
        }
        paused_ = false;
        uiMode_ = UiMode::LIST;
        refreshLibrary();
        return true;
    }
    // Already in LIST -> let caller return to CLOCK
    return false;
}

bool AppBadApple::openClip(const char* path) {
    if (fileOpen_) {
        file_.close();
        fileOpen_ = false;
    }
    if (!sd_.isMounted() || !path || !*path) return false;
    if (!ensureBuffers()) return false;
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

void AppBadApple::deleteSelectedClip(DeviceSettings& cfg) {
    if (listIdx_ < 0 || listIdx_ >= static_cast<int>(clipEntries_.size())) {
        uiMode_ = UiMode::LIST;
        return;
    }
    const String target = clipEntries_[static_cast<size_t>(listIdx_)].path;
    closeIfActive(target.c_str());
    const bool ok = sd_.isMounted() && LittleFS.remove(target.c_str());
    if (ok && cfg.videoFile[0] && target.equals(cfg.videoFile)) {
        cfg.videoFile[0] = '\0';
    }
    if (onClipsChanged_) onClipsChanged_();
    refreshLibrary();
    uiMode_ = UiMode::LIST;
    if (ok) {
        notifyToast(cfg.language == 1 ? "已删除" : "DELETED", 1100);
    } else {
        notifyToast(cfg.language == 1 ? "删除失败" : "DEL FAILED", 1100);
    }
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
                    di += cnt;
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
        seekToStart(nowMs);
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

bool AppBadApple::onWheel(WheelEvent ev, const SensorSnapshot&, DeviceSettings& cfg) {
    const bool zh = (cfg.language == 1);

    // Empty library: procedural demo, no submenu items to trap user
    if (clipEntries_.empty() && uiMode_ != UiMode::PLAYING) {
        return false;
    }

    if (uiMode_ == UiMode::LIST) {
        const int totalRows = static_cast<int>(clipEntries_.size()) + 1; // +1 for <- BACK
        if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
            listIdx_ = (listIdx_ + totalRows - 1) % totalRows;
            if (listIdx_ < listScroll_) listScroll_ = listIdx_;
            if (listIdx_ >= listScroll_ + 4) listScroll_ = listIdx_ - 3;
            return true;
        }
        if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
            listIdx_ = (listIdx_ + 1) % totalRows;
            if (listIdx_ < listScroll_) listScroll_ = listIdx_;
            if (listIdx_ >= listScroll_ + 4) listScroll_ = listIdx_ - 3;
            return true;
        }
        if (ev == WheelEvent::OK_SHORT) {
            if (listIdx_ >= static_cast<int>(clipEntries_.size())) {
                // Selected "<- BACK" -> let caller return to CLOCK
                return false;
            }
            actionIdx_ = 0; // Default focus on PLAY
            uiMode_ = UiMode::ACTION;
            return true;
        }
        return false;
    }

    if (uiMode_ == UiMode::ACTION) {
        if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
            actionIdx_ = static_cast<uint8_t>((actionIdx_ + 2) % 3);
            return true;
        }
        if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
            actionIdx_ = static_cast<uint8_t>((actionIdx_ + 1) % 3);
            return true;
        }
        if (ev == WheelEvent::OK_SHORT) {
            if (actionIdx_ == 0) {
                const String& p = clipEntries_[static_cast<size_t>(listIdx_)].path;
                strncpy(cfg.videoFile, p.c_str(), sizeof(cfg.videoFile) - 1);
                cfg.videoFile[sizeof(cfg.videoFile) - 1] = '\0';
                if (openClip(p.c_str())) {
                    uiMode_ = UiMode::PLAYING;
                    notifyToast(zh ? "双击或侧键返回列表" : "2xOK / SW2 LIST", 1400);
                } else {
                    uiMode_ = UiMode::LIST;
                    notifyToast(zh ? "打开视频失败" : "OPEN FAILED", 1100);
                }
            } else if (actionIdx_ == 1) {
                confirmIdx_ = 0; // Default focus on CANCEL (safe!)
                uiMode_ = UiMode::CONFIRM_DEL;
            } else {
                uiMode_ = UiMode::LIST;
            }
            return true;
        }
        return false;
    }

    if (uiMode_ == UiMode::CONFIRM_DEL) {
        if (ev == WheelEvent::LEFT || ev == WheelEvent::RIGHT) {
            confirmIdx_ = confirmIdx_ ? 0 : 1;
            return true;
        }
        if (ev == WheelEvent::OK_SHORT) {
            if (confirmIdx_ == 1) {
                deleteSelectedClip(cfg);
            } else {
                uiMode_ = UiMode::ACTION;
            }
            return true;
        }
        return false;
    }

    // ---- MODE_PLAYING ----
    if (ev == WheelEvent::OK_SHORT) {
        togglePause();
        return true;
    }
    if (ev == WheelEvent::LEFT || ev == WheelEvent::RIGHT) {
        if (clipEntries_.size() <= 1) {
            statusTip_ = zh ? "仅此一部" : "ONLY 1 CLIP";
            statusTipUntilMs_ = millis() + 1000;
            osdUntilMs_ = millis() + 1400;
            return true;
        }
        const int n = static_cast<int>(clipEntries_.size());
        if (ev == WheelEvent::RIGHT) listIdx_ = (listIdx_ + 1) % n;
        else                         listIdx_ = (listIdx_ + n - 1) % n;
        const String& p = clipEntries_[static_cast<size_t>(listIdx_)].path;
        strncpy(cfg.videoFile, p.c_str(), sizeof(cfg.videoFile) - 1);
        cfg.videoFile[sizeof(cfg.videoFile) - 1] = '\0';
        openClip(p.c_str());
        return true;
    }
    return false;
}

void AppBadApple::renderListView(GfxCanvas& gfx, const SensorSnapshot&, const DeviceSettings& cfg) const {
    gfx.clear(false);
    const bool zh = (cfg.language == 1);
    const bool rhine = (cfg.uiTheme == 1);
    const int nClips = static_cast<int>(clipEntries_.size());
    const int totalRows = nClips + 1;

    char freeStr[12];
    fmtByteSizeShort(lfsFreeBytes_, freeStr, sizeof(freeStr));

    if (rhine) {
        // ---- Industrial / Rhine Archive Video Library ----
        gfx.fillRect(0, 0, 26, 11, true);
        gfx.drawText(4, 2, "VID", 1, false);
        char hdr[36];
        snprintf(hdr, sizeof(hdr), zh ? "复古片库 %02d" : "ARCHIVE %02d", nClips);
        gfx.drawTextMix(31, 1, hdr, true);
        char freeBuf[20];
        snprintf(freeBuf, sizeof(freeBuf), "FREE %s", freeStr);
        const int fw = gfx.measureTextWidth(freeBuf, 1);
        gfx.drawText(250 - fw, 2, freeBuf, 1, true);
        gfx.drawHLine(0, 12, GfxCanvas::W, true);
        if (gfx.grayEnabled()) gfx.drawHLineGray(0, 13, GfxCanvas::W, GfxCanvas::GRAY_1);

        // Right vertical scrollbar track (4-gray aware)
        const int sbX = 248;
        if (gfx.grayEnabled()) gfx.fillRectGray(sbX, 16, 3, 44, GfxCanvas::GRAY_1);
        else gfx.drawVLine(sbX + 1, 16, 44, true);
        const int thumbH = (totalRows <= 4) ? 44 : 14;
        const int thumbY = (totalRows <= 1) ? 16 : (16 + ((44 - thumbH) * listIdx_) / (totalRows - 1));
        gfx.fillRect(sbX, thumbY, 3, thumbH, true);

        for (int row = 0; row < 4; ++row) {
            const int idx = listScroll_ + row;
            if (idx >= totalRows) break;
            const int ry = 15 + row * 12;
            const bool sel = (idx == listIdx_);
            if (sel) {
                gfx.fillRect(2, ry, 243, 11, true);
                gfx.fillRect(0, ry, 1, 11, true);
            }
            if (idx == nClips) {
                const char* bk = zh ? "<- 返回" : "<- BACK";
                gfx.drawTextMix(6, ry + 1, bk, !sel);
                gfx.drawText(237, ry + 2, "<", 1, !sel);
            } else {
                const ClipEntry& e = clipEntries_[static_cast<size_t>(idx)];
                char sz[10];
                fmtByteSizeShort(e.sizeBytes, sz, sizeof(sz));
                char meta[20];
                snprintf(meta, sizeof(meta), "%s %s", e.isV2Gray4 ? "[4G]" : "[1B]", sz);
                const int mw = gfx.measureTextWidth(meta, 1);
                const String name = clipShortName(e.path);
                gfx.drawTextMixEllipsis(6, ry + 1, 232 - mw - 6, name.c_str(), !sel);
                gfx.drawText(241 - mw, ry + 2, meta, 1, !sel);
            }
        }
    } else {
        // ---- Modern M3E Rounded Video Library ----
        gfx.fillRoundRect(3, 1, 78, 11, 3, true);
        const char* title = zh ? "复古视频" : "VIDEOS";
        const int tw = gfx.measureTextMix(title);
        gfx.drawTextMix(3 + (78 - tw) / 2, 1, title, false);

        char cntBuf[28];
        snprintf(cntBuf, sizeof(cntBuf), zh ? "(%d) 剩%s" : "(%d) FREE %s", nClips, freeStr);
        gfx.drawTextMix(86, 1, cntBuf, true);
        if (gfx.grayEnabled()) gfx.drawHLineGray(4, 13, 245, GfxCanvas::GRAY_1);
        else gfx.drawHLine(4, 13, 245, true);

        // Right scrollbar pill
        const int sbX = 248;
        if (gfx.grayEnabled()) gfx.fillRoundRectGray(sbX, 16, 3, 44, 1, GfxCanvas::GRAY_1);
        const int thumbH = (totalRows <= 4) ? 44 : 14;
        const int thumbY = (totalRows <= 1) ? 16 : (16 + ((44 - thumbH) * listIdx_) / (totalRows - 1));
        gfx.fillRoundRect(sbX, thumbY, 3, thumbH, 1, true);

        for (int row = 0; row < 4; ++row) {
            const int idx = listScroll_ + row;
            if (idx >= totalRows) break;
            const int ry = 15 + row * 12;
            const bool sel = (idx == listIdx_);
            if (sel) {
                gfx.fillRoundRect(4, ry, 241, 11, 3, true);
            }
            if (idx == nClips) {
                gfx.drawTextMix(10, ry + 1, zh ? "<- 返回" : "<- BACK", !sel);
                gfx.drawText(235, ry + 2, "<", 1, !sel);
            } else {
                const ClipEntry& e = clipEntries_[static_cast<size_t>(idx)];
                char sz[10];
                fmtByteSizeShort(e.sizeBytes, sz, sizeof(sz));
                char meta[20];
                snprintf(meta, sizeof(meta), "%s %s", e.isV2Gray4 ? "[4G]" : "[1B]", sz);
                const int mw = gfx.measureTextWidth(meta, 1);
                const String name = clipShortName(e.path);
                gfx.drawTextMixEllipsis(10, ry + 1, 228 - mw - 10, name.c_str(), !sel);
                gfx.drawText(239 - mw, ry + 2, meta, 1, !sel);
            }
        }
    }
}

void AppBadApple::renderActionModal(GfxCanvas& gfx, const DeviceSettings& cfg) const {
    const bool zh = (cfg.language == 1);
    const bool rhine = (cfg.uiTheme == 1);
    const int x = 22, y = 14, w = 209, h = 36;
    if (rhine) {
        gfx.fillRect(x - 1, y - 1, w + 2, h + 2, false);
        gfx.drawRect(x, y, w, h, true);
        gfx.fillRect(x, y, w, 13, true);
    } else {
        gfx.fillRoundRect(x - 1, y - 1, w + 2, h + 2, 4, false);
        gfx.drawRoundRect(x, y, w, h, 4, true);
        gfx.fillRoundRect(x + 2, y + 2, w - 4, 12, 2, true);
    }

    String title = "VIDEO";
    if (listIdx_ >= 0 && listIdx_ < static_cast<int>(clipEntries_.size())) {
        title = clipShortName(clipEntries_[static_cast<size_t>(listIdx_)].path);
    }
    gfx.drawTextMixEllipsis(x + 8, y + 2, w - 16, title.c_str(), false);

    const char* btnsZh[3] = { "播放", "删除", "取消" };
    const char* btnsEn[3] = { "PLAY", "DEL", "BACK" };
    for (int i = 0; i < 3; ++i) {
        const int bx = x + 10 + i * 65;
        const int by = y + 18;
        const int bw = 58, bh = 13;
        const bool sel = (actionIdx_ == static_cast<uint8_t>(i));
        if (rhine) {
            if (sel) gfx.fillRect(bx, by, bw, bh, true);
            else     gfx.drawRect(bx, by, bw, bh, true);
        } else {
            if (sel) gfx.fillRoundRect(bx, by, bw, bh, 3, true);
            else     gfx.drawRoundRect(bx, by, bw, bh, 3, true);
        }
        const char* lbl = zh ? btnsZh[i] : btnsEn[i];
        const int lw = gfx.measureTextMix(lbl);
        gfx.drawTextMix(bx + (bw - lw) / 2, by + 2, lbl, !sel);
    }
}

void AppBadApple::renderConfirmDelModal(GfxCanvas& gfx, const DeviceSettings& cfg) const {
    const bool zh = (cfg.language == 1);
    const bool rhine = (cfg.uiTheme == 1);
    const int x = 36, y = 14, w = 181, h = 36;
    if (rhine) {
        gfx.fillRect(x - 1, y - 1, w + 2, h + 2, false);
        gfx.drawRect(x, y, w, h, true);
        gfx.fillRect(x, y, w, 13, true);
    } else {
        gfx.fillRoundRect(x - 1, y - 1, w + 2, h + 2, 4, false);
        gfx.drawRoundRect(x, y, w, h, 4, true);
        gfx.fillRoundRect(x + 2, y + 2, w - 4, 12, 2, true);
    }
    const char* q = zh ? "确认删除?" : "DELETE?";
    const int qw = gfx.measureTextMix(q);
    gfx.drawTextMix(x + (w - qw) / 2, y + 2, q, false);

    const char* btnsZh[2] = { "取消", "确认" };
    const char* btnsEn[2] = { "NO", "YES" };
    for (int i = 0; i < 2; ++i) {
        const int bx = x + 18 + i * 79;
        const int by = y + 18;
        const int bw = 66, bh = 13;
        const bool sel = (confirmIdx_ == static_cast<uint8_t>(i));
        if (rhine) {
            if (sel) gfx.fillRect(bx, by, bw, bh, true);
            else     gfx.drawRect(bx, by, bw, bh, true);
        } else {
            if (sel) gfx.fillRoundRect(bx, by, bw, bh, 3, true);
            else     gfx.drawRoundRect(bx, by, bw, bh, 3, true);
        }
        const char* lbl = zh ? btnsZh[i] : btnsEn[i];
        const int lw = gfx.measureTextMix(lbl);
        gfx.drawTextMix(bx + (bw - lw) / 2, by + 2, lbl, !sel);
    }
}

void AppBadApple::renderProceduralDemo(GfxCanvas& gfx, const DeviceSettings& cfg, uint32_t nowMs) {
    const float t = nowMs * 0.001f;
    const float angle = t * 1.4f;
    const float cs = cosf(angle);
    const float sn = sinf(angle);
    const int cx = 148;
    const int cy = 32;
    const float R = 25.0f;

    gfx.clear(false);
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
    gfx.drawCircle(cx, cy, static_cast<int>(R), true);
    if (cfg.language == 1) {
        gfx.drawTextMix(12, 16, "复古视频", true);
        gfx.drawTextMix(12, 28, "暂无片源", true);
        gfx.drawTextMix(12, 40, "双击返回", true);
        gfx.drawText(12, 53, "vfd.local", 1, true);
    } else {
        gfx.drawText(14, 16, "RETRO VIDEO", 1, true);
        gfx.drawText(14, 28, "NO .VFDV FILE", 1, true);
        gfx.drawText(14, 40, "2xOK TO BACK", 1, true);
        gfx.drawText(14, 52, "http://vfd.local", 1, true);
    }
}

void AppBadApple::updateStageVu(int stageL, int stageR) {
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
    // v1.2.3: explicitly clear both sidebars on BOTH MSB+LSB planes so 4-GRAY video never bleeds behind HUD text
    if (stageL > 0) gfx.fillRect(0, 0, stageL, GfxCanvas::H, false);
    if (stageR < GfxCanvas::W) gfx.fillRect(stageR, 0, GfxCanvas::W - stageR, GfxCanvas::H, false);

    if (stageL >= 2) gfx.drawVLine(stageL - 2, 0, GfxCanvas::H, true);
    if (stageR <= GfxCanvas::W - 2) gfx.drawVLine(stageR + 1, 0, GfxCanvas::H, true);

    updateStageVu(stageL, stageR);

    const int leftW = stageL - 4;
    if (leftW >= 54) {
        char buf[16];
        const uint32_t curSec = (hdr_.fpsNum > 0) ? ((curFrameIdx_ * hdr_.fpsDen) / hdr_.fpsNum) : 0;
        const uint32_t totSec = hdr_.durationMs / 1000u;

        snprintf(buf, sizeof(buf), "%s %uF", paused_ ? "HOLD" : (isGray4_ ? "4G" : "VFDV"),
                 static_cast<unsigned>(hdr_.fpsNum / (hdr_.fpsDen ? hdr_.fpsDen : 1)));
        gfx.drawText(4, 21, buf, 1, true);

        snprintf(buf, sizeof(buf), "%02lu:%02lu", static_cast<unsigned long>(curSec / 60),
                 static_cast<unsigned long>(curSec % 60));
        gfx.drawText(4, 31, buf, 1, true);
        snprintf(buf, sizeof(buf), "/%02lu:%02lu", static_cast<unsigned long>(totSec / 60),
                 static_cast<unsigned long>(totSec % 60));
        gfx.drawText(16, 40, buf, 1, true);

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

    {
        const int rx = stageR + 5;
        const int rightW = GfxCanvas::W - rx - 2;
        if (rightW >= 52) {
            char buf[16];
            snprintf(buf, sizeof(buf), "%02u:%02u", snap.hour, snap.minute);
            gfx.drawText(GfxCanvas::W - 33, 2, buf, 1, true);

            gfx.drawText(rx, 15, "VFD", 1, true);
            gfx.drawText(rx, 24, "DECK", 1, true);

            const float frac = hdr_.frameCount ? (static_cast<float>(curFrameIdx_) / static_cast<float>(hdr_.frameCount)) : 0.0f;
            gfx.drawProgressBar(rx, 36, rightW, 6, frac);

            snprintf(buf, sizeof(buf), "#%lu", static_cast<unsigned long>(curFrameIdx_));
            gfx.drawText(rx, 46, buf, 1, true);
            gfx.drawText(rx, 55, paused_ ? "PAUSED" : "PLAY >", 1, true);
        }
    }
}

void AppBadApple::renderNasaLeftDeck(GfxCanvas& gfx, const SensorSnapshot& snap) {
    updateStageVu(74, GfxCanvas::W);

    // Clear left telemetry deck on BOTH MSB & LSB planes
    gfx.fillRect(0, 0, 73, GfxCanvas::H, false);

    gfx.drawVLine(72, 0, GfxCanvas::H, true);
    gfx.drawHLine(70, 15, 2, true);
    gfx.drawHLine(70, 31, 2, true);
    gfx.drawHLine(70, 47, 2, true);

    gfx.drawText(46, 2, paused_ ? "HOLD" : "CAM1", 1, true);
    gfx.drawHLine(46, 11, 24, true);
    gfx.drawHLine(2, 18, 69, true);

    {
        char buf[24];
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

    // Crisp fiducial corners strictly within 74..252, 0..62
    for (int k = 0; k < 4; ++k) {
        gfx.xorPixel(74 + k, 0);   gfx.xorPixel(74, k);
        gfx.xorPixel(252 - k, 0);  gfx.xorPixel(252, k);
        gfx.xorPixel(74 + k, 62);  gfx.xorPixel(74, 62 - k);
        gfx.xorPixel(252 - k, 62); gfx.xorPixel(252, 62 - k);
    }
}

void AppBadApple::renderWallpaperClock(GfxCanvas& gfx, const SensorSnapshot& snap, uint32_t nowMs) {
    constexpr int cx = 164;
    constexpr int cy = 33;
    constexpr int cw = 88;
    constexpr int ch = 29;

    // Clear BOTH MSB & LSB planes under floating clock card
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
    if (uiMode_ != UiMode::PLAYING) {
        if (clipEntries_.empty()) {
            renderProceduralDemo(gfx, cfg, nowMs);
            return;
        }
        renderListView(gfx, snap, cfg);
        if (uiMode_ == UiMode::ACTION) renderActionModal(gfx, cfg);
        else if (uiMode_ == UiMode::CONFIRM_DEL) renderConfirmDelModal(gfx, cfg);
        return;
    }

    if (!fileOpen_) {
        renderProceduralDemo(gfx, cfg, nowMs);
        return;
    }

    if (!paused_) {
        const uint64_t elapsedMs = nowMs - playStartMs_;
        const uint32_t targetIdx = static_cast<uint32_t>(
            (elapsedMs * hdr_.fpsNum) / (static_cast<uint64_t>(hdr_.fpsDen) * 1000ULL)
        );
        int catchup = 0;
        bool wrapped = false;
        while (curFrameIdx_ <= targetIdx && catchup < 8) {
            const DecodeStatus st = decodeNextFrame(nowMs);
            catchup++;
            if (st == DecodeStatus::WRAPPED) {
                wrapped = true;
                break;
            }
            if (st == DecodeStatus::ERR) break;
        }
        if (!wrapped && curFrameIdx_ < targetIdx) {
            playStartMs_ = nowMs - static_cast<uint32_t>(
                (static_cast<uint64_t>(curFrameIdx_) * hdr_.fpsDen * 1000ULL) / hdr_.fpsNum
            );
        }
    }

    const uint8_t tpl = forceWallpaper_ ? 4u : static_cast<uint8_t>((hdr_.flags >> 1) & 0x07u);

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
        renderCinemaSidebars(gfx, snap, 62, 190);
    } else if (tpl == 2) {
        renderCinemaSidebars(gfx, snap, 84, 169);
    } else if (tpl == 3) {
        renderNasaLeftDeck(gfx, snap);
    } else if (tpl == 4) {
        renderWallpaperClock(gfx, snap, nowMs);
    } else if (paused_ || static_cast<int32_t>(osdUntilMs_ - nowMs) > 0) {
        gfx.fillRect(0, 54, GfxCanvas::W, 9, false);
        gfx.drawHLine(0, 54, GfxCanvas::W, true);
        char osd[44];
        if (statusTip_.length() > 0 && static_cast<int32_t>(statusTipUntilMs_ - nowMs) > 0) {
            snprintf(osd, sizeof(osd), "%s", statusTip_.c_str());
            gfx.drawTextMix(4, 53, osd, true);
        } else {
            snprintf(osd, sizeof(osd), "%s %lu/%lu",
                     paused_ ? "PAUSED" : (isGray4_ ? "4G PLAY" : "PLAY"),
                     static_cast<unsigned long>(curFrameIdx_),
                     static_cast<unsigned long>(hdr_.frameCount));
            gfx.drawText(4, 56, osd, 1, true);
        }
        const float frac = hdr_.frameCount ? (static_cast<float>(curFrameIdx_) / static_cast<float>(hdr_.frameCount)) : 0.0f;
        gfx.drawProgressBar(130, 56, 122, 6, frac);
    }
}

uint8_t AppBadApple::getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                                  WakeZone* outZones, uint8_t maxZones) const {
    (void)snap;
    (void)cfg;
    if (!outZones || maxZones == 0) return 0;
    if (uiMode_ != UiMode::PLAYING || !fileOpen_) return 0;

    uint8_t n = 0;
    auto addZone = [&](uint16_t x, uint8_t y, uint16_t w, uint8_t h,
                       uint8_t startPct, uint8_t lockPct, uint8_t flags, uint8_t group) {
        if (n >= maxZones) return;
        WakeZone& z = outZones[n++];
        z.x = x; z.y = y; z.w = w; z.h = h;
        z.startPct = startPct; z.lockPct = lockPct; z.flags = flags; z.group = group;
    };

    const uint8_t tpl = forceWallpaper_ ? 4u : static_cast<uint8_t>((hdr_.flags >> 1) & 0x07u);
    if (tpl == 0 || tpl >= 5) return 0;
    if (tpl == 1 || tpl == 2) {
        const int stageL = (tpl == 1) ? 62 : 84;
        const int stageR = (tpl == 1) ? 190 : 169;
        addZone(4, 20, 54, 42, 10, 48, 0, 0);
        addZone(static_cast<uint16_t>(stageL), 0, static_cast<uint16_t>(stageR - stageL), 63, 26, 66, 0, 1);
        addZone(static_cast<uint16_t>(stageR + 4), 0, static_cast<uint16_t>(GfxCanvas::W - stageR - 4), 63, 18, 62, 0, 2);
        return n;
    }
    if (tpl == 3) {
        addZone(2, 0, 71, 63, 8, 48, 0, 0);
        addZone(74, 0, 179, 63, 28, 68, 0, 1);
        return n;
    }
    addZone(0, 0, 253, 63, 8, 40, WZ_SPARSE_SPARK | WZ_NO_JITTER, 0);
    return n;
}
