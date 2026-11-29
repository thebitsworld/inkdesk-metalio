#include "kosync.h"

#include "http.h"
#include "kosync_map.h"
#include "md5.h"
#include "net_util.h"

#include <cstdio>

#include <esp_log.h>
#include <esp_mac.h>
#include <nvs.h>

#define TAG "KoSync"

namespace {

constexpr const char* kNvs = "kosync";

// Any length (the size asked first): a server URL longer than a fixed
// buffer was saved but read back as nothing, the default server again.
std::string GetStr(nvs_handle_t h, const char* key) {
    size_t len = 0;
    if (nvs_get_str(h, key, nullptr, &len) != ESP_OK || len == 0) return {};
    std::string buf(len, '\0');
    return nvs_get_str(h, key, buf.data(), &len) == ESP_OK ? std::string(buf.c_str()) : std::string();
}

KoSync::Result FromStatus(int status) {
    if (status == 0) return KoSync::Result::Network;
    if (status >= 200 && status < 300) return KoSync::Result::Ok;
    if (status == 401) return KoSync::Result::AuthFailed;
    if (status == 402) return KoSync::Result::UserExists;
    if (status == 404) return KoSync::Result::NotFound;
    return KoSync::Result::Server;
}

} // namespace

KoSync& KoSync::Get() {
    static KoSync instance;
    return instance;
}

void KoSync::Load() {
    nvs_handle_t h;
    if (nvs_open(kNvs, NVS_READONLY, &h) != ESP_OK) return;
    const std::string server = GetStr(h, "server");
    // The first build saved KOReader's server as the default before anyone
    // chose it: read that as "the default" too.
    if (!server.empty() && server != "https://sync.koreader.rocks") server_ = server;
    user_ = GetStr(h, "user");
    key_ = GetStr(h, "key");
    uint8_t v = 0;
    if (nvs_get_u8(h, "byname", &v) == ESP_OK) by_name_ = v != 0;
    if (nvs_get_u8(h, "smart", &v) == ESP_OK) smart_ = v != 0;
    if (nvs_get_u8(h, "auto", &v) == ESP_OK) auto_ = v != 0;
    nvs_close(h);
}

void KoSync::Save() const {
    nvs_handle_t h;
    if (nvs_open(kNvs, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "server", server_.c_str());
    nvs_set_str(h, "user", user_.c_str());
    nvs_set_str(h, "key", key_.c_str());
    nvs_set_u8(h, "byname", by_name_ ? 1 : 0);
    nvs_set_u8(h, "smart", smart_ ? 1 : 0);
    nvs_set_u8(h, "auto", auto_ ? 1 : 0);
    nvs_commit(h);
    nvs_close(h);
}

void KoSync::SetServer(const std::string& url) {
    std::string s = url;
    while (!s.empty() && (s.back() == '/' || s.back() == ' ')) s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(0, 1);
    if (s.empty()) s = kDefaultServer;
    if (s.find("://") == std::string::npos) s = "https://" + s;
    server_ = s;
    Save();
}

void KoSync::SetUser(const std::string& user) {
    user_ = user;
    Save();
}

void KoSync::SetPassword(const std::string& password) {
    key_ = password.empty() ? std::string() : Md5::Hex(password);
    Save();
}

void KoSync::ToggleMatchByName() {
    by_name_ = !by_name_;
    Save();
}

void KoSync::ToggleSmart() {
    smart_ = !smart_;
    Save();
}

void KoSync::ToggleAuto() {
    auto_ = !auto_;
    Save();
}

std::string KoSync::DocumentId(const std::string& path) const {
    if (!by_name_) return KoDocumentId(path);
    const size_t slash = path.find_last_of('/');
    return Md5::Hex(slash == std::string::npos ? path : path.substr(slash + 1)); // KOReader: MD5 of the file name
}

std::string KoSync::DeviceId() const {
    uint8_t mac[6] = {};
    esp_efuse_mac_get_default(mac);
    Md5 md5;
    md5.Update(mac, sizeof(mac));
    return md5.HexDigest();
}

const char* KoSync::Describe(Result r) {
    switch (r) {
    case Result::Ok: return "Xong.";
    case Result::NoAccount: return "Chưa có tài khoản đồng bộ.";
    case Result::AuthFailed: return "Sai tên hoặc mật khẩu.";
    case Result::UserExists: return "Tên này đã có người dùng.";
    case Result::NotFound: return "Máy chủ chưa có vị trí của sách này.";
    case Result::Network: return "Không nối được máy chủ.";
    case Result::Server: return "Máy chủ báo lỗi.";
    }
    return "";
}

namespace {

HttpHeaders AuthHeaders(const std::string& user, const std::string& key) {
    return {{"Accept", "application/vnd.koreader.v1+json"}, {"x-auth-user", user}, {"x-auth-key", key}};
}

} // namespace

KoSync::Result KoSync::Login() {
    if (!Configured()) return Result::NoAccount;
    const HttpResponse r = HttpRequest("GET", server_ + "/users/auth", AuthHeaders(user_, key_), {}, 4096);
    ESP_LOGI(TAG, "login %s: %d", user_.c_str(), r.status);
    return FromStatus(r.status);
}

KoSync::Result KoSync::Register() {
    if (!Configured()) return Result::NoAccount;
    const std::string body = "{\"username\":" + JsonQuote(user_) + ",\"password\":" + JsonQuote(key_) + "}";
    const HttpResponse r = HttpRequest("POST", server_ + "/users/create",
                                       {{"Accept", "application/vnd.koreader.v1+json"},
                                        {"Content-Type", "application/json"}},
                                       body, 4096);
    ESP_LOGI(TAG, "register %s: %d %s", user_.c_str(), r.status, r.body.c_str());
    return FromStatus(r.status);
}

KoSync::Result KoSync::Pull(const std::string& document, Remote* out) {
    if (!Configured()) return Result::NoAccount;
    const HttpResponse r =
        HttpRequest("GET", server_ + "/syncs/progress/" + document, AuthHeaders(user_, key_), {}, 16 * 1024);
    ESP_LOGI(TAG, "pull %s: %d %s", document.c_str(), r.status, r.body.c_str());
    if (r.status == 204) return Result::NotFound; // some servers: nothing stored
    const Result res = FromStatus(r.status);
    if (res != Result::Ok) return res;
    out->progress = JsonString(r.body, "progress");
    out->percentage = JsonNumber(r.body, "percentage");
    out->device = JsonString(r.body, "device");
    out->device_id = JsonString(r.body, "device_id");
    out->timestamp = static_cast<int64_t>(JsonNumber(r.body, "timestamp"));
    // The reference server answers 200 with {} when it has nothing.
    return out->progress.empty() && out->percentage == 0 ? Result::NotFound : Result::Ok;
}

KoSync::Result KoSync::Push(const std::string& document, const std::string& progress, double percentage) {
    if (!Configured()) return Result::NoAccount;
    char pct[32];
    snprintf(pct, sizeof(pct), "%.4f", percentage);
    const std::string body = "{\"document\":" + JsonQuote(document) + ",\"progress\":" + JsonQuote(progress) +
                             ",\"percentage\":" + pct + ",\"device\":\"inkdesk\",\"device_id\":" +
                             JsonQuote(DeviceId()) + "}";
    HttpHeaders headers = AuthHeaders(user_, key_);
    headers.push_back({"Content-Type", "application/json"});
    const HttpResponse r = HttpRequest("PUT", server_ + "/syncs/progress", headers, body, 4096);
    ESP_LOGI(TAG, "push %s %s %s: %d", document.c_str(), pct, progress.c_str(), r.status);
    return FromStatus(r.status);
}
