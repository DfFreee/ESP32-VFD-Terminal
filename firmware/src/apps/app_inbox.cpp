#include "apps/app_inbox.h"
#include "ui/m3e_kit.h"
#include "ui/lone_trail_kit.h"
#include <Arduino.h>
#include <stdio.h>

namespace {
NotificationInbox gInbox;
constexpr uint32_t POPUP_MAX_MS = 15000UL;

void copyStr(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    // FW-19: truncate on a valid UTF-8 codepoint boundary (never leave a broken trailing glyph).
    const size_t n = strlen(src);
    const size_t maxBytes = cap - 1;
    size_t i = 0;
    while (i < n) {
        const uint8_t b = static_cast<uint8_t>(src[i]);
        size_t clen = 1;
        if ((b & 0xE0u) == 0xC0u) clen = 2;
        else if ((b & 0xF0u) == 0xE0u) clen = 3;
        else if ((b & 0xF8u) == 0xF0u) clen = 4;
        if (i + clen > n || i + clen > maxBytes) break;
        bool ok = true;
        for (size_t k = 1; k < clen; ++k) {
            if ((static_cast<uint8_t>(src[i + k]) & 0xC0u) != 0x80u) { ok = false; break; }
        }
        if (!ok) { clen = 1; }
        i += clen;
    }
    if (i < n && maxBytes >= 3) {
        // FW-19: storage-level truncation also reserves "...", never silently chops text.
        const size_t limit = maxBytes - 3;
        size_t j = 0;
        while (j < i) {
            const uint8_t b = static_cast<uint8_t>(src[j]);
            size_t clen = 1;
            if ((b & 0xE0u) == 0xC0u) clen = 2;
            else if ((b & 0xF0u) == 0xE0u) clen = 3;
            else if ((b & 0xF8u) == 0xF0u) clen = 4;
            if (j + clen > limit) break;
            j += clen;
        }
        if (j) memcpy(dst, src, j);
        dst[j] = '.'; dst[j + 1] = '.'; dst[j + 2] = '.';
        dst[j + 3] = '\0';
    } else {
        if (i) memcpy(dst, src, i);
        dst[i] = '\0';
    }
}
} // namespace

NotificationInbox& notificationInbox() { return gInbox; }

uint16_t pushNotification(const char* source, const char* title, const char* body,
                          const char* timeStr, uint8_t priority, uint8_t melodyId) {
    return gInbox.pushNotification(source, title, body, timeStr, priority, melodyId);
}

void NotificationInbox::clear() {
    memset(items_, 0, sizeof(items_));
    head_ = 0;
    count_ = 0;
    popupId_ = 0;
    popupStartMs_ = 0;
}

uint16_t NotificationInbox::pushNotification(const char* source, const char* title, const char* body,
                                             const char* timeStr, uint8_t priority, uint8_t melodyId) {
    uint8_t slot;
    if (count_ >= CAPACITY) {
        slot = head_;
        head_ = static_cast<uint8_t>((head_ + 1u) % CAPACITY);
    } else {
        slot = static_cast<uint8_t>((head_ + count_) % CAPACITY);
        count_++;
    }
    NotificationItem& it = items_[slot];
    memset(&it, 0, sizeof(it));
    it.id = nextId_++;
    if (nextId_ == 0) nextId_ = 1;
    copyStr(it.source, sizeof(it.source), source ? source : "SYS");
    copyStr(it.title, sizeof(it.title), title ? title : "");
    copyStr(it.body, sizeof(it.body), body ? body : "");
    copyStr(it.timeStr, sizeof(it.timeStr), timeStr ? timeStr : "");
    it.priority = priority ? 1 : 0;
    it.unread = true;
    it.melodyId = melodyId;
    if (it.priority >= 1) {
        popupId_ = it.id;
        popupStartMs_ = millis();
    }
    return it.id;
}

