#pragma once
#include <Arduino.h>
#include <WebServer.h>
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include "net/web_portal.h"
#include "utils/psram_alloc.h"
#include "utils/text_utils.h"

class HTTPClient;

namespace portal_internal {

static constexpr uint32_t NTP_RESYNC_INTERVAL_MS = 2UL * 3600UL * 1000UL;

inline float safeJsonFloat(float v) {
    return isfinite(v) ? v : 0.0f;
}

void appendJsonEscaped(char* dst, size_t cap, size_t& pos, const char* s);
void appendJsonEscapedStr(String& dst, const char* s);
int hexValChar(char c);
void urlDecodeInPlace(const char* src, size_t srcLen, char* dst, size_t dstCap);
bool sanitizeQweatherHost(const String& raw, char* out, size_t outCap);
bool portalReqField(WebServer& srv, const char* key, String& out);
bool endsWithIgnoreCase(const char* s, const char* suffix);
bool readHttpBytesBounded(HTTPClient& http, uint8_t* dst, size_t maxBytes, size_t& outLen);
bool decodeHttpBody(const uint8_t* raw, size_t rawLen, String& outJson, size_t maxOut = 28672);

} // namespace portal_internal
