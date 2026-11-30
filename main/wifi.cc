#include "wifi.h"

#include "metalio_rtc.h"
#include "settings.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>

#include <esp_event.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_netif_sntp.h>
#include <esp_mac.h>
#include <esp_random.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>

#define TAG "Wifi"

namespace {

constexpr const char* kNvs = "wifi";
constexpr size_t kMaxSaved = 8;
esp_netif_t* g_netif = nullptr;
esp_netif_t* g_ap_netif = nullptr;

} // namespace

Wifi& Wifi::Get() {
    static Wifi instance;
    return instance;
}

void Wifi::OnEvent(void* arg, const char* base, int32_t id, void* data) {
    Wifi* self = static_cast<Wifi*>(arg);
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED && data != nullptr) {
        const auto* c = static_cast<wifi_event_sta_connected_t*>(data);
        self->last_ssid_.assign(reinterpret_cast<const char*>(c->ssid), std::min<size_t>(c->ssid_len, sizeof(c->ssid)));
        memcpy(self->last_bssid_, c->bssid, sizeof(self->last_bssid_));
        self->last_channel_ = c->channel;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const auto* d = static_cast<wifi_event_sta_disconnected_t*>(data);
        ESP_LOGW(TAG, "disconnected, reason %d rssi %d", d ? d->reason : -1, d ? d->rssi : 0);
        self->connected_ = false;
        self->SetIp("");
        // Dropped while in use (the router restarted, a moment out of
        // reach): join again, or the transfer page stays dead. (Every
        // disconnect of our own clears keep_ first.)
        if (self->keep_) esp_wifi_connect();
        // Our own esp_wifi_disconnect() (Join leaving the network before
        // joining the next, Scan, Stop): its event can come in late, after
        // Join has cleared failed_ for the new attempt. Not a failure of
        // that attempt: neither a retry nor its reason (a new attempt that
        // fails says why with another reason).
        if (d != nullptr && d->reason == WIFI_REASON_ASSOC_LEAVE) return;
        self->reason_ = d ? d->reason : 0;
        self->failed_ = true;
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto* got = static_cast<ip_event_got_ip_t*>(data);
        char ip[16];
        snprintf(ip, sizeof(ip), IPSTR, IP2STR(&got->ip_info.ip));
        // DNS: the router's first; public servers behind it when it does not
        // answer (a router's DNS timed out for a CNAME host: KOSync failed).
        if (g_netif != nullptr) {
            esp_netif_dns_info_t dns = {};
            if (esp_netif_get_dns_info(g_netif, ESP_NETIF_DNS_MAIN, &dns) == ESP_OK) {
                ESP_LOGI(TAG, "DNS from the router: " IPSTR, IP2STR(&dns.ip.u_addr.ip4));
            }
            esp_netif_dns_info_t backup = {};
            backup.ip.type = ESP_IPADDR_TYPE_V4;
            backup.ip.u_addr.ip4.addr = ESP_IP4TOADDR(8, 8, 8, 8);
            esp_netif_set_dns_info(g_netif, ESP_NETIF_DNS_BACKUP, &backup);
            backup.ip.u_addr.ip4.addr = ESP_IP4TOADDR(1, 1, 1, 1);
            esp_netif_set_dns_info(g_netif, ESP_NETIF_DNS_FALLBACK, &backup);
        }
        self->SetIp(ip);
        self->connected_ = true;
    }
}

void Wifi::SetIp(const char* ip) {
    std::lock_guard<std::mutex> lock(ip_mu_);
    ip_ = ip;
}

std::string Wifi::Ip() const {
    std::lock_guard<std::mutex> lock(ip_mu_);
    return ip_;
}

std::string Wifi::Hostname() const {
    std::string name = HotspotSsid();
    for (char& c : name) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return name;
}