const NotificationItem* NotificationInbox::itemNewest(uint8_t idx) const {
    if (idx >= count_) return nullptr;
    const uint8_t pos = static_cast<uint8_t>((head_ + count_ - 1u - idx + CAPACITY) % CAPACITY);
    return &items_[pos];
}

uint8_t NotificationInbox::unreadCount() const {
    uint8_t u = 0;
    for (uint8_t i = 0; i < count_; ++i) {
        const NotificationItem* it = itemNewest(i);
        if (it && it->unread) u++;
    }
    return u;
}

bool NotificationInbox::markRead(uint8_t newestIdx) {
    if (newestIdx >= count_) return false;
    const uint8_t pos = static_cast<uint8_t>((head_ + count_ - 1u - newestIdx + CAPACITY) % CAPACITY);
    items_[pos].unread = false;
    return true;
}

void NotificationInbox::markAllRead() {
    for (uint8_t i = 0; i < count_; ++i) {
        const uint8_t pos = static_cast<uint8_t>((head_ + i) % CAPACITY);
        items_[pos].unread = false;
    }
}

const NotificationItem* NotificationInbox::popupItem() const {
    if (popupId_ == 0 || count_ == 0) return nullptr;
    for (uint8_t i = 0; i < count_; ++i) {
        const uint8_t pos = static_cast<uint8_t>((head_ + i) % CAPACITY);
        if (items_[pos].id == popupId_) return &items_[pos];
    }
    return nullptr;
}

bool NotificationInbox::popupActive(uint32_t nowMs) const {
    if (!popupItem()) { popupId_ = 0; return false; }
    // FW-13 P2: signed elapsed diff + clear expired popupId_ so re-show logic never stalls
    const int32_t el = static_cast<int32_t>(nowMs - popupStartMs_);
    if (el < 0 || el >= static_cast<int32_t>(POPUP_MAX_MS)) {
        popupId_ = 0;
        return false;
    }
    return true;
}

void NotificationInbox::dismissPopup(bool markItemRead) {
    if (markItemRead && popupId_ != 0) {
        for (uint8_t i = 0; i < count_; ++i) {
            const uint8_t pos = static_cast<uint8_t>((head_ + i) % CAPACITY);
            if (items_[pos].id == popupId_) {
                items_[pos].unread = false;
                break;
            }
        }
    }
    popupId_ = 0;
    popupStartMs_ = 0;
}

// ============================================================================
// AppInbox — notification center page (wheel browse / OK mark read)
// ============================================================================
void AppInbox::onEnter(const SensorSnapshot&, const DeviceSettings&) {
    selected_ = 0;
    selY_.snap(16.0f);
    selY_.springMode = true;
    selLastMs_ = 0;
    selPrimed_ = false;
}

bool AppInbox::onWheel(WheelEvent ev, const SensorSnapshot&, DeviceSettings&) {
    NotificationInbox& ib = notificationInbox();
    const uint8_t n = ib.count();
    if (n == 0) {
        selected_ = 0;
        // FW-19: INBOX is a SW2 special page; consume navigation wheel at edges (never jump main ring).
        return (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG ||
                ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG);
    }
    if (selected_ >= n) selected_ = static_cast<uint8_t>(n - 1);
    if (ev == WheelEvent::LEFT || ev == WheelEvent::LEFT_LONG) {
        if (selected_ > 0) selected_--;
        return true;
    }
    if (ev == WheelEvent::RIGHT || ev == WheelEvent::RIGHT_LONG) {
        if (selected_ + 1 < n) selected_++;
        return true;
    }
    // Short OK = mark current read; double OK = mark ALL read; OK_LONG stays global Astra menu!
    if (ev == WheelEvent::OK_SHORT) {
        ib.markRead(selected_);
        ib.dismissPopup(false);
        return true;
    }
    if (ev == WheelEvent::OK_DOUBLE) {
        ib.markAllRead();
        ib.dismissPopup(false);
        return true;
    }
    return false;
}


