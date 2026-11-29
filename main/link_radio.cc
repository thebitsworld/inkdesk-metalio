#include "link_radio.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "lwip/sockets.h"
#include "wifi.h"
#define TAG "link"
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#define ESP_LOGI(t, f, ...) std::fprintf(stderr, "I %s: " f "\n", t, ##__VA_ARGS__)
#define ESP_LOGW(t, f, ...) std::fprintf(stderr, "W %s: " f "\n", t, ##__VA_ARGS__)
#define TAG "link"
#endif

namespace link_radio {

// ---- UDP ---------------------------------------------------------------------------------------

UdpTransport::UdpTransport(std::vector<std::pair<uint32_t, uint16_t>> broadcast, uint16_t bind_port, bool needs_wifi)
    : broadcast_(std::move(broadcast)), bind_port_(bind_port), needs_wifi_(needs_wifi) {}

UdpTransport::~UdpTransport() { Stop(); }

bool UdpTransport::Start() {
    if (sock_ >= 0) return true;
#ifdef ESP_PLATFORM
    if (needs_wifi_ && !Wifi::Get().Connected()) return false;
#else
    (void)needs_wifi_;
#endif
    const int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return false;
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
    const uint16_t first = bind_port_ ? bind_port_ : kUdpPort;
    const uint16_t last = bind_port_ ? bind_port_ : static_cast<uint16_t>(kUdpPort + 3);
    for (uint16_t p = first; p <= last; ++p) {
        sockaddr_in a = {};
        a.sin_family = AF_INET;
        a.sin_port = htons(p);
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0) {
            sock_ = s;
            port_ = p;
            ESP_LOGI(TAG, "UDP on port %u", static_cast<unsigned>(p));
            return true;
        }
    }
    close(s);
    return false;
}

void UdpTransport::Stop() {
    if (sock_ < 0) return;
    close(sock_);
    sock_ = -1;
}

bool UdpTransport::Send(const peer_link::Address& to, const uint8_t* data, size_t len) {
    if (sock_ < 0) return false;
    auto send_to = [&](uint32_t ip, uint16_t port) {
        sockaddr_in a = {};
        a.sin_family = AF_INET;
        a.sin_port = htons(port);
        a.sin_addr.s_addr = htonl(ip);
        return sendto(sock_, data, len, 0, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == static_cast<int>(len);
    };
    if (to.Broadcast()) {
        bool any = false;
        for (const auto& [ip, port] : broadcast_) {
            if (ip == 0x7F000001u && port == port_) continue; // not to ourselves on one PC
            any = send_to(ip, port) || any;
        }
        return any;
    }
    if (to.kind != 2) return false;
    const uint32_t ip = (static_cast<uint32_t>(to.bytes[0]) << 24) | (to.bytes[1] << 16) | (to.bytes[2] << 8) | to.bytes[3];
    return send_to(ip, static_cast<uint16_t>((to.bytes[4] << 8) | to.bytes[5]));
}

bool UdpTransport::Receive(peer_link::Address* from, uint8_t* data, size_t* len) {
    if (sock_ < 0) return false;
    for (;;) {
        sockaddr_in a = {};
        socklen_t alen = sizeof(a);
        const int n = recvfrom(sock_, data, peer_link::kMaxFrame, MSG_DONTWAIT, reinterpret_cast<sockaddr*>(&a), &alen);
        if (n <= 0) return false;
        const uint32_t ip = ntohl(a.sin_addr.s_addr);
        const uint16_t port = ntohs(a.sin_port);
        if (ip == 0x7F000001u && port == port_) continue; // our own
        from->kind = 2;
        from->bytes[0] = static_cast<uint8_t>(ip >> 24);
        from->bytes[1] = static_cast<uint8_t>(ip >> 16);
        from->bytes[2] = static_cast<uint8_t>(ip >> 8);
        from->bytes[3] = static_cast<uint8_t>(ip);
        from->bytes[4] = static_cast<uint8_t>(port >> 8);
        from->bytes[5] = static_cast<uint8_t>(port);
        *len = static_cast<size_t>(n);
        return true;
    }
}

// ---- ESP-NOW (device) ------------------------------------------------------------------------------

#ifdef ESP_PLATFORM
namespace {

struct Received {
    uint8_t mac[6];
    uint8_t len;
    uint8_t data[peer_link::kMaxFrame];
};
std::mutex g_mutex;
std::deque<Received> g_inbox; // filled on the Wi-Fi task, emptied on the main task
uint8_t g_own_mac[6];

void RecvCb(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
    if (!info || len <= 0 || len > static_cast<int>(peer_link::kMaxFrame)) return;
    EspNowTransport::OnReceive(info->src_addr, data, len);
}

} // namespace

void EspNowTransport::OnReceive(const uint8_t mac[6], const uint8_t* data, int len) {
    if (std::memcmp(mac, g_own_mac, 6) == 0) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_inbox.size() >= 32) g_inbox.pop_front(); // the oldest goes: the protocol sends again
    Received r;
    std::memcpy(r.mac, mac, 6);
    r.len = static_cast<uint8_t>(len);
    std::memcpy(r.data, data, static_cast<size_t>(len));
    g_inbox.push_back(r);
}

