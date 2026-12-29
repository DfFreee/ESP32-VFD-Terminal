#include "apps/app_pomodoro.h"
#include "ui/lone_trail_kit.h"
#include "ui/m3e_kit.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static constexpr uint8_t POMO_BAYER_4X4[4][4] = {
    {  8, 136,  40, 168},
    {200,  72, 232, 104},
    { 56, 184,  24, 152},
    {248, 120, 216,  88}
};

struct TabGeom {
    int x;
    int w;
    const char* label;
};

static constexpr TabGeom PRESET_TABS[5] = {
    { 46, 38, "25/5"  },
    { 87, 42, "50/10" },
    {132, 38, "15/3"  },
    {173, 42, "90/20" },
    {218, 34, "DIY"   }
};

struct PresetCardText {
    const char* titleCn;
    const char* ruleCn;
    const char* l1Cn;
    const char* l2Cn;
    const char* hintCn;
    const char* titleEn;
    const char* ruleEn;
    const char* l1En;
    const char* l2En;
    const char* hintEn;
};

static constexpr PresetCardText PRESET_CARDS[5] = {
    {
        "经典标准版", "每4轮长休15分",
        "适用:日常刷题、背单词、整理笔记、",
        "启动拖延已久的任务", "OK开跑",
        "CLASSIC POMODORO", "L15M / 4R",
        "USE: DAILY STUDY, VOCAB, NOTES,",
        "AND STARTING DELAYED TASKS", "OK:GO"
    },
    {
        "深度心流版 (50/10)", "每3轮长休25分",
        "适用:高数推导、写代码、画电路原理图/",
        "PCB布线等强连贯硬核任务", "OK开跑",
        "DEEP FLOW (50/10)", "L25M / 3R",
        "USE: MATH, CODING, SCHEMATIC &",
        "PCB ROUTING (HIGH CONTINUITY)", "OK:GO"
    },
    {
        "超短启动版", "2轮后自动切25/5",
        "适用:极度抗拒学习、状态差、饭后犯困",
        "“骗大脑开机”模式(2轮切25/5)", "OK开跑",
        "WARMUP KICKSTART", "2R -> 25/5",
        "USE: LOW ENERGY OR POST-MEAL;",
        "TRICK BRAIN -> AUTO 25/5 (2R)", "OK:GO"
    },
    {
        "考试模拟版", "每2轮长休30分",
        "适用:模拟真实考试时间、完整攻克大型",
        "项目或实验调试(超日节律)", "OK开跑",
        "EXAM ULTRADIAN", "L30M / 2R",
        "USE: MOCK EXAMS, BIG PROJECTS &",
        "DEEP LAB DEBUG (90M CYCLE)", "OK:GO"
    },
    {
        "自定义时长", "2步微调向导",
        "手动进入2步向导:自由设定专注、短休、",
        "长休时长与大循环轮次", "OK设定",
        "CUSTOM 2-STEP", "ANY MINS",
        "USE: 2-STEP WIZARD FOR CUSTOM",
        "FOCUS, SHORT/LONG BREAK & ROUNDS", "OK:SET"
    }
};

static inline float clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static inline uint8_t clampU8(int v, int lo, int hi) {
    if (v < lo) return static_cast<uint8_t>(lo);
    if (v > hi) return static_cast<uint8_t>(hi);
    return static_cast<uint8_t>(v);
}

void AppPomodoro::queueToast(const char* msg) {
    if (!msg) return;
    snprintf(pendingToast_, sizeof(pendingToast_), "%.44s", msg);
    hasPendingToast_ = true;
}

bool AppPomodoro::consumeToast(char* outBuf, size_t maxLen) {
    if (!hasPendingToast_) return false;
    hasPendingToast_ = false;
    if (outBuf && maxLen > 0) {
        snprintf(outBuf, maxLen, "%s", pendingToast_);
    }
    return true;
}

bool AppPomodoro::consumeSettingsDirty() {
    if (!settingsDirty_) return false;
    settingsDirty_ = false;
    return true;
}

void AppPomodoro::applyPresetDefaults(uint8_t presetId, DeviceSettings& cfg) {
    cfg.pomoPreset = (presetId <= 4) ? presetId : 0;
    switch (cfg.pomoPreset) {
        case 0: // CLASSIC 25/5, 4R -> L15
            cfg.pomoFocusMin = 25; cfg.pomoShortMin = 5; cfg.pomoLongMin = 15; cfg.pomoRounds = 4;
            break;
        case 1: // FLOW 50/10, 3R -> L25
            cfg.pomoFocusMin = 50; cfg.pomoShortMin = 10; cfg.pomoLongMin = 25; cfg.pomoRounds = 3;
            break;
        case 2: // WARMUP 15/3 -> auto 25/5 after warmupRounds
            cfg.pomoFocusMin = 15; cfg.pomoShortMin = 3; cfg.pomoLongMin = 15; cfg.pomoRounds = 4;
            break;
        case 3: // EXAM 90/20, 2R -> L30
            cfg.pomoFocusMin = 90; cfg.pomoShortMin = 20; cfg.pomoLongMin = 30; cfg.pomoRounds = 2;
            break;
        default: // CUSTOM preserves user values
            cfg.pomoFocusMin = clampU8(cfg.pomoFocusMin, 5, 95);
            cfg.pomoShortMin = clampU8(cfg.pomoShortMin, 1, 30);
            cfg.pomoLongMin  = clampU8(cfg.pomoLongMin, 5, 60);
            cfg.pomoRounds   = clampU8(cfg.pomoRounds, 2, 6);
            break;
    }
}

void AppPomodoro::startFreshSession(const DeviceSettings& cfg, uint32_t nowMs) {
    phase_ = Phase::FOCUS;
    roundIdx_ = 1;
    inWarmup_ = (cfg.pomoPreset == 2 && cfg.pomoWarmupAutoStep);
    paused_ = false;
    ready_ = false;
    waitingConfirm_ = false;
    const uint8_t fm = inWarmup_ ? 15 : clampU8(cfg.pomoFocusMin, 5, 95);
    totalSec_ = static_cast<uint32_t>(fm) * 60u;
    remainSec_ = static_cast<float>(totalSec_);
    lastTickMs_ = nowMs;
    morphStartMs_ = (nowMs == 0) ? 1UL : nowMs;
    flipAnim_ = 0.001f;
    shakeEnergy_ = 1.0f;
    sessionPrimed_ = true;

    const uint8_t mm = fm;
    dOld_[0] = dCur_[0] = mm / 10;
    dOld_[1] = dCur_[1] = mm % 10;
    dOld_[2] = dCur_[2] = 0;
    dOld_[3] = dCur_[3] = 0;
    for (int i = 0; i < 4; ++i) dStartMs_[i] = nowMs - 500;
}

void AppPomodoro::stopSession(const DeviceSettings& cfg, bool withToast) {
    sessionPrimed_ = false;
    paused_ = false;
    ready_ = false;
    waitingConfirm_ = false;
    inWarmup_ = false;
    phase_ = Phase::FOCUS;
    roundIdx_ = 1;
    uiState_ = UiState::PRESET_DECK;
    selTab_ = (cfg.pomoPreset <= 4) ? cfg.pomoPreset : 0;
    tabX_.snap(static_cast<float>(PRESET_TABS[selTab_].x));
    tabW_.snap(static_cast<float>(PRESET_TABS[selTab_].w));
    if (withToast) {
        queueToast(cfg.language == 1 ? "番茄钟已结束" : "POMO ENDED");
    }
}

void AppPomodoro::onEnter(const SensorSnapshot&, const DeviceSettings& cfg) {
    const uint32_t nowMs = millis();
    lastRenderMs_ = nowMs;
    if (lastTickMs_ == 0) lastTickMs_ = nowMs;

    // Seed deterministic loose grains once
    for (int i = 0; i < 12; ++i) {
        if (grainV_[i] == 0.0f && grainU_[i] == 0.0f) {
            grainU_[i] = static_cast<float>((i * 37) % 100) * 0.01f - 0.5f;
            grainV_[i] = static_cast<float>((i * 53) % 100) * 0.01f;
        }
    }

    tabX_.springMode = true;
    tabW_.springMode = false;
    tabW_.alpha = 0.30f;

    // FW-07: entering Pomodoro goes straight to the M3E main timer page (no legacy
    // 5-tab deck blocking the screen). Preset deck is opened via double-OK / pause-left.
    uiState_ = UiState::RUNNING;
    if (!sessionPrimed_) {
        // FW-09: initialize duration but WAIT in READY state (paused, timer frozen) until OK / WebUI start
        startFreshSession(cfg, nowMs);
        ready_ = true;
        paused_ = true;
        morphStartMs_ = 0;
        lastTickMs_ = nowMs;
    }
}

void AppPomodoro::togglePresetDeck(const DeviceSettings& cfg, uint32_t nowMs) {
    if (uiState_ == UiState::PRESET_DECK || uiState_ == UiState::WIZARD_1 || uiState_ == UiState::WIZARD_2) {
        uiState_ = UiState::RUNNING;
        if (!sessionPrimed_) startFreshSession(cfg, nowMs);
    } else {
        uiState_ = UiState::PRESET_DECK;
        selTab_ = (cfg.pomoPreset <= 4) ? cfg.pomoPreset : 0;
        tabX_.snap(static_cast<float>(PRESET_TABS[selTab_].x));
        tabW_.snap(static_cast<float>(PRESET_TABS[selTab_].w));
    }
}

AppPomodoro::NextPreview AppPomodoro::getNextPreview(const DeviceSettings& cfg) const {
    const uint8_t warmTarget = clampU8(cfg.pomoWarmupRounds, 1, 3);
    if (phase_ == Phase::FOCUS) {
        if (inWarmup_) {
            return {"短休", "BRK", clampU8(cfg.pomoShortMin, 1, 30), false};
        }
        if (roundIdx_ >= clampU8(cfg.pomoRounds, 2, 6)) {
            return {"长休", "LONG", clampU8(cfg.pomoLongMin, 5, 60), true};
        }
        return {"短休", "BRK", clampU8(cfg.pomoShortMin, 1, 30), false};
    }
    // Currently in SHORT_BREAK or LONG_BREAK
    if (inWarmup_) {
        if (roundIdx_ >= warmTarget) {
            // Final warmup break -> highlight upcoming graduation to 25/5!
            return {"升25", "F25!", 25, true};
        }
        return {"热身", "WRM", 15, false};
    }
    const uint8_t fm = (cfg.pomoPreset == 2 && cfg.pomoWarmupAutoStep) ? 25 : clampU8(cfg.pomoFocusMin, 5, 95);
    return {"专注", "FOC", fm, false};
}

