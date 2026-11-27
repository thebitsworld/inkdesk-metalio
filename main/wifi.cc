#include "wifi.h"

#include "metalio_rtc.h"

#include <algorithm>
#include <cstring>
#include <ctime>

#include <esp_event.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_netif_sntp.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>

#define TAG "Wifi"

namespace {

constexpr const char* kNvs = "wifi";
esp_netif_t* g_netif = nullptr;

} // namespace

Wifi& Wifi::Get() {
    static Wifi instance;
    return instance;
}

void Wifi::OnEvent(void* arg, const char* base, int32_t id, void* data) {
    Wifi* self = static_cast<Wifi*>(arg);
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        self->connected_ = false;
        self->failed_ = true;
        self->ip_.clear();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto* got = static_cast<ip_event_got_ip_t*>(data);
        char ip[16];
        snprintf(ip, sizeof(ip), IPSTR, IP2STR(&got->ip_info.ip));
        self->ip_ = ip;
        self->connected_ = true;
    }
}

bool Wifi::Start() {
    if (started_) return true;
    if (!inited_) {
        esp_err_t err = esp_netif_init();
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return false;
        err = esp_event_loop_create_default();
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return false;
        g_netif = esp_netif_create_default_wifi_sta();
        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        if (esp_wifi_init(&cfg) != ESP_OK) return false;
        esp_wifi_set_storage(WIFI_STORAGE_RAM); // the network is saved by us, not by the driver
        esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &Wifi::OnEvent, this);
        esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &Wifi::OnEvent, this);
        esp_wifi_set_mode(WIFI_MODE_STA);
        inited_ = true;
    }
    if (esp_wifi_start() != ESP_OK) return false;
    started_ = true;
    return true;
}

void Wifi::Stop() {
    if (!started_) return;
    esp_wifi_disconnect();
    esp_wifi_stop();
    started_ = false;
    connected_ = false;
    ip_.clear();
    ESP_LOGI(TAG, "off");
}

std::vector<Wifi::Network> Wifi::Scan() {
    std::vector<Network> out;
    if (!Start()) return out;
    if (connected_) esp_wifi_disconnect(); // a scan while joined is slower; we reconnect on demand
    connected_ = false;
    wifi_scan_config_t scan = {};
    if (esp_wifi_scan_start(&scan, true) != ESP_OK) return out;
    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    std::vector<wifi_ap_record_t> aps(n);
    if (n > 0 && esp_wifi_scan_get_ap_records(&n, aps.data()) != ESP_OK) return out;
    for (uint16_t i = 0; i < n; ++i) {
        const std::string ssid(reinterpret_cast<const char*>(aps[i].ssid));
        if (ssid.empty()) continue;
        auto same = std::find_if(out.begin(), out.end(), [&](const Network& x) { return x.ssid == ssid; });
        if (same != out.end()) {
            same->rssi = std::max(same->rssi, static_cast<int>(aps[i].rssi));
            continue;
        }
        out.push_back({ssid, aps[i].rssi, aps[i].authmode != WIFI_AUTH_OPEN});
    }
    std::sort(out.begin(), out.end(), [](const Network& a, const Network& b) { return a.rssi > b.rssi; });
    ESP_LOGI(TAG, "%u network(s)", static_cast<unsigned>(out.size()));
    return out;
}

bool Wifi::Connect(const std::string& ssid, const std::string& pass) {
    if (!Start()) return false;
    wifi_config_t cfg = {};
    strncpy(reinterpret_cast<char*>(cfg.sta.ssid), ssid.c_str(), sizeof(cfg.sta.ssid) - 1);
    strncpy(reinterpret_cast<char*>(cfg.sta.password), pass.c_str(), sizeof(cfg.sta.password) - 1);
    cfg.sta.threshold.authmode = pass.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK;
    esp_wifi_disconnect();
    connected_ = false;
    failed_ = false;
    if (esp_wifi_set_config(WIFI_IF_STA, &cfg) != ESP_OK || esp_wifi_connect() != ESP_OK) return false;
    for (int i = 0; i < 150 && !connected_; ++i) { // 15 s
        vTaskDelay(pdMS_TO_TICKS(100));
        if (failed_ && i > 40) break; // refused (wrong password): give up after 4 s of tries
        if (failed_) {
            failed_ = false;
            esp_wifi_connect();
        }
    }
    ESP_LOGI(TAG, "\"%s\": %s %s", ssid.c_str(), connected_ ? "joined" : "failed", ip_.c_str());
    if (!connected_) return false;
    nvs_handle_t h;
    if (nvs_open(kNvs, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "ssid", ssid.c_str());
        nvs_set_str(h, "pass", pass.c_str());
        nvs_commit(h);
        nvs_close(h);
    }
    return true;
}

std::string Wifi::SavedSsid() const {
    nvs_handle_t h;
    char ssid[33] = {};
    size_t len = sizeof(ssid);
    if (nvs_open(kNvs, NVS_READONLY, &h) != ESP_OK) return {};
    const bool ok = nvs_get_str(h, "ssid", ssid, &len) == ESP_OK;
    nvs_close(h);
    return ok ? ssid : std::string();
}

bool Wifi::ConnectSaved() {
    if (connected_) return true;
    nvs_handle_t h;
    char ssid[33] = {}, pass[65] = {};
    size_t a = sizeof(ssid), b = sizeof(pass);
    if (nvs_open(kNvs, NVS_READONLY, &h) != ESP_OK) return false;
    const bool ok = nvs_get_str(h, "ssid", ssid, &a) == ESP_OK;
    nvs_get_str(h, "pass", pass, &b);
    nvs_close(h);
    return ok && Connect(ssid, pass);
}

void Wifi::Forget() {
    nvs_handle_t h;
    if (nvs_open(kNvs, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }
}

bool Wifi::SyncTime() {
    if (!connected_) return false;
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    if (esp_netif_sntp_init(&cfg) != ESP_OK) return false;
    const bool ok = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(10000)) == ESP_OK && time(nullptr) > 1735689600;
    esp_netif_sntp_deinit();
    if (ok) {
        MetalioRtc_SetSystemTime(static_cast<int64_t>(time(nullptr))); // and into the RTC chip
        ESP_LOGI(TAG, "clock set from the network");
    } else {
        ESP_LOGW(TAG, "no time from the network");
    }
    return ok;
}
