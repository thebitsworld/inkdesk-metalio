#include "wifi_view.h"

#include "battery_icon.h"
#include "fonts.h"
#include "metalio_bsp.h"

#include <algorithm>
#include <cstdio>

namespace {

constexpr int kW = METALIO_LOGICAL_W, kH = METALIO_LOGICAL_H;
constexpr int kMarginX = 40;
constexpr int kHeaderBaseline = 84;
constexpr int kHeaderBottom = 114;
constexpr int kStatusBase = 170;
constexpr int kButtonsTop = 196, kButtonH = 84; // two rows of two
constexpr int kListTop = 410, kRowH = 84, kRows = 8;
constexpr int kFooterBaseline = kH - 36;

void Frame(int x, int y, int w, int h, uint8_t gray) {
    metalio_panel_fill_rect(x, y, w, 2, gray);
    metalio_panel_fill_rect(x, y + h - 2, w, 2, gray);
    metalio_panel_fill_rect(x, y, 2, h, gray);
    metalio_panel_fill_rect(x + w - 2, y, 2, h, gray);
}

// Four bars, as many dark as the signal is strong.
void DrawSignal(int x, int base, int rssi) {
    const int bars = rssi > -55 ? 4 : rssi > -67 ? 3 : rssi > -78 ? 2 : 1;
    for (int i = 0; i < 4; ++i) {
        const int h = 8 + i * 7;
        metalio_panel_fill_rect(x + i * 10, base - h, 7, h, i < bars ? 0 : 12);
    }
}

void DrawLock(int x, int base) {
    // A shackle over a body.
    metalio_panel_fill_rect(x + 4, base - 26, 2, 10, 0);
    metalio_panel_fill_rect(x + 14, base - 26, 2, 10, 0);
    metalio_panel_fill_rect(x + 4, base - 28, 12, 2, 0);
    metalio_panel_fill_rect(x, base - 16, 20, 16, 0);
}

} // namespace

WifiView::WifiView() : ui_(UiFont()), big_(ReaderFonts(1, 20).heading) {}

void WifiView::ShowBusy(const char* text) {
    metalio_panel_clear();
    ui_.DrawLine("‹ Wi-Fi", kMarginX, kHeaderBaseline);
    metalio_panel_fill_rect(kMarginX, kHeaderBottom, kW - 2 * kMarginX, 3, 0);
    ui_.DrawLine(text, (kW - ui_.MeasureLine(text)) / 2, kH / 2);
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
}

