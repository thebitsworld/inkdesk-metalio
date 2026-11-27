#include "library_view.h"

#include "battery_icon.h"
#include "fonts.h"
#include "metalio_bsp.h"
#include "settings.h"
#include "thumbnail.h"
#include "txt_book.h"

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
// Grid of covers: 3 x 3 cells, the cover in a box, the title under it.
constexpr int kGridCols = 3, kGridRows = 3;
constexpr int kCellW = (METALIO_LOGICAL_W - 2 * kMarginX) / kGridCols;
constexpr int kCellH = 300;
constexpr int kCoverW = 150, kCoverH = 212;

// ".txt" or ".epub" (any case); also skips hidden and macOS "._" files.
bool IsBook(const std::string& name) {
    if (name.empty() || name[0] == '.') return false;
    const size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || dot == 0) return false;
    std::string ext = name.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    return ext == ".txt" || ext == ".epub";
}

std::string Stem(const std::string& name) {
    return name.substr(0, name.find_last_of('.'));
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
                if (!IsBook(name)) continue;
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

bool LibraryView::Grid() const {
    return Settings::Get().Index(Setting::kLibraryView) == 0;
}

int LibraryView::PerPage() const {
    return Grid() ? kGridCols * kGridRows : kRows;
}

int LibraryView::PageCount() const {
    return std::max(1, static_cast<int>((entries_.size() + PerPage() - 1) / PerPage()));
}

void LibraryView::ViewChanged() {
    // The page holding the first book of the old page (the old view's size).
    const int old_per_page = Grid() ? kRows : kGridCols * kGridRows;
    page_ = std::min(page_ * old_per_page / PerPage(), PageCount() - 1);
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
    // Header buttons: reading stats, settings, and hand the card to a PC over USB.
    auto button = [&](const char* label, int right) {
        const int w = ui_.MeasureLine(label) + 32;
        const int x = right - w;
        metalio_panel_fill_rect(x, kUsbTop, w, kUsbH, 0);
        metalio_panel_fill_rect(x + 3, kUsbTop + 3, w - 6, kUsbH - 6, 15);
        ui_.DrawLine(label, x + 16, kHeaderBaseline);
        return x;
    };
    usb_x_ = button("USB", METALIO_LOGICAL_W - kMarginX);
    settings_x_ = button("Cài đặt", usb_x_ - 16);
    stats_x_ = button("Thống kê", settings_x_ - 16);
    metalio_panel_fill_rect(kMarginX, kListTop - 16, METALIO_LOGICAL_W - 2 * kMarginX, 3, 0);

    if (Grid()) DrawGrid();
    else DrawList();

    DrawBattery(ui_, METALIO_LOGICAL_W - kMarginX - 180, kFooterBaseline); // room for "Sạc 100%"
    char footer[80];
    if (!sd_mounted_) {
        snprintf(footer, sizeof(footer), "Không đọc được thẻ nhớ");
    } else if (entries_.size() == 1) {
        snprintf(footer, sizeof(footer), "Chép tệp .txt/.epub vào thư mục books");
    } else {
        snprintf(footer, sizeof(footer), "Trang %d/%d", page_ + 1, PageCount());
    }
    metalio_panel_fill_rect(kMarginX, kFooterBaseline - ui_.Ascender() - 14, METALIO_LOGICAL_W - 2 * kMarginX, 1, 8);
    const int footer_w = ui_.DrawLine(footer, kMarginX, kFooterBaseline);
    // Switch the view: "Danh sách" in the grid, "Bìa sách" in the list.
    const char* other = Grid() ? "Danh sách" : "Bìa sách";
    view_w_ = ui_.MeasureLine(other) + 24;
    view_x_ = std::max(kMarginX + footer_w + 24, METALIO_LOGICAL_W / 2 - view_w_ / 2);
    metalio_panel_fill_rect(view_x_, kFooterBaseline - ui_.Ascender() - 6, view_w_, 2, 6);
    metalio_panel_fill_rect(view_x_, kFooterBaseline + 12, view_w_, 2, 6);
    metalio_panel_fill_rect(view_x_, kFooterBaseline - ui_.Ascender() - 6, 2, ui_.Ascender() + 20, 6);
    metalio_panel_fill_rect(view_x_ + view_w_ - 2, kFooterBaseline - ui_.Ascender() - 6, 2, ui_.Ascender() + 20, 6);
    ui_.DrawLine(other, view_x_ + 12, kFooterBaseline);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

void LibraryView::DrawList() {
    const int first = page_ * kRows;
    const int last = std::min(static_cast<int>(entries_.size()), first + kRows);
    for (int i = first; i < last; ++i) {
        const Entry& e = entries_[i];
        const int top = kListTop + (i - first) * kRowH;
        const int baseline = top + kRowH / 2 + ui_.Ascender() / 2 - 4;
        const std::string size = e.path.empty() ? "" : HumanSize(e.bytes);
        const int size_w = size.empty() ? 0 : ui_.MeasureLine(size.c_str());
        const std::string title = EllipsizeLine(ui_, e.title, METALIO_LOGICAL_W - 2 * kMarginX - size_w - 24);
        ui_.DrawLine(title.c_str(), kMarginX, baseline);
        if (!size.empty()) ui_.DrawLine(size.c_str(), METALIO_LOGICAL_W - kMarginX - size_w, baseline);
        metalio_panel_fill_rect(kMarginX, top + kRowH - 1, METALIO_LOGICAL_W - 2 * kMarginX, 1, 10);
    }
}

void LibraryView::DrawGrid() {
    const int per_page = kGridCols * kGridRows;
    const int first = page_ * per_page;
    const int last = std::min(static_cast<int>(entries_.size()), first + per_page);
    for (int i = first; i < last; ++i) {
        const Entry& e = entries_[i];
        const int cell = i - first;
        const int cx = kMarginX + (cell % kGridCols) * kCellW, top = kListTop + (cell / kGridCols) * kCellH;
        const int bx = cx + (kCellW - kCoverW) / 2, by = top + 12;
        Thumbnail thumb;
        bool have = !e.path.empty() && thumb.Load(e.path);
        if (!have && !e.path.empty() && IsEpubPath(e.path) && no_cover_.count(e.path) == 0) {
            // Not opened yet: the cover straight from the file, kept for next time.
            thumb = Thumbnail::FromEpub(e.path, kCoverW, kCoverH);
            have = thumb.w > 0;
            if (have) thumb.Save(e.path);
            else no_cover_.insert(e.path); // not again this session
        }
        if (have) {
            // The cover centred in its box, framed.
            const int x = bx + (kCoverW - thumb.w) / 2, y = by + (kCoverH - thumb.h) / 2;
            thumb.Draw(x, y);
            metalio_panel_fill_rect(x - 2, y - 2, thumb.w + 4, 2, 0);
            metalio_panel_fill_rect(x - 2, y + thumb.h, thumb.w + 4, 2, 0);
            metalio_panel_fill_rect(x - 2, y - 2, 2, thumb.h + 4, 0);
            metalio_panel_fill_rect(x + thumb.w, y - 2, 2, thumb.h + 4, 0);
        } else {
            // No cover yet: the title, a few words a line, in a gray frame.
            metalio_panel_fill_rect(bx, by, kCoverW, kCoverH, 14);
            metalio_panel_fill_rect(bx, by, kCoverW, 2, 6);
            metalio_panel_fill_rect(bx, by + kCoverH - 2, kCoverW, 2, 6);
            metalio_panel_fill_rect(bx, by, 2, kCoverH, 6);
            metalio_panel_fill_rect(bx + kCoverW - 2, by, 2, kCoverH, 6);
            std::vector<std::string> lines;
            std::string line, word;
            for (char c : e.title + " ") {
                if (c != ' ' && c != '_' && c != '-') {
                    word += c;
                    continue;
                }
                if (word.empty()) continue;
                const std::string tried = line.empty() ? word : line + " " + word;
                if (!line.empty() && ui_.MeasureLine(tried.c_str()) > kCoverW - 20) {
                    lines.push_back(line);
                    line = word;
                } else {
                    line = tried;
                }
                word.clear();
            }
            if (!line.empty()) lines.push_back(line);
            if (lines.size() > 5) lines.resize(5);
            const int step = ui_.Ascender() + 14;
            int y = by + kCoverH / 2 - static_cast<int>(lines.size()) * step / 2 + ui_.Ascender();
            for (const std::string& l : lines) {
                const std::string fit = EllipsizeLine(ui_, l, kCoverW - 12);
                ui_.DrawLine(fit.c_str(), bx + (kCoverW - ui_.MeasureLine(fit.c_str())) / 2, y);
                y += step;
            }
        }
        const std::string title = EllipsizeLine(ui_, e.title, kCellW - 12);
        ui_.DrawLine(title.c_str(), cx + (kCellW - ui_.MeasureLine(title.c_str())) / 2, by + kCoverH + 44);
    }
}

bool LibraryView::HitUsbButton(int x, int y) const {
    return x >= usb_x_ - 8 && y >= kUsbTop - 20 && y <= kUsbTop + kUsbH + 20;
}

bool LibraryView::HitStatsButton(int x, int y) const {
    return x >= stats_x_ - 20 && x < settings_x_ - 8 && y >= kUsbTop - 20 && y <= kUsbTop + kUsbH + 20;
}

bool LibraryView::HitSettingsButton(int x, int y) const {
    return x >= settings_x_ - 20 && x < usb_x_ - 8 && y >= kUsbTop - 20 && y <= kUsbTop + kUsbH + 20;
}

const std::string* LibraryView::Hit(int x, int y) const {
    if (x < kMarginX || x > METALIO_LOGICAL_W - kMarginX || y < kListTop) return nullptr;
    int i;
    if (Grid()) {
        const int col = (x - kMarginX) / kCellW, row = (y - kListTop) / kCellH;
        if (col >= kGridCols || row >= kGridRows) return nullptr;
        i = page_ * kGridCols * kGridRows + row * kGridCols + col;
    } else {
        const int row = (y - kListTop) / kRowH;
        if (row >= kRows) return nullptr;
        i = page_ * kRows + row;
    }
    if (i >= static_cast<int>(entries_.size())) return nullptr;
    return &entries_[i].path;
}

bool LibraryView::HitViewButton(int x, int y) const {
    return x >= view_x_ - 16 && x < view_x_ + view_w_ + 16 && y >= kFooterBaseline - 60;
}
