#pragma once

// Wi-Fi screens (design A+):
// - the networks: the connection's state, "Truyền tệp" and "Lấy giờ", the
//   networks in reach (saved ones marked), saved ones out of reach in gray,
//   and "+ Mạng khác" to type a network's name (new or hidden). Holding a
//   saved network opens a sheet: join, forget.
// - transferring files: the network in use (or the device's own Wi-Fi with
//   its password) with "Đổi mạng", the address of the file manager page to
//   open on a phone or PC, what has arrived, and "Xong". With no network
//   joined the list offers "Phát Wi-Fi riêng của máy" first.

#include <string>
#include <vector>

#include "ui.h"
#include "wifi.h"

class WifiView {
public:
    /** The network list; `status` is the line under the header. */
    void ShowList(const std::vector<Wifi::Network>& networks, const std::string& status, bool offer_hotspot = false);
    /** A full-screen message while something slow runs (scanning, joining). */
    void ShowBusy(const char* text);
    /** Sending books: the network, the address and what has arrived (`received` newest last). */
    void ShowTransfer(const std::string& ssid, const std::string& url, const std::vector<std::string>& received,
                      unsigned long long bytes, const std::string& hotspot_password = {});

    bool HitBack(int x, int y) const;
    /** A network row of the list (in reach or saved), or nullptr. */
    const Wifi::Network* HitNetwork(int x, int y) const;
    bool HitSend(int x, int y) const { return send_.Hit(x, y, 6); }
    bool HitClock(int x, int y) const { return clock_.Hit(x, y, 6); }
    bool HitOther(int x, int y) const { return other_.Hit(x, y); }
    bool HitHotspot(int x, int y) const { return hotspot_.Hit(x, y); }
    bool HitRescan(int x, int y) const { return rescan_.Hit(x, y, 8); }
    bool HitDone(int x, int y) const { return done_.Hit(x, y, 10); }        // the transfer screen's "Xong"
    bool HitChangeNetwork(int x, int y) const { return change_.Hit(x, y, 10); } // its "Đổi mạng"

    enum class SheetAction { kNone, kClose, kJoin, kForget };
    /** The sheet of a saved network (held). */
    void ShowSheet(const std::string& ssid);
    SheetAction HitSheet(int x, int y) const;
    const std::string& SheetNetwork() const { return sheet_ssid_; }

private:
    std::vector<Wifi::Network> rows_; // drawn rows: in reach, then saved out of reach (rssi 0)
    std::vector<ui::Rect> row_rects_;
    ui::Rect send_, clock_, other_, rescan_, done_, change_, hotspot_;
    ui::Sheet sheet_;
    std::string sheet_ssid_;
};
