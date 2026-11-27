#include "reader_view.h"

#include "fonts.h"

#include <cstdio>
#include <string>

#include <esp_log.h>
#include <esp_timer.h>

#define TAG "Reader"

namespace {

constexpr TextBox kPageBox = {40, 48, METALIO_LOGICAL_W - 80, METALIO_LOGICAL_H - 48 - 90};
constexpr int kFooterBaseline = METALIO_LOGICAL_H - 36;
constexpr int kCleanEvery = 8;
constexpr size_t kBackStep = 6000; // bytes to back up when paging before the resume point
constexpr size_t kAhead = 16 * 1024; // text needed after a page start (a page is a few KB)
// Pictures are scaled to the text box when a book is converted.
static_assert(kPageBox.w == kBookImageMaxW && kPageBox.h == kBookImageMaxH, "update kBookImageMax* and kCacheVersion");

// Cut a UTF-8 string to fit `max_w` pixels, adding an ellipsis.
std::string Ellipsize(TextPage& font, const std::string& s, int max_w) {
    if (font.MeasureLine(s.c_str()) <= max_w) return s;
    std::string out = s;
    while (!out.empty()) {
        do {
            out.pop_back();
        } while (!out.empty() && (static_cast<uint8_t>(out.back()) & 0xC0) == 0x80);
        if (!out.empty()) out.pop_back(); // drop the lead byte too
        if (font.MeasureLine((out + "…").c_str()) <= max_w) return out + "…";
    }
    return out;
}

} // namespace

ReaderView::ReaderView() : body_(ReaderFont(), HeadingFont()), ui_(UiFont()) {
    body_.SetStyleFonts(ReaderItalicFont(), ReaderBoldFont(), ReaderBoldItalicFont());
    body_.SetImageReader([this](uint32_t offset, size_t bytes, uint8_t* out) {
        return book_ != nullptr && book_->ReadImage(offset, bytes, out);
    });
}

void ReaderView::Open(const TxtBook* book) {
    book_ = book;
    starts_.assign(1, book->LoadPosition());
    index_ = 0;
    at_end_ = false;
    ESP_LOGI(TAG, "open \"%s\" at byte %u of %u", book->Title().c_str(), static_cast<unsigned>(starts_[0]),
             static_cast<unsigned>(book->Size()));
}

bool ReaderView::AddPagesBefore() {
    const size_t first = starts_.front();
    if (first == 0) return false;
    // Start at a paragraph boundary some way back and lay pages out forward
    // until the known start; the page breaks may differ slightly from the
    // first reading, as in most reflowing readers. Offsets into `text` are
    // relative to the window `base`; page starts are book offsets.
    const size_t back = first > kBackStep ? first - kBackStep : 0;
    size_t base = 0;
    const std::string& text = book_->Window(back, first + kAhead, &base);
    if (back < base || first > base + text.size()) return false; // card unreadable
    size_t from = back - base;
    while (from > 0 && text[from - 1] != '\n') --from;
    std::vector<size_t> before;
    size_t s = from;
    while (s < first - base) {
        before.push_back(base + s);
        const size_t next = body_.MeasurePage(text, s, kPageBox, style_);
        if (next <= s) break;
        s = next;
    }
    if (before.empty()) return false;
    starts_.insert(starts_.begin(), before.begin(), before.end());
    index_ += before.size();
    return true;
}

void ReaderView::Show(metalio_refresh_t refresh) {
    const int64_t t0 = esp_timer_get_time();
    const size_t total = book_->Size();
    const size_t start = starts_[index_];
    size_t base = 0;
    const std::string& text = book_->Window(start, start + kAhead, &base);
    const int64_t t_read = esp_timer_get_time();
    metalio_panel_clear();
    const bool readable =
        start >= base && start - base <= text.size() && (start < base + text.size() || base + text.size() >= total);
    size_t next = start;
    if (readable) {
        next = base + body_.DrawPage(text, start - base, kPageBox, style_);
        if (index_ + 1 == starts_.size() && next < total) starts_.push_back(next);
        at_end_ = next >= total;
    } else {
        ui_.DrawLine("Không đọc được sách trên thẻ nhớ.", kPageBox.x, kPageBox.y + ui_.Ascender());
        at_end_ = true; // no next page to go to
    }

    // Footer: percentage read, then the current chapter (or the title).
    const unsigned pct = total == 0 ? 100 : static_cast<unsigned>(static_cast<uint64_t>(next) * 100 / total);
    char left[24];
    snprintf(left, sizeof(left), "%u%%", pct);
    const int left_w = ui_.DrawLine(left, kPageBox.x, kFooterBaseline);
    const int title_x = kPageBox.x + left_w + 24;
    const TocEntry* chapter = CurrentChapter();
    const std::string title =
        Ellipsize(ui_, chapter ? chapter->label : book_->Title(), kPageBox.x + kPageBox.w - title_x);
    ui_.DrawLine(title.c_str(), kPageBox.x + kPageBox.w - ui_.MeasureLine(title.c_str()), kFooterBaseline);
    metalio_panel_fill_rect(kPageBox.x, kFooterBaseline - ui_.Ascender() - 14, kPageBox.w, 1, 8);
    const int64_t t1 = esp_timer_get_time();

    metalio_panel_refresh(refresh);
    book_->SavePosition(starts_[index_]);
    ESP_LOGI(TAG, "page at byte %u (%u%%): read %lld ms, layout+draw %lld ms, refresh %lld ms",
             static_cast<unsigned>(starts_[index_]), pct, static_cast<long long>((t_read - t0) / 1000),
             static_cast<long long>((t1 - t_read) / 1000), static_cast<long long>((esp_timer_get_time() - t1) / 1000));
}

void ReaderView::Turn(int delta) {
    if (delta > 0) {
        if (at_end_) return;
        ++index_;
    } else {
        if (index_ == 0 && !AddPagesBefore()) return;
        --index_;
    }
    const bool clean = ++turns_ % kCleanEvery == 0;
    Show(clean ? METALIO_REFRESH_CLEAN : METALIO_REFRESH_GRAY);
}

const TocEntry* ReaderView::CurrentChapter() const {
    const TocEntry* best = nullptr;
    const size_t pos = Position();
    for (const TocEntry& e : book_->Toc()) {
        if (e.offset <= pos && (best == nullptr || e.offset >= best->offset)) best = &e;
    }
    return best;
}

size_t ReaderView::Position() const {
    return starts_.empty() ? 0 : starts_[index_];
}

void ReaderView::JumpTo(size_t offset) {
    starts_.assign(1, offset);
    index_ = 0;
    at_end_ = false;
    Show(METALIO_REFRESH_CLEAN);
}