bool Wifi::Start() {
    if (hotspot_) Stop(); // the hotspot ends: a station again
    if (started_) return true;
    if (!inited_) {
        esp_err_t err = esp_netif_init();
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return false;
        err = esp_event_loop_create_default();
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return false;
        // Once only: a second one aborts (a retry after esp_wifi_init failed).
        if (g_netif == nullptr) {
            g_netif = esp_netif_create_default_wifi_sta();
            // A name of our own for the router (DHCP), before any lease: the
            // book server accepts it as a Host (net_util HostAllowed).
            if (g_netif != nullptr) esp_netif_set_hostname(g_netif, Hostname().c_str());
        }
        if (g_ap_netif == nullptr) g_ap_netif = esp_netif_create_default_wifi_ap();
        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        if (esp_wifi_init(&cfg) != ESP_OK) return false;
        esp_wifi_set_storage(WIFI_STORAGE_RAM); // the network is saved by us, not by the driver
        esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &Wifi::OnEvent, this);
        esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &Wifi::OnEvent, this);
        inited_ = true;
    }
    esp_wifi_set_mode(WIFI_MODE_STA);
    if (esp_wifi_start() != ESP_OK) return false;
    started_ = true;
    ApplyTxPower();
    return true;
}

// CloudZao v2.0.85 caps this board at 48 (12 dBm, BOARD_WIFI_MAX_TX_POWER,
// set after every start: the driver forgets it on stop). Less draw on the
// battery and on the rail shared with the speaker; a weak router can be
// given more in Cài đặt › Nâng cao.
void Wifi::ApplyTxPower() {
    if (!started_) return;
    const int quarter_dbm = Settings::Get().WifiTxPowerQuarterDbm();
    const esp_err_t err = esp_wifi_set_max_tx_power(static_cast<int8_t>(quarter_dbm));
    int8_t now = 0;
    esp_wifi_get_max_tx_power(&now);
    ESP_LOGI(TAG, "tx power cap %d (0.25 dBm): %s, now %d", quarter_dbm, esp_err_to_name(err), now);
}

void Wifi::Stop() {
    joined_.clear();
    keep_ = false;
    if (!started_) return;
    if (!hotspot_) esp_wifi_disconnect();
    esp_wifi_stop();
    started_ = false;
    hotspot_ = false;
    connected_ = false;
    SetIp("");
    ESP_LOGI(TAG, "off");
}

std::vector<Wifi::Network> Wifi::Scan() {
    std::vector<Network> out;
    if (!Start()) return out;
    // A scan while joined is slower, and refused while still joining (a
    // Connect that timed out, a rejoin): left; we reconnect on demand.
    keep_ = false;
    esp_wifi_disconnect();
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

// The radio is left as it was found when joining fails: a caller that
// found it off (a Desk fetch, an automatic sync) need not remember Stop().
bool Wifi::Connect(const std::string& ssid, const std::string& pass) {
    const bool was_on = started_ && !hotspot_;
    if (Join(ssid, pass)) return true;
    if (!was_on) Stop();
    return false;
}

bool Wifi::Join(const std::string& ssid, const std::string& pass, bool fast) {
    error_.clear();
    if (!Start()) {
        error_ = "Không bật được Wi-Fi.";
        return false;
    }
    if (!pass.empty() && pass.size() < 8) { // WPA needs 8..63 characters: the driver refuses shorter ones
        ESP_LOGW(TAG, "\"%s\": password of %u characters", ssid.c_str(), static_cast<unsigned>(pass.size()));
        error_ = "Mật khẩu Wi-Fi phải có ít nhất 8 ký tự.";
        return false;
    }
    wifi_config_t cfg = {};
    // All of a 32-byte name and of a 64-digit hex key: the driver takes
    // them without a NUL when they fill the field.
    memcpy(cfg.sta.ssid, ssid.data(), std::min(ssid.size(), sizeof(cfg.sta.ssid)));
    memcpy(cfg.sta.password, pass.data(), std::min(pass.size(), sizeof(cfg.sta.password)));
    cfg.sta.threshold.authmode = pass.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK;
    cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH; // WPA3 networks too
    cfg.sta.pmf_cfg.capable = true;
    cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    if (fast) {
        cfg.sta.scan_method = WIFI_FAST_SCAN;
        cfg.sta.channel = static_cast<uint8_t>(last_channel_);
        cfg.sta.bssid_set = true;
        memcpy(cfg.sta.bssid, last_bssid_, sizeof(cfg.sta.bssid));
    }
    keep_ = false;
    esp_wifi_disconnect();
    connected_ = false;
    failed_ = false;
    reason_ = 0;
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    if (err == ESP_OK) err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "\"%s\": cannot start joining: %s (password %u characters)", ssid.c_str(), esp_err_to_name(err),
                 static_cast<unsigned>(pass.size()));
        error_ = std::string("Wi-Fi báo lỗi ") + esp_err_to_name(err) + ".";
        return false;
    }
    ESP_LOGI(TAG, "\"%s\": joining%s (password %u characters)", ssid.c_str(), fast ? " the last access point" : "",
             static_cast<unsigned>(pass.size()));
    for (int i = 0; i < (fast ? 50 : 150) && !connected_; ++i) { // 5 s fast, else 15 s
        vTaskDelay(pdMS_TO_TICKS(100));
        if (failed_ && i > 40) break; // refused (wrong password): give up after 4 s of tries
        if (failed_) {
            failed_ = false;
            esp_wifi_connect();
        }
    }
    ESP_LOGI(TAG, "\"%s\": %s %s (reason %d)", ssid.c_str(), connected_ ? "joined" : "failed", Ip().c_str(), reason_);
    if (!connected_) {
        esp_wifi_disconnect(); // the driver may still be trying: stopped (a scan is refused meanwhile)
        switch (reason_) {
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_AUTH_FAIL:
        case WIFI_REASON_MIC_FAILURE:
            error_ = "Sai mật khẩu Wi-Fi.";
            break;
        case WIFI_REASON_NO_AP_FOUND:
            error_ = "Không thấy mạng này (mạng 5 GHz? máy chỉ dùng 2,4 GHz).";
            break;
        default:
            error_ = reason_ ? "Không nối được (mã " + std::to_string(reason_) + ")." : "Không nối được: hết thời gian chờ.";
            break;
        }
        return false;
    }
    // Saved first in the list (the last used first), at most kMaxSaved.
    std::vector<Saved> list = LoadSaved();
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Saved& x) { return x.ssid == ssid; }), list.end());
    list.insert(list.begin(), {ssid, pass});
    if (list.size() > kMaxSaved) list.resize(kMaxSaved);
    StoreSaved(list);
    joined_ = ssid;
    keep_ = true;
    return true;
}