void AppPomodoro::advancePhase(const DeviceSettings& cfg, uint32_t nowMs) {
    const uint8_t warmTarget = clampU8(cfg.pomoWarmupRounds, 1, 3);
    const uint8_t maxRounds = clampU8(cfg.pomoRounds, 2, 6);
    const bool cn = (cfg.language == 1);

    waitingConfirm_ = false;
    paused_ = false;
    ready_ = false; // FW-13 P0: leaving READY state unconditionally on any advance/skip

    if (phase_ == Phase::FOCUS) {
        if (inWarmup_) {
            phase_ = Phase::SHORT_BREAK;
            totalSec_ = static_cast<uint32_t>(clampU8(cfg.pomoShortMin, 1, 30)) * 60u;
        } else if (roundIdx_ >= maxRounds) {
            phase_ = Phase::LONG_BREAK;
            totalSec_ = static_cast<uint32_t>(clampU8(cfg.pomoLongMin, 5, 60)) * 60u;
        } else {
            phase_ = Phase::SHORT_BREAK;
            totalSec_ = static_cast<uint32_t>(clampU8(cfg.pomoShortMin, 1, 30)) * 60u;
        }
    } else {
        // Leaving a break -> back to focus
        if (inWarmup_) {
            if (roundIdx_ >= warmTarget) {
                // Graduate seamlessly from WARMUP 15/3 to CLASSIC 25/5!
                inWarmup_ = false;
                roundIdx_ = 1;
                phase_ = Phase::FOCUS;
                totalSec_ = 25u * 60u;
                queueToast(cn ? "热身完成 -> 25/5!" : "WARMUP -> 25/5!");
            } else {
                roundIdx_++;
                phase_ = Phase::FOCUS;
                totalSec_ = 15u * 60u;
            }
        } else {
            if (phase_ == Phase::LONG_BREAK) {
                roundIdx_ = 1;
            } else {
                roundIdx_ = (roundIdx_ < maxRounds) ? (roundIdx_ + 1) : maxRounds;
            }
            phase_ = Phase::FOCUS;
            const uint8_t fm = (cfg.pomoPreset == 2 && cfg.pomoWarmupAutoStep) ? 25 : clampU8(cfg.pomoFocusMin, 5, 95);
            totalSec_ = static_cast<uint32_t>(fm) * 60u;
        }
    }

    remainSec_ = static_cast<float>(totalSec_);
    lastTickMs_ = nowMs;
    morphStartMs_ = (nowMs == 0) ? 1UL : nowMs;
    flipAnim_ = 0.001f;
    shakeEnergy_ = 1.25f;
}

bool AppPomodoro::tickBackground(uint32_t nowMs, const DeviceSettings& cfg) {
    if (!sessionPrimed_ || uiState_ != UiState::RUNNING) {
        lastTickMs_ = nowMs;
        return false;
    }
    const float dt = static_cast<float>(nowMs - lastTickMs_) * 0.001f;
    lastTickMs_ = nowMs;
    if (dt <= 0.0f || dt > 5.0f) return false;
    if (paused_ || waitingConfirm_) return false;

    remainSec_ -= dt;
    if (remainSec_ <= 0.0f) {
        remainSec_ = 0.0f;
        if (phase_ == Phase::FOCUS && totalSec_ >= 60u) {
            completedFocusMin_ = static_cast<uint16_t>(completedFocusMin_ + ((totalSec_ + 30u) / 60u));
        }
        phaseFlashUntilMs_ = nowMs + 900u;
        shakeEnergy_ = 1.1f;
        phaseDoneEvent_ = true;
        morphStartMs_ = (nowMs == 0) ? 1UL : nowMs;
        if (cfg.pomoAutoNext) {
            advancePhase(cfg, nowMs);
        } else {
            waitingConfirm_ = true;
        }
        return true; // Notify main.cpp to wake & switch to Pomodoro
    }
    return false;
}

void AppPomodoro::updateWizardDigits(uint8_t val, uint32_t nowMs) {
    const uint8_t d0 = val / 10;
    const uint8_t d1 = val % 10;
    if (d0 != wizCur_[0]) { wizOld_[0] = wizCur_[0]; wizCur_[0] = d0; wizStartMs_[0] = nowMs; }
    if (d1 != wizCur_[1]) { wizOld_[1] = wizCur_[1]; wizCur_[1] = d1; wizStartMs_[1] = nowMs; }
}

void AppPomodoro::updateRollingDigits(uint32_t nowMs) {
    const uint32_t sInt = (remainSec_ <= 0.0f) ? 0u : static_cast<uint32_t>(ceilf(remainSec_));
    uint32_t mm = sInt / 60u;
    if (mm > 99u) mm = 99u;
    const uint32_t ss = sInt % 60u;
    const uint8_t nextD[4] = {
        static_cast<uint8_t>(mm / 10u),
        static_cast<uint8_t>(mm % 10u),
        static_cast<uint8_t>(ss / 10u),
        static_cast<uint8_t>(ss % 10u)
    };
    for (int i = 0; i < 4; ++i) {
        if (nextD[i] != dCur_[i]) {
            dOld_[i] = dCur_[i];
            dCur_[i] = nextD[i];
            dStartMs_[i] = nowMs;
        }
    }
}

void AppPomodoro::primeRhineWiz1(const DeviceSettings& cfg, uint32_t nowMs) {
    const uint8_t v = clampU8(cfg.pomoFocusMin, 5, 95);
    wiz1Old_[0] = wiz1Cur_[0] = static_cast<uint8_t>(v / 10);
    wiz1Old_[1] = wiz1Cur_[1] = static_cast<uint8_t>(v % 10);
    wiz1StartMs_[0] = wiz1StartMs_[1] = 0;
    wiz1Dir_ = 1;
    wiz1RulerTo_ = (static_cast<float>(v - 5) * 14.0f) / 90.0f;
    wiz1RulerFrom_ = wiz1RulerPos_ = wiz1RulerTo_;
    wiz1RulerStartMs_ = nowMs - 1000UL;
    wiz1RulerPrimed_ = true;
    wiz1RulerLastVal_ = v;
}

void AppPomodoro::primeRhineWiz2(const DeviceSettings& cfg, uint32_t nowMs) {
    (void)nowMs;
    const uint8_t vals[3] = {cfg.pomoShortMin, cfg.pomoLongMin, cfg.pomoRounds};
    for (int i = 0; i < 3; ++i) {
        if (i < 2) {
            wiz2Old_[i][0] = wiz2Cur_[i][0] = static_cast<uint8_t>(vals[i] / 10);
            wiz2Old_[i][1] = wiz2Cur_[i][1] = static_cast<uint8_t>(vals[i] % 10);
            wiz2StartMs_[i][0] = wiz2StartMs_[i][1] = 0;
        } else {
            wiz2Old_[i][0] = wiz2Cur_[i][0] = static_cast<uint8_t>(vals[i] % 10);
            wiz2StartMs_[i][0] = 0;
        }
        wiz2Dir_[i] = 1;
    }
    wiz2RollPrimed_ = true;
}

void AppPomodoro::updateRhineWiz2(const DeviceSettings& cfg, uint32_t nowMs, int dir) {
    const uint8_t vals[3] = {cfg.pomoShortMin, cfg.pomoLongMin, cfg.pomoRounds};
    if (!wiz2RollPrimed_) {
        primeRhineWiz2(cfg, nowMs);
        return;
    }
    for (int i = 0; i < 3; ++i) {
        const int digits = (i < 2) ? 2 : 1;
        for (int k = 0; k < digits; ++k) {
            const uint8_t nd = (i < 2) ? static_cast<uint8_t>((k == 0) ? (vals[i] / 10) : (vals[i] % 10))
                                       : static_cast<uint8_t>(vals[i] % 10);
            if (nd != wiz2Cur_[i][k]) {
                wiz2Old_[i][k] = wiz2Cur_[i][k];
                wiz2Cur_[i][k] = nd;
                wiz2StartMs_[i][k] = nowMs;
                wiz2Dir_[i] = static_cast<int8_t>(dir >= 0 ? 1 : -1);
            }
        }
    }
}

