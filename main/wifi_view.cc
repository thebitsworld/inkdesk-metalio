#include "wifi_view.h"

#include <algorithm>
#include <cstdio>

#include "qrcodegen.h"

using namespace ui;

namespace {

constexpr int kRowH = 88;
constexpr int kBottom = kH - 70; // the footer line

// Four bars, as many dark as the signal is strong.
void DrawSignal(int x, int base, int rssi) {
    const int bars = rssi > -55 ? 4 : rssi > -67 ? 3 : rssi > -78 ? 2 : 1;
    for (int i = 0; i < 4; ++i) {
        const int h = 8 + i * 7;
        metalio_panel_fill_rect(x + i * 10, base - h, 7, h, i < bars ? 0 : 12);
    }
}

void DrawLock(int x, int base) {
    metalio_panel_fill_rect(x + 4, base - 26, 2, 10, 0);
    metalio_panel_fill_rect(x + 14, base - 26, 2, 10, 0);
    metalio_panel_fill_rect(x + 4, base - 28, 12, 2, 0);
    metalio_panel_fill_rect(x, base - 16, 20, 16, 0);
}

// A QR code of `text` as large as fits a `size` square at (x, y), with its
// white quiet zone; false if it does not encode.
bool DrawQr(const std::string& text, int x, int y, int size) {
    static uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];
    static uint8_t tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(10)];
    if (!qrcodegen_encodeText(text.c_str(), tmp, qr, qrcodegen_Ecc_MEDIUM, 1, 10, qrcodegen_Mask_AUTO, true)) return false;
    const int n = qrcodegen_getSize(qr);
    const int m = size / (n + 4); // a module's pixels; 2 modules of quiet zone around
    if (m < 2) return false;
    const int off = (size - n * m) / 2;
    metalio_panel_fill_rect(x, y, size, size, 15);
    for (int r = 0; r < n; ++r) {
        for (int c = 0; c < n; ++c) {
            if (qrcodegen_getModule(qr, c, r)) metalio_panel_fill_rect(x + off + c * m, y + off + r * m, m, m, 0);
        }
    }
    return true;
}

// The Wi-Fi QR text phones join with: WIFI:T:WPA;S:<ssid>;P:<password>;;
std::string WifiQrText(const std::string& ssid, const std::string& password) {
    auto escape = [](const std::string& v) {
        std::string out;
        for (char ch : v) {
            if (ch == '\\' || ch == ';' || ch == ',' || ch == ':' || ch == '"') out += '\\';
            out += ch;
        }
        return out;
    };
    return "WIFI:T:WPA;S:" + escape(ssid) + ";P:" + escape(password) + ";;";
}

Rect Button(const Rect& r, const char* label, bool primary) {
    if (primary) {
        RoundFill(r, r.h / 2, kBlack);
        TextMiddle(UiSize::kBodyBold, label, r, true, kWhite, kBlack);
    } else {
        RoundFrame(r, r.h / 2, 3, kBlack);
        TextMiddle(UiSize::kBody, label, r, true);
    }
    return r;
}

} // namespace

void WifiView::ShowBusy(const char* text) {
    metalio_panel_clear();
    StatusBar();
    Header("Wi-Fi", true);
    TextCenter(UiSize::kBody, text, kW / 2, kH / 2, kBlack, kWhite, kW - 2 * kPad);
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
}