std::vector<Wifi::Saved> Wifi::LoadSaved() const {
    std::vector<Saved> out;
    nvs_handle_t h;
    if (nvs_open(kNvs, NVS_READONLY, &h) != ESP_OK) return out;
    auto get = [&](const char* key) {
        char buf[65] = {};
        size_t len = sizeof(buf);
        return nvs_get_str(h, key, buf, &len) == ESP_OK ? std::string(buf) : std::string();
    };
    uint8_t n = 0;
    if (nvs_get_u8(h, "n", &n) == ESP_OK) {
        char key[8];
        for (int i = 0; i < n && i < static_cast<int>(kMaxSaved); ++i) {
            snprintf(key, sizeof(key), "s%d", i);
            const std::string ssid = get(key);
            snprintf(key, sizeof(key), "p%d", i);
            if (!ssid.empty()) out.push_back({ssid, get(key)});
        }
    } else {
        // Before the list: one network as "ssid" / "pass".
        const std::string ssid = get("ssid");
        if (!ssid.empty()) out.push_back({ssid, get("pass")});
    }
    nvs_close(h);
    return out;
}

void Wifi::StoreSaved(const std::vector<Saved>& list) const {
    nvs_handle_t h;
    if (nvs_open(kNvs, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_erase_all(h);
    nvs_set_u8(h, "n", static_cast<uint8_t>(list.size()));
    char key[16];
    for (size_t i = 0; i < list.size(); ++i) {
        snprintf(key, sizeof(key), "s%u", static_cast<unsigned>(i));
        nvs_set_str(h, key, list[i].ssid.c_str());
        snprintf(key, sizeof(key), "p%u", static_cast<unsigned>(i));
        nvs_set_str(h, key, list[i].pass.c_str());
    }
    nvs_commit(h);
    nvs_close(h);
}

std::vector<std::string> Wifi::SavedSsids() const {
    std::vector<std::string> out;
    for (const Saved& s : LoadSaved()) out.push_back(s.ssid);
    return out;
}

bool Wifi::IsSaved(const std::string& ssid) const {
    for (const Saved& s : LoadSaved()) {
        if (s.ssid == ssid) return true;
    }
    return false;
}

void Wifi::Forget(const std::string& ssid) {
    std::vector<Saved> list = LoadSaved();
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Saved& x) { return x.ssid == ssid; }), list.end());
    StoreSaved(list);
    ESP_LOGI(TAG, "\"%s\" forgotten", ssid.c_str());
}