bool AppPomodoro::onWheel(WheelEvent ev, const SensorSnapshot&, DeviceSettings& cfg) {
    const uint32_t nowMs = millis();
    const bool cn = (cfg.language == 1);

    if (uiState_ == UiState::PRESET_DECK) {
        // V3.8: no more %5 wrap-around -- on the first/last tab the wheel escapes to the
        // previous/next PAGE instead of trapping the user inside Pomodoro forever.
        if (ev == WheelEvent::LEFT) {
            if (selTab_ == 0) return false;   // hand LEFT back to main.cpp -> previous page
            --selTab_;
            tabX_.setTarget(static_cast<float>(PRESET_TABS[selTab_].x));
            tabW_.setTarget(static_cast<float>(PRESET_TABS[selTab_].w));
            return true;
        }
        if (ev == WheelEvent::RIGHT) {
            if (selTab_ == 4) return false;   // hand RIGHT back to main.cpp -> next page
            ++selTab_;
            tabX_.setTarget(static_cast<float>(PRESET_TABS[selTab_].x));
            tabW_.setTarget(static_cast<float>(PRESET_TABS[selTab_].w));
            return true;
        }
        if (ev == WheelEvent::OK_SHORT) {
        if (selTab_ == 4) {
            cfg.pomoPreset = 4;
            uiState_ = UiState::WIZARD_1;
            wizOld_[0] = wizCur_[0] = cfg.pomoFocusMin / 10;
            wizOld_[1] = wizCur_[1] = cfg.pomoFocusMin % 10;
            wizStartMs_[0] = wizStartMs_[1] = nowMs - 500;
            primeRhineWiz1(cfg, nowMs);
            return true;
        }
            applyPresetDefaults(selTab_, cfg);
            cfg.pomoConfigured = true;
            settingsDirty_ = true;
            uiState_ = UiState::RUNNING;
            startFreshSession(cfg, nowMs);
            queueToast(cn ? PRESET_CARDS[selTab_].titleCn : PRESET_CARDS[selTab_].titleEn);
            return true;
        }
        return false;
    }

    if (uiState_ == UiState::WIZARD_1) {
        if (ev == WheelEvent::LEFT) {
            cfg.pomoFocusMin = clampU8(static_cast<int>(cfg.pomoFocusMin) - 5, 5, 95);
            updateWizardDigits(cfg.pomoFocusMin, nowMs);
            wiz1Dir_ = -1;
            {
                const uint8_t v = cfg.pomoFocusMin;
                const uint8_t d0 = static_cast<uint8_t>(v / 10), d1 = static_cast<uint8_t>(v % 10);
                if (d0 != wiz1Cur_[0]) { wiz1Old_[0] = wiz1Cur_[0]; wiz1Cur_[0] = d0; wiz1StartMs_[0] = nowMs; }
                if (d1 != wiz1Cur_[1]) { wiz1Old_[1] = wiz1Cur_[1]; wiz1Cur_[1] = d1; wiz1StartMs_[1] = nowMs; }
                float fromPos = wiz1RulerPos_;
                const int32_t tel = static_cast<int32_t>(nowMs - wiz1RulerStartMs_);
                if (wiz1RulerPrimed_ && tel >= 120) fromPos = wiz1RulerTo_;
                else if (wiz1RulerPrimed_ && tel > 0) {
                    const float p = static_cast<float>(tel) / 120.0f, q = 1.0f - p;
                    fromPos = wiz1RulerFrom_ + (wiz1RulerTo_ - wiz1RulerFrom_) * (1.0f - q * q * q);
                }
                wiz1RulerPos_ = fromPos;
                wiz1RulerFrom_ = fromPos;
                wiz1RulerTo_ = (static_cast<float>(static_cast<int>(v) - 5) * 14.0f) / 90.0f;
                wiz1RulerStartMs_ = nowMs;
                wiz1RulerLastVal_ = v;
                wiz1RulerPrimed_ = true;
            }
            return true;
        }
        if (ev == WheelEvent::RIGHT) {
            cfg.pomoFocusMin = clampU8(static_cast<int>(cfg.pomoFocusMin) + 5, 5, 95);
            updateWizardDigits(cfg.pomoFocusMin, nowMs);
            wiz1Dir_ = +1;
            {
                const uint8_t v = cfg.pomoFocusMin;
                const uint8_t d0 = static_cast<uint8_t>(v / 10), d1 = static_cast<uint8_t>(v % 10);
                if (d0 != wiz1Cur_[0]) { wiz1Old_[0] = wiz1Cur_[0]; wiz1Cur_[0] = d0; wiz1StartMs_[0] = nowMs; }
                if (d1 != wiz1Cur_[1]) { wiz1Old_[1] = wiz1Cur_[1]; wiz1Cur_[1] = d1; wiz1StartMs_[1] = nowMs; }
                float fromPos = wiz1RulerPos_;
                const int32_t tel = static_cast<int32_t>(nowMs - wiz1RulerStartMs_);
                if (wiz1RulerPrimed_ && tel >= 120) fromPos = wiz1RulerTo_;
                else if (wiz1RulerPrimed_ && tel > 0) {
                    const float p = static_cast<float>(tel) / 120.0f, q = 1.0f - p;
                    fromPos = wiz1RulerFrom_ + (wiz1RulerTo_ - wiz1RulerFrom_) * (1.0f - q * q * q);
                }
                wiz1RulerPos_ = fromPos;
                wiz1RulerFrom_ = fromPos;
                wiz1RulerTo_ = (static_cast<float>(static_cast<int>(v) - 5) * 14.0f) / 90.0f;
                wiz1RulerStartMs_ = nowMs;
                wiz1RulerLastVal_ = v;
                wiz1RulerPrimed_ = true;
            }
            return true;
        }
        if (ev == WheelEvent::OK_SHORT) {
            uiState_ = UiState::WIZARD_2;
            wiz2Sub_ = 0;
            primeRhineWiz2(cfg, nowMs);
            return true;
        }
        return false;
    }

    if (uiState_ == UiState::WIZARD_2) {
        if (ev == WheelEvent::LEFT || ev == WheelEvent::RIGHT) {
            const int dir = (ev == WheelEvent::RIGHT) ? 1 : -1;
            if (wiz2Sub_ == 0)      cfg.pomoShortMin = clampU8(static_cast<int>(cfg.pomoShortMin) + dir, 1, 30);
            else if (wiz2Sub_ == 1) cfg.pomoLongMin  = clampU8(static_cast<int>(cfg.pomoLongMin) + dir * 5, 5, 60);
            else                    cfg.pomoRounds   = clampU8(static_cast<int>(cfg.pomoRounds) + dir, 2, 6);
            updateRhineWiz2(cfg, nowMs, dir);
            return true;
        }
        if (ev == WheelEvent::OK_SHORT) {
            if (wiz2Sub_ < 2) {
                wiz2Sub_++;
                return true;
            }
            cfg.pomoPreset = 4;
            cfg.pomoConfigured = true;
            settingsDirty_ = true;
            uiState_ = UiState::RUNNING;
            startFreshSession(cfg, nowMs);
            queueToast(cn ? "自定义已启动" : "CUSTOM STARTED");
            return true;
        }
        return false;
    }

    // Main RUNNING state
    if (waitingConfirm_) {
        if (ev == WheelEvent::OK_SHORT) {
            advancePhase(cfg, nowMs);
            return true;
        }
        if (ev == WheelEvent::LEFT) {
            stopSession(cfg, true);
            return true;
        }
        return false;
    }

    if (ev == WheelEvent::OK_SHORT) {
        if (ready_) {
            ready_ = false;
            paused_ = false;
            morphStartMs_ = (nowMs == 0) ? 1UL : nowMs;
            lastTickMs_ = nowMs;
            queueToast(cn ? "开始专注" : "FOCUS START");
            return true;
        }
        paused_ = !paused_;
        morphStartMs_ = (nowMs == 0) ? 1UL : nowMs;
        lastTickMs_ = nowMs;
        queueToast(paused_ ? (cn ? "已暂停" : "PAUSED") : (cn ? "继续专注" : "RESUMED"));
        return true;
    }

    // Paused secondary entry: LEFT -> open preset deck (session preserved, resume via double-OK), RIGHT -> Skip phase
    // FW-13 P0: READY/PRE-START waits in place -> LEFT/RIGHT return false for clean app paging
    if (paused_ && !ready_) {
        if (ev == WheelEvent::LEFT) {
            uiState_ = UiState::PRESET_DECK;
            selTab_ = (cfg.pomoPreset <= 4) ? cfg.pomoPreset : 0;
            tabX_.snap(static_cast<float>(PRESET_TABS[selTab_].x));
            tabW_.snap(static_cast<float>(PRESET_TABS[selTab_].w));
            return true;
        }
        if (ev == WheelEvent::RIGHT) {
            advancePhase(cfg, nowMs);
            queueToast(cn ? "已切下一阶段" : "NEXT PHASE");
            return true;
        }
    }

    // While running, return false for LEFT/RIGHT so main.cpp switches global apps while timer ticks in background!
    return false;
}

bool AppPomodoro::handleBack(DeviceSettings& cfg, uint32_t nowMs) {
    const bool cn = (cfg.language == 1);
    if (uiState_ == UiState::WIZARD_2) {
        if (wiz2Sub_ > 0) {
            wiz2Sub_--;
            return true;
        }
        uiState_ = UiState::WIZARD_1;
        wizOld_[0] = wizCur_[0] = cfg.pomoFocusMin / 10;
        wizOld_[1] = wizCur_[1] = cfg.pomoFocusMin % 10;
        wizStartMs_[0] = wizStartMs_[1] = nowMs - 500;
        primeRhineWiz1(cfg, nowMs);
        return true;
    }
    if (uiState_ == UiState::WIZARD_1) {
        // Cancel custom wizard -> back to PRESET_DECK with DIY tab selected
        uiState_ = UiState::PRESET_DECK;
        selTab_ = 4;
        tabX_.snap(static_cast<float>(PRESET_TABS[selTab_].x));
        tabW_.snap(static_cast<float>(PRESET_TABS[selTab_].w));
        return true;
    }
    if (uiState_ == UiState::PRESET_DECK) {
        // Exit preset card -> RUNNING timer screen without clearing current session
        uiState_ = UiState::RUNNING;
        if (!sessionPrimed_) startFreshSession(cfg, nowMs);
        return true;
    }

    // RUNNING state
    if (waitingConfirm_) {
        // Cancel phase-confirm screen: stopSession + reset to initial ready state
        stopSession(cfg, false);
        startFreshSession(cfg, nowMs);
        uiState_ = UiState::RUNNING;
        ready_ = true;
        paused_ = true;
        updateRollingDigits(nowMs);
        queueToast(cn ? "已取消专注" : "SESSION CANCELED");
        return true;
    }
    if (!ready_) {
        // Cancel active or paused focus: reset current preset to initial pre-start ready state
        phase_ = Phase::FOCUS;
        roundIdx_ = 1;
        inWarmup_ = (cfg.pomoPreset == 2 && cfg.pomoWarmupAutoStep);
        waitingConfirm_ = false;
        ready_ = true;
        paused_ = true;
        const uint8_t fm = inWarmup_ ? 15 : clampU8(cfg.pomoFocusMin, 5, 95);
        totalSec_ = static_cast<uint32_t>(fm) * 60u;
        remainSec_ = totalSec_;
        sessionPrimed_ = true;
        morphStartMs_ = (nowMs == 0) ? 1UL : nowMs;
        updateRollingDigits(nowMs);
        queueToast(cn ? "已取消专注" : "SESSION CANCELED");
        return true;
    }
    // RUNNING + ready_ (already at top-level pre-start): let priority 5 return to CLOCK
    return false;
}

void AppPomodoro::applyFromWeb(DeviceSettings& cfg, bool resetTimer, uint32_t nowMs) {
    cfg.pomoConfigured = true;
    if (resetTimer) {
        uiState_ = UiState::RUNNING;
        startFreshSession(cfg, nowMs);
    }
}

void AppPomodoro::remoteAction(const char* action, DeviceSettings& cfg, uint32_t nowMs) {
    if (!action) return;
    if (strcmp(action, "toggle") == 0) {
        if (!sessionPrimed_ || uiState_ != UiState::RUNNING) {
            cfg.pomoConfigured = true;
            uiState_ = UiState::RUNNING;
            startFreshSession(cfg, nowMs);
        } else if (waitingConfirm_) {
            advancePhase(cfg, nowMs);
        } else if (ready_) {
            ready_ = false;
            paused_ = false;
            morphStartMs_ = (nowMs == 0) ? 1UL : nowMs;
            lastTickMs_ = nowMs;
        } else {
            paused_ = !paused_;
            morphStartMs_ = (nowMs == 0) ? 1UL : nowMs;
            lastTickMs_ = nowMs;
        }
    } else if (strcmp(action, "skip") == 0) {
        uiState_ = UiState::RUNNING;
        ready_ = false;
        if (!sessionPrimed_) startFreshSession(cfg, nowMs);
        else advancePhase(cfg, nowMs);
    } else if (strcmp(action, "reset") == 0) {
        uiState_ = UiState::RUNNING;
        startFreshSession(cfg, nowMs);
    } else if (strcmp(action, "stop") == 0) {
        stopSession(cfg, true);
    } else if (strcmp(action, "wizard") == 0) {
        stopSession(cfg, false);
    }
}

void AppPomodoro::formatStatusJson(char* out, size_t cap, const DeviceSettings& cfg) const {
    const uint32_t remS = (remainSec_ <= 0.0f) ? 0u : static_cast<uint32_t>(ceilf(remainSec_));
    const char* phStr = (phase_ == Phase::FOCUS) ? (inWarmup_ ? "warmup" : "focus")
                      : (phase_ == Phase::SHORT_BREAK ? "short" : "long");
    const uint8_t maxR = inWarmup_ ? clampU8(cfg.pomoWarmupRounds, 1, 3) : clampU8(cfg.pomoRounds, 2, 6);
    snprintf(out, cap,
             "{\"active\":%s,\"preset\":%u,\"style\":%u,\"focus\":%u,\"short\":%u,\"long\":%u,"
             "\"rounds\":%u,\"warmupRounds\":%u,\"warmupAuto\":%s,\"autoNext\":%s,\"goalMin\":%u,"
             "\"phase\":\"%s\",\"round\":%u,\"maxRound\":%u,\"remainSec\":%lu,\"totalSec\":%lu,"
             "\"paused\":%s,\"waitOk\":%s,\"ui\":%u}",
             sessionPrimed_ ? "true" : "false",
             cfg.pomoPreset, cfg.pomoStyle, cfg.pomoFocusMin, cfg.pomoShortMin, cfg.pomoLongMin,
             cfg.pomoRounds, cfg.pomoWarmupRounds,
             cfg.pomoWarmupAutoStep ? "true" : "false",
             cfg.pomoAutoNext ? "true" : "false",
             static_cast<unsigned>(cfg.pomoDailyGoalMin),
             phStr, roundIdx_, maxR,
             static_cast<unsigned long>(remS), static_cast<unsigned long>(totalSec_),
             paused_ ? "true" : "false",
             waitingConfirm_ ? "true" : "false",
             static_cast<unsigned>(uiState_));
}

