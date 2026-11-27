#include "panel_view.h"

#include "battery_icon.h"
#include "fonts.h"
#include "metalio_bsp.h"

#include <algorithm>

namespace {

constexpr int kW = METALIO_LOGICAL_W, kH = METALIO_LOGICAL_H;
constexpr int kMarginX = 40;
constexpr int kHeaderBaseline = 84;
constexpr int kHeaderBottom = 114;
constexpr int kStatusBase = 170;
constexpr int kRowsTop = 200, kRowH = 104;
constexpr int kButtonsTop = kH - 190, kButtonH = 84;
constexpr int kBusyY = kH / 2;

void Frame(int x, int y, int w, int h) {
    metalio_panel_fill_rect(x, y, w, 2, 0);
    metalio_panel_fill_rect(x, y + h - 2, w, 2, 0);
    metalio_panel_fill_rect(x, y, 2, h, 0);
    metalio_panel_fill_rect(x + w - 2, y, 2, h, 0);
}

} // namespace

PanelView::PanelView() : ui_(UiFont()), body_(ReaderFonts(0, 16).regular) {}

void PanelView::Show(const std::string& title, const std::string& status, const std::vector<Row>& rows,
                     const std::string& body, const std::vector<std::string>& buttons) {
    rows_ = rows.size();
    buttons_ = std::min<size_t>(buttons.size(), 2);
    metalio_panel_clear();
    const std::string head = EllipsizeLine(ui_, "‹ " + title, kW - 2 * kMarginX);
    ui_.DrawLine(head.c_str(), kMarginX, kHeaderBaseline);
    metalio_panel_fill_rect(kMarginX, kHeaderBottom, kW - 2 * kMarginX, 3, 0);
    if (!status.empty()) {
        const std::string st = EllipsizeLine(ui_, status, kW - 2 * kMarginX);
        ui_.DrawLine(st.c_str(), kMarginX, kStatusBase);
    }
    int y = kRowsTop;
    for (const Row& r : rows) {
        ui_.DrawLine(r.label.c_str(), kMarginX, y + 40);
        const std::string value = EllipsizeLine(ui_, r.value, kW - 2 * kMarginX - 24);
        ui_.DrawLine(value.c_str(), kMarginX + 24, y + 84);
        metalio_panel_fill_rect(kMarginX, y + kRowH - 2, kW - 2 * kMarginX, 1, 10);
        y += kRowH;
    }
    if (!body.empty()) {
        const TextBox box = {kMarginX, y + 24, kW - 2 * kMarginX, kButtonsTop - y - 48};
        PageStyle style;
        style.first_line_indent = 0;
        style.justify = false;
        body_.DrawPage(body, 0, box, style);
    }
    const int bw = buttons_ == 2 ? (kW - 2 * kMarginX - 24) / 2 : kW - 2 * kMarginX;
    for (size_t i = 0; i < buttons_; ++i) {
        const int x = kMarginX + static_cast<int>(i) * (bw + 24);
        Frame(x, kButtonsTop, bw, kButtonH);
        const std::string label = EllipsizeLine(ui_, buttons[i], bw - 16);
        ui_.DrawLine(label.c_str(), x + (bw - ui_.MeasureLine(label.c_str())) / 2,
                     kButtonsTop + kButtonH / 2 + ui_.Ascender() / 2 - 4);
    }
    DrawBattery(ui_, kW - kMarginX - 150, kH - 36);
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
}

void PanelView::ShowBusy(const std::string& title, const std::string& text) {
    rows_ = buttons_ = 0;
    metalio_panel_clear();
    const std::string head = EllipsizeLine(ui_, title, kW - 2 * kMarginX);
    ui_.DrawLine(head.c_str(), kMarginX, kHeaderBaseline);
    metalio_panel_fill_rect(kMarginX, kHeaderBottom, kW - 2 * kMarginX, 3, 0);
    const std::string t = EllipsizeLine(ui_, text, kW - 2 * kMarginX);
    ui_.DrawLine(t.c_str(), (kW - ui_.MeasureLine(t.c_str())) / 2, kBusyY);
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
}

void PanelView::UpdateBusy(const std::string& text) {
    const int top = kBusyY - 60;
    metalio_panel_fill_rect(0, top, kW, 100, 15);
    const std::string t = EllipsizeLine(ui_, text, kW - 2 * kMarginX);
    ui_.DrawLine(t.c_str(), (kW - ui_.MeasureLine(t.c_str())) / 2, kBusyY);
    metalio_panel_refresh_area(METALIO_REFRESH_FAST, 0, top, kW, 100);
}

bool PanelView::HitBack(int x, int y) const {
    (void)x;
    return y < kHeaderBottom + 8;
}

int PanelView::HitRow(int x, int y) const {
    if (x < kMarginX || x > kW - kMarginX || y < kRowsTop) return -1;
    const int row = (y - kRowsTop) / kRowH;
    return row < static_cast<int>(rows_) ? row : -1;
}

int PanelView::HitButton(int x, int y) const {
    if (buttons_ == 0 || y < kButtonsTop - 10 || y > kButtonsTop + kButtonH + 10) return -1;
    if (buttons_ == 1) return 0;
    return x < kW / 2 ? 0 : 1;
}
