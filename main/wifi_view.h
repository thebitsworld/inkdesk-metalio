#pragma once

// Wi-Fi screens (Settings › Wi-Fi):
// - the networks in reach (signal bars, a lock when it needs a password),
//   the state of the connection, and four buttons: "Gửi sách", "Lấy giờ",
//   "Đồng bộ KOReader" (KOSync account) and "Thư viện mạng" (OPDS);
// - sending books: the address to open on a phone or PC on the same
//   network, what has arrived, and "Xong".

#include <string>
#include <vector>

#include "text_page.h"
#include "wifi.h"

class WifiView {
public:
    WifiView();

    /** The network list; `status` is the line under the header. */
    void ShowList(const std::vector<Wifi::Network>& networks, const std::string& status);
    /** A full-screen message while something slow runs (scanning, joining). */
    void ShowBusy(const char* text);
    /** Sending books: the address and what has arrived (`received` newest last). */
    void ShowTransfer(const std::string& url, const std::vector<std::string>& received, unsigned long long bytes);

    bool HitBack(int x, int y) const;
    /** A network row of the list, or nullptr. */
    const Wifi::Network* HitNetwork(int x, int y) const;
    bool HitSend(int x, int y) const;
    bool HitClock(int x, int y) const;
    bool HitSync(int x, int y) const;
    bool HitOpds(int x, int y) const;
    bool HitRescan(int x, int y) const;
    bool HitDone(int x, int y) const; // the transfer screen's "Xong"

private:
    TextPage ui_;
    TextPage big_;
    std::vector<Wifi::Network> networks_;
};