// ============================================================================
// FW-17A Lone Trail v3 LONE THEME Notification Center (LT3-11):
//   inverse chamfer header + caution hatch, star timeline, up to 3 cut-corner
//   cards, high-priority /// strip + inverse [HIGH] stamp, inverse selection,
//   and deep-space NO DISPATCH empty state.
// ============================================================================
void AppInbox::renderLoneTrail(GfxCanvas& gfx, const SensorSnapshot& snap,
                               const DeviceSettings& cfg, uint32_t nowMs) {
    (void)snap;
    gfx.clear(false);
    const bool zh = (cfg.language == 1);
    const bool g4 = gfx.grayEnabled();
    NotificationInbox& ib = notificationInbox();
    const uint8_t n = ib.count();
    const uint8_t unread = ib.unreadCount();
    if (n == 0) selected_ = 0;
    else if (selected_ >= n) selected_ = static_cast<uint8_t>(n - 1);
    // #FW-29 Direction A: full-width solid inverse status header
    gfx.fillRect(0, 0, GfxCanvas::W, 12, true);
    char headBuf[48];
    if (zh) snprintf(headBuf, sizeof(headBuf), "DISPATCH | %u 未读", static_cast<unsigned>(unread));
    else snprintf(headBuf, sizeof(headBuf), "DISPATCH | %u UNREAD", static_cast<unsigned>(unread));
    gfx.drawTextMixClipped(5, 1, 180, headBuf, false);
    LoneTrailKit::drawDiagHatch45(gfx, 190, 0, 58, 12, 6, 2, false);
    if (n == 0) {
        const int ew = gfx.measureTextWidth("NO DISPATCH", 1);
        gfx.drawText((GfxCanvas::W - ew) / 2, 27, "NO DISPATCH", 1, true);
        if (zh) {
            const int cw = gfx.measureTextMix("暂无调度");
            gfx.drawTextMix((GfxCanvas::W - cw) / 2, 40, "暂无调度", true);
        }
        const char* hint = zh ? "SW2 单按返回" : "SW2: BACK";
        const int hw = gfx.measureTextMix(hint);
        gfx.drawTextMix((GfxCanvas::W - hw) / 2, 52, hint, true);
        return;
    }
    const int winStart = (selected_ > 2) ? static_cast<int>(selected_) - 2 : 0;
    const int selRow = constrain(static_cast<int>(selected_) - winStart, 0, 2);
    // FW-19 / FW-38A: equal-pitch rows (15px), crisp L3 solid bar + L0 black text for selected row!
    const int rowY[3] = {16, 31, 46};
    for (int r = 0; r < 3; ++r) {
        const int idx = winStart + r;
        if (idx >= static_cast<int>(n)) break;
        const NotificationItem* it = ib.itemNewest(static_cast<uint8_t>(idx));
        if (!it) continue;
        const int y = rowY[r];
        const bool high = (it->priority >= 1);
        const bool isSel = (r == selRow);
        if (isSel) gfx.fillRect(3, y, 247, 12, true);
        int textX = 4;
        int clipW = 240;
        if (high) {
            if (isSel) {
                gfx.fillRect(2, y, 4, 11, false);
                gfx.fillRect(8, y, 30, 11, false);
                const int hw = gfx.measureTextWidth("HIGH", 1);
                gfx.drawText(8 + (30 - hw) / 2, y + 2, "HIGH", 1, true);
                for (int i = 0; i < 3; ++i) gfx.fillRect(181 + i * 7, y + 4, 3, 3, false);
            } else {
                LoneTrailKit::drawDiagHatch45(gfx, 2, y, 4, 11, 4, 2, true);
                LoneTrailKit::drawInvertedBadge(gfx, 8, y, 30, 11, "HIGH", nullptr, true);
                for (int i = 0; i < 3; ++i) gfx.fillRect(181 + i * 7, y + 4, 3, 3, true);
            }
            textX = 43;
        } else {
            if (it->unread) {
                if (isSel) gfx.fillRect(2, y + 2, 4, 8, false);
                else       LoneTrailKit::drawDiagHatch45(gfx, 2, y, 4, 11, 4, 2, true);
            } else {
                gfx.fillRect(3, y + 4, 3, 3, !isSel);
            }
            textX = 11;
        }
        int tw = 0;
        if (it->timeStr[0]) tw = gfx.measureTextMix(it->timeStr);
        const int tx = (tw > 0) ? (245 - tw) : 245;
        if (high) clipW = (181 - 5) - textX;
        else clipW = (tx - 6) - textX;
        char line[128];
        const char* src = it->source[0] ? it->source : (zh ? "系统" : "SYS");
        const char* bodyTxt = it->title[0] ? it->title : it->body;
        if (high) {
            if (it->source[0]) snprintf(line, sizeof(line), "%s %s", it->source, bodyTxt);
            else               snprintf(line, sizeof(line), "%s", bodyTxt); // #FW-38A: no leading space!
        } else {
            snprintf(line, sizeof(line), "%s %s", src, bodyTxt);
        }
        if (clipW > 8) {
            if (isSel)                      gfx.drawTextMixEllipsis(textX, y + 1, clipW, line, false);
            else if (g4 && !it->unread && !high) gfx.drawTextMixEllipsisGray(textX, y + 1, clipW, line, GfxCanvas::GRAY_1);
            else if (g4 && !high)           gfx.drawTextMixEllipsisGray(textX, y + 1, clipW, line, GfxCanvas::GRAY_2);
            else                            gfx.drawTextMixEllipsis(textX, y + 1, clipW, line, true);
        }
        if (tw > 0) {
            if (isSel)  gfx.drawTextMix(tx, y + 1, it->timeStr, false);
            else if (g4) gfx.drawTextMixGray(tx, y + 1, it->timeStr, it->unread ? GfxCanvas::GRAY_2 : GfxCanvas::GRAY_1);
            else         gfx.drawTextMix(tx, y + 1, it->timeStr, true);
        }
    }
    selY_.snap(static_cast<float>(rowY[selRow]));
    selLastMs_ = nowMs;
    selPrimed_ = true;
}
void AppInbox::render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    if (cfg.uiTheme == 1) { renderLoneTrail(gfx, snap, cfg, nowMs); return; }
    (void)nowMs;
    gfx.clear(false);
    const bool zh = (cfg.language == 1);
    const bool g4 = gfx.grayEnabled();
    NotificationInbox& ib = notificationInbox();
    const uint8_t n = ib.count();
    const uint8_t unread = ib.unreadCount();
    if (n == 0) selected_ = 0;
    else if (selected_ >= n) selected_ = static_cast<uint8_t>(n - 1);

    // Header (#UI-05 frame 10): [通知/INBOX] filled pill + "N 条未读" + right 8-lobe flower
    const int pillW = M3eKit::drawPillText(gfx, 4, 2, 14, zh ? "通知" : "NOTIF", true, true, 6);
    char meta[32];
    if (zh) snprintf(meta, sizeof(meta), "%u 条未读", static_cast<unsigned>(unread));
    else    snprintf(meta, sizeof(meta), "%u UNREAD", static_cast<unsigned>(unread));
    gfx.drawTextMixHalo(pillW + 9, 4, meta);
    // right 8-lobe flower badge (odd-symmetric centered around (240,8))
    M3eKit::drawCircleFill(gfx, 240.5f, 8.5f, 8.2f, false);
    M3eKit::drawScallop8(gfx, 240, 8, 6, 0.0f, true);
    if (unread > 0) {
        char nb[4];
        snprintf(nb, sizeof(nb), "%u", static_cast<unsigned>(unread > 9 ? 9 : unread));
        gfx.drawText35(239, 6, nb, false, 4);
    }

    if (n == 0) {
        M3eKit::drawSquircleOutlined(gfx, 8, 20, 237, 38, 10, true, false);
        const char* empty = zh ? "暂无未读消息" : "NO NEW NOTIFICATIONS";
        const int ew = gfx.measureTextMix(empty);
        gfx.drawTextMix((GfxCanvas::W - ew) / 2, 28, empty, true);
        const char* hint = zh ? "SW2 单按返回" : "SW2: BACK";
        const int hw = gfx.measureTextMix(hint);
        gfx.drawTextMix((GfxCanvas::W - hw) / 2, 43, hint, true);
        return;
    }

    // FW-19: 3 visible equal rows (y=16/31/46, h=12), same pitch as Rhine DISPATCH.
    const int winStart = (selected_ > 2) ? static_cast<int>(selected_) - 2 : 0;
    for (int r = 0; r < 3; ++r) {
        const int idx = winStart + r;
        if (idx >= static_cast<int>(n)) break;
        const NotificationItem* it = ib.itemNewest(static_cast<uint8_t>(idx));
        if (!it) continue;
        const bool sel = (idx == static_cast<int>(selected_));
        const int y = 16 + r * 15;
        if (sel) M3eKit::drawPillFilled(gfx, 4, y, 245, 12, true, true);
        else     M3eKit::drawSquircleOutlined(gfx, 4, y, 245, 12, 6, true, false);

        // Left marker: unread 8-lobe flower or priority star/dot
        if (it->unread) {
            M3eKit::drawScallop8(gfx, 13, y + 6, 4.2f, 0.2f, !sel);
        } else if (it->priority >= 1) {
            M3eKit::drawCircleFill(gfx, 13, y + 6, 2.4f, !sel);
        } else {
            gfx.drawCircle(13, y + 6, 2, !sel);
        }
        // Source + title combined; right-aligned time (mixed font supports Chinese e.g. "2分钟前")
        char src[28];
        if (it->source[0]) snprintf(src, sizeof(src), "%.22s", it->source);
        else snprintf(src, sizeof(src), "%s", zh ? "系统" : "SYS");
        char titleBuf[112];
        if (it->title[0]) snprintf(titleBuf, sizeof(titleBuf), "%s %s", src, it->title);
        else snprintf(titleBuf, sizeof(titleBuf), "%s %s", src, it->body[0] ? it->body : "");
        int timeW = 0;
        if (it->timeStr[0]) timeW = gfx.measureTextMix(it->timeStr);
        const int xTitle = 21;
        const int maxTitleW = 242 - timeW - 5 - xTitle;
        if (maxTitleW > 12) {
            if (sel)                                gfx.drawTextMixEllipsis(xTitle, y + 1, maxTitleW, titleBuf, false);
            else if (g4 && it->priority >= 1)       gfx.drawTextMixEllipsisGray(xTitle, y + 1, maxTitleW, titleBuf, GfxCanvas::GRAY_3);
            else if (g4 && it->unread)              gfx.drawTextMixEllipsisGray(xTitle, y + 1, maxTitleW, titleBuf, GfxCanvas::GRAY_2);
            else if (g4)                            gfx.drawTextMixEllipsisGray(xTitle, y + 1, maxTitleW, titleBuf, GfxCanvas::GRAY_1);
            else                                    gfx.drawTextMixEllipsis(xTitle, y + 1, maxTitleW, titleBuf, true);
        }
        if (it->timeStr[0]) {
            const int tx = 242 - timeW;
            if (tx > xTitle + 20) {
                if (sel)                            gfx.drawTextMix(tx, y + 1, it->timeStr, false);
                else if (g4 && it->priority >= 1)   gfx.drawTextMixGray(tx, y + 1, it->timeStr, GfxCanvas::GRAY_3);
                else if (g4 && it->unread)          gfx.drawTextMixGray(tx, y + 1, it->timeStr, GfxCanvas::GRAY_2);
                else if (g4)                        gfx.drawTextMixGray(tx, y + 1, it->timeStr, GfxCanvas::GRAY_1);
                else                                gfx.drawTextMix(tx, y + 1, it->timeStr, true);
            } else {
                M3eKit::drawText35RightHalo(gfx, it->timeStr, 242, y + 3, !sel, 4);
            }
        }
    }
}

