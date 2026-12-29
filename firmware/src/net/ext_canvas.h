#pragma once
#include <Arduino.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "drivers/gfx_canvas.h"
#if defined(ESP32)
#include <esp_heap_caps.h>
#endif

// ============================================================================
// #V12-A: External 2-bit 4-level Canvas Takeover + 16-slot Input Event Ring
//   - Lazy 4,048 B PSRAM buffer ([MSB 2024B][LSB 2024B], matches VM_FLAG_GRAY2)
//   - Safety watchdog auto-releases back to Clock after 5,000 ms of silence
//   - SW2 LONG on device force-exits immediately with toast
//   - Captures wheel / SW2 events into a monotonic seq ring for /api/input/events
//     and WS :81 broadcast ("INPUT:<seq>:<key>")
// ============================================================================
class ExtCanvasManager {
public:
    static constexpr size_t PLANE_BYTES = GfxCanvas::BANDS * GfxCanvas::W; // 2024 B
    static constexpr size_t GRAY2_BYTES = PLANE_BYTES * 2u;                // 4048 B
    static constexpr uint32_t WATCHDOG_MS = 5000UL;
    static constexpr size_t EVENT_CAP = 16u;

    struct InputEvent {
        uint32_t seq = 0;
        uint32_t ms = 0;
        char key[16]{};
    };

    bool ensureBuf() {
        if (buf_) return true;
#if defined(ESP32)
        buf_ = static_cast<uint8_t*>(heap_caps_malloc(GRAY2_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!buf_) buf_ = static_cast<uint8_t*>(malloc(GRAY2_BYTES));
#else
        buf_ = static_cast<uint8_t*>(malloc(GRAY2_BYTES));
#endif
        if (buf_) memset(buf_, 0, GRAY2_BYTES);
        return buf_ != nullptr;
    }

    bool pushFrameGray2(const uint8_t* data, size_t len, uint32_t nowMs) {
        if (!data || len != GRAY2_BYTES || !ensureBuf()) return false;
        memcpy(buf_, data, GRAY2_BYTES);
        active_ = true;
        lastFrameMs_ = nowMs;
        framesRx_++;
        return true;
    }

    bool pushFrameMono1(const uint8_t* data, size_t len, uint32_t nowMs) {
        if (!data || len != PLANE_BYTES || !ensureBuf()) return false;
        memcpy(buf_, data, PLANE_BYTES);
        memcpy(buf_ + PLANE_BYTES, data, PLANE_BYTES);
        active_ = true;
        lastFrameMs_ = nowMs;
        framesRx_++;
        return true;
    }

    void release() {
        active_ = false;
    }

    bool isActive(uint32_t nowMs) {
        if (!active_) return false;
        if (static_cast<uint32_t>(nowMs - lastFrameMs_) >= WATCHDOG_MS) {
            active_ = false;
            return false;
        }
        return true;
    }

    bool isActiveConst(uint32_t nowMs) const {
        if (!active_) return false;
        return static_cast<uint32_t>(nowMs - lastFrameMs_) < WATCHDOG_MS;
    }

    void blitTo(GfxCanvas& gfx) const {
        if (!buf_) return;
        memcpy(gfx.raw(), buf_, PLANE_BYTES);
        if (gfx.rawLsb() != nullptr) {
            memcpy(*gfx.rawLsb(), buf_ + PLANE_BYTES, PLANE_BYTES);
        }
    }

    uint32_t pushInput(const char* key, uint32_t nowMs) {
        if (!key || !key[0]) return lastSeq_;
        lastSeq_++;
        InputEvent& slot = events_[evHead_];
        slot.seq = lastSeq_;
        slot.ms = nowMs;
        strncpy(slot.key, key, sizeof(slot.key) - 1);
        slot.key[sizeof(slot.key) - 1] = '\0';
        evHead_ = (evHead_ + 1u) % EVENT_CAP;
        if (evCount_ < EVENT_CAP) evCount_++;
        return lastSeq_;
    }

    uint32_t lastSeq() const { return lastSeq_; }
    uint32_t framesRx() const { return framesRx_; }

    size_t formatEventsJson(uint32_t sinceSeq, uint32_t nowMs, char* out, size_t cap) const {
        if (!out || cap < 64) return 0;
        size_t pos = 0;
        pos += static_cast<size_t>(snprintf(out + pos, cap - pos, "{\"events\":["));
        bool first = true;
        const size_t start = (evCount_ == EVENT_CAP) ? evHead_ : 0u;
        for (size_t i = 0; i < evCount_; ++i) {
            const InputEvent& e = events_[(start + i) % EVENT_CAP];
            if (e.seq <= sinceSeq) continue;
            if (pos + 64 >= cap) break;
            pos += static_cast<size_t>(snprintf(
                out + pos, cap - pos, "%s{\"seq\":%lu,\"key\":\"%s\",\"ms\":%lu}",
                first ? "" : ",",
                static_cast<unsigned long>(e.seq), e.key, static_cast<unsigned long>(e.ms)));
            first = false;
        }
        pos += static_cast<size_t>(snprintf(
            out + pos, cap - pos, "],\"lastSeq\":%lu,\"canvasActive\":%s}",
            static_cast<unsigned long>(lastSeq_),
            isActiveConst(nowMs) ? "true" : "false"));
        return pos;
    }

private:
    uint8_t* buf_ = nullptr;
    bool active_ = false;
    uint32_t lastFrameMs_ = 0;
    uint32_t framesRx_ = 0;

    InputEvent events_[EVENT_CAP]{};
    size_t evHead_ = 0;
    size_t evCount_ = 0;
    uint32_t lastSeq_ = 0;
};

inline ExtCanvasManager& extCanvas() {
    static ExtCanvasManager inst;
    return inst;
}