bool Wifi::ConnectKnown(const std::string& ssid) {
    for (const Saved& s : LoadSaved()) {
        if (s.ssid == ssid) return Connect(s.ssid, s.pass);
    }
    error_ = "Mạng này chưa được lưu.";
    return false;
}

std::string Wifi::SavedSsid() const {
    if (connected_ && !joined_.empty()) return joined_;
    const std::vector<Saved> list = LoadSaved();
    return list.empty() ? std::string() : list.front().ssid;
}

bool Wifi::ConnectSaved() {
    if (connected_) return true;
    const std::vector<Saved> saved = LoadSaved();
    if (saved.empty()) {
        error_ = "Chưa lưu mạng Wi-Fi nào.";
        return false;
    }
    // The access point joined last this boot, straight away: no scan (seen: the
    // scan and the driver's own scan before joining took ~6 s of ~8).
    if (last_channel_ > 0) {
        for (const Saved& s : saved) {
            if (s.ssid != last_ssid_) continue;
            if (Join(s.ssid, s.pass, true)) return true;
            ESP_LOGI(TAG, "\"%s\": not at its last access point, scanning", s.ssid.c_str());
            break;
        }
    }
    // The saved networks in reach, in the saved order (the last used first).
    const bool was_on = started_ && !hotspot_; // else off again if none joins (Connect)
    const std::vector<Network> seen = Scan();
    bool tried = false;
    for (const Saved& s : saved) {
        if (std::none_of(seen.begin(), seen.end(), [&](const Network& n) { return n.ssid == s.ssid; })) continue;
        tried = true;
        ESP_LOGI(TAG, "saved network \"%s\" in reach: joining", s.ssid.c_str());
        if (Join(s.ssid, s.pass)) return true;
    }
    if (!tried) {
        // None seen: the last used, it may not show its name.
        ESP_LOGI(TAG, "no saved network seen: trying \"%s\"", saved.front().ssid.c_str());
        if (Join(saved.front().ssid, saved.front().pass)) return true;
        error_ = "Không thấy mạng đã lưu nào ở đây.";
    }
    if (!was_on) Stop();
    return false;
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

std::string Wifi::HotspotSsid() const {
    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    char ssid[24];
    snprintf(ssid, sizeof(ssid), "inkdesk-%02X%02X", mac[4], mac[5]);
    return ssid;
}

std::string Wifi::HotspotPassword() const {
    nvs_handle_t h;
    char pass[16] = {};
    size_t len = sizeof(pass);
    if (nvs_open("hotspot", NVS_READWRITE, &h) != ESP_OK) return "inkdesk1";
    if (nvs_get_str(h, "pass", pass, &len) != ESP_OK || strlen(pass) < 8) {
        snprintf(pass, sizeof(pass), "%08lu", static_cast<unsigned long>(esp_random() % 100000000UL));
        nvs_set_str(h, "pass", pass);
        nvs_commit(h);
    }
    nvs_close(h);
    return pass;
}

bool Wifi::StartHotspot() {
    if (hotspot_) return true;
    if (!Start()) return false; // initialised (as a station), then turned into an access point
    keep_ = false;
    esp_wifi_disconnect();
    esp_wifi_stop();
    connected_ = false;
    SetIp("");
    joined_.clear();
    const std::string ssid = HotspotSsid(), pass = HotspotPassword();
    wifi_config_t cfg = {};
    strncpy(reinterpret_cast<char*>(cfg.ap.ssid), ssid.c_str(), sizeof(cfg.ap.ssid) - 1);
    cfg.ap.ssid_len = static_cast<uint8_t>(ssid.size());
    strncpy(reinterpret_cast<char*>(cfg.ap.password), pass.c_str(), sizeof(cfg.ap.password) - 1);
    cfg.ap.channel = 6;
    cfg.ap.max_connection = 4;
    cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    if (esp_wifi_set_mode(WIFI_MODE_AP) != ESP_OK || esp_wifi_set_config(WIFI_IF_AP, &cfg) != ESP_OK ||
        esp_wifi_start() != ESP_OK) {
        ESP_LOGW(TAG, "hotspot not started");
        started_ = false;
        return false;
    }
    started_ = true;
    hotspot_ = true;
    ApplyTxPower();
    ESP_LOGI(TAG, "hotspot \"%s\" on, the device at %s", ssid.c_str(), kHotspotIp);
    return true;
}
