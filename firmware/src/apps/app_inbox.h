#pragma once
#include <stdint.h>
#include <string.h>
#include "apps/app_base.h"
#include "ui/astra_lite.h"

// ============================================================================
// FW-05 NotificationInbox — zero-heap 16-entry ring queue + SW2/INBOX page.
//   Public pushNotification(...) API is ready for FW-06 POST /api/notify.
//   High-priority items (priority >= 1) trigger the full-screen inverse popup
//   overlay + hardware invert flash + buzzer melody; SW2 single mutes + marks read.
// ============================================================================
struct NotificationItem {
    uint16_t id;
    char source[16];
    char title[48];
    char body[96];
    char timeStr[12];
    uint8_t priority;   // 0 = normal, 1 = high priority
    bool unread;
    uint8_t melodyId;   // 0 message, 1 AI done, 2 pomo win, 3 sit reminder
};

class NotificationInbox {
public:
    static constexpr uint8_t CAPACITY = 16;

    void clear();
    uint16_t pushNotification(const char* source, const char* title, const char* body,
                              const char* timeStr, uint8_t priority = 0, uint8_t melodyId = 0);
    uint8_t count() const { return count_; }
    uint8_t unreadCount() const;
    // idx 0 = newest notification
    const NotificationItem* itemNewest(uint8_t idx) const;
    bool markRead(uint8_t newestIdx);
    void markAllRead();

    // High-priority full-screen popup state
    bool popupActive(uint32_t nowMs) const;
    const NotificationItem* popupItem() const;
    uint32_t popupStartMs() const { return popupStartMs_; }
    uint16_t popupId() const { return popupId_; }
    void dismissPopup(bool markItemRead = true);

private:
    NotificationItem items_[CAPACITY]{};
    uint8_t head_ = 0;       // oldest entry
    uint8_t count_ = 0;
    uint16_t nextId_ = 1;
    mutable uint16_t popupId_ = 0;
    uint32_t popupStartMs_ = 0;
};

NotificationInbox& notificationInbox();

// Convenience global API (also usable by FW-06 /api/notify)
uint16_t pushNotification(const char* source, const char* title, const char* body,
                          const char* timeStr, uint8_t priority = 0, uint8_t melodyId = 0);

class AppInbox : public AppBase {
public:
    AppId id() const override { return AppId::INBOX; }
    uint32_t targetFrameMs() const override { return 16; } // FW-26: 60 FPS selection spring

    void onEnter(const SensorSnapshot& snap, const DeviceSettings& cfg) override;
    bool onWheel(WheelEvent ev, const SensorSnapshot& snap, DeviceSettings& cfg) override;
    void render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) override;
    uint8_t getWakeZones(const SensorSnapshot& snap, const DeviceSettings& cfg,
                         WakeZone* outZones, uint8_t maxZones) const override;

    uint8_t selected() const { return selected_; }

private:
    void renderLoneTrail(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs);
    uint8_t selected_ = 0;   // index among newest-first notifications
    AstraEase selY_;         // FW-19 Rhine selection bar 150ms spring slide
    uint32_t selLastMs_ = 0;
    bool selPrimed_ = false;
};

// Full-screen inverse high-priority popup (main draws it after the app, before present()).
bool inboxPopupVisible(uint32_t nowMs);
void renderInboxPopup(GfxCanvas& gfx, uint32_t nowMs, const DeviceSettings* cfg = nullptr, bool loneTheme = false);
