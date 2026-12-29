#include "drivers/buzzer.h"

const uint16_t Buzzer::VOLUME_DUTY_PERMILLE[9] = {0, 10, 22, 40, 75, 130, 210, 320, 480};

namespace {
// #FW-37 MLT-7525 recomposed sound suite: resonant peak 2.7 kHz, sweet spot 1.8..3.8 kHz.
// Zero heap, flash-resident, non-blocking sequencer, GPIO16 parked LOW when idle.
const Buzzer::Note MEL_BOOT_CHORD[]  = {{2093, 55}, {2637, 55}, {3136, 55}, {3520, 120}}; // C7-E7-G7-A7
const Buzzer::Note MEL_POMO_WIN[]    = {{2093, 65}, {2637, 65}, {3136, 65}, {3520, 95}, {3136, 60}, {3520, 160}};
const Buzzer::Note MEL_MESSAGE[]     = {{2349, 48}, {3136, 85}};                          // D7 -> G7 crisp ping
const Buzzer::Note MEL_AI_DONE[]     = {{2637, 48}, {3136, 52}, {3520, 95}};              // E7-G7-A7 precision chime
const Buzzer::Note MEL_SIT_REMIND[]  = {{2637, 70}, {2093, 70}, {2637, 70}, {1976, 130}}; // gentle reminder
// FW-37 music box tunes transposed cleanly into MLT-7525 1.8..3.8 kHz sweet spot (loud & crystal clear)
const Buzzer::Note MEL_BOX_TWINKLE[] = {{2093,120},{2093,120},{3136,120},{3136,120},{3520,120},{3520,120},{3136,210},{2794,120},{2794,120},{2637,120},{2637,120},{2349,120},{2349,120},{2093,220}};
const Buzzer::Note MEL_BOX_ODE[]     = {{2637,110},{2637,110},{2794,110},{3136,110},{3136,110},{2794,110},{2637,110},{2349,110},{2093,110},{2093,110},{2349,110},{2637,110},{2637,145},{2349,85},{2349,210}};
const Buzzer::Note MEL_BOX_SCALE[]   = {{1976,80},{2093,80},{2349,80},{2637,80},{2794,80},{3136,80},{3520,80},{3729,140},{3520,80},{3136,80},{2794,80},{2637,80},{2349,80},{2093,80},{1976,180}};
const Buzzer::Note MEL_BOX_JINGLE[]  = {{2637,110},{2637,110},{2637,165},{2637,110},{2637,110},{2637,165},{2637,110},{3136,110},{2093,110},{2349,110},{2637,260},{2794,115},{2794,115},{2794,115},{2794,165}};
const Buzzer::Note MEL_BOX_HAPPY[]   = {{2349,110},{2349,110},{2637,160},{2349,160},{3136,160},{2960,260},{2349,110},{2349,110},{2637,160},{2349,160},{3520,160},{3136,260},{2349,110},{2349,110},{3729,160},{3520,160},{3136,160},{2960,160},{2637,170}};
const Buzzer::Note MEL_BOX_CHIME[]   = {{2093,85},{2637,85},{3136,85},{3520,130},{3136,85},{3520,85},{3729,210},{3136,85},{2637,85},{2093,180}};

const Buzzer::Note OS_CLICK[]        = {{Buzzer::CLICK_FREQ_HZ, Buzzer::CLICK_DUR_MS}}; // 2700 Hz, 4 ms
const Buzzer::Note OS_CONFIRM[]      = {{2349, 24}, {3136, 36}};  // upward crisp confirm
const Buzzer::Note OS_BACK[]         = {{2637, 24}, {1976, 38}};  // downward crisp cancel/back
const Buzzer::Note OS_PREVIEW[]      = {{2700, 32}};              // resonant peak preview
const Buzzer::Note OS_THUNDER[]      = {{1850, 28}, {1800, 42}};  // crisp coil-safe rumble
// FW-37 Rhine vs M3E precision instrument micro-acoustics (all inside 1.8..3.8 kHz!)
const Buzzer::Note OS_RHINE_TICK[3]  = {{2400, 18}, {2700, 18}, {3000, 18}};
const Buzzer::Note OS_RHINE_DECRYPT[]= {{2489, 22}, {3322, 32}};
const Buzzer::Note OS_RHINE_CONFIRM[]= {{2349, 28}, {3136, 44}};
const Buzzer::Note OS_RHINE_THEME[]  = {{2093, 38}, {2637, 40}, {3520, 68}}; // cold sci-fi 3-note
const Buzzer::Note OS_M3E_THEME[]    = {{1976, 38}, {2489, 40}, {2960, 68}}; // warm lively 3-note
const Buzzer::Note OS_MUELSYSE_DROP[]= {{1976, 26}, {2489, 30}, {2960, 40}};
} // namespace

