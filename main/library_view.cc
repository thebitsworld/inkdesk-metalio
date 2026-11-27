#include "library_view.h"

#include "fonts.h"
#include "metalio_bsp.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <dirent.h>
#include <sys/stat.h>

#include <esp_log.h>

#define TAG "Library"

namespace {

constexpr int kMarginX = 40;
constexpr int kHeaderBaseline = 84;
constexpr int kListTop = 130;
constexpr int kRowH = 92;
constexpr int kRows = 10;
constexpr int kFooterBaseline = METALIO_LOGICAL_H - 36;
constexpr int kUsbTop = 36;
constexpr int kUsbH = 66;

bool HasTxtExtension(const std::string& name) {
    if (name.size() < 5 || name[0] == '.') return false; // also skips macOS "._" files
    std::string ext = name.substr(name.size() - 4);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    return ext == ".txt";
}

std::string Stem(const std::string& name) {
    return name.substr(0, name.size() - 4);
}

std::string HumanSize(size_t bytes) {
    char buf[24];
    if (bytes >= 1024 * 1024) {
        snprintf(buf, sizeof(buf), "%.1f MB", bytes / (1024.0 * 1024.0));
    } else {
        snprintf(buf, sizeof(buf), "%u KB", static_cast<unsigned>((bytes + 1023) / 1024));
    }
    return buf;
}

} // namespace

LibraryView::LibraryView() : ui_(UiFont()) {}

void LibraryView::Scan(bool sd_mounted) {
    sd_mounted_ = sd_mounted;
    entries_.clear();
    if (sd_mounted) {
        for (const std::string& dir : {std::string(METALIO_SD_MOUNT) + "/books", std::string(METALIO_SD_MOUNT)}) {
            DIR* d = opendir(dir.c_str());
            if (d == nullptr) continue;
            while (dirent* e = readdir(d)) {
                const std::string name = e->d_name;
                if (!HasTxtExtension(name)) continue;
                const std::string path = dir + "/" + name;
                struct stat st = {};
                if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
                entries_.push_back({path, Stem(name), static_cast<size_t>(st.st_size)});
            }
            closedir(d);
        }
        std::sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) { return a.title < b.title; });
    }
    entries_.push_back({kSample, "Trang thử chữ (có sẵn)", 0});
    page_ = 0;
    ESP_LOGI(TAG, "%u books (sd %s)", static_cast<unsigned>(entries_.size() - 1), sd_mounted ? "mounted" : "missing");
}

int LibraryView::PageCount() const {
    return std::max(1, static_cast<int>((entries_.size() + kRows - 1) / kRows));
}

void LibraryView::Page(int delta) {
    const int next = std::clamp(page_ + delta, 0, PageCount() - 1);
    if (next == page_) return;
    page_ = next;
    Show();
}

void LibraryView::Show() {
    metalio_panel_clear();
    ui_.DrawLine("Thư viện", kMarginX, kHeaderBaseline);
    // Header button: hand the card to a PC over USB.
    const char* usb = "Chép qua USB";
    const int usb_w = ui_.MeasureLine(usb);
    const int bx = METALIO_LOGICAL_W - kMarginX - usb_w - 32;
    metalio_panel_fill_rect(bx, kUsbTop, usb_w + 32, kUsbH, 0);
    metalio_panel_fill_rect(bx + 3, kUsbTop + 3, usb_w + 26, kUsbH - 6, 15);
    ui_.DrawLine(usb, bx + 16, kHeaderBaseline);
    metalio_panel_fill_rect(kMarginX, kListTop - 16, METALIO_LOGICAL_W - 2 * kMarginX, 3, 0);

    const int first = page_ * kRows;
    const int last = std::min(static_cast<int>(entries_.size()), first + kRows);
    for (int i = first; i < last; ++i) {
        const Entry& e = entries_[i];
        const int top = kListTop + (i - first) * kRowH;
        const int baseline = top + kRowH / 2 + ui_.Ascender() / 2 - 4;
        const std::string size = e.path.empty() ? "" : HumanSize(e.bytes);
        const int size_w = size.empty() ? 0 : ui_.MeasureLine(size.c_str());
        const int max_title = METALIO_LOGICAL_W - 2 * kMarginX - size_w - 24;
        std::string title = e.title;
        while (!title.empty() && ui_.MeasureLine(title.c_str()) > max_title) {
            do {
                title.pop_back();
            } while (!title.empty() && (static_cast<uint8_t>(title.back()) & 0xC0) == 0x80);
            if (!title.empty()) title.pop_back();
            if (ui_.MeasureLine((title + "…").c_str()) <= max_title) {
                title += "…";
                break;
            }
        }
        ui_.DrawLine(title.c_str(), kMarginX, baseline);
        if (!size.empty()) ui_.DrawLine(size.c_str(), METALIO_LOGICAL_W - kMarginX - size_w, baseline);
        metalio_panel_fill_rect(kMarginX, top + kRowH - 1, METALIO_LOGICAL_W - 2 * kMarginX, 1, 10);
    }

    char footer[80];
    if (!sd_mounted_) {
        snprintf(footer, sizeof(footer), "Không đọc được thẻ nhớ");
    } else if (entries_.size() == 1) {
        snprintf(footer, sizeof(footer), "Chép tệp .txt vào thư mục books");
    } else {
        snprintf(footer, sizeof(footer), "Trang %d/%d", page_ + 1, PageCount());
    }
    metalio_panel_fill_rect(kMarginX, kFooterBaseline - ui_.Ascender() - 14, METALIO_LOGICAL_W - 2 * kMarginX, 1, 8);
    ui_.DrawLine(footer, kMarginX, kFooterBaseline);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

bool LibraryView::HitUsbButton(int x, int y) const {
    // Generous target: the right half of the header band.
    return x >= METALIO_LOGICAL_W / 2 && y >= kUsbTop - 20 && y <= kUsbTop + kUsbH + 20;
}

const std::string* LibraryView::Hit(int x, int y) const {
    if (x < kMarginX || x > METALIO_LOGICAL_W - kMarginX || y < kListTop) return nullptr;
    const int row = (y - kListTop) / kRowH;
    const int i = page_ * kRows + row;
    if (row >= kRows || i >= static_cast<int>(entries_.size())) return nullptr;
    return &entries_[i].path;
}
