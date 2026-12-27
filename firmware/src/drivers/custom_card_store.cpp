#include "drivers/custom_card_store.h"
#include <LittleFS.h>
#include <string.h>

namespace {
constexpr const char* kCardPath = "/data/cards.dat";
constexpr uint32_t kMagic = 0x43443034UL; // "CD04"
constexpr uint16_t kVersion = 1;

struct CardBlob {
    uint32_t magic;
    uint16_t version;
    CustomCardSlot slots[CustomCardStore::SLOTS];
};

CustomCardStore gCardStore;
} // namespace

CustomCardStore& customCardStore() { return gCardStore; }

void CustomCardStore::copyField(char* dst, uint32_t cap, const char* src) {
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    strncpy(dst, src, cap - 1);
    dst[cap - 1] = '\0';
    // UTF-8-safe tail: never leave an incomplete multibyte sequence
    size_t n = strlen(dst);
    if (n == 0) return;
    size_t cont = 0;
    while (n > 0 && (static_cast<uint8_t>(dst[n - 1]) & 0xC0u) == 0x80u) { n--; cont++; }
    if (n == 0) { dst[0] = '\0'; return; }
    const uint8_t lead = static_cast<uint8_t>(dst[n - 1]);
    if (lead < 0x80u) { if (cont > 0) dst[n] = '\0'; return; }
    size_t exp = ((lead & 0xE0u) == 0xC0u) ? 2 : (((lead & 0xF0u) == 0xE0u) ? 3 : (((lead & 0xF8u) == 0xF0u) ? 4 : 0));
    if (exp == 0 || (cont + 1u) < exp) dst[n - 1] = '\0';
    else if ((cont + 1u) > exp) dst[n - 1 + exp] = '\0';
}

void CustomCardStore::begin() {
    if (loaded_) return;
    loaded_ = true;
    if (!load()) {
        // 2 built-in example cards + 2 empty slots for empty-board preview
        memset(slots_, 0, sizeof(slots_));
        copyField(slots_[0].title, sizeof(slots_[0].title), "宿舍电费");
        copyField(slots_[0].value, sizeof(slots_[0].value), "12.8 元");
        copyField(slots_[0].sub, sizeof(slots_[0].sub), "约 4.2 天");
        copyField(slots_[0].badge, sizeof(slots_[0].badge), "谷电");
        slots_[0].used = true;
        copyField(slots_[1].title, sizeof(slots_[1].title), "B站粉丝");
        copyField(slots_[1].value, sizeof(slots_[1].value), "1,284");
        copyField(slots_[1].sub, sizeof(slots_[1].sub), "+37 今日");
        copyField(slots_[1].badge, sizeof(slots_[1].badge), "UP");
        slots_[1].used = true;
        copyField(slots_[2].title, sizeof(slots_[2].title), "自定义 3");
        copyField(slots_[2].value, sizeof(slots_[2].value), "--");
        copyField(slots_[2].sub, sizeof(slots_[2].sub), "等待推送");
        copyField(slots_[3].title, sizeof(slots_[3].title), "自定义 4");
        copyField(slots_[3].value, sizeof(slots_[3].value), "--");
        copyField(slots_[3].sub, sizeof(slots_[3].sub), "等待推送");
        save();
    }
}

bool CustomCardStore::load() {
    if (!LittleFS.exists(kCardPath)) return false;
    File f = LittleFS.open(kCardPath, "r");
    if (!f) return false;
    CardBlob blob{};
    const size_t got = f.read(reinterpret_cast<uint8_t*>(&blob), sizeof(blob));
    f.close();
    if (got != sizeof(blob) || blob.magic != kMagic || blob.version != kVersion) return false;
    memcpy(slots_, blob.slots, sizeof(slots_));
    for (uint8_t i = 0; i < SLOTS; ++i) {
        slots_[i].title[sizeof(slots_[i].title) - 1] = '\0';
        slots_[i].value[sizeof(slots_[i].value) - 1] = '\0';
        slots_[i].sub[sizeof(slots_[i].sub) - 1] = '\0';
        slots_[i].badge[sizeof(slots_[i].badge) - 1] = '\0';
    }
    return true;
}

bool CustomCardStore::save() const {
    CardBlob blob{};
    blob.magic = kMagic;
    blob.version = kVersion;
    memcpy(blob.slots, slots_, sizeof(slots_));
    File f = LittleFS.open(kCardPath, "w");
    if (!f) return false;
    const size_t put = f.write(reinterpret_cast<const uint8_t*>(&blob), sizeof(blob));
    f.close();
    return put == sizeof(blob);
}

const CustomCardSlot& CustomCardStore::slot(uint8_t i) const {
    if (i >= SLOTS) i = 0;
    return slots_[i];
}

bool CustomCardStore::setCardSlot(uint8_t i, const char* title, const char* value,
                                  const char* sub, const char* badge) {
    if (i >= SLOTS) return false;
    CustomCardSlot& s = slots_[i];
    copyField(s.title, sizeof(s.title), title);
    copyField(s.value, sizeof(s.value), value);
    copyField(s.sub, sizeof(s.sub), sub);
    copyField(s.badge, sizeof(s.badge), badge);
    s.used = true;
    return save();
}