uint16_t Buzzer::dutyFromPermille(uint16_t permille) {
    // Hard cap <= 50% => <= 500 permille => <= 511 / 1023.
    if (permille > DUTY_MAX_PERMILLE) permille = DUTY_MAX_PERMILLE;
    return static_cast<uint16_t>((static_cast<uint32_t>(permille) * DUTY_FULL_SCALE) / 1000u);
}

uint16_t Buzzer::dutyForVolume(uint8_t volume) {
    if (volume > VOLUME_MAX) volume = VOLUME_MAX;
    return dutyFromPermille(VOLUME_DUTY_PERMILLE[volume]);
}

const Buzzer::Note* Buzzer::melodyTable(Melody m, uint8_t& count) {
    switch (m) {
        case Melody::BOOT_CHORD:
            count = static_cast<uint8_t>(sizeof(MEL_BOOT_CHORD) / sizeof(MEL_BOOT_CHORD[0]));
            return MEL_BOOT_CHORD;
        case Melody::POMO_WIN:
            count = static_cast<uint8_t>(sizeof(MEL_POMO_WIN) / sizeof(MEL_POMO_WIN[0]));
            return MEL_POMO_WIN;
        case Melody::MESSAGE:
            count = static_cast<uint8_t>(sizeof(MEL_MESSAGE) / sizeof(MEL_MESSAGE[0]));
            return MEL_MESSAGE;
        case Melody::AI_DONE:
            count = static_cast<uint8_t>(sizeof(MEL_AI_DONE) / sizeof(MEL_AI_DONE[0]));
            return MEL_AI_DONE;
        case Melody::SIT_REMIND:
            count = static_cast<uint8_t>(sizeof(MEL_SIT_REMIND) / sizeof(MEL_SIT_REMIND[0]));
            return MEL_SIT_REMIND;
        case Melody::BOX_TWINKLE:
            count = static_cast<uint8_t>(sizeof(MEL_BOX_TWINKLE) / sizeof(MEL_BOX_TWINKLE[0]));
            return MEL_BOX_TWINKLE;
        case Melody::BOX_ODE:
            count = static_cast<uint8_t>(sizeof(MEL_BOX_ODE) / sizeof(MEL_BOX_ODE[0]));
            return MEL_BOX_ODE;
        case Melody::BOX_SCALE:
            count = static_cast<uint8_t>(sizeof(MEL_BOX_SCALE) / sizeof(MEL_BOX_SCALE[0]));
            return MEL_BOX_SCALE;
        case Melody::BOX_JINGLE:
            count = static_cast<uint8_t>(sizeof(MEL_BOX_JINGLE) / sizeof(MEL_BOX_JINGLE[0]));
            return MEL_BOX_JINGLE;
        case Melody::BOX_HAPPY:
            count = static_cast<uint8_t>(sizeof(MEL_BOX_HAPPY) / sizeof(MEL_BOX_HAPPY[0]));
            return MEL_BOX_HAPPY;
        case Melody::BOX_CHIME:
            count = static_cast<uint8_t>(sizeof(MEL_BOX_CHIME) / sizeof(MEL_BOX_CHIME[0]));
            return MEL_BOX_CHIME;
        default:
            count = 0;
            return nullptr;
    }
}

void Buzzer::hwOff() {
    if (outputOn_) {
        ledcWrite(LEDC_CHANNEL, 0);
        ledcDetachPin(BoardPins::BUZZER_PWM);
        outputOn_ = false;
    }
    // Always park the MOSFET gate LOW when idle (never float / never stay HIGH).
    pinMode(BoardPins::BUZZER_PWM, OUTPUT);
    digitalWrite(BoardPins::BUZZER_PWM, LOW);
    lastFreq_ = 0;
    lastDuty_ = 0;
}