// ---- Parametric IMU-Sloshing Sand Hourglass (Zero Heap, Deterministic) ----
void AppPomodoro::drawHourglass(GfxCanvas& gfx, int cx, int cy, int halfW, int halfH,
                                float prog01, uint32_t nowMs, bool withRing) const {
    const float flipRad = (flipAnim_ > 0.0f) ? (sinf(flipAnim_ * 1.5707963f) * 3.1415926f) : 0.0f;
    const float cf = cosf(flipRad);
    const float sf = sinf(flipRad);

    auto rotPx = [&](int lx, int ly, bool on) {
        if (flipAnim_ <= 0.0f) {
            gfx.setPixel(cx + lx, cy + ly, on);
        } else {
            const int rx = static_cast<int>(roundf(lx * cf - ly * sf));
            const int ry = static_cast<int>(roundf(lx * sf + ly * cf));
            gfx.setPixel(cx + rx, cy + ry, on);
        }
    };

    // 1) Optional Scheme A outer radial progress ring (R=22..25, NASA ticks)
    if (withRing) {
        constexpr int rOut = 25;
        constexpr int rIn = 22;
        // radial graduation ticks + 4-way cardinal index marks (vacuum frame glow)
        for (int a = 0; a < 360; a += 6) {
            const float rad = static_cast<float>(a - 90) * 0.01745329f;
            gfx.setPixel(cx + static_cast<int>(roundf(cosf(rad) * 24.0f)),
                         cy + static_cast<int>(roundf(sinf(rad) * 24.0f)), true);
        }
        gfx.drawVLine(cx, cy - rOut - 2, 2, true);
        gfx.drawVLine(cx, cy + rOut + 1, 2, true);
        gfx.drawHLine(cx - rOut - 2, cy, 2, true);
        gfx.drawHLine(cx + rOut + 1, cy, 2, true);
        // Bayer-halftone progress sweep around the ring
        const float sweep = clampf(prog01, 0.0f, 1.0f) * 360.0f;
        for (int dy = -rOut; dy <= rOut; ++dy) {
            for (int dx = -rOut; dx <= rOut; ++dx) {
                const int d2 = dx * dx + dy * dy;
                if (d2 < rIn * rIn || d2 > rOut * rOut) continue;
                float ang = atan2f(static_cast<float>(dy), static_cast<float>(dx)) * 57.29578f + 90.0f;
                if (ang < 0.0f) ang += 360.0f;
                if (ang <= sweep) {
                    const bool onEdge = (d2 >= (rOut - 1) * (rOut - 1)) || (ang >= sweep - 7.0f);
                    if (onEdge || POMO_BAYER_4X4[(cy + dy + 64) & 3][(cx + dx + 256) & 3] < 185) {
                        gfx.setPixel(cx + dx, cy + dy, true);
                    }
                }
            }
        }
    }

    auto glassW = [&](int ly) -> float {
        const int ay = (ly < 0) ? -ly : ly;
        if (ay <= 2) return 1.8f;
        const float u = clampf(static_cast<float>(ay - 2) / static_cast<float>(halfH - 2), 0.0f, 1.0f);
        return 1.8f + (static_cast<float>(halfW) - 1.8f) * powf(u, 0.72f);
    };

    const float topRemain = clampf(1.0f - prog01, 0.0f, 1.0f);
    const float botFill = clampf(prog01, 0.0f, 1.0f);
    const float slope = tanf(clampf(sandAngle_, -0.75f, 0.75f));
    const float tSec = static_cast<float>(nowMs) * 0.001f;
    const bool flowing = (!paused_ && !waitingConfirm_);

    int moundTopY = halfH - 2;

    // 2) Upper Chamber Sand (area-preserving tilted surface + drain funnel)
    if (topRemain > 0.01f) {
        const int yMin = -halfH + 2;
        const int yMax = -2;
        int totalArea = 0;
        for (int ly = yMin; ly <= yMax; ++ly) {
            const int gw = static_cast<int>(floorf(glassW(ly) - 1.2f));
            totalArea += (gw > 0) ? (gw * 2 + 1) : 1;
        }
        const float targetArea = static_cast<float>(totalArea) * topRemain;
        float lo = static_cast<float>(yMin), hi = static_cast<float>(yMax);
        for (int it = 0; it < 6; ++it) {
            const float mid = 0.5f * (lo + hi);
            int area = 0;
            for (int ly = yMin; ly <= yMax; ++ly) {
                const int gw = static_cast<int>(floorf(glassW(ly) - 1.2f));
                for (int lx = -gw; lx <= gw; ++lx) {
                    const float ax = (lx < 0) ? static_cast<float>(-lx) : static_cast<float>(lx);
                    const float funnel = (flowing && topRemain > 0.05f) ? fmaxf(0.0f, 2.2f - ax * 0.45f) : 0.0f;
                    if (static_cast<float>(ly) >= mid + static_cast<float>(lx) * slope + funnel) area++;
                }
            }
            if (static_cast<float>(area) > targetArea) lo = mid; else hi = mid;
        }
        const float ySurf = 0.5f * (lo + hi);
        for (int ly = yMin; ly <= yMax; ++ly) {
            const int gw = static_cast<int>(floorf(glassW(ly) - 1.2f));
            for (int lx = -gw; lx <= gw; ++lx) {
                const float ax = (lx < 0) ? static_cast<float>(-lx) : static_cast<float>(lx);
                const float funnel = (flowing && topRemain > 0.05f) ? fmaxf(0.0f, 2.2f - ax * 0.45f) : 0.0f;
                const float depth = static_cast<float>(ly) - (ySurf + static_cast<float>(lx) * slope + funnel);
                if (depth >= 0.0f) {
                    const float wave = sinf(static_cast<float>(lx) * 0.9f + tSec * 12.0f) * shakeEnergy_ * 0.7f;
                    if (depth + wave >= 0.0f) {
                        const uint8_t thresh = (depth < 1.5f) ? 220 : 175;
                        if (POMO_BAYER_4X4[(ly + 64) & 3][(lx + 64) & 3] < thresh) rotPx(lx, ly, true);
                    }
                }
            }
        }
    }

    // 3) Lower Chamber Sand (tilted base + conical mound under impact point)
    if (botFill > 0.01f) {
        const int yMin = 3;
        const int yMax = halfH - 2;
        int totalArea = 0;
        for (int ly = yMin; ly <= yMax; ++ly) {
            const int gw = static_cast<int>(floorf(glassW(ly) - 1.2f));
            totalArea += (gw > 0) ? (gw * 2 + 1) : 1;
        }
        const float targetArea = static_cast<float>(totalArea) * botFill;
        const float peakX = clampf(sinf(sandAngle_) * static_cast<float>(halfH) * 0.55f,
                                   -static_cast<float>(halfW) * 0.65f, static_cast<float>(halfW) * 0.65f);
        const float coneH = clampf(botFill * static_cast<float>(halfH) * 0.34f, 1.5f, static_cast<float>(halfH) * 0.28f) *
                            (1.0f - fminf(0.65f, fabsf(sandAngle_)));
        float lo = static_cast<float>(yMin), hi = static_cast<float>(yMax);
        for (int it = 0; it < 6; ++it) {
            const float mid = 0.5f * (lo + hi);
            int area = 0;
            for (int ly = yMin; ly <= yMax; ++ly) {
                const int gw = static_cast<int>(floorf(glassW(ly) - 1.2f));
                for (int lx = -gw; lx <= gw; ++lx) {
                    const float cone = fmaxf(0.0f, coneH - fabsf(static_cast<float>(lx) - peakX) * 0.45f);
                    if (static_cast<float>(ly) >= mid + static_cast<float>(lx) * slope - cone) area++;
                }
            }
            if (static_cast<float>(area) > targetArea) lo = mid; else hi = mid;
        }
        const float yBase = 0.5f * (lo + hi);
        moundTopY = static_cast<int>(roundf(yBase - coneH));
        if (moundTopY < 3) moundTopY = 3;
        for (int ly = yMin; ly <= yMax; ++ly) {
            const int gw = static_cast<int>(floorf(glassW(ly) - 1.2f));
            for (int lx = -gw; lx <= gw; ++lx) {
                const float cone = fmaxf(0.0f, coneH - fabsf(static_cast<float>(lx) - peakX) * 0.45f);
                const float depth = static_cast<float>(ly) - (yBase + static_cast<float>(lx) * slope - cone);
                if (depth >= 0.0f) {
                    const uint8_t thresh = (depth < 1.4f) ? 230 : 185;
                    if (POMO_BAYER_4X4[(ly + 64) & 3][(lx + 64) & 3] < thresh) rotPx(lx, ly, true);
                }
            }
        }
    }

    // 4) Falling Sand Stream (deflects with IMU tilt)
    if (flowing && topRemain > 0.01f && flipAnim_ <= 0.0f && fabsf(sandAngle_) < 0.72f) {
        int flowEnd = moundTopY + 1;
        if (flowEnd > halfH - 2) flowEnd = halfH - 2;
        if (flowEnd < 2) flowEnd = 2;
        const uint32_t pt = nowMs / 55u;
        for (int ly = -1; ly <= flowEnd; ++ly) {
            const int lx = static_cast<int>(roundf(sinf(sandAngle_) * static_cast<float>(ly > 0 ? ly : 0) * 0.52f));
            if (fabsf(static_cast<float>(lx)) < glassW(ly) - 1.0f) {
                if ((((ly - static_cast<int>(pt)) & 1) == 0) || ly <= 2) rotPx(lx, ly, true);
            }
        }
        if (flowEnd > 4 && (pt & 1u)) {
            const int ix = static_cast<int>(roundf(sinf(sandAngle_) * static_cast<float>(flowEnd) * 0.52f));
            if (fabsf(static_cast<float>(ix - 2)) < glassW(flowEnd - 1)) rotPx(ix - 2, flowEnd - 1, true);
            if (fabsf(static_cast<float>(ix + 2)) < glassW(flowEnd - 1)) rotPx(ix + 2, flowEnd - 1, true);
        }
    }

    // 5) Loose grains kicking up when tilted/shaken
    if (shakeEnergy_ > 0.12f) {
        for (int i = 0; i < 12; ++i) {
            const int ly = 3 + static_cast<int>(roundf(grainV_[i] * static_cast<float>(halfH - 7)));
            const int gw = static_cast<int>(floorf(glassW(ly) - 2.0f));
            if (gw >= 1) {
                const int lx = static_cast<int>(roundf(clampf(grainU_[i] * static_cast<float>(gw) * 1.6f,
                                                              -static_cast<float>(gw), static_cast<float>(gw))));
                rotPx(lx, ly, true);
            }
        }
    }

    // 6) Vintage Glass Wall + Brass Caps (+ Side Rods on Scheme B)
    for (int ly = -halfH + 1; ly <= halfH - 1; ++ly) {
        const int gw = static_cast<int>(roundf(glassW(ly)));
        rotPx(-gw, ly, true);
        rotPx(gw, ly, true);
    }
    const int capW = halfW + (withRing ? 1 : 3);
    for (int lx = -capW; lx <= capW; ++lx) {
        rotPx(lx, -halfH, true);     rotPx(lx, -halfH - 1, true);
        rotPx(lx, halfH, true);      rotPx(lx, halfH + 1, true);
    }
    if (!withRing) {
        for (int ly = -halfH + 2; ly <= halfH - 2; ly += 2) {
            rotPx(-capW + 1, ly, true);
            rotPx(capW - 1, ly, true);
        }
    }
}

