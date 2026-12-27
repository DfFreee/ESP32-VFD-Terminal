#pragma once
#include <stdint.h>
#include <stdbool.h>

// ============================================================================
// FW-05 CustomCardStore — 4-slot crawler / custom info card store persisted in
// internal LittleFS ("/data/cards.dat"). Public setCardSlot(...) API is ready
// for FW-06 POST /api/card/<slot>. Zero heap; fixed-size binary blob.
// ============================================================================
struct CustomCardSlot {
    char title[28];
    char value[32];
    char sub[28];
    char badge[16];
    bool used;
};

class CustomCardStore {
public:
    static constexpr uint8_t SLOTS = 4;

    void begin();
    const CustomCardSlot& slot(uint8_t i) const;
    bool setCardSlot(uint8_t i, const char* title, const char* value,
                     const char* sub, const char* badge);
    bool save() const;

private:
    bool load();
    static void copyField(char* dst, uint32_t cap, const char* src);

    CustomCardSlot slots_[SLOTS]{};
    bool loaded_ = false;
};

CustomCardStore& customCardStore();
