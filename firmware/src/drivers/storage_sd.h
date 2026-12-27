#pragma once
#include <Arduino.h>
#include <LittleFS.h>
#include <vector>
#include "app_config.h"

// ============================================================================
// V4.0 FW-01: Internal LittleFS storage layer (replaces legacy SPI3 SD NAND).
// Keeps the historical class/API name so the data store, caches, external font
// and statistics modules keep using the unified fs::FS& mount interface.
// The 7.875 MB data partition comes from partitions_16mb.csv ("spiffs").
// ============================================================================
class StorageSd {
public:
    bool begin(SensorSnapshot& snap);
    bool isMounted() const { return mounted_; }

    // Enumerate .vfdv video clips inside /video
    std::vector<String> listVideoFiles() const;

    fs::FS& fs() { return LittleFS; }

private:
    bool mounted_ = false;
};