void AppPomodoro::renderPresetDeck(GfxCanvas& gfx, const DeviceSettings& cfg, float dt) {
    tabX_.step(dt);
    tabW_.step(dt);
    gfx.clear(false);

    // Top Horizontal 5-Tab Bar + XOR selection capsule
    // (strictly x >= 46 to protect top-left x<44,y<18 burn-in!)
    for (int i = 0; i < 5; ++i) {
        const TabGeom& t = PRESET_TABS[i];
        gfx.drawRoundRect(t.x, 2, t.w, 11, 1, true);
        const int tw = gfx.measureTextWidth(t.label, 1);
        gfx.drawText(t.x + ((t.w - tw) >> 1), 4, t.label, 1, true);
    }
    gfx.invertRoundRect(tabX_.rounded() + 1, 3, tabW_.rounded() - 2, 9, 1);

    // 2) Full-Width Static Preset Card (x=3..252, y=15..62)
    const PresetCardText& p = PRESET_CARDS[selTab_ < 5 ? selTab_ : 0];
    const bool cn = (cfg.language == 1);

    // Card frame + preset title/rule line
    gfx.drawRoundRect(3, 15, 250, 48, 2, true);
    if (cn) {
        gfx.drawTextMix(9, 19, p.titleCn, true);
        const int rw = gfx.measureTextMix(p.ruleCn);
        gfx.drawTextMix(247 - rw, 19, p.ruleCn, true);
    } else {
        gfx.drawText(9, 20, p.titleEn, 1, true);
        const int rw = gfx.measureTextWidth(p.ruleEn, 1);
        gfx.drawText(246 - rw, 20, p.ruleEn, 1, true);
    }

    // Separator rule + both parameter lines
    if (cn) {
        gfx.drawHLine(7, 31, 242, true);
        gfx.drawTextMix(9, 35, p.l1Cn, true);
        gfx.drawTextMix(9, 49, p.l2Cn, true);
    } else {
        gfx.drawHLine(7, 30, 242, true);
        gfx.drawText(9, 36, p.l1En, 1, true);
        gfx.drawText(9, 48, p.l2En, 1, true);
    }

    // Inverted bottom-right action hint capsule
    if (cn) {
        const int hw = gfx.measureTextMix(p.hintCn) + 8;
        gfx.fillRoundRect(248 - hw, 48, hw, 11, 1, true);
        gfx.drawTextMix(252 - hw, 49, p.hintCn, false);
    } else {
        const int hw = gfx.measureTextWidth(p.hintEn, 1) + 8;
        gfx.fillRoundRect(248 - hw, 49, hw, 11, 1, true);
        gfx.drawText(252 - hw, 51, p.hintEn, 1, false);
    }
}

void AppPomodoro::renderWizard(GfxCanvas& gfx, const DeviceSettings& cfg, uint32_t nowMs) {
    gfx.clear(false);
    const bool cn = (cfg.language == 1);
    const int W = GfxCanvas::W;
    // FW-33: track 2-step wizard transitions for 260ms Worm liquid dots
    const uint8_t curWizStep = (uiState_ == UiState::WIZARD_2) ? 1 : 0;
    if (wormWizPrev_ == 255) {
        wormWizPrev_ = curWizStep;
        wormWizFrom_ = curWizStep;
        wormWizStartMs_ = 0;
    } else if (curWizStep != wormWizPrev_) {
        wormWizFrom_ = wormWizPrev_;
        wormWizPrev_ = curWizStep;
        wormWizStartMs_ = nowMs;
    }
    float wizWormProg = 1.0f;
    if (wormWizStartMs_ != 0) {
        const uint32_t el = nowMs - wormWizStartMs_;
        wizWormProg = (el >= 260UL) ? 1.0f : (static_cast<float>(el) / 260.0f);
    }

    if (uiState_ == UiState::WIZARD_1) {
        // Top bar y=1..13: inverted step pill + title + 2-dot Worm liquid indicator
        const char* step = cn ? "自定义 1/2" : "STEP 1/2";
        const int pillW = M3eKit::drawPillText(gfx, 4, 1, 12, step, true, true, 6);
        const char* title = cn ? "专注时长" : "FOCUS MIN";
        gfx.drawTextMix(4 + pillW + 5, 2, title, true);
        LoneTrailKit::drawWormDots(gfx, 248, 7, 2, static_cast<int>(wormWizFrom_), 0,
                                   wizWormProg, 10, 1, 3, true, true);

        // Middle y=16..44: centered hero minutes + MIN outlined pill + M3E < > capsules
        char num[4];
        snprintf(num, sizeof(num), "%02u", static_cast<unsigned>(constrain(static_cast<int>(cfg.pomoFocusMin), 5, 95)));
        const int heroH = 27;
        const int heroW = M3eKit::heroMeasure(num, heroH);
        const char* unit = "MIN";
        const int unitW = gfx.measureTextMix(unit) + 10;
        const int gap = 5;
        const int totalW = heroW + gap + unitW;
        int hx = (W - totalW) / 2;
        if (hx < 28) hx = 28;
        if (hx + totalW > W - 28) hx = W - 28 - totalW;
        if (hx < 24) hx = 24;
        M3eKit::drawHeroText(gfx, num, hx, 17, heroH, true, true);
        M3eKit::drawPillText(gfx, hx + heroW + gap, 24, 14, unit, false, true, 5);
        M3eKit::drawPillText(gfx, 4, 24, 14, "<", false, true, 5);
        M3eKit::drawBadgeText(gfx, W - 4, 24, 14, ">", false, true, 5);

        // Bottom y=47..49 linear progress (5..95 MIN) + centered key legend y=51..60 (<=246px)
        const float frac = clampf((static_cast<float>(cfg.pomoFocusMin) - 5.0f) / 90.0f, 0.0f, 1.0f);
        M3eKit::drawM3LinearGapTrack(gfx, 10, 238, 47, frac, true);
        const char* foot = cn ? "SW2 返回 · 左/右 调 · OK 下一步" : "SW2 BACK · L/R ADJ · OK NEXT";
        int fw = gfx.measureTextMix(foot);
        if (fw > 246) fw = 246;
        gfx.drawTextMix((W - fw) / 2, 51, foot, true);
        return;
    }

    // WIZARD_2: top bar + 3 equal M3E cards (selected = solid inverted, unselected = outlined)
    const char* step = cn ? "自定义 2/2" : "STEP 2/2";
    const int pillW = M3eKit::drawPillText(gfx, 4, 1, 12, step, true, true, 6);
    const char* title = cn ? "休息与轮次" : "BREAK & CYCLE";
    gfx.drawTextMix(4 + pillW + 5, 2, title, true);
    LoneTrailKit::drawWormDots(gfx, 248, 7, 2, static_cast<int>(wormWizFrom_), 1,
                               wizWormProg, 10, 1, 3, true, true);

    const int xs[3] = {4, 87, 170};
    const int cy = 16, cw = 78, ch = 31, cr = 6;
    const char* titlesCn[3] = {"短休息", "长休息", "大循环"};
    const char* titlesEn[3] = {"SHORT", "LONG", "CYCLE"};
    char vals[3][8];
    snprintf(vals[0], sizeof(vals[0]), "%02uM", static_cast<unsigned>(clampU8(cfg.pomoShortMin, 1, 30)));
    snprintf(vals[1], sizeof(vals[1]), "%02uM", static_cast<unsigned>(clampU8(cfg.pomoLongMin, 5, 60)));
    snprintf(vals[2], sizeof(vals[2]), "%uR", static_cast<unsigned>(clampU8(cfg.pomoRounds, 2, 6)));
    for (int i = 0; i < 3; ++i) {
        const bool sel = (i == static_cast<int>(wiz2Sub_));
        const int x = xs[i];
        if (sel) {
            gfx.fillRoundRect(x, cy, cw, ch, cr, true);
        } else {
            M3eKit::drawSquircleOutlined(gfx, x, cy, cw, ch, cr, true, false);
        }
        const char* tt = cn ? titlesCn[i] : titlesEn[i];
        const int tw = gfx.measureTextMix(tt);
        gfx.drawTextMix(x + (cw - tw) / 2, 18, tt, !sel);
        const int vw = gfx.measureTextWidth(vals[i], 2);
        gfx.drawText(x + (cw - vw) / 2, 29, vals[i], 2, !sel);
    }
    const char* foot = (wiz2Sub_ < 2)
        ? (cn ? "SW2 上一步 · OK 下一项" : "SW2 BACK · OK NEXT")
        : (cn ? "SW2 上一步 · OK 保存开跑" : "SW2 BACK · OK START!");
    int fw = gfx.measureTextMix(foot);
    if (fw > 246) fw = 246;
    gfx.drawTextMix((W - fw) / 2, 51, foot, true);
}

