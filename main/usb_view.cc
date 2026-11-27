#include "usb_view.h"

#include "fonts.h"
#include "metalio_bsp.h"

#include <string>

#include <esp_log.h>

#define TAG "UsbView"

namespace {

constexpr int kMarginX = 40;
constexpr int kButtonW = 260;
constexpr int kButtonH = 96;
constexpr int kButtonX = (METALIO_LOGICAL_W - kButtonW) / 2;
constexpr int kButtonY = METALIO_LOGICAL_H - 220;

} // namespace

UsbView::UsbView() : ui_(UiFont()) {}

void UsbView::Draw(bool started) {
    metalio_panel_clear();
    ui_.DrawLine("Chép sách qua USB", kMarginX, 84);
    metalio_panel_fill_rect(kMarginX, 114, METALIO_LOGICAL_W - 2 * kMarginX, 3, 0);

    std::string body;
    if (!started) {
        body = "Không mở được thẻ nhớ.\nHãy kiểm tra thẻ rồi thử lại.";
    } else {
        body = host_shown_ ? "Máy tính đã nhận ổ đĩa.\n"
                           : "Đang chờ máy tính. Nối máy với máy tính bằng cáp USB-C.\n";
        body +=
            "Thẻ nhớ hiện là một ổ đĩa trên máy tính. Chép các tệp .txt vào thư mục books.\n"
            "Xong việc, hãy tháo ổ đĩa an toàn trên máy tính (Eject), rồi chạm Xong.\n"
            "Trong lúc này cổng nối tiếp của máy (nhật ký, nạp firmware) tạm tắt.";
    }
    PageStyle style;
    style.justify = false;
    style.first_line_indent = 0;
    style.paragraph_gap = 24;
    const TextBox box = {kMarginX, 160, METALIO_LOGICAL_W - 2 * kMarginX, kButtonY - 200};
    ui_.DrawPage(body, 0, box, style);

    // Diagnostics line (bring-up): raw TinyUSB state.
    if (started) ui_.DrawLine(status_.c_str(), kMarginX, METALIO_LOGICAL_H - 40);

    metalio_panel_fill_rect(kButtonX, kButtonY, kButtonW, kButtonH, 0);
    const char* label = started ? "Xong" : "Quay lại";
    const int lw = ui_.MeasureLine(label);
    // Outlined button: black frame, white inside, black label.
    metalio_panel_fill_rect(kButtonX + 4, kButtonY + 4, kButtonW - 8, kButtonH - 8, 15);
    ui_.DrawLine(label, kButtonX + (kButtonW - lw) / 2, kButtonY + kButtonH / 2 + ui_.Ascender() / 2 - 4);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

bool UsbView::Start() {
    host_shown_ = false;
    const bool ok = metalio_usb_disk_start() == ESP_OK;
    char status[96];
    metalio_usb_disk_status(status, sizeof(status));
    status_ = status;
    Draw(ok);
    return ok;
}

void UsbView::Poll() {
    if (!metalio_usb_disk_active()) return;
    // Redraw only when the PC connection changes: the diagnostic registers
    // (frame number, interrupts) change every millisecond while the PC reads
    // or writes, and redrawing on them made the panel flash continuously.
    const bool host = metalio_usb_disk_host_connected();
    if (host != host_shown_) {
        host_shown_ = host;
        char status[96];
        metalio_usb_disk_status(status, sizeof(status));
        status_ = status;
        ESP_LOGI(TAG, "%s host=%d", status, host);
        Draw(true);
    }
}

void UsbView::Stop() {
    if (metalio_usb_disk_stop() != ESP_OK) ESP_LOGW(TAG, "card not remounted after USB");
}

bool UsbView::HitDone(int x, int y) const {
    return x >= kButtonX - 20 && x <= kButtonX + kButtonW + 20 && y >= kButtonY - 20 && y <= kButtonY + kButtonH + 20;
}
