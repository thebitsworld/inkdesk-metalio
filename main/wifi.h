#pragma once

// Wi-Fi as a station, on only while something needs it (choosing a network,
// sending books, setting the clock), then stopped to save the battery.
// The network last joined is saved in NVS ("wifi": ssid, pass).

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
    /** Join the saved network, if any. */
    bool ConnectSaved();
    /** Stop Wi-Fi (the radio off). */
    void Stop();

    bool Connected() const { return connected_; }
    const std::string& Ip() const { return ip_; }
    std::string SavedSsid() const;
    void Forget();

    /** Set the clock from the network (NTP) and write the RTC; needs a connection. */
    bool SyncTime();

private:
    bool Start();
    static void OnEvent(void* arg, const char* base, int32_t id, void* data);

    bool started_ = false, inited_ = false;
    volatile bool connected_ = false;
    volatile bool failed_ = false;
    std::string ip_;
};
