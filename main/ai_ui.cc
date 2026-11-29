#include "ai_ui.h"

#include <cstdlib>

#include <esp_timer.h>

namespace aiui {

namespace {
constexpr int kTouchKeyY = 1250; // raw y past the display: the touch keys (app_main TouchKeyAt)
constexpr int kSwipe = 70;
} // namespace

std::vector<std::string> Lines(UiSize size, const std::string& text, int w) {
    std::vector<std::string> out;
    size_t i = 0;
    bool first = true;
    while (i <= text.size()) {
        size_t nl = text.find('\n', i);
        if (nl == std::string::npos) nl = text.size();
        std::string para = text.substr(i, nl - i);
        while (!para.empty() && para.back() == ' ') para.pop_back();
        if (!para.empty()) {
            if (!first && !out.empty() && !out.back().empty()) out.push_back(std::string());
            for (std::string& l : ui::Wrap(size, para, w, 1000)) out.push_back(std::move(l));
            first = false;
        }
        i = nl + 1;
    }
    return out;
}

int64_t TouchReader::HeldUs() const { return down_ ? esp_timer_get_time() - down_at_ : 0; }

Touch TouchReader::Poll() {
    Touch t;
    metalio_touch_point_t p;
    if (metalio_touch_read(&p)) {
        if (!down_) {
            down_ = true;
            consumed_ = false;
            down_at_ = esp_timer_get_time();
            start_ = p;
        }
        last_ = p;
        return t;
    }
    if (!down_) return t;
    down_ = false;
    if (consumed_) return t;
    t.x = start_.start_x;
    t.y = start_.start_y;
    if (start_.raw_y >= kTouchKeyY) {
        t.kind = start_.raw_x < 150 ? Touch::Kind::kKeyLeft : start_.raw_x < 250 ? Touch::Kind::kKeyMiddle
                                                                                 : Touch::Kind::kKeyRight;
        return t;
    }
    const int dx = last_.x - start_.start_x, dy = last_.y - start_.start_y;
    if (std::abs(dx) >= kSwipe && std::abs(dx) > std::abs(dy)) {
        t.kind = dx < 0 ? Touch::Kind::kSwipeLeft : Touch::Kind::kSwipeRight;
    } else if (dy >= 2 * kSwipe && dy > std::abs(dx)) {
        t.kind = Touch::Kind::kSwipeDown;
    } else {
        t.kind = Touch::Kind::kTap;
    }
    return t;
}

} // namespace aiui

#include "qrcodegen.h"

namespace aiui {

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

} // namespace aiui