void AppPomodoro::renderMainTimer(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    gfx.clear(false);
    const bool zh = (cfg.language == 1);
    const uint8_t maxR = inWarmup_ ? clampU8(cfg.pomoWarmupRounds, 1, 3) : clampU8(cfg.pomoRounds, 2, 6);

    // #UI-05 frame 11: top [专注] inverse pill + round text
    const char* statusTxt;
    if (waitingConfirm_) statusTxt = zh ? "时间到" : "DONE";
    else if (ready_) statusTxt = zh ? "待开始" : "READY";
    else if (paused_) statusTxt = zh ? "已暂停" : "PAUSED";
    else if (phase_ == Phase::FOCUS) statusTxt = inWarmup_ ? (zh ? "热身" : "WARMUP") : (zh ? "专注" : "FOCUS");
    else if (phase_ == Phase::SHORT_BREAK) statusTxt = zh ? "短休息" : "BREAK";
    else statusTxt = zh ? "长休息" : "LONG";
    const int pillW = M3eKit::drawPillText(gfx, 4, 1, 12, statusTxt, true, true, 6);
    char rbuf[40];
    if (zh) snprintf(rbuf, sizeof(rbuf), "第 %u/%u 轮", static_cast<unsigned>(roundIdx_), static_cast<unsigned>(maxR));
    else    snprintf(rbuf, sizeof(rbuf), "ROUND %u/%u", static_cast<unsigned>(roundIdx_), static_cast<unsigned>(maxR));
    if (pillW + 8 + gfx.measureTextMix(rbuf) <= 170) gfx.drawTextMixHalo(pillW + 8, 2, rbuf);
    else gfx.drawTextMix(pillW + 8, 2, rbuf, true);

    // Left 36px rounded bold countdown
    uint32_t sec = remainSecInt();
    uint32_t mm = sec / 60UL;
    const uint32_t ss = sec % 60UL;
    if (mm > 99UL) mm = 99UL;
    char tbuf[12];
    snprintf(tbuf, sizeof(tbuf), "%02u:%02u", static_cast<unsigned>(mm), static_cast<unsigned>(ss));
    M3eKit::drawHeroText(gfx, tbuf, 8, 16, 32, true, true);   // rows 16..47; 3px black gap y=13..15 & y=48..50

    // Bottom mixed-font stats: 已用 mm:ss + 今日 Xm Y轮 (zero CJK into ASCII APIs)
    const uint32_t elapsed = (totalSec_ > sec) ? (totalSec_ - sec) : 0UL;
    char usedBuf[40];
    if (zh) snprintf(usedBuf, sizeof(usedBuf), "已用 %02u:%02u", static_cast<unsigned>(elapsed / 60UL), static_cast<unsigned>(elapsed % 60UL));
    else    snprintf(usedBuf, sizeof(usedBuf), "USED %02u:%02u", static_cast<unsigned>(elapsed / 60UL), static_cast<unsigned>(elapsed % 60UL));
    gfx.drawTextMix(6, 51, usedBuf, true);        // rows 51..60 (2px bottom margin to 62)
    const int usedW = gfx.measureTextMix(usedBuf);
    char todayBuf[48];
    if (zh) snprintf(todayBuf, sizeof(todayBuf), "今日 %um %u轮", static_cast<unsigned>(snap.todayPomoMin), static_cast<unsigned>(snap.todayPomoRounds));
    else    snprintf(todayBuf, sizeof(todayBuf), "TODAY %um %uR", static_cast<unsigned>(snap.todayPomoMin), static_cast<unsigned>(snap.todayPomoRounds));
    const int tx = 6 + usedW + 8;
    if (tx + gfx.measureTextMix(todayBuf) <= 170) gfx.drawTextMix(tx, 51, todayBuf, true);
    else if (tx + 12 < 170) gfx.drawTextMixClipped(tx, 51, 170 - tx, todayBuf, true);

    // Right Ø46 M3 thick rounded ring (cx=202, cy=31, r=23, thickness 6) with 8-lobe morph
    const float frac = clampf(remainSec_ / static_cast<float>(totalSec_ ? totalSec_ : 1u), 0.0f, 1.0f);
    const uint32_t el = (morphStartMs_ != 0) ? static_cast<uint32_t>(nowMs - morphStartMs_) : 9999UL;
    const bool morph = (morphStartMs_ != 0 && el < 360UL);
    if (morph) {
        const float p = static_cast<float>(el) / 360.0f;
        const float scale = 0.82f + 0.18f * sinf(p * 3.14159f);
        M3eKit::drawScallop8(gfx, 202, 31, static_cast<int>(lroundf(23.0f * scale)), p * 0.9f, true);
        M3eKit::drawCircleFill(gfx, 202, 31, 15.0f, false);
        gfx.drawCircle(202, 31, 15, true);
    } else {
        if (morphStartMs_ != 0 && el >= 360UL) morphStartMs_ = 0;
        M3eKit::drawM3CircularArc(gfx, 202, 31, 23, 6, frac, true);
    }
    if (!morph) {
        if (waitingConfirm_) {
            gfx.drawText(195, 23, "OK", 1, true);
        } else if (paused_ && !ready_) {
            gfx.fillRect(196, 22, 3, 10, true);
            gfx.fillRect(204, 22, 3, 10, true);
        } else {
            // filled play triangle pointing right (height 11, width 10)
            for (int x = 196; x <= 205; ++x) {
                const int half = ((205 - x) * 5 + 5) / 10;
                gfx.drawVLine(x, 27 - half, half * 2 + 1, true);
            }
        }
        char mbuf[8];
        snprintf(mbuf, sizeof(mbuf), "%uM", static_cast<unsigned>(totalSec_ / 60u));
        const int mw = gfx.measureText35Width(mbuf, 4);
        gfx.drawText35(202 - mw / 2, 36, mbuf, true, 4);
    }
}


