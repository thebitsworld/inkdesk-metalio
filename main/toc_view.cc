#include "toc_view.h"

#include "fonts.h"
#include "metalio_bsp.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace {

constexpr int kMarginX = 40;
constexpr int kHeaderBaseline = 84;
constexpr int kListTop = 130;
constexpr int kRowH = 92;
constexpr int kRows = 10;
constexpr int kIndent = 28;
constexpr int kFooterBaseline = METALIO_LOGICAL_H - 36;

std::string Ellipsize(TextPage& font, std::string s, int max_w) {
    if (font.MeasureLine(s.c_str()) <= max_w) return s;
    while (!s.empty()) {
        do {
            s.pop_back();
        } while (!s.empty() && (static_cast<uint8_t>(s.back()) & 0xC0) == 0x80);
        if (!s.empty()) s.pop_back();
        if (font.MeasureLine((s + "…").c_str()) <= max_w) return s + "…";
    }
    return s;
}

} // namespace

TocView::TocView() : ui_(UiFont()) {}

int TocView::PageCount() const {
    const int n = toc_ ? static_cast<int>(toc_->size()) : 0;
    return std::max(1, (n + kRows - 1) / kRows);
}

void TocView::Open(const std::vector<TocEntry>* toc, size_t position) {
    toc_ = toc;
    current_ = -1;
    for (int i = 0; i < static_cast<int>(toc->size()); ++i) {
        if ((*toc)[i].offset <= position && (current_ < 0 || (*toc)[i].offset >= (*toc)[current_].offset)) current_ = i;
    }
    page_ = current_ < 0 ? 0 : current_ / kRows;
    Show();
}

void TocView::Page(int delta) {
    const int next = std::clamp(page_ + delta, 0, PageCount() - 1);
    if (next == page_) return;
    page_ = next;
    Show();
}

void TocView::Show() {
    metalio_panel_clear();
    ui_.DrawLine("‹ Mục lục", kMarginX, kHeaderBaseline);
    metalio_panel_fill_rect(kMarginX, kListTop - 16, METALIO_LOGICAL_W - 2 * kMarginX, 3, 0);

    const int n = static_cast<int>(toc_->size());
    if (n == 0) {
        ui_.DrawLine("Sách này không có mục lục.", kMarginX, kListTop + kRowH / 2 + ui_.Ascender() / 2);
    }
    const int first = page_ * kRows;
    const int last = std::min(n, first + kRows);
    for (int i = first; i < last; ++i) {
        const TocEntry& e = (*toc_)[i];
        const int top = kListTop + (i - first) * kRowH;
        const int baseline = top + kRowH / 2 + ui_.Ascender() / 2 - 4;
        const int x = kMarginX + 20 + std::min(e.depth, 4) * kIndent;
        const std::string label = Ellipsize(ui_, e.label, METALIO_LOGICAL_W - kMarginX - x);
        if (i == current_) metalio_panel_fill_rect(kMarginX, top + 18, 6, kRowH - 36, 0); // current chapter
        ui_.DrawLine(label.c_str(), x, baseline);
        metalio_panel_fill_rect(kMarginX, top + kRowH - 1, METALIO_LOGICAL_W - 2 * kMarginX, 1, 10);
    }

    char footer[48];
    snprintf(footer, sizeof(footer), "Trang %d/%d", page_ + 1, PageCount());
    metalio_panel_fill_rect(kMarginX, kFooterBaseline - ui_.Ascender() - 14, METALIO_LOGICAL_W - 2 * kMarginX, 1, 8);
    ui_.DrawLine(footer, kMarginX, kFooterBaseline);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

const TocEntry* TocView::Hit(int x, int y) const {
    if (toc_ == nullptr || x < kMarginX || x > METALIO_LOGICAL_W - kMarginX || y < kListTop) return nullptr;
    const int row = (y - kListTop) / kRowH;
    const int i = page_ * kRows + row;
    if (row >= kRows || i >= static_cast<int>(toc_->size())) return nullptr;
    return &(*toc_)[i];
}

bool TocView::HitBack(int x, int y) const {
    (void)x;
    return y < kListTop - 16;
}
