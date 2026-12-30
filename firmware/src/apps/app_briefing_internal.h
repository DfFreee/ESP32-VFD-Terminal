#pragma once
#include <stdint.h>
#include "apps/app_briefing.h"

namespace briefing_internal {
extern const char* const BRIEF_WK1_CN[7];
extern const char* const BRIEF_WK2_EN[7];
const char* briefWmoCn(uint8_t code);
const char* briefWmoEn(uint8_t code);
uint8_t briefBft(float kmh);
}