bool EspNowTransport::Start() {
    if (started_) return true;
    Wifi& wifi = Wifi::Get();
    const bool was_on = wifi.RadioOn();
    if (!wifi.StartRadio()) {
        ESP_LOGW(TAG, "radio did not start");
        return false;
    }
    started_radio_ = !was_on;
    if (!wifi.Connected()) esp_wifi_set_channel(kEspNowChannel, WIFI_SECOND_CHAN_NONE);
    esp_wifi_get_mac(WIFI_IF_STA, g_own_mac);
    if (esp_now_init() != ESP_OK) {
        ESP_LOGW(TAG, "esp_now_init failed");
        if (started_radio_) wifi.Stop();
        return false;
    }
    esp_now_register_recv_cb(RecvCb);
    esp_now_peer_info_t peer = {};
    std::memset(peer.peer_addr, 0xFF, 6);
    peer.channel = 0; // the current one
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = false;
    esp_now_add_peer(&peer);
    peers_.clear();
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_inbox.clear();
    }
    started_ = true;
    uint8_t ch = 0;
    wifi_second_chan_t second;
    esp_wifi_get_channel(&ch, &second);
    ESP_LOGI(TAG, "ESP-NOW on channel %u", static_cast<unsigned>(ch));
    return true;
}

void EspNowTransport::Stop() {
    if (!started_) return;
    esp_now_unregister_recv_cb();
    esp_now_deinit();
    started_ = false;
    if (started_radio_ && !Wifi::Get().Connected()) Wifi::Get().Stop();
    started_radio_ = false;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_inbox.clear();
    ESP_LOGI(TAG, "ESP-NOW off");
}

bool EspNowTransport::Send(const peer_link::Address& to, const uint8_t* data, size_t len) {
    if (!started_) return false;
    static const uint8_t kAll[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const uint8_t* mac = kAll;
    if (!to.Broadcast()) {
        if (to.kind != 1) return false;
        mac = to.bytes;
        std::array<uint8_t, 6> m;
        std::memcpy(m.data(), mac, 6);
        if (std::find(peers_.begin(), peers_.end(), m) == peers_.end()) {
            esp_now_peer_info_t peer = {};
            std::memcpy(peer.peer_addr, mac, 6);
            peer.channel = 0;
            peer.ifidx = WIFI_IF_STA;
            if (esp_now_add_peer(&peer) == ESP_OK || esp_now_is_peer_exist(mac)) peers_.push_back(m);
        }
    }
    return esp_now_send(mac, data, len) == ESP_OK;
}

bool EspNowTransport::Receive(peer_link::Address* from, uint8_t* data, size_t* len) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_inbox.empty()) return false;
    const Received& r = g_inbox.front();
    from->kind = 1;
    std::memcpy(from->bytes, r.mac, 6);
    std::memcpy(data, r.data, r.len);
    *len = r.len;
    g_inbox.pop_front();
    return true;
}

peer_link::Transport* DeviceTransport() {
    static EspNowTransport espnow;
    static UdpTransport udp({{0xFFFFFFFFu, kUdpPort}}, kUdpPort, true);
    static MultiTransport both({&espnow, &udp});
    return &both;
}
#endif

// ---- Both -----------------------------------------------------------------------------------------

bool MultiTransport::Start() {
    bool any = false;
    for (auto* t : parts_) any = t->Start() || any;
    return any;
}

void MultiTransport::Stop() {
    for (auto* t : parts_) t->Stop();
}

bool MultiTransport::Started() const {
    for (auto* t : parts_) {
        if (t->Started()) return true;
    }
    return false;
}

bool MultiTransport::Send(const peer_link::Address& to, const uint8_t* data, size_t len) {
    bool any = false;
    for (auto* t : parts_) {
        if (t->Started()) any = t->Send(to, data, len) || any;
    }
    return any;
}

bool MultiTransport::Receive(peer_link::Address* from, uint8_t* data, size_t* len) {
    for (size_t i = 0; i < parts_.size(); ++i) {
        peer_link::Transport* t = parts_[(next_ + i) % parts_.size()];
        if (t->Started() && t->Receive(from, data, len)) {
            next_ = (next_ + i + 1) % parts_.size();
            return true;
        }
    }
    return false;
}

const char* MultiTransport::Name() const {
    name_.clear();
    for (auto* t : parts_) {
        if (!t->Started()) continue;
        if (!name_.empty()) name_ += " + ";
        name_ += t->Name();
    }
    return name_.empty() ? "off" : name_.c_str();
}

} // namespace link_radio