void Buzzer::applyOutput(uint16_t freqHz, uint16_t duty) {
    if (freqHz == 0 || duty == 0) {
        hwOff();
        return;
    }
    if (outputOn_ && lastFreq_ == freqHz && lastDuty_ == duty) return;
    if (outputOn_) {
        ledcWrite(LEDC_CHANNEL, 0);
        ledcDetachPin(BoardPins::BUZZER_PWM);
        outputOn_ = false;
    }
    ledcSetup(LEDC_CHANNEL, freqHz, LEDC_RES_BITS);
    ledcAttachPin(BoardPins::BUZZER_PWM, LEDC_CHANNEL);
    ledcWrite(LEDC_CHANNEL, duty);
    outputOn_ = true;
    lastFreq_ = freqHz;
    lastDuty_ = duty;
}

void Buzzer::begin() {
    volume_ = 5;
    muted_ = false;
    clickEnabled_ = true;
    melody_ = Melody::NONE;
    melodyNotes_ = nullptr;
    melodyCount_ = 0;
    melodyIdx_ = 0;
    melodyPlaying_ = false;
    melodyEndMs_ = 0;
    oneShotCount_ = 0;
    oneShotIdx_ = 0;
    oneShotActive_ = false;
    oneShotAlert_ = false;
    oneShotEndMs_ = 0;
    outputOn_ = false;
    lastFreq_ = 0;
    lastDuty_ = 0;
    hwOff();
}

void Buzzer::setVolume(uint8_t volume) {
    if (volume > VOLUME_MAX) volume = VOLUME_MAX;
    if (volume == volume_) return;
    volume_ = volume;
    if (volume_ == 0) {
        stop();
    } else if (outputOn_ && lastFreq_ != 0) {
        const uint16_t duty = dutyForVolume(volume_);
        if (duty == 0) {
            stop();
        } else {
            ledcWrite(LEDC_CHANNEL, duty);
            lastDuty_ = duty;
        }
    }
}

void Buzzer::setMuted(bool muted) {
    if (muted == muted_) return;
    muted_ = muted;
    if (muted_) stop();
}

void Buzzer::setClickEnabled(bool clickEnabled) {
    clickEnabled_ = clickEnabled;
}

void Buzzer::stop() {
    melodyPlaying_ = false;
    melody_ = Melody::NONE;
    melodyNotes_ = nullptr;
    melodyCount_ = 0;
    melodyIdx_ = 0;
    oneShotActive_ = false;
    oneShotAlert_ = false;
    oneShotCount_ = 0;
    oneShotIdx_ = 0;
    hwOff();
}

void Buzzer::startOneShot(const Note* notes, uint8_t count, bool alert) {
    if (!notes || count == 0) return;
    if (muted_ || volume_ == 0) return;
    uint8_t n = (count > 4) ? 4 : count;
    oneShotActive_ = true;
    oneShotAlert_ = alert;
    oneShotCount_ = n;
    oneShotIdx_ = 0;
    for (uint8_t i = 0; i < n; ++i) oneShotNotes_[i] = notes[i];
    const uint32_t now = millis();
    oneShotEndMs_ = now + (oneShotNotes_[0].durMs ? oneShotNotes_[0].durMs : 1);
    if (oneShotNotes_[0].freqHz == 0) {
        hwOff();
    } else {
        applyOutput(oneShotNotes_[0].freqHz, dutyForVolume(volume_));
    }
}

void Buzzer::playClick() {
    if (!clickEnabled_ || muted_ || volume_ == 0) return;
    startOneShot(OS_CLICK, 1, false);
}

void Buzzer::playConfirmBeep() {
    if (muted_ || volume_ == 0) return;
    startOneShot(OS_CONFIRM, 2, false);
}

void Buzzer::playBackBeep() {
    if (muted_ || volume_ == 0) return;
    startOneShot(OS_BACK, 2, false);
}

void Buzzer::playLevelPreview() {
    if (muted_ || volume_ == 0) return;
    startOneShot(OS_PREVIEW, 1, false);
}

void Buzzer::playArcPulse(uint8_t intensity) {
    if (muted_ || volume_ == 0) return;
    // #FW-37: micro arc crackle tuned inside MLT-7525 sweet spot (2.6 - 3.8 kHz, 3 - 8 ms).
    const uint16_t freq = static_cast<uint16_t>(2600u + (static_cast<uint32_t>(intensity) * 1200u) / 255u);
    const Note n = { freq, static_cast<uint16_t>(3u + static_cast<uint8_t>(intensity) / 51u) };
    startOneShot(&n, 1, false);
}

