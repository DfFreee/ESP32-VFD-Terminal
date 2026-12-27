#include "drivers/buzzer.h"

const uint16_t Buzzer::VOLUME_DUTY_PERMILLE[9] = {0, 10, 22, 40, 75, 130, 210, 320, 480};

namespace {
// Lightweight 8-bit style prompt melodies (flash-resident, zero heap)
const Buzzer::Note MEL_BOOT_CHORD[]  = {{523, 80}, {659, 80}, {784, 80}, {1047, 150}};
const Buzzer::Note MEL_POMO_WIN[]    = {{523, 90}, {659, 90}, {784, 90}, {1047, 120}, {784, 80}, {1047, 200}};
const Buzzer::Note MEL_MESSAGE[]     = {{880, 70}, {1319, 110}};
const Buzzer::Note MEL_AI_DONE[]     = {{1319, 90}, {1047, 150}};
const Buzzer::Note MEL_SIT_REMIND[]  = {{784, 120}, {659, 140}, {784, 200}};
// FW-05 8-bit music box short tunes
const Buzzer::Note MEL_BOX_TWINKLE[] = {{523,140},{523,140},{784,140},{784,140},{880,140},{880,140},{784,240},{698,140},{698,140},{659,140},{659,140},{587,140},{587,140},{523,260}};
const Buzzer::Note MEL_BOX_ODE[]     = {{659,120},{659,120},{698,120},{784,120},{784,120},{698,120},{659,120},{587,120},{523,120},{523,120},{587,120},{659,120},{659,160},{587,90},{587,240}};
const Buzzer::Note MEL_BOX_SCALE[]   = {{523,90},{587,90},{659,90},{698,90},{784,90},{880,90},{988,90},{1047,160},{988,90},{880,90},{784,90},{698,90},{659,90},{587,90},{523,220}};
const Buzzer::Note MEL_BOX_JINGLE[]  = {{659,120},{659,120},{659,180},{659,120},{659,120},{659,180},{659,120},{784,120},{523,120},{587,120},{659,300},{698,130},{698,130},{698,130},{698,180}};
const Buzzer::Note MEL_BOX_HAPPY[]   = {{784,120},{784,120},{880,180},{784,180},{1047,180},{988,320},{784,120},{784,120},{880,180},{784,180},{1175,180},{1047,320},{784,120},{784,120},{1397,180},{1319,180},{1047,180},{988,180},{880,180}};
const Buzzer::Note MEL_BOX_CHIME[]   = {{523,100},{659,100},{784,100},{1047,160},{880,100},{1047,100},{1319,260},{1047,100},{784,100},{523,220}};

const Buzzer::Note OS_CLICK[]   = {{Buzzer::CLICK_FREQ_HZ, Buzzer::CLICK_DUR_MS}};
const Buzzer::Note OS_CONFIRM[] = {{2600, 30}};
const Buzzer::Note OS_PREVIEW[] = {{2400, 40}};
const Buzzer::Note OS_THUNDER[] = {{110, 45}, {65, 75}};
// FW-17B RhineLabUI-inspired light electronic micro-drops (non-alert one-shots)
const Buzzer::Note OS_RHINE_TICK[3] = {{2200, 28}, {2520, 28}, {2860, 28}};
const Buzzer::Note OS_RHINE_DECRYPT[] = {{2500, 24}, {3350, 34}};
const Buzzer::Note OS_RHINE_CONFIRM[] = {{1960, 32}, {2940, 48}};
const Buzzer::Note OS_MUELSYSE_DROP[] = {{1320, 28}, {1760, 32}, {2340, 42}};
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
    startOneShot(OS_CONFIRM, 1, false);
}

void Buzzer::playLevelPreview() {
    if (muted_ || volume_ == 0) return;
    startOneShot(OS_PREVIEW, 1, false);
}

void Buzzer::playArcPulse(uint8_t intensity) {
    if (muted_ || volume_ == 0) return;
    // Micro arc crackle: 3.6 - 5.4 kHz, 3 - 9 ms depending on spark intensity.
    const Note n = {
        static_cast<uint16_t>(3600u + static_cast<uint16_t>(intensity) * 7u),
        static_cast<uint16_t>(3u + static_cast<uint8_t>(intensity) / 42u)
    };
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