void WifiView::ShowList(const std::vector<Wifi::Network>& networks, const std::string& status) {
    networks_ = networks;
    if (networks_.size() > static_cast<size_t>(kRows)) networks_.resize(kRows);
    metalio_panel_clear();
    ui_.DrawLine("‹ Wi-Fi", kMarginX, kHeaderBaseline);
    metalio_panel_fill_rect(kMarginX, kHeaderBottom, kW - 2 * kMarginX, 3, 0);
    const std::string st = EllipsizeLine(ui_, status, kW - 2 * kMarginX);
    ui_.DrawLine(st.c_str(), kMarginX, kStatusBase);
    // Four buttons: send books, set the clock, KOReader sync, online libraries.
    const char* labels[] = {"Gửi sách", "Lấy giờ", "Đồng bộ KOReader", "Thư viện mạng"};
    const int bw = (kW - 2 * kMarginX - 20) / 2;
    for (int i = 0; i < 4; ++i) {
        const int x = kMarginX + (i % 2) * (bw + 20), y = kButtonsTop + (i / 2) * kButtonH;
        Frame(x, y, bw, kButtonH - 12, 0);
        const std::string label = EllipsizeLine(ui_, labels[i], bw - 12);
        ui_.DrawLine(label.c_str(), x + (bw - ui_.MeasureLine(label.c_str())) / 2,
                     y + (kButtonH - 12) / 2 + ui_.Ascender() / 2 - 4);
    }
    ui_.DrawLine("Mạng Wi-Fi", kMarginX, kListTop - 14);
    for (size_t i = 0; i < networks_.size(); ++i) {
        const int top = kListTop + static_cast<int>(i) * kRowH;
        const int base = top + kRowH / 2 + ui_.Ascender() / 2;
        const std::string name = EllipsizeLine(ui_, networks_[i].ssid, kW - 2 * kMarginX - 100);
        ui_.DrawLine(name.c_str(), kMarginX, base);
        if (networks_[i].secure) DrawLock(kW - kMarginX - 76, base);
        DrawSignal(kW - kMarginX - 40, base, networks_[i].rssi);
        metalio_panel_fill_rect(kMarginX, top + kRowH - 1, kW - 2 * kMarginX, 1, 10);
    }
    if (networks_.empty()) ui_.DrawLine("Không thấy mạng nào.", kMarginX, kListTop + 50);
    metalio_panel_fill_rect(kMarginX, kFooterBaseline - ui_.Ascender() - 14, kW - 2 * kMarginX, 1, 8);
    ui_.DrawLine("Quét lại ›", kMarginX, kFooterBaseline);
    DrawBattery(ui_, kW - kMarginX - 150, kFooterBaseline);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

void WifiView::ShowTransfer(const std::string& url, const std::vector<std::string>& received, unsigned long long bytes) {
    metalio_panel_clear();
    ui_.DrawLine("Gửi sách qua Wi-Fi", kMarginX, kHeaderBaseline);
    metalio_panel_fill_rect(kMarginX, kHeaderBottom, kW - 2 * kMarginX, 3, 0);
    ui_.DrawLine("Trên điện thoại hoặc máy tính cùng mạng,", kMarginX, 190);
    ui_.DrawLine("mở trình duyệt và vào địa chỉ:", kMarginX, 240);
    big_.DrawLine(url.c_str(), (kW - big_.MeasureLine(url.c_str())) / 2, 340);
    ui_.DrawLine("Sách .epub/.txt vào thư mục books,", kMarginX, 430);
    ui_.DrawLine("phông .cpfont vào fonts, từ điển vào dict.", kMarginX, 480);
    char line[64];
    snprintf(line, sizeof(line), "Đã nhận %u tệp (%.1f MB)", static_cast<unsigned>(received.size()), bytes / (1024.0 * 1024.0));
    ui_.DrawLine(line, kMarginX, 580);
    int y = 640;
    for (size_t i = received.size() > 8 ? received.size() - 8 : 0; i < received.size(); ++i) {
        const std::string name = EllipsizeLine(ui_, "• " + received[i], kW - 2 * kMarginX);
        ui_.DrawLine(name.c_str(), kMarginX, y);
        y += 48;
    }
    // "Xong" at the bottom: stops the server and Wi-Fi.
    const char* done = "Xong";
    const int dw = ui_.MeasureLine(done) + 80;
    Frame((kW - dw) / 2, kH - 170, dw, 80, 0);
    ui_.DrawLine(done, (kW - ui_.MeasureLine(done)) / 2, kH - 170 + 40 + ui_.Ascender() / 2 - 4);
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
}

bool WifiView::HitBack(int x, int y) const {
    (void)x;
    return y < kHeaderBottom + 8;
}

const Wifi::Network* WifiView::HitNetwork(int x, int y) const {
    if (x < kMarginX || x > kW - kMarginX || y < kListTop) return nullptr;
    const size_t row = static_cast<size_t>((y - kListTop) / kRowH);
    return row < networks_.size() ? &networks_[row] : nullptr;
}

bool WifiView::HitSend(int x, int y) const {
    return y >= kButtonsTop && y < kButtonsTop + kButtonH && x < kW / 2;
}

bool WifiView::HitClock(int x, int y) const {
    return y >= kButtonsTop && y < kButtonsTop + kButtonH && x >= kW / 2;
}

bool WifiView::HitSync(int x, int y) const {
    return y >= kButtonsTop + kButtonH && y < kButtonsTop + 2 * kButtonH && x < kW / 2;
}

bool WifiView::HitOpds(int x, int y) const {
    return y >= kButtonsTop + kButtonH && y < kButtonsTop + 2 * kButtonH && x >= kW / 2;
}

bool WifiView::HitRescan(int x, int y) const {
    return y >= kFooterBaseline - 60 && x < kW / 2;
}

bool WifiView::HitDone(int x, int y) const {
    (void)x;
    return y >= kH - 190;
}
