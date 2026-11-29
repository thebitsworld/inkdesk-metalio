#include "peer_link.h"

#include <cstdio>
#include <cstring>

namespace peer_link {

// A frame, little-endian:
//   0  'I' 'K'      magic
//   2  version (1)
//   3  type         Hello, Join, Welcome, Data, Ack, Ping, Bye
//   4  channel      u32, FNV-1a of the app id
//   8  session      u32, chosen by the host (0 in nothing)
//   12 seq          u16, the message number (Data), else 0
//   14 ack          u16, the last message received in order
//   16 len          u8, payload bytes
//   17 payload      Hello: the code ("0427"); Join: code + guest nonce (u32);
//                   Welcome: guest nonce; Data: the message
namespace {

constexpr uint8_t kVersion = 1;

void Put16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
}
void Put32(uint8_t* p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
uint16_t Get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t Get32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
// a comes after b, with the 16-bit numbers wrapping.
bool After(uint16_t a, uint16_t b) { return static_cast<int16_t>(a - b) > 0; }

std::string NonceBytes(uint32_t n) {
    std::string s(4, '\0');
    Put32(reinterpret_cast<uint8_t*>(&s[0]), n);
    return s;
}

} // namespace

bool Address::operator==(const Address& o) const {
    return kind == o.kind && std::memcmp(bytes, o.bytes, sizeof(bytes)) == 0;
}

uint32_t ChannelOf(const std::string& app_id) {
    uint32_t h = 2166136261u;
    for (unsigned char c : app_id) h = (h ^ c) * 16777619u;
    return h;
}

PeerLink::PeerLink(Transport* transport, std::function<uint32_t()> random)
    : transport_(transport), random_(std::move(random)) {}

PeerLink::~PeerLink() {
    if (transport_ && transport_->Started()) transport_->Stop();
}

const char* PeerLink::StateName() const {
    switch (state_) {
    case State::kOff: return "off";
    case State::kHosting: return "hosting";
    case State::kJoining: return "joining";
    case State::kPaired: return "paired";
    case State::kLost: return "lost";
    }
    return "off";
}

void PeerLink::Reset() {
    role_ = Role::kNone;
    code_.clear();
    session_ = nonce_ = 0;
    peer_ = Address{};
    next_seq_ = expected_ = 1;
    ack_due_ = false;
    unacked_.clear();
    last_beacon_ = last_sent_ = last_heard_ = last_resend_ = 0;
}

std::string PeerLink::Host(uint32_t channel, uint32_t now_ms) {
    Reset();
    char code[8];
    std::snprintf(code, sizeof(code), "%04u", static_cast<unsigned>(random_() % 10000));
    code_ = code;
    channel_ = channel;
    session_ = random_() | 1u;
    state_ = State::kHosting;
    role_ = Role::kHost;
    want_radio_ = true;
    bye_pending_ = false;
    started_ms_ = now_ms;
    last_beacon_ = now_ms - kBeaconMs; // at once
    return code_;
}

bool PeerLink::Join(uint32_t channel, const std::string& code, uint32_t now_ms) {
    if (code.size() != 4) return false;
    for (char c : code) {
        if (c < '0' || c > '9') return false;
    }
    Reset();
    code_ = code;
    channel_ = channel;
    nonce_ = random_() | 1u;
    state_ = State::kJoining;
    role_ = Role::kGuest;
    want_radio_ = true;
    bye_pending_ = false;
    started_ms_ = now_ms;
    last_beacon_ = now_ms - kBeaconMs;
    return true;
}

void PeerLink::Close() {
    if (state_ == State::kPaired) bye_pending_ = true;
    state_ = State::kOff;
    want_radio_ = false;
    unacked_.clear();
}

bool PeerLink::Send(const std::string& message) {
    if (state_ != State::kPaired || message.size() > kMaxMessage || unacked_.size() >= kMaxQueued) return false;
    unacked_.push_back({next_seq_++, message, false});
    return true;
}

bool PeerLink::TakeEvent(Event* e) {
    if (events_.empty()) return false;
    *e = std::move(events_.front());
    events_.pop_front();
    return true;
}

void PeerLink::Raise(Event::Kind kind, std::string data) { events_.push_back({kind, std::move(data)}); }

void PeerLink::SendFrame(Type type, const Address& to, uint16_t seq, const std::string& payload) {
    if (!transport_ || !transport_->Started() || payload.size() > kMaxMessage) return;
    uint8_t f[kMaxFrame];
    f[0] = 'I';
    f[1] = 'K';
    f[2] = kVersion;
    f[3] = type;
    Put32(f + 4, channel_);
    Put32(f + 8, session_);
    Put16(f + 12, seq);
    Put16(f + 14, static_cast<uint16_t>(expected_ - 1));
    f[16] = static_cast<uint8_t>(payload.size());
    if (!payload.empty()) std::memcpy(f + kHeader, payload.data(), payload.size());
    if (transport_->Send(to, f, kHeader + payload.size())) ++stats_.sent;
}

void PeerLink::Paired(const Address& peer, uint32_t now) {
    peer_ = peer;
    state_ = State::kPaired;
    last_heard_ = last_sent_ = now;
    Raise(Event::Kind::kPaired, role_ == Role::kHost ? "host" : "guest");
}

void PeerLink::Handle(const Address& from, const uint8_t* f, size_t len, uint32_t now) {
    if (len < kHeader || f[0] != 'I' || f[1] != 'K' || f[2] != kVersion || f[16] + kHeader > len) {
        ++stats_.dropped;
        return;
    }
    if (Get32(f + 4) != channel_) return; // another app
    const uint8_t type = f[3];
    const uint32_t session = Get32(f + 8);
    const uint16_t seq = Get16(f + 12), ack = Get16(f + 14);
    const std::string payload(reinterpret_cast<const char*>(f + kHeader), f[16]);

    if (state_ == State::kHosting) {
        if (type == kJoin && session == session_ && payload.size() == 8 && payload.compare(0, 4, code_) == 0) {
            nonce_ = Get32(reinterpret_cast<const uint8_t*>(payload.data()) + 4);
            Paired(from, now);
            SendFrame(kWelcome, peer_, 0, NonceBytes(nonce_));
        }
        return;
    }
    if (state_ == State::kJoining) {
        if (type == kHello && payload == code_ && (session_ == 0 || session == session_)) {
            if (session_ == 0) {
                session_ = session; // the host we will join
                peer_ = from;
            }
            if (from == peer_) SendFrame(kJoin, peer_, 0, code_ + NonceBytes(nonce_));
        } else if (type == kWelcome && session == session_ && from == peer_ && payload == NonceBytes(nonce_)) {
            Paired(from, now);
        }
        return;
    }
    if (state_ != State::kPaired || session != session_ || !(from == peer_)) return;

    last_heard_ = now;
    ++stats_.received;
    // Whatever it is, it says how far the peer has our messages.
    while (!unacked_.empty() && !After(unacked_.front().seq, ack)) unacked_.pop_front();
    switch (type) {
    case kJoin: // our Welcome was lost: the guest still asks
        if (role_ == Role::kHost && payload.size() == 8) SendFrame(kWelcome, peer_, 0, NonceBytes(nonce_));
        break;
    case kData:
        if (seq == expected_) {
            ++expected_;
            Raise(Event::Kind::kMessage, payload);
        }
        ack_due_ = true; // also for a repeat: our ack was lost
        break;
    case kBye:
        state_ = State::kOff;
        want_radio_ = false;
        unacked_.clear();
        Raise(Event::Kind::kClosed);
        break;
    default: // Ack, Ping, Hello/Welcome repeats
        break;
    }
}

void PeerLink::Poll(uint32_t now) {
    if (!transport_) return;
    if (want_radio_ && !transport_->Started()) {
        if (!transport_->Start()) {
            std::fprintf(stderr, "peer_link: %s did not start\n", transport_->Name());
            want_radio_ = false;
            state_ = State::kLost;
            Raise(Event::Kind::kLost);
            return;
        }
    }
    if (!want_radio_) {
        if (transport_->Started()) {
            if (bye_pending_) {
                const State s = state_;
                state_ = State::kPaired; // a Bye carries the session
                for (int i = 0; i < 3; ++i) SendFrame(kBye, peer_, 0, {});
                state_ = s;
                bye_pending_ = false;
            }
            transport_->Stop();
        }
        return;
    }

    Address from;
    uint8_t buf[kMaxFrame + 16];
    size_t len = 0;
    for (int n = 0; n < 64 && transport_->Receive(&from, buf, &len); ++n) Handle(from, buf, len, now);
    if (!want_radio_) { // the peer said Bye
        transport_->Stop();
        return;
    }

    switch (state_) {
    case State::kHosting:
    case State::kJoining:
        if (now - started_ms_ >= kPairTimeoutMs) {
            state_ = State::kLost;
            want_radio_ = false;
            Raise(Event::Kind::kLost);
            transport_->Stop();
            return;
        }
        if (state_ == State::kHosting && now - last_beacon_ >= kBeaconMs) {
            last_beacon_ = now;
            SendFrame(kHello, Address{}, 0, code_);
        }
        break;
    case State::kPaired: {
        if (now - last_heard_ >= kLostMs) {
            state_ = State::kLost;
            want_radio_ = false;
            unacked_.clear();
            Raise(Event::Kind::kLost);
            transport_->Stop();
            return;
        }
        // New messages go out at once (a window of 8 unacknowledged); all
        // of the window again when the oldest waited kResendMs.
        bool sent = false;
        const bool resend = !unacked_.empty() && unacked_.front().sent && now - last_resend_ >= kResendMs;
        int n = 0;
        for (auto& m : unacked_) {
            if (n++ >= 8) break;
            if (m.sent && !resend) continue;
            if (m.sent) ++stats_.resent;
            SendFrame(kData, peer_, m.seq, m.data);
            if (!m.sent) last_resend_ = now; // the timer runs from the newest send
            m.sent = true;
            sent = true;
        }
        if (resend) last_resend_ = now;
        if (ack_due_ && !sent) SendFrame(kAck, peer_, 0, {});
        ack_due_ = false;
        if (sent) last_sent_ = now;
        else if (now - last_sent_ >= kPingMs) {
            SendFrame(kPing, peer_, 0, {});
            last_sent_ = now;
        }
        break;
    }
    default:
        break;
    }
}

// ---- Loopback air (tests, simulator) ----------------------------------------------

LoopbackAir::Endpoint* LoopbackAir::Add() {
    auto* e = new Endpoint();
    e->air_ = this;
    e->index_ = static_cast<int>(endpoints_.size());
    endpoints_.push_back(e);
    return e;
}

uint32_t LoopbackAir::Next() {
    seed_ = seed_ * 1103515245u + 12345u;
    return (seed_ >> 8) % 100;
}

void LoopbackAir::Deliver(uint32_t now_ms) {
    now = now_ms;
    while (!flying_.empty() && static_cast<int32_t>(now_ms - flying_.front().at) >= 0) {
        InFlight f = std::move(flying_.front());
        flying_.pop_front();
        Endpoint* e = endpoints_[f.to];
        if (e->started_) e->inbox_.push_back({f.from, std::move(f.data)});
    }
}

bool LoopbackAir::Endpoint::Send(const Address& to, const uint8_t* data, size_t len) {
    if (!started_) return false;
    for (Endpoint* e : air_->endpoints_) {
        if (e == this || (!to.Broadcast() && !(e->address() == to))) continue;
        if (air_->Next() < static_cast<uint32_t>(air_->loss_percent)) continue;
        const int copies = air_->Next() < static_cast<uint32_t>(air_->duplicate_percent) ? 2 : 1;
        for (int i = 0; i < copies; ++i) {
            air_->flying_.push_back({air_->now + air_->delay_ms, e->index_, address(),
                                     std::vector<uint8_t>(data, data + len)});
        }
    }
    return true;
}

bool LoopbackAir::Endpoint::Receive(Address* from, uint8_t* data, size_t* len) {
    if (inbox_.empty()) return false;
    auto& f = inbox_.front();
    *from = f.first;
    *len = f.second.size();
    std::memcpy(data, f.second.data(), f.second.size());
    inbox_.pop_front();
    return true;
}

} // namespace peer_link