void Buzzer::playThunderPulse() {
    if (muted_ || volume_ == 0) return;
    startOneShot(OS_THUNDER, 2, false);
}

void Buzzer::playRhineTypeTick(uint8_t step) {
    if (muted_ || volume_ == 0) return;
    startOneShot(&OS_RHINE_TICK[step % 3], 1, false);
}

void Buzzer::playRhineDecrypt() {
    if (muted_ || volume_ == 0) return;
    startOneShot(OS_RHINE_DECRYPT, 2, false);
}

void Buzzer::playRhineConfirm() {
    if (muted_ || volume_ == 0) return;
    startOneShot(OS_RHINE_CONFIRM, 2, false);
}

void Buzzer::playRhineThemeChime() {
    if (muted_ || volume_ == 0) return;
    startOneShot(OS_RHINE_THEME, 3, false);
}

void Buzzer::playM3eThemeChime() {
    if (muted_ || volume_ == 0) return;
    startOneShot(OS_M3E_THEME, 3, false);
}

void Buzzer::playMuelsyseDrop() {
    if (muted_ || volume_ == 0) return;
    startOneShot(OS_MUELSYSE_DROP, 3, false);
}

void Buzzer::playBoxTune(uint8_t idx) {
    switch (idx % BOX_TUNE_COUNT) {
        case 0: playMelody(Melody::BOX_TWINKLE); break;
        case 1: playMelody(Melody::BOX_ODE); break;
        case 2: playMelody(Melody::BOX_SCALE); break;
        case 3: playMelody(Melody::BOX_JINGLE); break;
        case 4: playMelody(Melody::BOX_HAPPY); break;
        default: playMelody(Melody::BOX_CHIME); break;
    }
}

void Buzzer::playMelody(Melody m) {
    if (m == Melody::NONE) return;
    if (muted_ || volume_ == 0) return;
    uint8_t count = 0;
    const Note* notes = melodyTable(m, count);
    if (!notes || count == 0) return;
    melody_ = m;
    melodyNotes_ = notes;
    melodyCount_ = count;
    melodyIdx_ = 0;
    melodyPlaying_ = true;
    melodyEndMs_ = millis() + (notes[0].durMs ? notes[0].durMs : 1);
    if (notes[0].freqHz == 0) {
        hwOff();
    } else {
        applyOutput(notes[0].freqHz, dutyForVolume(volume_));
    }
}

void Buzzer::tick(uint32_t nowMs) {
    if (muted_ || volume_ == 0) {
        if (melodyPlaying_ || oneShotActive_ || outputOn_) {
            melodyPlaying_ = false;
            melody_ = Melody::NONE;
            oneShotActive_ = false;
            oneShotAlert_ = false;
            hwOff();
        }
        return;
    }

    // 1) One-shot effects (click / arc / thunder / confirm) overlay melodies.
    if (oneShotActive_) {
        if (static_cast<int32_t>(nowMs - oneShotEndMs_) >= 0) {
            oneShotIdx_++;
            if (oneShotIdx_ >= oneShotCount_) {
                oneShotActive_ = false;
                oneShotAlert_ = false;
            } else {
                const Note& n = oneShotNotes_[oneShotIdx_];
                oneShotEndMs_ = nowMs + (n.durMs ? n.durMs : 1);
                if (n.freqHz == 0) hwOff();
                else applyOutput(n.freqHz, dutyForVolume(volume_));
                return;
            }
        } else {
            const Note& n = oneShotNotes_[oneShotIdx_];
            if (n.freqHz == 0) hwOff();
            else applyOutput(n.freqHz, dutyForVolume(volume_));
            return;
        }
    }

    // 2) Melody sequencer
    if (!melodyPlaying_) {
        if (outputOn_) hwOff();
        return;
    }
    if (static_cast<int32_t>(nowMs - melodyEndMs_) >= 0) {
        melodyIdx_++;
        if (melodyIdx_ >= melodyCount_) {
            melodyPlaying_ = false;
            melody_ = Melody::NONE;
            hwOff();
            return;
        }
        melodyEndMs_ = nowMs + (melodyNotes_[melodyIdx_].durMs ? melodyNotes_[melodyIdx_].durMs : 1);
    }
    const Note& n = melodyNotes_[melodyIdx_];
    if (n.freqHz == 0) hwOff();
    else applyOutput(n.freqHz, dutyForVolume(volume_));
}
