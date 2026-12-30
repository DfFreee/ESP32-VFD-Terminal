#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

// Trim any incomplete trailing UTF-8 multi-byte sequence in-place so strings
// truncated by fixed byte caps never leave dangling lead/continuation bytes.
inline void trimUtf8Tail(char* s) {
    if (!s) return;
    size_t len = strlen(s);
    if (len == 0) return;
    size_t i = len;
    while (i > 0 && (static_cast<uint8_t>(s[i - 1]) & 0xC0u) == 0x80u) --i;
    if (i > 0) {
        const uint8_t lead = static_cast<uint8_t>(s[i - 1]);
        size_t need = 1;
        if ((lead & 0xE0u) == 0xC0u) need = 2;
        else if ((lead & 0xF0u) == 0xE0u) need = 3;
        else if ((lead & 0xF8u) == 0xF0u) need = 4;
        if (len - (i - 1) < need) s[i - 1] = '\0';
    }
}

// Howard Hinnant civil-from-days inverse: returns days relative to 1970-01-01.
inline int32_t civilToDays(int y, int m, int d) {
    y -= (m <= 2);
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153u * static_cast<unsigned>(m + (m > 2 ? -3 : 9)) + 2u) / 5u + static_cast<unsigned>(d) - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + static_cast<int>(doe) - 719468;
}
