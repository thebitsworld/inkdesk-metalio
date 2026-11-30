#pragma once

// Wi-Fi as a station, on only while something needs it (choosing a network,
// sending books, setting the clock), then stopped to save the battery.
// Up to 8 networks joined before are kept in NVS ("wifi": n, s<i>, p<i>),
// the last one used first; ConnectSaved joins one of them in reach.

#include <mutex>
#include <string>
#include <vector>

class Wifi {
public:
    static Wifi& Get();

    struct Network {
        std::string ssid;
        int rssi = 0;
        bool secure = false;
    };

    /** Networks in reach, strongest first (starts Wi-Fi; blocks a few seconds). */
    std::vector<Network> Scan();
    /** Join a network; true once it has an address (timeout 15 s). Saved on success. */
    bool Connect(const std::string& ssid, const std::string& pass);
    /** Why the last Connect failed, for the screen (Vietnamese), or empty. */
    const std::string& LastError() const { return error_; }
    /**
     * Join a saved network in reach: a scan, then each saved one seen
     * (the last used first); none seen: the last used (it may be hidden).
     */
    bool ConnectSaved();
    /** Join a saved network by name with its saved password. */
    bool ConnectKnown(const std::string& ssid);
    /** Stop Wi-Fi (the radio off). */
    void Stop();
    /** The radio on as a station without joining a network (two-device play over ESP-NOW). */
    bool StartRadio() { return Start(); }
    /** The radio is on (joined or not). */
    bool RadioOn() const { return started_; }
    /** The transmit power cap from Cài đặt › Nâng cao, applied now if the radio is on (also at every start). */
    void ApplyTxPower();

    bool Connected() const { return connected_; }
    /** The address on the network joined ("" when none); a copy (the event task writes it). */
    std::string Ip() const;
    /**
     * The name the device gives the router (DHCP), "inkdesk-xxxx" as its
     * hotspot's name in lower case; set once Wi-Fi first starts.
     */
    std::string Hostname() const;
    /** The network joined now, else the last one used ("" if none saved). */
    std::string SavedSsid() const;
    /** Saved networks, the last used first. */
    std::vector<std::string> SavedSsids() const;
    bool IsSaved(const std::string& ssid) const;
    /** Forget one network (its password too). */
    void Forget(const std::string& ssid);
    /** Forget them all. */
    void Forget();

    /**
     * The device's own Wi-Fi, for transferring files with no network around:
     * "inkdesk-XXXX" (from its MAC), WPA2 with an 8-digit password made once
     * and kept (NVS "hotspot"); the device is at 192.168.4.1. Stop() ends it.
     */
    bool StartHotspot();
    bool HotspotOn() const { return hotspot_; }
    std::string HotspotSsid() const;
    std::string HotspotPassword() const;
    static constexpr const char* kHotspotIp = "192.168.4.1";

    /** Set the clock from the network (NTP) and write the RTC; needs a connection. */
    bool SyncTime();

private:
    bool Start();
    // Connect, the radio left on. `fast`: straight to the access point last
    // joined (its BSSID and channel, no scan), given up after 5 s.
    bool Join(const std::string& ssid, const std::string& pass, bool fast = false);
    struct Saved {
        std::string ssid, pass;
    };
    std::vector<Saved> LoadSaved() const;
    void StoreSaved(const std::vector<Saved>& list) const;
    std::string joined_; // the network joined now
    static void OnEvent(void* arg, const char* base, int32_t id, void* data);

    bool started_ = false, inited_ = false;
    bool hotspot_ = false;
    volatile bool connected_ = false;
    volatile bool failed_ = false;
    volatile bool keep_ = false; // joined by Connect: joined again when dropped
    void SetIp(const char* ip); // under ip_mu_
    mutable std::mutex ip_mu_;
    std::string ip_; // under ip_mu_: written by the event task, read by the UI
    std::string error_;
    volatile int reason_ = 0; // last disconnect reason (wifi_err_reason_t)
    // The access point joined last (this boot), for a fast rejoin: written by the event task.
    std::string last_ssid_;
    uint8_t last_bssid_[6] = {};
    volatile int last_channel_ = 0;
};
