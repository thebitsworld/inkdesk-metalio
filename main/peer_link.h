#pragma once

// Two-device play for Lua apps (smudge.link_*): one app on two readers pairs
// with a 4-digit code and then trades short messages on its own channel.
//
// This file is the protocol, with no radio in it: a Transport carries frames
// (ESP-NOW on the device, UDP broadcast on a shared Wi-Fi, a loopback in the
// host test), PeerLink pairs, numbers, acknowledges and resends them, so the
// messages of a paired app arrive once and in order, or the link is "lost".
// Apps never see addresses or sockets. The format is in apps/README.md
// ("Two-device play"), so other firmwares (the Xteink X4) can speak it.
//
// Everything runs on one task (inkdesk's main loop): Poll() reads the
// transport, sends what is due and raises events; Lua calls only queue.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace peer_link {

constexpr size_t kMaxMessage = 200;   // bytes of one message (ESP-NOW frames carry 250)
constexpr size_t kHeader = 17;        // see Frame in peer_link.cc
constexpr size_t kMaxFrame = kHeader + kMaxMessage;
constexpr size_t kMaxQueued = 32;     // messages waiting to be acknowledged
constexpr uint32_t kBeaconMs = 400;   // host and guest announce themselves this often
constexpr uint32_t kResendMs = 250;   // an unacknowledged message goes again after this
constexpr uint32_t kPingMs = 1000;    // something is sent at least this often once paired
constexpr uint32_t kLostMs = 8000;    // nothing heard for this long: the peer is lost
constexpr uint32_t kPairTimeoutMs = 120000; // nobody came: give up waiting

/** Where a frame came from or goes to: kind 0 broadcast, else transport-defined (MAC, IPv4:port). */
struct Address {
    uint8_t kind = 0;
    uint8_t bytes[6] = {};
    bool operator==(const Address& o) const;
    bool Broadcast() const { return kind == 0; }
};

/** Carries frames. Start/Stop are called from the main task only. */
class Transport {
public:
    virtual ~Transport() = default;
    virtual bool Start() = 0;
    virtual void Stop() = 0;
    virtual bool Started() const = 0;
    /** Send one frame to `to` (kind 0: everyone in reach). False if it could not go out. */
    virtual bool Send(const Address& to, const uint8_t* data, size_t len) = 0;
    /** The next frame received, if any (never blocks). */
    virtual bool Receive(Address* from, uint8_t* data, size_t* len) = 0;
    /** For the log and the pairing screen ("ESP-NOW", "Wi-Fi"). */
    virtual const char* Name() const = 0;
};

/** FNV-1a of an app id: the app's channel, so two different apps never talk. */
uint32_t ChannelOf(const std::string& app_id);

class PeerLink {
public:
    enum class State { kOff, kHosting, kJoining, kPaired, kLost };
    enum class Role { kNone, kHost, kGuest };
    struct Event {
        enum class Kind { kPaired, kMessage, kLost, kClosed } kind;
        std::string data; // the message (kMessage)
    };

    /** `random` gives 32-bit random numbers (the codes and session ids). */
    PeerLink(Transport* transport, std::function<uint32_t()> random);
    ~PeerLink();

    /** Wait for a guest on `channel`; returns the 4-digit code to show ("0427"). */
    std::string Host(uint32_t channel, uint32_t now_ms);
    /** Look for a host on `channel` showing `code` (4 digits). False if the code is not 4 digits. */
    bool Join(uint32_t channel, const std::string& code, uint32_t now_ms);
    /** Leave: the peer hears "closed"; the radio goes off at the next Poll. */
    void Close();

    /** Queue a message for the peer; false when not paired, too long or too many waiting. */
    bool Send(const std::string& message);
    /** Receive, resend, ping; starts or stops the transport as needed. */
    void Poll(uint32_t now_ms);
    bool TakeEvent(Event* e);

    State state() const { return state_; }
    Role role() const { return role_; }
    const std::string& code() const { return code_; }
    const char* StateName() const;
    /** The transport is on (the radio is used). */
    bool RadioOn() const { return transport_ && transport_->Started(); }
    /** Frames sent and received, resends (for the log and tests). */
    struct Stats {
        uint32_t sent = 0, received = 0, resent = 0, dropped = 0;
    };
    const Stats& stats() const { return stats_; }

private:
    enum Type : uint8_t { kHello = 1, kJoin = 2, kWelcome = 3, kData = 4, kAck = 5, kPing = 6, kBye = 7 };
    struct Outgoing {
        uint16_t seq;
        std::string data;
        bool sent = false;
    };
    void Reset();
    void SendFrame(Type type, const Address& to, uint16_t seq, const std::string& payload);
    void Handle(const Address& from, const uint8_t* data, size_t len, uint32_t now);
    void Paired(const Address& peer, uint32_t now);
    void Raise(Event::Kind kind, std::string data = {});

    Transport* transport_;
    std::function<uint32_t()> random_;
    State state_ = State::kOff;
    Role role_ = Role::kNone;
    std::string code_;
    uint32_t channel_ = 0, session_ = 0, nonce_ = 0;
    Address peer_;
    bool want_radio_ = false;
    bool bye_pending_ = false;
    uint32_t started_ms_ = 0, last_beacon_ = 0, last_sent_ = 0, last_heard_ = 0, last_resend_ = 0;
    uint16_t next_seq_ = 1;     // sequence number of the next message queued
    uint16_t expected_ = 1;     // the next message number to deliver
    bool ack_due_ = false;
    std::deque<Outgoing> unacked_;
    std::deque<Event> events_;
    Stats stats_;
};

/** A shared "air" for tests: frames between loopback transports, with loss and delay. */
class LoopbackAir {
public:
    explicit LoopbackAir(uint32_t seed = 1) : seed_(seed) {}
    int loss_percent = 0;     // frames lost on the way (each receiver separately)
    int duplicate_percent = 0; // frames delivered twice
    uint32_t delay_ms = 0;    // delivered this late (Deliver(now))
    class Endpoint;
    Endpoint* Add();
    /** Moves frames whose time has come into the receivers' queues. */
    void Deliver(uint32_t now_ms);
    uint32_t now = 0;

private:
    friend class Endpoint;
    uint32_t Next();
    struct InFlight {
        uint32_t at;
        int to;
        Address from;
        std::vector<uint8_t> data;
    };
    uint32_t seed_;
    std::vector<Endpoint*> endpoints_;
    std::deque<InFlight> flying_;
};

class LoopbackAir::Endpoint : public Transport {
public:
    bool Start() override { started_ = true; return true; }
    void Stop() override { started_ = false; inbox_.clear(); }
    bool Started() const override { return started_; }
    bool Send(const Address& to, const uint8_t* data, size_t len) override;
    bool Receive(Address* from, uint8_t* data, size_t* len) override;
    const char* Name() const override { return "loopback"; }
    Address address() const { Address a; a.kind = 9; a.bytes[5] = static_cast<uint8_t>(index_ + 1); return a; }

private:
    friend class LoopbackAir;
    LoopbackAir* air_ = nullptr;
    int index_ = 0;
    bool started_ = false;
    std::deque<std::pair<Address, std::vector<uint8_t>>> inbox_;
};

} // namespace peer_link
