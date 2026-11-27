#include "highlights_view.h"

#include "fonts.h"
#include "metalio_bsp.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace {

constexpr int kMarginX = 40;
constexpr int kHeaderBaseline = 84;
constexpr int kListTop = 130;
constexpr int kRowH = 136;
constexpr int kRows = 7;
constexpr int kFooterBaseline = METALIO_LOGICAL_H - 36;

std::string OneLine(std::string s) {
    for (char& c : s) {
        if (c == '\n') c = ' ';
    }
    return s;
}

} // namespace

HighlightsView::HighlightsView() : ui_(UiFont()) {}

int HighlightsView::PageCount() const {
    const int n = highlights_ ? static_cast<int>(highlights_->Items().size()) : 0;
    return std::max(1, (n + kRows - 1) / kRows);
}

void HighlightsView::Open(const Highlights* highlights, const TxtBook* book, size_t position) {
    highlights_ = highlights;
    book_ = book;
    // Start on the page of the last highlight at or before the reading position.
    int at = 0;
    const auto& items = highlights->Items();
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        if (items[i].begin <= position) at = i;
    }
    page_ = at / kRows;
    Show();
}

void HighlightsView::Page(int delta) {
    const int next = std::clamp(page_ + delta, 0, PageCount() - 1);
    if (next == page_) return;
    page_ = next;
    Show();
}

void HighlightsView::Show() {
    const auto& items = highlights_->Items();
    metalio_panel_clear();
    char header[48];
    snprintf(header, sizeof(header), "‹ Tô sáng (%u)", static_cast<unsigned>(items.size()));
    ui_.DrawLine(header, kMarginX, kHeaderBaseline);
    metalio_panel_fill_rect(kMarginX, kListTop - 16, METALIO_LOGICAL_W - 2 * kMarginX, 3, 0);

    const int width = METALIO_LOGICAL_W - 2 * kMarginX - 20;
    if (items.empty()) {
        ui_.DrawLine("Chưa có đoạn nào được tô sáng.", kMarginX, kListTop + 60);
        ui_.DrawLine("Nhấn giữ một từ trên trang để chọn.", kMarginX, kListTop + 120);
    }
    const int first = page_ * kRows;
    const int last = std::min(static_cast<int>(items.size()), first + kRows);
    for (int i = first; i < last; ++i) {
        const Highlight& h = items[i];
        const int top = kListTop + (i - first) * kRowH;
        metalio_panel_fill_rect(kMarginX, top + 22, 6, kRowH - 44, 10); // gray bar: a highlight
        const std::string quote = EllipsizeLine(ui_, "“" + OneLine(h.quote) + "”", width);
        ui_.DrawLine(quote.c_str(), kMarginX + 20, top + 54);
        const TocEntry* chapter = nullptr;
        for (const TocEntry& e : book_->Toc()) {
            if (e.offset <= h.begin && (chapter == nullptr || e.offset >= chapter->offset)) chapter = &e;
        }
        const unsigned pct =
            book_->Size() ? static_cast<unsigned>(static_cast<uint64_t>(h.begin) * 100 / book_->Size()) : 0;
        char meta_pct[16];
        snprintf(meta_pct, sizeof(meta_pct), "%u%%", pct);
        std::string meta = meta_pct;
        if (!h.found) meta += " · không còn tìm thấy";
        else if (!h.note.empty()) meta += " · Ghi chú: " + OneLine(h.note);
        else if (chapter) meta += " · " + StripStyleMarks(chapter->label);
        meta = EllipsizeLine(ui_, meta, width);
        ui_.DrawLine(meta.c_str(), kMarginX + 20, top + 104);
        metalio_panel_fill_rect(kMarginX, top + kRowH - 1, METALIO_LOGICAL_W - 2 * kMarginX, 1, 10);
    }

    char footer[48];
    snprintf(footer, sizeof(footer), "Trang %d/%d", page_ + 1, PageCount());
    metalio_panel_fill_rect(kMarginX, kFooterBaseline - ui_.Ascender() - 14, METALIO_LOGICAL_W - 2 * kMarginX, 1, 8);
    ui_.DrawLine(footer, kMarginX, kFooterBaseline);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

const Highlight* HighlightsView::Hit(int x, int y) const {
    if (highlights_ == nullptr || x < kMarginX || x > METALIO_LOGICAL_W - kMarginX || y < kListTop) return nullptr;
    const int row = (y - kListTop) / kRowH;
    const int i = page_ * kRows + row;
    if (row >= kRows || i >= static_cast<int>(highlights_->Items().size())) return nullptr;
    const Highlight& h = highlights_->Items()[i];
    return h.found ? &h : nullptr;
}

bool HighlightsView::HitBack(int x, int y) const {
    (void)x;
    return y < kListTop - 16;
}
