#pragma once
#include <stdint.h>

// ============================================================================
// FW-03 SW2 (GPIO0 / KEY_BOOT) zero-blocking debounced state machine.
//   - Single press  : release + 320 ms double-click window expiry
//   - Double press  : 2nd press down within 320 ms of first release, then release
//   - Long press    : held >= 1500 ms (fires once while held, cancels pending taps)
// Pure logic (no Arduino calls) so it is offline unit-testable.
// ============================================================================
class Sw2Button {
public:
    enum class Event : uint8_t {
        NONE = 0,
        SINGLE,
        DOUBLE,
        LONG
    };

    static constexpr uint32_t DEBOUNCE_MS = 25;
    static constexpr uint32_t DOUBLE_WINDOW_MS = 320;
    static constexpr uint32_t LONG_HOLD_MS = 1500;

    void reset() {
        prevRaw_ = false;
        stable_ = false;
        longFired_ = false;
        pendingSingle_ = false;
        secondCandidate_ = false;
        changeMs_ = 0;
        downMs_ = 0;
        releaseMs_ = 0;
    }

    // rawPressed == true when GPIO0 reads LOW (active-low button).
    Event update(bool rawPressed, uint32_t nowMs) {
        Event ev = Event::NONE;

        if (rawPressed != prevRaw_) {
            prevRaw_ = rawPressed;
            changeMs_ = nowMs;
        }
        if ((nowMs - changeMs_) >= DEBOUNCE_MS && rawPressed != stable_) {
            stable_ = rawPressed;
            if (stable_) {
                // Press-down edge
                secondCandidate_ = pendingSingle_ && ((nowMs - releaseMs_) <= DOUBLE_WINDOW_MS);
                if (pendingSingle_ && !secondCandidate_) {
                    pendingSingle_ = false;
                    ev = Event::SINGLE;
                }
                downMs_ = nowMs;
                longFired_ = false;
            } else {
                // Release edge
                if (!longFired_) {
                    if (secondCandidate_) {
                        secondCandidate_ = false;
                        pendingSingle_ = false;
                        ev = Event::DOUBLE;
                    } else if (ev == Event::NONE) {
                        pendingSingle_ = true;
                        releaseMs_ = nowMs;
                    }
                }
                longFired_ = false;
            }
        }

        if (stable_ && !longFired_ && (nowMs - downMs_) >= LONG_HOLD_MS) {
            longFired_ = true;
            pendingSingle_ = false;
            secondCandidate_ = false;
            ev = Event::LONG;
        }

        if (ev == Event::NONE && pendingSingle_ && !stable_ &&
            (nowMs - releaseMs_) > DOUBLE_WINDOW_MS) {
            pendingSingle_ = false;
            ev = Event::SINGLE;
        }

        return ev;
    }

private:
    bool prevRaw_ = false;
    bool stable_ = false;
    bool longFired_ = false;
    bool pendingSingle_ = false;
    bool secondCandidate_ = false;
    uint32_t changeMs_ = 0;
    uint32_t downMs_ = 0;
    uint32_t releaseMs_ = 0;
};