// ============================================================================
// FW-17A Lone Trail v3 LONE THEME Pomodoro:
//   LT3-04 Apollo multistage launch countdown, LT3-05A/B star-track wizards,
//   and a cut-corner engineered preset deck fallback (all states zero-overlap).
// ============================================================================
void AppPomodoro::renderLoneTrail(GfxCanvas& gfx, const SensorSnapshot& snap,
                                  const DeviceSettings& cfg, uint32_t nowMs) {
    gfx.clear(false);
    const bool zh = (cfg.language == 1);
    float trailDt = 0.03f;
    if (lastRenderMs_ != 0 && nowMs >= lastRenderMs_) {
        trailDt = static_cast<float>(nowMs - lastRenderMs_) * 0.001f;
        if (trailDt <= 0.0f || trailDt > 0.08f) trailDt = 0.03f;
    }
    lastRenderMs_ = nowMs;
    tabX_.step(trailDt);
    tabW_.step(trailDt);
    const uint32_t remain = remainSecInt();
    const uint32_t elapsed = (totalSec_ > remain) ? (totalSec_ - remain) : 0;
    auto mmss = [](uint32_t sec, char* out, size_t cap) {
        snprintf(out, cap, "%02u:%02u", static_cast<unsigned>((sec / 60) % 100), static_cast<unsigned>(sec % 60));
    };

    if (uiState_ == UiState::PRESET_DECK) {
        // Rhine preset deck: 5-tab spring capsule + full PRESET_CARDS descriptions (zero overlap)
        gfx.drawText(4, 4, "PRESET", 1, true);
        for (int i = 0; i < 5; ++i) {
            const TabGeom& t = PRESET_TABS[i];
            gfx.drawRect(t.x, 2, t.w, 11, true);
            const int tw = gfx.measureTextWidth(t.label, 1);
            gfx.drawText(t.x + (t.w - tw) / 2, 4, t.label, 1, true);
        }
        // #FW-30 [修-11]: exact inner fill inside selected tab border (no stray black seam on DIY!)
        const TabGeom& selGeom = PRESET_TABS[selTab_ < 5 ? selTab_ : 0];
        int capX = tabX_.rounded() + 1;
        int capW = tabW_.rounded() - 2;
        if (capW < 2) capW = 2;
        if (capX < 47) capX = 47;
        const int maxR = selGeom.x + selGeom.w - 1;
        if (capX + capW > maxR && tabX_.settled()) capW = maxR - capX;
        if (capX + capW > 251) capW = 251 - capX;
        if (capW > 2) gfx.invertRect(capX, 3, capW, 9);
        const PresetCardText& p = PRESET_CARDS[selTab_ < 5 ? selTab_ : 0];
        if (zh) {
            gfx.drawTextMix(8, 15, p.titleCn, true);
            const int rw = gfx.measureTextMix(p.ruleCn);
            int rx = 247 - rw;
            if (rx < 110) rx = 110;
            gfx.drawTextMixClipped(rx, 15, 247 - rx, p.ruleCn, true);
            gfx.drawHLine(6, 27, 242, true);
            gfx.drawTextMixClipped(8, 29, 240, p.l1Cn, true);
            gfx.drawTextMixClipped(8, 40, 240, p.l2Cn, true);
            gfx.drawTextMix(8, 51, "左/右 切换预设", true);
            const int hw = gfx.measureTextMix(p.hintCn) + 12;
            const int bx = 249 - hw;
            LoneTrailKit::drawInvertedBadgeMix(gfx, bx, 49, hw, 13, p.hintCn, true);
        } else {
            gfx.drawText(8, 17, p.titleEn, 1, true);
            const int rw = gfx.measureTextWidth(p.ruleEn, 1);
            int rx = 247 - rw;
            if (rx < 110) rx = 110;
            gfx.drawText(rx, 17, p.ruleEn, 1, true);
            gfx.drawHLine(6, 27, 242, true);
            gfx.drawTextMixClipped(8, 30, 240, p.l1En, true);
            gfx.drawTextMixClipped(8, 41, 240, p.l2En, true);
            gfx.drawText(8, 52, "L/R PRESET", 1, true);
            const int hw = gfx.measureTextWidth(p.hintEn, 1) + 12;
            const int bx = 249 - hw;
            LoneTrailKit::drawInvertedBadge(gfx, bx, 49, hw, 13, p.hintEn, nullptr, true);
        }
        return;
    }

if (uiState_ == UiState::WIZARD_1) {
    // RL-05A SETUP 01/02 focus duration
    if (!wiz1RulerPrimed_) primeRhineWiz1(cfg, nowMs);
    if (wormWizPrev_ == 255) {
        wormWizPrev_ = 0; wormWizFrom_ = 0; wormWizStartMs_ = 0;
    } else if (wormWizPrev_ != 0) {
        wormWizFrom_ = wormWizPrev_; wormWizPrev_ = 0; wormWizStartMs_ = nowMs;
    }
    const float wizWormP = (wormWizStartMs_ != 0)
        ? ((nowMs - wormWizStartMs_ >= 260UL) ? 1.0f : static_cast<float>(nowMs - wormWizStartMs_) / 260.0f)
        : 1.0f;
    gfx.drawText(4, 3, "SETUP 01 / 02", 1, true);
    gfx.drawTextMix(86, 0, zh ? "专注时长" : "FOCUS MIN", true);
    LoneTrailKit::drawWormDots(gfx, 248, 6, 2, static_cast<int>(wormWizFrom_), 0, wizWormP, 12, 1, 3, true, true);
    const uint8_t w0 = static_cast<uint8_t>('0' + wiz1Cur_[0]);
    const uint8_t w1 = static_cast<uint8_t>('0' + wiz1Cur_[1]);
    const int dw0 = LoneTrailKit::measureOflChar(RH_M40, static_cast<char>(w0));
    const int dw1 = LoneTrailKit::measureOflChar(RH_M40, static_cast<char>(w1));
    const int numW = dw0 + dw1;
    const int arrowW = gfx.measureTextWidth("<", 1);
    const int minW = gfx.measureTextWidth("MIN", 1);
    const int total = arrowW + 12 + numW + 8 + minW + 8 + arrowW;
    int gx = (GfxCanvas::W - total) / 2;
    // FW-27: RL-05A strictly separate RH_M40 (y=10..38) / ruler (y=42..48) / footer (y=52..61) -> 3px gaps, 0 overlap!
    gfx.drawText(gx, 22, "<", 1, true);
    const int nx = gx + arrowW + 12;
    auto wiz1Prog = [&](int idx) -> float {
        if (wiz1StartMs_[idx] == 0) return 1.0f;
        const int32_t el = static_cast<int32_t>(nowMs - wiz1StartMs_[idx]);
        if (el <= 0) return 0.0f;
        if (el >= 225) return 1.0f;
        return static_cast<float>(el) / 225.0f;
    };
    LoneTrailKit::drawOflDigitTelemetryRoll(gfx, RH_M40, static_cast<char>('0' + wiz1Old_[0]), static_cast<char>(w0),
                                            wiz1Prog(0), nx, 10, wiz1Dir_, true, true);
    LoneTrailKit::drawOflDigitTelemetryRoll(gfx, RH_M40, static_cast<char>('0' + wiz1Old_[1]), static_cast<char>(w1),
                                            wiz1Prog(1), nx + dw0, 10, wiz1Dir_, true, true);
    gfx.drawText(nx + numW + 8, 22, "MIN", 1, true);
    gfx.drawText(nx + numW + 8 + minW + 8, 22, ">", 1, true);
    {
        const int32_t rt = static_cast<int32_t>(nowMs - wiz1RulerStartMs_);
        if (!wiz1RulerPrimed_ || rt >= 120) wiz1RulerPos_ = wiz1RulerTo_;
        else if (rt > 0) {
            const float p = static_cast<float>(rt) / 120.0f, q = 1.0f - p;
            wiz1RulerPos_ = wiz1RulerFrom_ + (wiz1RulerTo_ - wiz1RulerFrom_) * (1.0f - q * q * q);
        }
    }
    LoneTrailKit::drawRhineTickRulerSmooth(gfx, 24, 228, 48, 15, wiz1RulerPos_, 3, 6);
    const char* f1Txt = zh ? "SW2 返回 · 左/右 调 · OK 下一步" : "SW2 BACK / L-R ADJUST / OK NEXT";
    const int f1W = gfx.measureTextMix(f1Txt);
    gfx.drawTextMixClipped((GfxCanvas::W - f1W) / 2, 52, 245, f1Txt, true);
    return;
}

    if (uiState_ == UiState::WIZARD_2) {
        // RL-05B SETUP 02/02; top gap rows10..12 fully black (verified in host selfcheck)
        if (wormWizPrev_ == 255) {
            wormWizPrev_ = 1; wormWizFrom_ = 1; wormWizStartMs_ = 0;
        } else if (wormWizPrev_ != 1) {
            wormWizFrom_ = wormWizPrev_; wormWizPrev_ = 1; wormWizStartMs_ = nowMs;
        }
        const float wizWormP = (wormWizStartMs_ != 0)
            ? ((nowMs - wormWizStartMs_ >= 260UL) ? 1.0f : static_cast<float>(nowMs - wormWizStartMs_) / 260.0f)
            : 1.0f;
        gfx.drawText(4, 3, "SETUP 02 / 02", 1, true);
        gfx.drawTextMix(86, 0, zh ? "休息与轮次" : "BREAK & CYCLES", true);
        LoneTrailKit::drawWormDots(gfx, 248, 6, 2, static_cast<int>(wormWizFrom_), 1, wizWormP, 12, 1, 3, true, true);
    const char* eyebrows[3] = {"SHORT", "LONG", "CYCLE"};
    const char* labelsCn[3] = {"短休息", "长休息", "大循环"};
    const char* labelsEn[3] = {"BREAK", "REST", "CYCLES"};
    if (!wiz2RollPrimed_) primeRhineWiz2(cfg, nowMs);
    const uint8_t wvals[3] = {cfg.pomoShortMin, cfg.pomoLongMin, cfg.pomoRounds};
    for (int i = 0; i < 3; ++i) {
        const int x0 = 4 + i * 82;
        const int cw = 76;
        const bool sel = (i == static_cast<int>(wiz2Sub_));
        // FW-27: RL-05B eyebrow y=12..18, divider y=20, box y=23..45 (23px tall -> 2px top/bot pad around RH_M28 asc=19)
        const int ew = gfx.measureTextWidth(eyebrows[i], 1);
        gfx.drawText(x0 + (cw - ew) / 2, 12, eyebrows[i], 1, true);
        gfx.drawHLine(x0, 20, cw, true);
        if (sel) gfx.fillRect(x0, 23, cw, 23, true);
        else gfx.drawRect(x0, 23, cw, 23, true);
        // FW-22: per-digit telemetry roll with direction wiz2Dir_[i], inverted when selected.
        const int nDigits = (i < 2) ? 2 : 1;
        char curCh[2] = {'0', '0'};
        char oldCh[2] = {'0', '0'};
        int adv[2] = {0, 0};
        if (nDigits == 2) {
            curCh[0] = static_cast<char>('0' + wiz2Cur_[i][0]);
            curCh[1] = static_cast<char>('0' + wiz2Cur_[i][1]);
            oldCh[0] = static_cast<char>('0' + wiz2Old_[i][0]);
            oldCh[1] = static_cast<char>('0' + wiz2Old_[i][1]);
            adv[0] = LoneTrailKit::measureOflChar(RH_M28, curCh[0]);
            adv[1] = LoneTrailKit::measureOflChar(RH_M28, curCh[1]);
        } else {
            curCh[0] = static_cast<char>('0' + (wvals[i] % 10));
            oldCh[0] = static_cast<char>('0' + wiz2Old_[i][0]);
            adv[0] = LoneTrailKit::measureOflChar(RH_M28, curCh[0]);
        }
        const char suffix = (i < 2) ? 'M' : 'R';
        const int suffAdv = LoneTrailKit::measureOflChar(RH_M28, suffix);
        const int vw = adv[0] + (nDigits == 2 ? adv[1] : 0) + suffAdv;
        const int vx = x0 + (cw - vw) / 2;
        int dx = vx;
        for (int k = 0; k < nDigits; ++k) {
            float pr = 1.0f;
            if (wiz2StartMs_[i][k] != 0) {
                const int32_t el = static_cast<int32_t>(nowMs - wiz2StartMs_[i][k]);
                pr = (el <= 0) ? 0.0f : ((el >= 225) ? 1.0f : static_cast<float>(el) / 225.0f);
            }
            LoneTrailKit::drawOflDigitTelemetryRoll(gfx, RH_M28, oldCh[k], curCh[k], pr, dx, 25,
                                                    wiz2Dir_[i], !sel, false);
            dx += adv[k];
        }
        LoneTrailKit::drawOflText(gfx, RH_M28, (i < 2) ? "M" : "R", dx, 25, !sel);
        // Guard row46..48 strictly pure black (3px gap between card bottom y=45 and labels y=49..58)
        gfx.fillRect(x0, 46, cw, 2, false);
        const char* lab = zh ? labelsCn[i] : labelsEn[i];
            if (zh) {
                const int lw = gfx.measureTextMix(lab);
                gfx.drawTextMix(x0 + (cw - lw) / 2, 49, lab, true);
            } else {
                const int lw = gfx.measureTextWidth(lab, 1);
                gfx.drawText(x0 + (cw - lw) / 2, 51, lab, 1, true);
            }
        }
        return;
    }

// ---------------- RUNNING RL-04 Rhine vertical round console ----------------
    // FW-22: real roundIdx_/cfg.pomoRounds + rolling round digits + real round squares.
    updateRollingDigits(nowMs);
    const uint8_t maxRounds = clampU8(cfg.pomoRounds, 2, 6);
    const uint8_t roundCur = clampU8(roundIdx_, 1, maxRounds);
    char roundMaxBuf[8];
    snprintf(roundMaxBuf, sizeof(roundMaxBuf), "/%02u", static_cast<unsigned>(maxRounds));
    if (!rhineRoundPrimed_) {
        rhineRoundPrimed_ = true;
        rhineRoundLastSeen_ = roundIdx_;
        rhineRoundCur_[0] = rhineRoundOld_[0] = static_cast<uint8_t>(roundCur / 10);
        rhineRoundCur_[1] = rhineRoundOld_[1] = static_cast<uint8_t>(roundCur % 10);
        rhineRoundStartMs_[0] = rhineRoundStartMs_[1] = 0;
    } else if (roundIdx_ != rhineRoundLastSeen_) {
        rhineRoundLastSeen_ = roundIdx_;
        const uint32_t base = (morphStartMs_ != 0 && morphStartMs_ <= nowMs && (nowMs - morphStartMs_) < 1000UL)
                              ? morphStartMs_ : nowMs;
        const uint8_t nd[2] = {static_cast<uint8_t>(roundCur / 10), static_cast<uint8_t>(roundCur % 10)};
        int cascade = 0;
        for (int i = 1; i >= 0; --i) {
            if (nd[i] != rhineRoundCur_[i]) {
                rhineRoundOld_[i] = rhineRoundCur_[i];
                rhineRoundCur_[i] = nd[i];
                rhineRoundStartMs_[i] = base + static_cast<uint32_t>(cascade) * 25UL;
                ++cascade;
            }
        }
    }
    // #FW-29 / #FW-36 Direction A5: Swiss Brutalist Split Pomodoro console (4-level gray!)
    const bool g4 = gfx.grayEnabled();
    const char* phaseLbl = (phase_ == Phase::FOCUS) ? "FOCUS" : "BREAK";
    LoneTrailKit::drawSwissPosterRail(gfx, 0, 0, 66, 63, "05", phaseLbl, !g4);
    if (g4) gfx.drawDiagHatch45Gray(0, 0, 66, 5, 6, 2, GfxCanvas::GRAY_1);
    gfx.fillRect(4, 44, 58, 14, false);
    char roundBadge[12];
    snprintf(roundBadge, sizeof(roundBadge), "R%u/%u", static_cast<unsigned>(roundCur), static_cast<unsigned>(maxRounds));
    const int rbW = gfx.measureTextWidth(roundBadge, 1);
    gfx.drawText(4 + (58 - rbW) / 2, 48, roundBadge, 1, true);

    // Header badge + Worm liquid round dots
    const char* stateTag = paused_ ? "PAUSED" : "RUNNING";
    LoneTrailKit::drawInvertedBadge(gfx, 73, 2, 52, 9, stateTag, nullptr, true);
    const int rndCount = constrain(static_cast<int>(maxRounds), 2, 6);
    const uint8_t curRndIdx = static_cast<uint8_t>(constrain(static_cast<int>(roundCur) - 1, 0, rndCount - 1));
    if (wormRndPrev_ == 255 || wormRndPrev_ >= rndCount) {
        wormRndPrev_ = curRndIdx;
        wormRndFrom_ = curRndIdx;
        wormRndStartMs_ = 0;
    } else if (curRndIdx != wormRndPrev_) {
        wormRndFrom_ = wormRndPrev_;
        wormRndPrev_ = curRndIdx;
        wormRndStartMs_ = nowMs;
    }
    const float rndWormP = (wormRndStartMs_ != 0)
        ? ((nowMs - wormRndStartMs_ >= 260UL) ? 1.0f : static_cast<float>(nowMs - wormRndStartMs_) / 260.0f)
        : 1.0f;
    LoneTrailKit::drawWormDots(gfx, 248, 6, rndCount, static_cast<int>(wormRndFrom_), static_cast<int>(curRndIdx),
                               rndWormP, 9, 1, 3, true, true);

    // FW-22: MM:SS per-digit roll dir=-1 (up-over-down) with 25ms right-to-left cascade.
    auto mssProg = [&](int idx) -> float {
        const uint32_t st = dStartMs_[idx];
        if (st == 0) return 1.0f;
        int delay = 0;
        for (int j = idx + 1; j < 4; ++j) {
            if (dStartMs_[j] == st && dOld_[j] != dCur_[j]) delay += 25;
        }
        const int32_t el = static_cast<int32_t>(nowMs - st) - delay;
        if (el <= 0) return 0.0f;
        if (el >= 225) return 1.0f;
        return static_cast<float>(el) / 225.0f;
    };
    {
        const int cw0 = LoneTrailKit::measureOflChar(RH_M40, static_cast<char>('0' + dCur_[0]));
        const int cw1 = LoneTrailKit::measureOflChar(RH_M40, static_cast<char>('0' + dCur_[1]));
        const int cw2 = LoneTrailKit::measureOflChar(RH_M40, static_cast<char>('0' + dCur_[2]));
        const int cw3 = LoneTrailKit::measureOflChar(RH_M40, static_cast<char>('0' + dCur_[3]));
        const int cwColon = LoneTrailKit::measureOflChar(RH_M40, ':');
        int dx = 73;
        LoneTrailKit::drawOflDigitTelemetryRoll(gfx, RH_M40, static_cast<char>('0' + dOld_[0]),
                                                static_cast<char>('0' + dCur_[0]), mssProg(0), dx, 13, -1, true, true); dx += cw0;
        LoneTrailKit::drawOflDigitTelemetryRoll(gfx, RH_M40, static_cast<char>('0' + dOld_[1]),
                                                static_cast<char>('0' + dCur_[1]), mssProg(1), dx, 13, -1, true, true); dx += cw1;
        LoneTrailKit::drawOflText(gfx, RH_M40, ":", dx, 13, true); dx += cwColon;
        LoneTrailKit::drawOflDigitTelemetryRoll(gfx, RH_M40, static_cast<char>('0' + dOld_[2]),
                                                static_cast<char>('0' + dCur_[2]), mssProg(2), dx, 13, -1, true, true); dx += cw2;
        LoneTrailKit::drawOflDigitTelemetryRoll(gfx, RH_M40, static_cast<char>('0' + dOld_[3]),
                                                static_cast<char>('0' + dCur_[3]), mssProg(3), dx, 13, -1, true, true); dx += cw3;
    }

    // Swiss progress bar + real daily stats / action hint
    const float totalFrac = (totalSec_ > 0) ? constrain(static_cast<float>(elapsed) / static_cast<float>(totalSec_), 0.0f, 1.0f) : 0.0f;
    LoneTrailKit::drawSwissProgressBar(gfx, 73, 45, 174, 5, totalFrac, true);
    char usedBuf[12];
    mmss(elapsed, usedBuf, sizeof(usedBuf));
    char footBuf[72];
    if (zh) snprintf(footBuf, sizeof(footBuf), "今日%uM %u轮  OK:%s",
                     static_cast<unsigned>(snap.todayPomoMin), static_cast<unsigned>(snap.todayPomoRounds),
                     paused_ ? "继续" : "暂停");
    else snprintf(footBuf, sizeof(footBuf), "TODAY %uM %uR  OK:%s",
                  static_cast<unsigned>(snap.todayPomoMin), static_cast<unsigned>(snap.todayPomoRounds),
                  paused_ ? "GO" : "PAUSE");
    if (g4) gfx.drawTextMixClippedGray(73, 52, 176, footBuf, GfxCanvas::GRAY_2);
    else    gfx.drawTextMixClipped(73, 52, 176, footBuf, true);
}
void AppPomodoro::render(GfxCanvas& gfx, const SensorSnapshot& snap, const DeviceSettings& cfg, uint32_t nowMs) {
    if (cfg.uiTheme == 1) { renderLoneTrail(gfx, snap, cfg, nowMs); return; }
    float dt = static_cast<float>(nowMs - lastRenderMs_) * 0.001f;
    lastRenderMs_ = nowMs;
    if (dt <= 0.0f || dt > 0.08f) dt = 0.03f;

    if (flipAnim_ > 0.0f) {
        flipAnim_ += dt * 3.1f;
        if (flipAnim_ >= 1.0f) flipAnim_ = 0.0f;
    }

    // V4.0: IMU removed -> no tilt / shake input; the sand pendulum settles calmly.
    const float targetTilt = 0.0f;
    (void)snap;
    const float acc = (targetTilt - sandAngle_) * 38.0f - sandVel_ * 4.8f;
    sandVel_ += acc * dt;
    sandAngle_ = clampf(sandAngle_ + sandVel_ * dt, -0.78f, 0.78f);
    shakeEnergy_ = fmaxf(0.0f, shakeEnergy_ - dt * 1.8f) + fminf(0.35f, fabsf(sandVel_) * 0.06f);
    for (int i = 0; i < 12; ++i) {
        grainU_[i] += (sinf(sandAngle_) * 0.8f + ((i & 1) ? 0.25f : -0.25f) * shakeEnergy_) * dt;
        if (grainU_[i] > 0.5f) grainU_[i] = -0.5f;
        if (grainU_[i] < -0.5f) grainU_[i] = 0.5f;
        grainV_[i] += dt * (0.6f + shakeEnergy_ * 0.9f);
        if (grainV_[i] >= 1.0f) grainV_[i] -= 1.0f;
    }

    if (uiState_ == UiState::PRESET_DECK) {
        renderPresetDeck(gfx, cfg, dt);
    } else if (uiState_ == UiState::WIZARD_1 || uiState_ == UiState::WIZARD_2) {
        renderWizard(gfx, cfg, nowMs);
    } else {
        updateRollingDigits(nowMs);
        renderMainTimer(gfx, snap, cfg, nowMs);
    }
}