uint8_t AppInbox::getWakeZones(const SensorSnapshot&, const DeviceSettings& cfg,
                               WakeZone* outZones, uint8_t maxZones) const {
    if (!outZones || maxZones == 0) return 0;
    uint8_t n = 0;
    auto put = [&](uint16_t x, uint8_t y, uint16_t w, uint8_t h, uint8_t s, uint8_t l, uint8_t f) {
        if (n >= maxZones) return;
        outZones[n].x = x; outZones[n].y = y; outZones[n].w = w; outZones[n].h = h;
        outZones[n].startPct = s; outZones[n].lockPct = l; outZones[n].flags = f; outZones[n].group = 0;
        n++;
    };
    if (cfg.uiTheme == 1) {
        put(4, 1, 180, 12, 5, 26, WZ_FAST);
        put(190, 2, 56, 10, 12, 36, WZ_NO_JITTER);
        put(6, 16, 8, 46, 18, 46, WZ_NO_JITTER);
        for (uint8_t r = 0; r < 3; ++r) {
            put(4, static_cast<uint8_t>(16 + r * 15), 245, 12,
                static_cast<uint8_t>(22 + r * 9), static_cast<uint8_t>(54 + r * 12), 0);
        }
        return n;
    }
    put(4, 2, 196, 14, 5, 28, WZ_FAST);
    put(224, 1, 24, 15, 14, 42, WZ_NO_JITTER);
    put(4, 16, 245, 12, 22, 58, 0);
    put(4, 31, 245, 12, 36, 74, 0);
    put(4, 46, 245, 12, 50, 90, WZ_STUBBORN | WZ_NO_JITTER);
    return n;
}

