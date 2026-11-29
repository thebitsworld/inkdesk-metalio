#include "updater.h"

#include "metalio_bsp.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <algorithm>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

#include <esp_app_desc.h>
#include <esp_log.h>
#include <esp_ota_ops.h>
#include <nvs.h>

#define TAG "Updater"

namespace updater {

namespace {

constexpr const char* kNamespace = "update";
constexpr size_t kChunk = 16 * 1024;

} // namespace

std::string RunningVersion() { return esp_app_get_description()->version; }

std::string BuildDate() {
    const esp_app_desc_t* d = esp_app_get_description();
    return std::string(d->date) + " " + d->time;
}

const char* CardFile() { return METALIO_SD_MOUNT "/inkdesk-update.bin"; }

bool CardFileSize(size_t* bytes) {
    struct stat st = {};
    if (stat(CardFile(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
    *bytes = static_cast<size_t>(st.st_size);
    return true;
}

bool BatteryOk(std::string* why) {
    const metalio_battery_t b = metalio_battery();
    if (b.charging) return true;
    if (b.level < 0) {
        *why = "Không đọc được pin: cắm sạc rồi thử lại.";
        return false;
    }
    if (b.level < 30) {
        *why = "Pin dưới 30%: cắm sạc rồi thử lại.";
        return false;
    }
    return true;
}

bool InstallFile(const std::string& path, const std::function<void(size_t, size_t)>& progress, std::string* error,
                 bool remove_after) {
    if (!BatteryOk(error)) return false;
    FILE* f = fopen(path.c_str(), "rb");
    if (f == nullptr) {
        *error = "Không mở được tệp cập nhật.";
        return false;
    }
    struct stat st = {};
    stat(path.c_str(), &st);
    const size_t total = static_cast<size_t>(st.st_size);
    const esp_partition_t* target = esp_ota_get_next_update_partition(nullptr);
    if (target == nullptr || total == 0 || total > target->size) {
        fclose(f);
        *error = total == 0 ? "Tệp cập nhật rỗng." : "Tệp lớn hơn chỗ chứa firmware.";
        return false;
    }
    std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[kChunk]);
    if (!buf) {
        fclose(f);
        *error = "Không đủ bộ nhớ.";
        return false;
    }
    // The first block says what the file is: an ESP image (0xE9).
    size_t n = fread(buf.get(), 1, kChunk, f);
    if (n < 64 || buf[0] != 0xE9) {
        fclose(f);
        *error = "Tệp không phải firmware.";
        return false;
    }
    esp_ota_handle_t ota = 0;
    esp_err_t err = esp_ota_begin(target, total, &ota);
    if (err != ESP_OK) {
        fclose(f);
        *error = std::string("Không chuẩn bị được vùng ghi (") + esp_err_to_name(err) + ").";
        return false;
    }
    ESP_LOGI(TAG, "writing %u bytes from %s to %s", static_cast<unsigned>(total), path.c_str(), target->label);
    size_t done = 0;
    while (n > 0) {
        err = esp_ota_write(ota, buf.get(), n);
        if (err != ESP_OK) break;
        done += n;
        if (progress) progress(done, total);
        n = fread(buf.get(), 1, kChunk, f);
    }
    fclose(f);
    if (err != ESP_OK || done != total) {
        esp_ota_abort(ota);
        *error = std::string("Ghi không xong (") + esp_err_to_name(err) + ").";
        return false;
    }
    err = esp_ota_end(ota); // checks the image (segments, checksum, SHA-256, chip)
    if (err != ESP_OK) {
        *error = std::string("Firmware hỏng hoặc không dành cho máy này (") + esp_err_to_name(err) + ").";
        return false;
    }
    esp_app_desc_t desc = {};
    if (esp_ota_get_partition_description(target, &desc) != ESP_OK ||
        strcmp(desc.project_name, esp_app_get_description()->project_name) != 0) {
        *error = "Đây không phải firmware inkdesk.";
        return false;
    }
    err = esp_ota_set_boot_partition(target);
    if (err != ESP_OK) {
        *error = std::string("Không đặt được bản khởi động (") + esp_err_to_name(err) + ").";
        return false;
    }
    ESP_LOGI(TAG, "installed %s (%s) in %s; next boot runs it", desc.version, desc.date, target->label);
    if (remove_after) remove(path.c_str());
    return true;
}

std::vector<std::string> FindImages() {
    std::vector<std::string> out;
    for (const char* sub : {"", "/update", "/firmware"}) {
        const std::string dir = std::string(METALIO_SD_MOUNT) + sub;
        DIR* d = opendir(dir.c_str());
        if (d == nullptr) continue;
        while (dirent* e = readdir(d)) {
            const std::string name = e->d_name;
            if (name.size() < 5 || name[0] == '.' || strcasecmp(name.c_str() + name.size() - 4, ".bin") != 0) continue;
            out.push_back(dir + "/" + name);
        }
        closedir(d);
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool PendingVerify() {
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    const esp_partition_t* running = esp_ota_get_running_partition();
    return running && esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
}

void MarkGood() {
    const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    ESP_LOGI(TAG, "this firmware (%s) accepted: %s", RunningVersion().c_str(), esp_err_to_name(err));
}

std::string RolledBackVersion() {
    const esp_partition_t* bad = esp_ota_get_last_invalid_partition();
    esp_app_desc_t desc = {};
    if (bad == nullptr || esp_ota_get_partition_description(bad, &desc) != ESP_OK) return {};
    return desc.version;
}

std::string Url() {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) != ESP_OK) return {};
    // Any length (the size asked first), as it was saved.
    std::string out;
    size_t len = 0;
    if (nvs_get_str(h, "url", nullptr, &len) == ESP_OK && len > 0) {
        std::string buf(len, '\0');
        if (nvs_get_str(h, "url", buf.data(), &len) == ESP_OK) out = buf.c_str();
    }
    nvs_close(h);
    return out;
}

void SetUrl(const std::string& url) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "url", url.c_str());
    nvs_commit(h);
    nvs_close(h);
}

} // namespace updater
