#pragma once
#include <Arduino.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#if defined(ESP32)
#include <esp_partition.h>
#include <esp_ota_ops.h>
#include <esp_app_format.h>
#endif

// ============================================================================
// #V12-B: ota_1 (4MB) Offline Standalone Plugin Slot Manager
//   - Partition table verified from partitions_16mb.csv:
//       app0 (ota_0): 0x10000,  0x400000 (4 MB)
//       app1 (ota_1): 0x410000, 0x400000 (4 MB)
//   - Safety Layer 1: launch() strictly checks 0xE9 image magic + valid
//     esp_app_desc_t magic before esp_ota_set_boot_partition(ota1).
//   - Upload NEVER modifies otadata/boot partition -> mid-upload power loss
//     leaves app0 bootable 100% untouched!
// ============================================================================
class PluginSlotManager {
public:
    struct SlotInfo {
        bool found = false;
        bool installed = false;
        uint32_t offset = 0;
        uint32_t maxBytes = 0;
        char name[36]{};
        char version[36]{};
        char compileDate[24]{};
        char idfVer[24]{};
    };

    SlotInfo inspect() const {
        if (cacheValid_) return cachedInfo_;
        SlotInfo info{};
#if defined(ESP32)
        const esp_partition_t* p = esp_partition_find_first(
            ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);
        if (!p) {
            cachedInfo_ = info;
            cacheValid_ = true;
            return info;
        }
        info.found = true;
        info.offset = p->address;
        info.maxBytes = p->size;

        uint8_t magic = 0;
        if (esp_partition_read(p, 0, &magic, 1) != ESP_OK || magic != 0xE9u) {
            cachedInfo_ = info;
            cacheValid_ = true;
            return info;
        }
        esp_app_desc_t desc{};
        if (esp_ota_get_partition_description(p, &desc) != ESP_OK) {
            cachedInfo_ = info;
            cacheValid_ = true;
            return info;
        }
        if (desc.magic_word != ESP_APP_DESC_MAGIC_WORD) {
            cachedInfo_ = info;
            cacheValid_ = true;
            return info;
        }
        info.installed = true;
        snprintf(info.name, sizeof(info.name), "%.31s", desc.project_name);
        snprintf(info.version, sizeof(info.version), "%.31s", desc.version);
        snprintf(info.compileDate, sizeof(info.compileDate), "%.15s", desc.date);
        snprintf(info.idfVer, sizeof(info.idfVer), "%.23s", desc.idf_ver);
#endif
        cachedInfo_ = info;
        cacheValid_ = true;
        return info;
    }

    void invalidateCache() { cacheValid_ = false; }

    size_t formatJson(char* out, size_t cap) const {
        if (!out || cap < 64) return 0;
        const SlotInfo info = inspect();
        return static_cast<size_t>(snprintf(
            out, cap,
            "{\"found\":%s,\"installed\":%s,\"offset\":\"0x%lX\",\"maxBytes\":%lu,"
            "\"name\":\"%s\",\"version\":\"%s\",\"compileDate\":\"%s\",\"idfVer\":\"%s\"}",
            info.found ? "true" : "false",
            info.installed ? "true" : "false",
            static_cast<unsigned long>(info.offset),
            static_cast<unsigned long>(info.maxBytes),
            info.name, info.version, info.compileDate, info.idfVer));
    }

    bool prepareLaunch(SlotInfo* outInfo = nullptr) const {
        const SlotInfo info = inspect();
        if (!info.found || !info.installed) return false;
#if defined(ESP32)
        const esp_partition_t* p = esp_partition_find_first(
            ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);
        if (!p) return false;
        if (esp_ota_set_boot_partition(p) != ESP_OK) return false;
        if (outInfo) *outInfo = info;
        return true;
#else
        (void)outInfo;
        return false;
#endif
    }

    bool eraseSlot() {
#if defined(ESP32)
        abortUpload();
        const esp_partition_t* p = esp_partition_find_first(
            ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);
        if (!p || p->size < 65536u) return false;
        // Erase first 64 KB (image header + esp_app_desc_t) -> instant, WDT-safe, inspect().installed == false
        const bool ok = (esp_partition_erase_range(p, 0, 65536u) == ESP_OK);
        cacheValid_ = false;
        return ok;
#else
        return false;
#endif
    }