// ============================================================================
// Full-screen inverse high-priority popup overlay (spring drop from top)
// ============================================================================
bool inboxPopupVisible(uint32_t nowMs) {
    return notificationInbox().popupActive(nowMs);
}

void renderInboxPopup(GfxCanvas& gfx, uint32_t nowMs, const DeviceSettings* cfg, bool loneTheme) {
    NotificationInbox& ib = notificationInbox();
    if (!ib.popupActive(nowMs)) return;
    const NotificationItem* it = ib.popupItem();
    if (!it) return;
    const bool zhPopup = (cfg != nullptr) && (cfg->language == 1);
    // FW-17B sharp damped popup: easeOutCubic 300ms slide-up 12px in / 200ms slide-down 8px out
    const uint32_t el = static_cast<uint32_t>(nowMs - ib.popupStartMs());
    auto easeOutCubicF = [](float x) {
        if (x <= 0.0f) return 0.0f;
        if (x >= 1.0f) return 1.0f;
        const float q = 1.0f - x;
        return 1.0f - q * q * q;
    };
    const float pin = constrain(el / 300.0f, 0.0f, 1.0f);
    int py = -12 + static_cast<int>(lroundf(12.0f * easeOutCubicF(pin)));
    const int32_t remain = 15000L - static_cast<int32_t>(el);
    if (remain >= 0 && remain < 200) {
        const float pout = 1.0f - static_cast<float>(remain) / 200.0f;
        py = static_cast<int>(lroundf(8.0f * easeOutCubicF(pout)));
    }
    if (py > 0) py = 0; // full-screen inverse sheet stays anchored at top when entering (micro drop 12px)
    const int oy = py;

    if (loneTheme) {
        // Rhine cut-corner inverse engineering sheet
        gfx.fillRect(0, 0, GfxCanvas::W, GfxCanvas::H, false);
        LoneTrailKit::fillChamferBox(gfx, 0, oy, GfxCanvas::W, GfxCanvas::H, 6, true, 0x0F);
        LoneTrailKit::fillChamferBox(gfx, 0, oy + 2, GfxCanvas::W, 11, 4, false, 0x0A);
        gfx.drawTextMixEllipsis(6, oy + 3, 74, it->source[0] ? it->source : "NOTIFY", true);
        gfx.drawText35(84, oy + 5, "HIGH", true, 4);
        if (it->timeStr[0]) {
            const int tw = gfx.measureTextMix(it->timeStr);
            int tx = 247 - tw;
            if (tx < 112) tx = 112;
            if (tx + tw <= 247) gfx.drawTextMix(tx, oy + 3, it->timeStr, true);
            else gfx.drawTextMixClipped(tx, oy + 3, 247 - tx, it->timeStr, true);
        }
        // FW-27: white body ends at oy+47, explicit 2px pure-black seam oy+48..49 before footer oy+50!
        if (gfx.measureTextMix(it->title) <= 237) {
            gfx.drawTextMixEllipsis(8, oy + 15, 237, it->title, false);
            gfx.drawTextMix2LinesEllipsis(8, oy + 27, 237, 10, it->body, false);
        } else {
            gfx.drawTextMix2LinesEllipsis(8, oy + 15, 237, 10, it->title, false);
            gfx.drawTextMixEllipsis(8, oy + 37, 237, it->body, false);
        }
        gfx.fillRect(0, oy + 48, GfxCanvas::W, 2, false);
        LoneTrailKit::fillChamferBox(gfx, 0, oy + 50, GfxCanvas::W, 13, 4, false, 0x0A);
        gfx.drawTextMix(8, oy + 52, zhPopup ? "双击SW2:通知 · OK:消音" : "2xSW2:INBOX · OK:MUTE", true);
        M3eKit::drawText35RightHalo(gfx, "INBOX", 245, oy + 54, true, 4);
        return;
    }

    // Sliding full-screen inverse panel (white card, black text), translated by py
    gfx.fillRect(0, 0, GfxCanvas::W, GfxCanvas::H, false);
    {
        const int visY0 = (py < 0) ? 0 : py;
        const int visY1 = (py + GfxCanvas::H > GfxCanvas::H) ? GfxCanvas::H : (py + GfxCanvas::H);
        if (visY1 > visY0) gfx.fillRect(0, visY0, GfxCanvas::W, visY1 - visY0, true);
    }

    // Header black bar within white panel: source (clipped before x=84 HIGH) + HIGH + mixed right time
    gfx.fillRect(0, oy + 2, GfxCanvas::W, 11, false);
    gfx.drawTextMixEllipsis(6, oy + 3, 74, it->source[0] ? it->source : "NOTIFY", true);
    gfx.drawText35(84, oy + 5, "HIGH", true, 4);
    if (it->timeStr[0]) {
        const int tw = gfx.measureTextMix(it->timeStr);
        int tx = 247 - tw;
        if (tx < 112) tx = 112;
        if (tx + tw <= 247) gfx.drawTextMix(tx, oy + 3, it->timeStr, true);
        else gfx.drawTextMixClipped(tx, oy + 3, 247 - tx, it->timeStr, true);
    }
    // Title / body (black on white): FW-27 safe area y13..47, explicit 2px pure-black seam y48..49.
    if (gfx.measureTextMix(it->title) <= 237) {
        gfx.drawTextMixEllipsis(8, oy + 15, 237, it->title, false);
        gfx.drawTextMix2LinesEllipsis(8, oy + 27, 237, 10, it->body, false);
    } else {
        gfx.drawTextMix2LinesEllipsis(8, oy + 15, 237, 10, it->title, false);
        gfx.drawTextMixEllipsis(8, oy + 37, 237, it->body, false);
    }
    gfx.fillRect(0, oy + 48, GfxCanvas::W, 2, false);
    // Footer black bar
    gfx.fillRect(0, oy + 50, GfxCanvas::W, 13, false);
    gfx.drawTextMix(8, oy + 52, zhPopup ? "双击SW2:通知 · OK:消音" : "2xSW2:INBOX · OK:MUTE", true);
    M3eKit::drawText35RightHalo(gfx, "INBOX", 245, oy + 54, true, 4);
}
