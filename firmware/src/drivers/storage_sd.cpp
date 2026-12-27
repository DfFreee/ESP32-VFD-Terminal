#include "drivers/storage_sd.h"
#include "board_pins.h"

bool StorageSd::begin(SensorSnapshot& snap) {
    // V4.0: internal 16MB flash LittleFS on the existing 7.875MB data partition.
    // No SPI3 / SD NAND hardware exists on the GP1247AI mainboard.
    if (LittleFS.begin(true)) {
        mounted_ = true;
    } else {
        mounted_ = false;
    }

    snap.sdMounted = mounted_;
    if (mounted_) {
        snap.sdTotalMB = static_cast<uint32_t>(LittleFS.totalBytes() / (1024ULL * 1024ULL));
        snap.sdUsedMB  = static_cast<uint32_t>(LittleFS.usedBytes() / (1024ULL * 1024ULL));
        if (!LittleFS.exists("/video"))  LittleFS.mkdir("/video");
        if (!LittleFS.exists("/config")) LittleFS.mkdir("/config");
        if (!LittleFS.exists("/data"))   LittleFS.mkdir("/data");
        if (!LittleFS.exists("/fonts"))  LittleFS.mkdir("/fonts");
    } else {
        snap.sdTotalMB = 0;
        snap.sdUsedMB  = 0;
    }
    return mounted_;
}

std::vector<String> StorageSd::listVideoFiles() const {
    std::vector<String> files;
    if (!mounted_) return files;

    File dir = LittleFS.open("/video");
    if (!dir || !dir.isDirectory()) return files;

    while (true) {
        File f = dir.openNextFile();
        if (!f) break;
        if (!f.isDirectory()) {
            String name = f.name();
            if (!name.startsWith("/")) {
                name = String("/video/") + name;
            }
            String lower = name;
            lower.toLowerCase();
            if (lower.endsWith(".vfdv")) {
                files.push_back(name);
            }
        }
        f.close();
    }
    dir.close();
    return files;
}