    // ---- Streaming OTA upload into ota_1 (never calls esp_ota_set_boot_partition!) ----
    bool beginUpload() {
#if defined(ESP32)
        abortUpload();
        const esp_partition_t* p = esp_partition_find_first(
            ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);
        if (!p) {
            uploadErr_ = "no_ota1_partition";
            return false;
        }
        uploadPart_ = p;
        uploadStarted_ = false;
        uploadBytes_ = 0;
        uploadOk_ = true;
        uploadTouched_ = true;
        uploadErr_ = "";
        return true;
#else
        uploadErr_ = "unsupported_host";
        return false;
#endif
    }

    bool writeChunk(const uint8_t* data, size_t len) {
#if defined(ESP32)
        if (!uploadOk_ || !uploadPart_ || !data || len == 0) return uploadOk_;
        if (!uploadStarted_) {
            if (data[0] != 0xE9u) {
                uploadOk_ = false;
                uploadErr_ = "invalid_esp32_magic";
                return false;
            }
            if (esp_ota_begin(uploadPart_, OTA_WITH_SEQUENTIAL_WRITES, &uploadHandle_) != ESP_OK) {
                uploadOk_ = false;
                uploadErr_ = "ota_begin_failed";
                return false;
            }
            uploadStarted_ = true;
        }
        if (uploadBytes_ + len > uploadPart_->size) {
            uploadOk_ = false;
            uploadErr_ = "exceeds_4mb_slot";
            abortUpload();
            return false;
        }
        if (esp_ota_write(uploadHandle_, data, len) != ESP_OK) {
            uploadOk_ = false;
            uploadErr_ = "ota_write_failed";
            abortUpload();
            return false;
        }
        uploadBytes_ += len;
        return true;
#else
        (void)data; (void)len;
        return false;
#endif
    }

    bool finishUpload() {
#if defined(ESP32)
        if (!uploadOk_ || !uploadStarted_ || uploadBytes_ == 0) {
            uploadOk_ = false;
            abortUpload();
            if (!uploadErr_ || uploadErr_[0] == '\0') uploadErr_ = "empty_upload";
            cacheValid_ = false;
            return false;
        }
        const esp_err_t err = esp_ota_end(uploadHandle_);
        uploadStarted_ = false;
        uploadHandle_ = 0;
        uploadPart_ = nullptr;
        cacheValid_ = false;
        if (err != ESP_OK) {
            uploadOk_ = false;
            uploadErr_ = "ota_end_failed";
            return false;
        }
        if (!inspect().installed) {
            uploadOk_ = false;
            uploadErr_ = "invalid_app_desc";
            return false;
        }
        uploadOk_ = true;
        return true;
#else
        uploadOk_ = false;
        uploadErr_ = "unsupported_host";
        return false;
#endif
    }

    void abortUpload() {
#if defined(ESP32)
        if (uploadStarted_) {
            esp_ota_abort(uploadHandle_);
            uploadStarted_ = false;
            uploadHandle_ = 0;
        }
        uploadPart_ = nullptr;
        cacheValid_ = false;
#endif
        uploadOk_ = false;
        if (!uploadErr_ || uploadErr_[0] == '\0') uploadErr_ = "upload_aborted";
    }

    void resetUploadStatus() {
        uploadOk_ = false;
        uploadTouched_ = false;
        uploadBytes_ = 0;
        uploadErr_ = "";
    }

    bool uploadOk() const { return uploadOk_; }
    bool uploadTouched() const { return uploadTouched_; }
    size_t uploadBytes() const { return uploadBytes_; }
    const char* uploadErr() const { return uploadErr_; }

private:
#if defined(ESP32)
    const esp_partition_t* uploadPart_ = nullptr;
    esp_ota_handle_t uploadHandle_ = 0;
#endif
    mutable bool cacheValid_ = false;
    mutable SlotInfo cachedInfo_{};
    bool uploadStarted_ = false;
    bool uploadOk_ = false;
    bool uploadTouched_ = false;
    size_t uploadBytes_ = 0;
    const char* uploadErr_ = "";
};

inline PluginSlotManager& pluginSlot() {
    static PluginSlotManager inst;
    return inst;
}