void WifiView::ShowList(const std::vector<Wifi::Network>& networks, const std::string& status, bool offer_hotspot) {
    Wifi& w = Wifi::Get();
    metalio_panel_clear();
    StatusBar();
    int y = Header("Wi-Fi", true);
    for (const std::string& l : Wrap(UiSize::kSmall, status, kW - 2 * kPad, 2)) {
        y += LineHeight(UiSize::kSmall);
        Text(UiSize::kSmall, l, kPad, y, kInk2);
    }
    y += 24;
    const int bw = (kW - 2 * kPad - 16) / 2;
    send_ = Button({kPad, y, bw, 72}, "Truyền tệp", true);
    clock_ = Button({kPad + bw + 16, y, bw, 72}, "Lấy giờ", false);
    y += 72 + 16;
    y = Section("MẠNG WI-FI", y);
    hotspot_ = {};
    if (offer_hotspot) {
        // No network about: the device's own.
        hotspot_ = {kPad, y, kW - 2 * kPad, kRowH};
        DrawIcon(Icon::kWifi, hotspot_.x, hotspot_.CenterY() - 18, 36);
        Text(UiSize::kBodyBold, "Phát Wi-Fi riêng của máy", hotspot_.x + 56, hotspot_.CenterY() - 2);
        Text(UiSize::kCaption, "khi không có mạng: điện thoại nối thẳng vào máy", hotspot_.x + 56, hotspot_.CenterY() + 30, kInk2);
        HLine(hotspot_.x, hotspot_.Bottom() - 1, hotspot_.w, 1, kRule);
        y += kRowH;
    }
    // In reach (strongest first), then the saved ones not seen.
    rows_.clear();
    row_rects_.clear();
    for (const Wifi::Network& n : networks) rows_.push_back(n);
    for (const std::string& s : w.SavedSsids()) {
        if (std::none_of(networks.begin(), networks.end(), [&](const Wifi::Network& n) { return n.ssid == s; })) {
            rows_.push_back({s, 0, true});
        }
    }
    const std::string joined = w.Connected() ? w.SavedSsid() : std::string();
    const int room = (kBottom - kRowH - y) / kRowH; // the "+ Mạng khác" row at the end
    if (static_cast<int>(rows_.size()) > room) rows_.resize(std::max(0, room));
    for (const Wifi::Network& n : rows_) {
        const Rect r{kPad, y, kW - 2 * kPad, kRowH};
        const bool in_reach = n.rssi != 0, saved = w.IsSaved(n.ssid);
        const std::string note = n.ssid == joined ? "đang nối" : (saved ? (in_reach ? "đã lưu" : "đã lưu · không thấy") : "");
        const uint8_t ink = in_reach ? kBlack : kInk3;
        Text(n.ssid == joined ? UiSize::kBodyBold : UiSize::kBody, n.ssid, r.x, note.empty() ? r.CenterY() + 10 : r.CenterY() - 2,
             ink, kWhite, r.w - 110);
        if (!note.empty()) Text(UiSize::kCaption, note, r.x, r.CenterY() + 30, kInk2);
        if (in_reach) {
            if (n.secure) DrawLock(r.Right() - 82, r.CenterY() + 14);
            DrawSignal(r.Right() - 42, r.CenterY() + 14, n.rssi);
        }
        HLine(r.x, r.Bottom() - 1, r.w, 1, kRule);
        row_rects_.push_back(r);
        y += kRowH;
    }
    other_ = {kPad, y, kW - 2 * kPad, kRowH};
    Text(UiSize::kBody, "+ Mạng khác", other_.x, other_.CenterY() - 2);
    Text(UiSize::kCaption, "nhập tên và mật khẩu (mạng mới hoặc ẩn)", other_.x, other_.CenterY() + 30, kInk2);
    HLine(other_.x, other_.Bottom() - 1, other_.w, 1, kRule);
    rescan_ = {kPad, kBottom, 260, 60};
    HLine(kPad, kBottom, kW - 2 * kPad, 1, kRule);
    Text(UiSize::kSmall, "Quét lại ›", kPad, kBottom + 42);
    TextRight(UiSize::kCaption, "giữ một mạng đã lưu: quên", kW - kPad, kBottom + 42, kInk2);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

void WifiView::ShowTransfer(const std::string& ssid, const std::string& url, const std::vector<std::string>& received,
                            unsigned long long bytes, const std::string& hotspot_password) {
    metalio_panel_clear();
    StatusBar();
    int y = Header("Truyền tệp qua Wi-Fi", true);
    // The network (or the device's own, with its password), and a way to another one.
    change_ = {kW - kPad - 200, y + 18, 200, 64};
    const bool own = !hotspot_password.empty();
    Text(UiSize::kCaption, own ? "WI-FI CỦA MÁY: NỐI ĐIỆN THOẠI VÀO" : "MẠNG", kPad, y + 40, kInk2);
    Text(UiSize::kBodyBold, ssid, kPad, y + 76, kBlack, kWhite, change_.x - kPad - 16);
    Button(change_, "Đổi mạng", false);
    y += 100;
    if (own) {
        Text(UiSize::kBody, "Mật khẩu: " + hotspot_password, kPad, y + 20);
        y += 40;
    }
    HLine(kPad, y, kW - 2 * kPad, 1, kRule);
    int ty = y + 8;
    for (const std::string& l : Wrap(UiSize::kSmall, own ? "Rồi mở trình duyệt và vào:"
                                                            : "Trên điện thoại hoặc máy tính cùng mạng, mở trình duyệt và vào:",
                                     kW - 2 * kPad, 2)) {
        ty += LineHeight(UiSize::kSmall);
        Text(UiSize::kSmall, l, kPad, ty, kInk2);
    }
    const Rect box{kPad, ty + 20, kW - 2 * kPad, 110};
    RoundFrame(box, 20, 3, kBlack);
    TextMiddle(UiSize::kHuge, url, box, true);
    y = box.Bottom() + 24;
    // QR codes to scan instead of typing: the device's Wi-Fi (own network),
    // then the page.
    {
        constexpr int kQr = 250;
        struct Code { std::string text, caption; };
        std::vector<Code> codes;
        if (own) codes.push_back({WifiQrText(ssid, hotspot_password), "1. Quét để nối Wi-Fi"});
        codes.push_back({url, own ? "2. Quét để mở trang" : "Quét để mở trang"});
        const int gap = (kW - static_cast<int>(codes.size()) * kQr) / static_cast<int>(codes.size() + 1);
        for (size_t i = 0; i < codes.size(); ++i) {
            const int qx = gap + static_cast<int>(i) * (kQr + gap);
            DrawQr(codes[i].text, qx, y, kQr);
            TextCenter(UiSize::kCaption, codes[i].caption, qx + kQr / 2, y + kQr + 28, kInk2);
        }
        y += kQr + 84;
    }
    for (const std::string& l : Wrap(UiSize::kCaption,
                                     "Trang quản lý tệp: xem thư mục trên thẻ nhớ, tải lên, tải về, đổi tên, xoá. "
                                     "Sách để trong books, phông trong fonts, từ điển trong dict.",
                                     kW - 2 * kPad, 3)) {
        Text(UiSize::kCaption, l, kPad, y, kInk2);
        y += LineHeight(UiSize::kCaption);
    }
    y += 10;
    char line[64];
    snprintf(line, sizeof(line), "ĐÃ NHẬN %u TỆP · %.1f MB", static_cast<unsigned>(received.size()), bytes / (1024.0 * 1024.0));
    y = Section(line, y);
    const size_t fit = static_cast<size_t>(std::max(0, (kH - 140 - y) / 50));
    for (size_t i = received.size() > fit ? received.size() - fit : 0; i < received.size(); ++i) {
        y += 50;
        Text(UiSize::kSmall, received[i], kPad, y, kBlack, kWhite, kW - 2 * kPad);
    }
    done_ = Button({kPad, kH - 120, kW - 2 * kPad, 84}, "Xong", true);
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
}

bool WifiView::HitBack(int x, int y) const { return BackButton().Hit(x, y, 16); }

const Wifi::Network* WifiView::HitNetwork(int x, int y) const {
    for (size_t i = 0; i < row_rects_.size(); ++i) {
        if (row_rects_[i].Hit(x, y)) return &rows_[i];
    }
    return nullptr;
}

void WifiView::ShowSheet(const std::string& ssid) {
    sheet_ssid_ = ssid;
    sheet_.Draw(ssid, "Mạng đã lưu", {{"Nối mạng này", "", true, Icon::kWifi}, {"Quên mạng này", "", true, Icon::kTrash, true}},
                -1, false);
    metalio_panel_refresh_area(METALIO_REFRESH_FULL, 0, sheet_.Top(), kW, kH - sheet_.Top());
}

WifiView::SheetAction WifiView::HitSheet(int x, int y) const {
    if (sheet_.Outside(x, y)) return SheetAction::kClose;
    switch (sheet_.Hit(x, y)) {
    case 0: return SheetAction::kJoin;
    case 1: return SheetAction::kForget;
    default: return SheetAction::kNone;
    }
}
