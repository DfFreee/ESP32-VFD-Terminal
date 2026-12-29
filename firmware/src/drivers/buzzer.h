#pragma once
#include <Arduino.h>
#include <stdint.h>
#include "board_pins.h"

// ============================================================================
// FW-03/FW-04 Passive Buzzer Driver — MLT-7525 (2.7 kHz coil, 16 ohm DC) driven
// by AO3400A low-side MOSFET on IO16 via ESP32-S3 LEDC PWM.
//
// Hard electrical constraints:
//   - 10-bit LEDC (0..1023); duty cycle HARD CAP <= 50% (<= 511/1023).
//   - 9 volume steps (0=mute, 1..8) use an acoustic-permille table:
//       {0, 10, 22, 40, 75, 130, 210, 320, 480} permille (0%..48%)
//   - When silent / idle / at boot / after every note the PWM channel is
//     explicitly shut down (duty 0, LEDC detached) and IO16 is driven LOW.
//   - Fully non-blocking tone sequencer (tick(nowMs) from main loop), zero
//     delay() calls; one-shot effects overlay melodies.
// ============================================================================
class Buzzer {
public:
    enum class Melody : uint8_t {
        NONE = 0,
        BOOT_CHORD,
        POMO_WIN,
        MESSAGE,
        AI_DONE,
        SIT_REMIND,
        // FW-05 8-bit music box tunes (public-domain short melodies)
        BOX_TWINKLE,
        BOX_ODE,
        BOX_SCALE,
        BOX_JINGLE,
        BOX_HAPPY,
        BOX_CHIME
    };

    struct Note {
        uint16_t freqHz;
        uint16_t durMs;
    };

    static constexpr uint8_t DUTY_MAX_PCT = 50;          // compatibility (percent)
    static constexpr uint16_t DUTY_MAX_PERMILLE = 500;   // hard cap 50%
    static constexpr uint16_t DUTY_FULL_SCALE = 1023;    // 10-bit LEDC max
    static constexpr uint8_t LEDC_CHANNEL = 0;
    static constexpr uint8_t LEDC_RES_BITS = 10;
    static constexpr uint8_t VOLUME_MAX = 8;
    // 0=mute, 1..8 acoustic-permille steps (10,22,40,75,130,210,320,480 => 1%..48%)
    static const uint16_t VOLUME_DUTY_PERMILLE[9];
    static constexpr uint16_t CLICK_FREQ_HZ = 2700;
    static constexpr uint16_t CLICK_DUR_MS = 4;

    void begin();
    void setVolume(uint8_t volume);   // 0..8 (default 5)
    void setMuted(bool muted);
    void setClickEnabled(bool clickEnabled);
    void tick(uint32_t nowMs);
    void stop();

    bool isPlaying() const { return melodyPlaying_ || oneShotActive_; }
    bool isAlerting() const {
        if (oneShotActive_ && oneShotAlert_) return true;
        if (!melodyPlaying_ || melody_ == Melody::NONE || melody_ == Melody::BOOT_CHORD) return false;
        // Music-box tunes are entertainment, not alarm melodies.
        if (melody_ == Melody::BOX_TWINKLE || melody_ == Melody::BOX_ODE || melody_ == Melody::BOX_SCALE ||
            melody_ == Melody::BOX_JINGLE || melody_ == Melody::BOX_HAPPY || melody_ == Melody::BOX_CHIME) {
            return false;
        }
        return true;
    }
    bool isOutputActive() const { return outputOn_; }
    uint8_t volume() const { return volume_; }
    bool muted() const { return muted_; }
    bool clickEnabled() const { return clickEnabled_; }

    // Short effects (respect volume / DND mute) — #FW-37 MLT-7525 2.7kHz sweet spot (1.8..3.8kHz)
    void playClick();                        // 2700 Hz, 4 ms camera-dial crisp click
    void playConfirmBeep();                  // crisp upward pair 2349 -> 3136 Hz
    void playBackBeep();                     // crisp downward pair 2637 -> 1976 Hz
    void playLevelPreview();                 // menu volume browse audition tick @ 2700 Hz
    void playArcPulse(uint8_t intensity);    // VfdTubeFx spark callback: 2.6..3.8 kHz micro arc
    void playThunderPulse();                 // lightning EMP: short restrained pulse in coil range
    // FW-17B / FW-37 Rhine & M3E micro-acoustics (non-blocking one-shots, never alert)
    void playRhineTypeTick(uint8_t step);    // step%3 -> 2400/2700/3000 Hz, 18 ms
    void playRhineDecrypt();                 // 2489 Hz 22 ms -> 3322 Hz 32 ms
    void playRhineConfirm();                 // 2349 Hz 28 ms -> 3136 Hz 44 ms
    void playRhineThemeChime();              // Rhine cold sci-fi 3-note: 2093 -> 2637 -> 3520 Hz
    void playM3eThemeChime();                // M3E warm lively 3-note: 1976 -> 2489 -> 2960 Hz
    void playMuelsyseDrop();                 // 1976 Hz 26 -> 2489 Hz 30 -> 2960 Hz 40 ms

    // Melodies (non-blocking, restart replaces current melody)
    void playMelody(Melody m);
    void playBootChord()    { playMelody(Melody::BOOT_CHORD); }
    void playPomodoroWin()  { playMelody(Melody::POMO_WIN); }
    void playMessage()      { playMelody(Melody::MESSAGE); }
    void playAiDone()       { playMelody(Melody::AI_DONE); }
    void playSitReminder()  { playMelody(Melody::SIT_REMIND); }
    static constexpr uint8_t BOX_TUNE_COUNT = 6;
    void playBoxTune(uint8_t idx);
    bool isBoxTunePlaying() const {
        return melodyPlaying_ && (melody_ == Melody::BOX_TWINKLE || melody_ == Melody::BOX_ODE ||
            melody_ == Melody::BOX_SCALE || melody_ == Melody::BOX_JINGLE ||
            melody_ == Melody::BOX_HAPPY || melody_ == Melody::BOX_CHIME);
    }

    // Pure helpers (offline self-check / unit testable)
    static uint16_t clampDutyPermille(uint16_t permille) { return (permille > DUTY_MAX_PERMILLE) ? DUTY_MAX_PERMILLE : permille; }
    static uint16_t dutyFromPermille(uint16_t permille);
    static uint16_t dutyForVolume(uint8_t volume);

private:
    void hwOff();
    void applyOutput(uint16_t freqHz, uint16_t duty);
    void startOneShot(const Note* notes, uint8_t count, bool alert);
    static const Note* melodyTable(Melody m, uint8_t& count);

    uint8_t volume_ = 5;
    bool muted_ = false;
    bool clickEnabled_ = true;

    bool outputOn_ = false;
    uint16_t lastFreq_ = 0;
    uint16_t lastDuty_ = 0;

    Melody melody_ = Melody::NONE;
    const Note* melodyNotes_ = nullptr;
    uint8_t melodyCount_ = 0;
    uint8_t melodyIdx_ = 0;
    bool melodyPlaying_ = false;
    uint32_t melodyEndMs_ = 0;

    Note oneShotNotes_[4]{};
    uint8_t oneShotCount_ = 0;
    uint8_t oneShotIdx_ = 0;
    bool oneShotActive_ = false;
    bool oneShotAlert_ = false;
    uint32_t oneShotEndMs_ = 0;
};
