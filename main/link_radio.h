#pragma once

// The transports of two-device play (peer_link.h):
//   EspNowTransport  ESP-NOW on Wi-Fi channel 1 (or the channel of the network
//                    the reader is on): no router needed. The device only.
//   UdpTransport     UDP broadcast on port 47820 of the Wi-Fi both readers are
//                    on, the fallback; also the simulator's (to 127.0.0.1).
//   MultiTransport   both at once; frames are numbered, so one arriving twice
//                    (by both ways) is taken once.
// The radio is on only while a link is open: Start when an app hosts or joins,
// Stop when it closes, is lost or the app ends.

#include <array>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "peer_link.h"

namespace link_radio {

constexpr uint16_t kUdpPort = 47820;
constexpr uint8_t kEspNowChannel = 1;

class UdpTransport : public peer_link::Transport {
public:
    /**
     * `broadcast`: where a broadcast goes (IPv4 in host order and port), e.g.
     * 255.255.255.255:47820; `bind_port` the port listened on (0: the first
     * free of kUdpPort .. kUdpPort + 3, for several simulators on one PC).
     * `needs_wifi`: start only while the reader is on a Wi-Fi network.
     */
    UdpTransport(std::vector<std::pair<uint32_t, uint16_t>> broadcast, uint16_t bind_port, bool needs_wifi);
    ~UdpTransport() override;
    bool Start() override;
    void Stop() override;
    bool Started() const override { return sock_ >= 0; }
    bool Send(const peer_link::Address& to, const uint8_t* data, size_t len) override;
    bool Receive(peer_link::Address* from, uint8_t* data, size_t* len) override;
    const char* Name() const override { return "Wi-Fi"; }
    uint16_t port() const { return port_; }

private:
    std::vector<std::pair<uint32_t, uint16_t>> broadcast_;
    uint16_t bind_port_, port_ = 0;
    bool needs_wifi_;
    int sock_ = -1;
};

#ifdef ESP_PLATFORM
class EspNowTransport : public peer_link::Transport {
public:
    ~EspNowTransport() override { Stop(); }
    bool Start() override;
    void Stop() override;
    bool Started() const override { return started_; }
    bool Send(const peer_link::Address& to, const uint8_t* data, size_t len) override;
    bool Receive(peer_link::Address* from, uint8_t* data, size_t* len) override;
    const char* Name() const override { return "ESP-NOW"; }

    static void OnReceive(const uint8_t mac[6], const uint8_t* data, int len);

private:
    bool started_ = false, started_radio_ = false;
    std::vector<std::array<uint8_t, 6>> peers_;
};
#endif

class MultiTransport : public peer_link::Transport {
public:
    explicit MultiTransport(std::vector<peer_link::Transport*> parts) : parts_(std::move(parts)) {}
    bool Start() override;
    void Stop() override;
    bool Started() const override;
    bool Send(const peer_link::Address& to, const uint8_t* data, size_t len) override;
    bool Receive(peer_link::Address* from, uint8_t* data, size_t* len) override;
    const char* Name() const override;

private:
    std::vector<peer_link::Transport*> parts_;
    size_t next_ = 0;
    mutable std::string name_;
};

/** The device's: ESP-NOW, and UDP when on a Wi-Fi network. */
peer_link::Transport* DeviceTransport();

} // namespace link_radio