// ============================================================================
// V3.8.30-R2: spatial ignition zones for the focus timer.
//   PRESET_DECK: 5 tabs sputter left->right, then the card body, hint capsule last.
//   WIZARD:      step title -> rolling digits / option cards -> unit -> legend tail.
//   RUNNING:     phase label -> hourglass chambers bottom-up -> MM:SS digits ->
//                footer/chevrons/next-phase card as the stubborn tail.
// ============================================================================
uint8_t AppPomodoro::getWakeZones(const SensorSnapshot&, const DeviceSettings& cfg,
                                  WakeZone* out, uint8_t maxZones) const {
    if (!out || maxZones == 0) return 0;

    uint8_t n = 0;
    auto put = [&](uint16_t x, uint8_t y, uint16_t w, uint8_t h, uint8_t s, uint8_t l, uint8_t f) {
        if (n >= maxZones) return;
        WakeZone z;
        z.x = x; z.y = y; z.w = w; z.h = h;
        z.startPct = s; z.lockPct = l; z.flags = f; z.group = 0;
        out[n++] = z;
    };

    if (cfg.uiTheme == 1) {
        if (uiState_ == UiState::PRESET_DECK) {
            put(3, 2, 40, 11, 5, 24, WZ_FAST);
            for (uint8_t i = 0; i < 5; ++i) {
                const TabGeom& t = PRESET_TABS[i];
                put(static_cast<uint16_t>(t.x), 2, static_cast<uint16_t>(t.w), 11, 8, 32, 0);
            }
            put(4, 15, 245, 35, 20, 62, 0);
            put(4, 51, 150, 11, 68, 86, WZ_NO_JITTER);
            put(196, 51, 53, 11, 86, 98, WZ_STUBBORN | WZ_NO_JITTER);
            return n;
        }
        if (uiState_ == UiState::WIZARD_1) {
            put(4, 1, 72, 12, 5, 26, WZ_FAST);
            put(80, 2, 138, 10, 10, 34, 0);
            put(222, 2, 26, 10, 12, 36, 0);
            put(8, 25, 22, 16, 18, 46, 0);
            put(86, 18, 36, 28, 22, 52, 0);
            put(132, 25, 34, 16, 26, 56, 0);
            put(222, 25, 22, 16, 30, 60, 0);
            put(7, 48, 236, 5, 52, 78, WZ_NO_JITTER);
            put(24, 53, 205, 10, 80, 100, WZ_STUBBORN);
            return n;
        }
        if (uiState_ == UiState::WIZARD_2) {
            put(4, 1, 72, 12, 5, 26, WZ_FAST);
            put(80, 2, 138, 10, 10, 34, 0);
            put(222, 2, 26, 10, 12, 36, 0);
            for (uint8_t i = 0; i < 3; ++i) put(static_cast<uint16_t>(4 + i * 83), 17, 78, 31,
                static_cast<uint8_t>(16 + i * 10), static_cast<uint8_t>(44 + i * 12), 0);
            put(24, 53, 205, 10, 78, 100, WZ_STUBBORN);
            return n;
        }
        // RUNNING LT3-04 Apollo launch console
        put(4, 4, 39, 54, 6, 28, WZ_FAST);
        put(48, 1, 48, 12, 10, 32, WZ_FAST);
        put(96, 2, 138, 10, 14, 38, 0);
        put(222, 2, 28, 10, 16, 40, WZ_NO_JITTER);
        put(48, 17, 202, 28, 20, 54, 0);
        put(48, 47, 176, 4, 56, 80, WZ_NO_JITTER);
        put(232, 44, 12, 9, 60, 84, 0);
        put(40, 53, 213, 10, 76, 100, WZ_STUBBORN);
        return n;
    }
    if (uiState_ == UiState::PRESET_DECK) {
        for (uint8_t i = 0; i < 5; ++i) {
            const TabGeom& t = PRESET_TABS[i];
            const uint8_t s = static_cast<uint8_t>(6 + i * 6);
            put(t.x, 2, t.w, 11, s, static_cast<uint8_t>(s + 24), 0);
        }
        put(3, 15, 250, 16, 34, 60, 0);            // card frame + title/rule
        put(3, 31, 250, 17, 46, 74, 0);            // separator + parameter lines 1/2
        put(198, 47, 54, 14, 68, 100, WZ_STUBBORN);// bottom-right hint capsule (198+54=252 <=253)
        return n;
    }

    if (uiState_ == UiState::WIZARD_1) {
        put(4, 1, 226, 12, 6, 30, 0);              // step pill + title + 2 step dots
        put(4, 23, 16, 14, 20, 48, 0);             // < direction capsule
        put(84, 17, 84, 28, 14, 54, 0);            // hero minutes + MIN pill
        put(233, 23, 16, 14, 24, 52, 0);           // > direction capsule
        put(8, 45, 240, 6, 58, 80, 0);             // linear progress lane
        put(48, 50, 156, 12, 82, 100, WZ_STUBBORN); // key legend tail
        return n;
    }
    if (uiState_ == UiState::WIZARD_2) {
        put(4, 1, 226, 12, 6, 30, 0);              // step pill + title + 2 step dots
        for (uint8_t i = 0; i < 3; ++i) {
            const uint8_t s = static_cast<uint8_t>(12 + i * 9);
            put(static_cast<uint16_t>(4 + i * 83), 16, 78, 31, s,
                static_cast<uint8_t>(s + 30), 0);
        }
        put(48, 50, 156, 12, 82, 100, WZ_STUBBORN); // key legend tail
        return n;
    }

    // RUNNING (#UI-05 frame 11: status pill, round text, 36px digits, footer, Ø46 ring)
    put(4, 1, 76, 12, 5, 26, WZ_FAST);
    put(84, 1, 86, 12, 12, 36, 0);
    // 32px hero digit boxes (x=8, digit advance scales with h=32), rows 16..47
    put(8, 16, 18, 32, 18, 44, 0);
    put(31, 16, 18, 32, 24, 52, 0);
    put(54, 21, 9, 22, 28, 58, WZ_NO_JITTER);
    put(67, 16, 18, 32, 32, 64, 0);
    put(89, 16, 18, 32, 38, 70, 0);
    put(6, 51, 108, 10, 62, 84, 0);
    put(120, 51, 52, 10, 68, 90, 0);
    put(176, 5, 52, 52, 74, 100, WZ_STUBBORN);    // Ø46 ring + centre glyph + total
    return n;
}
