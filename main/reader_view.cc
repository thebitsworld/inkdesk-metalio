#include "reader_view.h"

#include "ui.h"

#include "battery_icon.h"
#include "fonts.h"
#include "sd_fonts.h"
#include "metalio_rtc.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <string>

#include <esp_log.h>
#include <esp_timer.h>

#define TAG "Reader"

namespace {

constexpr int kPageTop = 48;
constexpr int kPageH = METALIO_LOGICAL_H - 48 - 90;
constexpr int kFooterBaseline = METALIO_LOGICAL_H - 36;
constexpr size_t kBackStep = 6000; // bytes to back up when paging before the resume point
constexpr size_t kAhead = 16 * 1024; // text needed after a page start (a page is a few KB)
constexpr uint8_t kHighlightGray = 13; // light: black text stays crisp
constexpr uint8_t kSelectionGray = 10;
constexpr int kBarTop = METALIO_LOGICAL_H - 90; // the action bar covers the footer
constexpr int kWordSlop = 40;                   // pixels around a word that still pick it
constexpr int kChromeX = 40; // footer, menu and note box keep this margin whatever the text's

// Reader menu sheet (y from kMenuTop to the bottom), rows top to bottom.
constexpr int kW = METALIO_LOGICAL_W, kH = METALIO_LOGICAL_H;
constexpr int kMenuTop = 476; // one row higher for the text tone (darkness, contrast)
constexpr int kMenuChapterBase = kMenuTop + 56;   // chapter title and percentage
constexpr int kMenuBarY = kMenuTop + 104;         // progress track (touch it to jump)
constexpr int kMenuBarTouch = 44;                 // touch band around the track
constexpr int kMenuNavTop = kMenuTop + 150;       // "‹ Chương" | "Mục lục" | "Chương ›"
constexpr int kMenuRowH = 84;
constexpr int kMenuStepTop = kMenuNavTop + kMenuRowH + 12; // size, spacing, margin rows
constexpr int kMenuToneTop = kMenuStepTop + 3 * kMenuRowH;  // Độ đậm | Tương phản
constexpr int kMenuToggleTop = kMenuToneTop + kMenuRowH + 8;
constexpr int kToneBoxW = 50, kToneValueW = 42;              // the tone row's − value +
constexpr int kStepBoxW = 92;                     // the − and + boxes
constexpr int kPlusX = kW - kChromeX - kStepBoxW;
constexpr int kValueW = 120;
constexpr int kMinusX = kPlusX - kValueW - kStepBoxW;

// The three stepper rows and the three cycling buttons of the menu.
constexpr Setting kStepRows[] = {Setting::kFontSize, Setting::kLineSpacing, Setting::kMargin};
constexpr Setting kToggles[] = {Setting::kAlign, Setting::kIndent, Setting::kParagraphGap, Setting::kFontFamily,
                                Setting::kTextSmooth};
constexpr int kToggleCount = 5;
constexpr Setting kToneRow[] = {Setting::kTextDarkness, Setting::kTextContrast};

// Where the tone row's half `i` has its − and + boxes.
int ToneEnd(int i) { return i == 0 ? kW / 2 - 20 : kW - kChromeX; }
int ToneMinusX(int i) { return ToneEnd(i) - 2 * kToneBoxW - kToneValueW; }
int TonePlusX(int i) { return ToneEnd(i) - kToneBoxW; }
constexpr int kRowX = 24; // the rows of four buttons use more of the width
// Bookmark ribbon at the top right of the page, and its touch zone.
constexpr int kRibbonX = kW - 64, kRibbonW = 28, kRibbonH = 42;
constexpr int kCornerW = 110, kCornerH = 100;
// Bookmark and search buttons of the menu, right of the chapter row.
constexpr int kMenuMarkX = kW - kChromeX - 44;
constexpr int kMenuSearchX = kMenuMarkX - 64;
constexpr int kMenuSyncX = kMenuSearchX - 64;
// "AI" (Giải thích / Dịch / Tóm tắt the page) left of the search or sync icon.
int MenuAiX(bool sync) { return (sync ? kMenuSyncX : kMenuSearchX) - 70; }

// A ribbon hanging from y: a band with a notch cut at its foot.
void DrawRibbon(int x, int y, int w, int h, bool filled) {
    const int notch = w / 2;
    for (int row = 0; row < h; ++row) {
        const int cut = row > h - notch ? row - (h - notch) : 0; // notch depth on this row
        if (filled) {
            metalio_panel_fill_rect(x, y + row, notch - cut, 1, 0);
            metalio_panel_fill_rect(x + notch + cut, y + row, w - notch - cut, 1, 0);
        } else {
            metalio_panel_fill_rect(x, y + row, 2, 1, 0);
            metalio_panel_fill_rect(x + w - 2, y + row, 2, 1, 0);
            if (cut > 0) {
                metalio_panel_fill_rect(x + notch - cut, y + row, 2, 1, 0);
                metalio_panel_fill_rect(x + notch + cut - 1, y + row, 2, 1, 0);
            }
        }
    }
    if (!filled) metalio_panel_fill_rect(x, y, w, 2, 0);
}

// A magnifying glass: a ring and a handle, centred on cx, cy.
void DrawSearchIcon(int cx, int cy) {
    constexpr int kR = 12, kT = 3;
    for (int dy = -kR; dy <= kR; ++dy) {
        for (int dx = -kR; dx <= kR; ++dx) {
            const int d = dx * dx + dy * dy;
            if (d <= kR * kR && d > (kR - kT) * (kR - kT)) metalio_panel_pixel(cx - 4 + dx, cy - 4 + dy, 0);
        }
    }
    for (int i = 0; i < 12; ++i) metalio_panel_fill_rect(cx + 3 + i, cy + 3 + i, 4, 4, 0);
}

// Sync: two arcs of a ring, each ending in an arrowhead (as a "refresh" sign).
void DrawSyncIcon(int cx, int cy) {
    constexpr int kR = 13, kT = 3;
    for (int dy = -kR; dy <= kR; ++dy) {
        for (int dx = -kR; dx <= kR; ++dx) {
            const int d = dx * dx + dy * dy;
            if (d > kR * kR || d <= (kR - kT) * (kR - kT)) continue;
            // Gaps at the upper right and lower left, where the arrows point.
            if ((dx > 2 && dy < -2 && dx > -dy - 6 && dx < -dy + 6) || (dx < -2 && dy > 2 && -dx > dy - 6 && -dx < dy + 6)) {
                continue;
            }
            metalio_panel_pixel(cx + dx, cy + dy, 0);
        }
    }
    for (int i = 0; i < 7; ++i) { // arrowheads: small triangles at the gaps
        metalio_panel_fill_rect(cx + kR - 3 - i, cy - kR + 2 + i, 2 * i + 1 > 9 ? 9 : 2 * i + 1, 1, 0);
        metalio_panel_fill_rect(cx - kR - 5 + i, cy + kR - 2 - i, 2 * i + 1 > 9 ? 9 : 2 * i + 1, 1, 0);
    }
}

void Box(int x, int y, int w, int h, uint8_t gray) {
    metalio_panel_fill_rect(x, y, w, 2, gray);
    metalio_panel_fill_rect(x, y + h - 2, w, 2, gray);
    metalio_panel_fill_rect(x, y, 2, h, gray);
    metalio_panel_fill_rect(x + w - 2, y, 2, h, gray);
}

// Buttons of the selection bar, left to right.
struct BarButton {
    const char* label;
    ReaderView::SelectionAction action;
};
int BarButtons(bool can_remove, BarButton* out) {
    int n = 0;
    out[n++] = {"Tra từ", ReaderView::SelectionAction::Lookup};
    out[n++] = {"Tô sáng", ReaderView::SelectionAction::Highlight};
    out[n++] = {"Ghi chú", ReaderView::SelectionAction::Note};
    out[n++] = {"Hỏi AI", ReaderView::SelectionAction::Ai};
    if (can_remove) out[n++] = {"Xoá", ReaderView::SelectionAction::Remove};
    out[n++] = {"Huỷ", ReaderView::SelectionAction::Cancel};
    return n;
}
// Pictures are scaled at conversion to a 604 px wide box (40 px margins);
// TextPage shrinks them for wider margins and centres them in narrower ones.
static_assert(kPageH == kBookImageMaxH, "update kBookImageMaxH");

} // namespace

ReaderView::ReaderView() : body_(ReaderFont(), HeadingFont()), ui_(UiFont()) {
    body_.SetImageReader([this](uint32_t offset, size_t bytes, uint8_t* out) {
        return book_ != nullptr && book_->ReadImage(offset, bytes, out);
    });
    SetLayout(Settings::Get().Layout());
}

void ReaderView::SetLayout(const ReaderLayout& layout) {
    ReaderFontSet card_fonts;
    const bool from_card = !layout.font_name.empty() && SdFonts::Get().Load(layout.font_name, layout.font_size, &card_fonts);
    const ReaderFontSet& fonts = from_card ? card_fonts : ReaderFonts(layout.family, layout.font_size);
    body_.SetFonts(fonts.regular, fonts.heading);
    body_.SetStyleFonts(fonts.italic, fonts.bold, fonts.bold_italic);
    const int line = fonts.regular->advanceY;
    // "1,0" is the font's own line height (Bitter's already has some air);
    // 1,2 gives the 7-8 px used before this setting.
    style_.line_gap = line * (layout.line_percent - 100) / 100;
    style_.paragraph_gap = layout.paragraph_gap;
    style_.first_line_indent = layout.indent ? line * 9 / 10 : 0;
    style_.justify = layout.justify;
    style_.word_spacing = layout.word_spacing;
    style_.letter_spacing = layout.letter_spacing;
    box_ = {layout.margin, kPageTop, kW - 2 * layout.margin, kPageH};
    if (book_ != nullptr && !starts_.empty()) { // same first byte, new page breaks
        const size_t pos = Position();
        starts_.assign(1, pos);
        index_ = 0;
        at_end_ = false;
    }
    ESP_LOGI(TAG, "layout: %d pt, line %d%% (+%d px), margin %d, %s, indent %d, paragraph +%d", layout.font_size,
             layout.line_percent, style_.line_gap, layout.margin, layout.justify ? "justified" : "left",
             style_.first_line_indent, style_.paragraph_gap);
}

void ReaderView::Open(const TxtBook* book) {
    book_ = book;
    body_.SetHyphenate(book->Hyphenate());
    note_open_ = false;
    selecting_ = false;
    menu_open_ = false;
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
        const size_t next = body_.MeasurePage(text, s, box_, style_);
        if (next <= s) break;
        s = next;
    }
    if (before.empty()) return false;
    starts_.insert(starts_.begin(), before.begin(), before.end());
    index_ += before.size();
    return true;
}

void ReaderView::Show(metalio_refresh_t refresh, bool push) {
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
    note_open_ = false;
    definition_open_ = false;
    page_base_ = base;
    {
        // Highlights and the selection, as offsets into this window.
        std::vector<TextPage::Mark> marks;
        const size_t wend = base + text.size();
        auto add = [&](size_t b, size_t e, uint8_t gray) {
            if (e > base && b < wend) marks.push_back({std::max(b, base) - base, std::min(e, wend) - base, gray});
        };
        if (highlights_ != nullptr) {
            for (const Highlight& h : highlights_->Items()) {
                if (h.found) add(h.begin, h.end, kHighlightGray);
            }
        }
        if (selecting_) add(sel_begin_, sel_end_, kSelectionGray);
        body_.SetMarks(std::move(marks));
    }
    if (readable) {
        next = base + body_.DrawPage(text, start - base, box_, style_);
        if (bookmarks_ != nullptr && bookmarks_->Has(start, std::max(next, start + 1))) {
            DrawRibbon(kRibbonX, 0, kRibbonW, kRibbonH, true);
        }
        if (index_ + 1 == starts_.size() && next < total) starts_.push_back(next);
        at_end_ = next >= total;
    } else {
        ui_.DrawLine("Không đọc được sách trên thẻ nhớ.", box_.x, box_.y + ui_.Ascender());
        at_end_ = true; // no next page to go to
    }

    page_end_ = std::max(next, start + 1);
    const unsigned pct = total == 0 ? 100 : static_cast<unsigned>(static_cast<uint64_t>(next) * 100 / total);
    progress_pct_ = std::min(pct, 100u);
    if (selecting_) {
        // Action bar instead of the footer: one cell per button.
        BarButton buttons[6];
        const int n = BarButtons(can_remove_, buttons);
        metalio_panel_fill_rect(0, kBarTop, METALIO_LOGICAL_W, METALIO_LOGICAL_H - kBarTop, 15);
        metalio_panel_fill_rect(0, kBarTop, METALIO_LOGICAL_W, 3, 0);
        const int cell = METALIO_LOGICAL_W / n;
        for (int i = 0; i < n; ++i) {
            if (i > 0) metalio_panel_fill_rect(i * cell, kBarTop + 16, 2, METALIO_LOGICAL_H - kBarTop - 32, 8);
            const int w = ui_.MeasureLine(buttons[i].label);
            ui_.DrawLine(buttons[i].label, i * cell + (cell - w) / 2, kBarTop + 45 + ui_.Ascender() / 2);
        }
    } else if (menu_open_) {
        DrawMenu(pct);
    } else {
        DrawFooter(pct);
    }
    const int64_t t1 = esp_timer_get_time();

    if (push) metalio_panel_refresh(refresh);
    book_->SavePosition(starts_[index_]);
    ESP_LOGI(TAG, "page at byte %u (%u%%): read %lld ms, layout+draw %lld ms, refresh %lld ms",
             static_cast<unsigned>(starts_[index_]), pct, static_cast<long long>((t_read - t0) / 1000),
             static_cast<long long>((t1 - t_read) / 1000), static_cast<long long>((esp_timer_get_time() - t1) / 1000));
}

void ReaderView::DrawFooter(unsigned pct) {
    // Left and right ends and the progress line as chosen in the settings
    // ("Chân trang ..."). Text sits 36 px above the panel's edge (CrossPoint:
    // descenders at the very edge ghost).
    constexpr int kFooterW = kW - 2 * kChromeX;
    const Settings& cfg = Settings::Get();
    const int left_choice = cfg.Index(Setting::kFooterLeft);   // % and battery, %, battery, clock and battery, none
    const int right_choice = cfg.Index(Setting::kFooterRight); // chapter, title, pages left, none
    const int bar_choice = cfg.Index(Setting::kFooterBar);     // book, chapter, none

    // The chapter around the page: [chapter_begin, chapter_end).
    const TocEntry* chapter = CurrentChapter();
    size_t chapter_begin = chapter ? chapter->offset : 0, chapter_end = book_->Size();
    for (const TocEntry& e : book_->Toc()) {
        if (e.offset > Position() && e.offset < chapter_end) chapter_end = e.offset;
    }

    int left_w = 0;
    if (left_choice == 0 || left_choice == 1) {
        char text[16];
        snprintf(text, sizeof(text), "%u%%", pct);
        left_w = ui_.DrawLine(text, kChromeX, kFooterBaseline);
    }
    if (left_choice == 3 && MetalioRtc_TimeValid()) {
        const time_t now = time(nullptr);
        struct tm local = {};
        localtime_r(&now, &local);
        char text[8];
        strftime(text, sizeof(text), "%H:%M", &local);
        left_w = ui_.DrawLine(text, kChromeX, kFooterBaseline);
    }
    if (left_choice == 0 || left_choice == 2 || left_choice == 3) {
        const int x = kChromeX + (left_w > 0 ? left_w + 24 : 0);
        const int battery_w = DrawBattery(ui_, x, kFooterBaseline);
        if (battery_w > 0) left_w = x - kChromeX + battery_w;
    }

    std::string right;
    if (right_choice == 0) {
        right = chapter ? chapter->label : book_->Title();
    } else if (right_choice == 1) {
        right = book_->Title();
    } else if (right_choice == 2) {
        // Pages left in the chapter, estimated from this page's size (the
        // chapter is not laid out ahead).
        const size_t page_bytes = page_end_ > Position() ? page_end_ - Position() : 1;
        const size_t left_bytes = chapter_end > page_end_ ? chapter_end - page_end_ : 0;
        const size_t pages = (left_bytes + page_bytes - 1) / page_bytes;
        char text[40];
        if (pages == 0) snprintf(text, sizeof(text), "Trang cuối chương");
        else snprintf(text, sizeof(text), "Chương còn ~%u trang", static_cast<unsigned>(pages));
        right = text;
    }
    if (!right.empty()) {
        const int right_x = kChromeX + (left_w > 0 ? left_w + 24 : 0);
        right = EllipsizeLine(ui_, right, kChromeX + kFooterW - right_x);
        ui_.DrawLine(right.c_str(), kChromeX + kFooterW - ui_.MeasureLine(right.c_str()), kFooterBaseline);
    }

    if (bar_choice < 2) {
        int done = static_cast<int>(pct);
        if (bar_choice == 1 && chapter_end > chapter_begin) {
            const size_t at = std::min(std::max(page_end_, chapter_begin), chapter_end);
            done = static_cast<int>(static_cast<uint64_t>(at - chapter_begin) * 100 / (chapter_end - chapter_begin));
        }
        const int line_y = kFooterBaseline - ui_.Ascender() - 14;
        metalio_panel_fill_rect(kChromeX, line_y, kFooterW, 1, 10);
        metalio_panel_fill_rect(kChromeX, line_y - 1, kFooterW * done / 100, 3, 0);
    }
}

void ReaderView::DrawMenu(unsigned pct) {
    metalio_panel_fill_rect(0, kMenuTop, kW, kH - kMenuTop, 15);
    metalio_panel_fill_rect(0, kMenuTop, kW, 3, 0);
    // A grip, as on a sheet that can be pulled down.
    metalio_panel_fill_rect(kW / 2 - 40, kMenuTop + 14, 80, 6, 8);

    // Chapter (or title) and percentage; the progress track under them.
    char right[16];
    snprintf(right, sizeof(right), "%u%%", pct);
    const int rw = ui_.MeasureLine(right);
    const bool marked = bookmarks_ != nullptr && bookmarks_->Has(Position(), page_end_);
    if (bookmarks_ != nullptr && bookmarks_->Enabled()) {
        DrawRibbon(kMenuMarkX + 8, kMenuChapterBase - 34, 26, 40, marked);
    }
    DrawSearchIcon(kMenuSearchX + 20, kMenuChapterBase - 14);
    if (sync_enabled_) DrawSyncIcon(kMenuSyncX + 20, kMenuChapterBase - 14);
    const int ai_x = MenuAiX(sync_enabled_);
    ui::RoundFrame({ai_x, kMenuChapterBase - 36, 56, 40}, 10, 2, ui::kBlack);
    ui::TextCenter(UiSize::kSmallBold, "AI", ai_x + 28, kMenuChapterBase - 7);
    const int right_x = ai_x - 16 - rw;
    ui_.DrawLine(right, right_x, kMenuChapterBase);
    const TocEntry* chapter = CurrentChapter();
    const std::string title = EllipsizeLine(ui_, chapter ? chapter->label : book_->Title(), right_x - 24 - kChromeX);
    ui_.DrawLine(title.c_str(), kChromeX, kMenuChapterBase);
    constexpr int kTrackW = kW - 2 * kChromeX;
    metalio_panel_fill_rect(kChromeX, kMenuBarY - 2, kTrackW, 4, 10);
    const int done = kTrackW * static_cast<int>(pct) / 100;
    metalio_panel_fill_rect(kChromeX, kMenuBarY - 3, done, 6, 0);
    metalio_panel_fill_rect(kChromeX + done - 9, kMenuBarY - 14, 18, 28, 0); // knob
    // Chapter marks on the track (not for books of hundreds of chapters:
    // they would make one gray band).
    const size_t total = book_->Size();
    for (const TocEntry& e : book_->Toc()) {
        if (total == 0 || book_->Toc().size() > 40) break;
        if (e.offset == 0) continue;
        const int x = kChromeX + static_cast<int>(static_cast<uint64_t>(e.offset) * kTrackW / total);
        metalio_panel_fill_rect(x, kMenuBarY + 6, 2, 8, 6);
    }

    // ‹ Chương | Mục lục | Chương ›
    const char* nav[] = {"‹ Chương", "Mục lục", "Dấu trang", "Chương ›"};
    const int cell = (kW - 2 * kRowX) / 4;
    for (int i = 0; i < 4; ++i) {
        const int x = kRowX + i * cell;
        Box(x + 4, kMenuNavTop + 6, cell - 8, kMenuRowH - 12, 6);
        const int w = ui_.MeasureLine(nav[i]);
        ui_.DrawLine(nav[i], x + (cell - w) / 2, kMenuNavTop + kMenuRowH / 2 + ui_.Ascender() / 2);
    }

    // Label   [ − ]  value  [ + ]
    const Settings& cfg = Settings::Get();
    for (int r = 0; r < 3; ++r) {
        const Setting s = kStepRows[r];
        const int top = kMenuStepTop + r * kMenuRowH;
        const int base = top + kMenuRowH / 2 + ui_.Ascender() / 2;
        ui_.DrawLine(cfg.Label(s), kChromeX, base);
        const bool at_min = cfg.Index(s) == 0, at_max = cfg.Index(s) == cfg.Choices(s) - 1;
        Box(kMinusX, top + 8, kStepBoxW, kMenuRowH - 16, at_min ? 11 : 0);
        Box(kPlusX, top + 8, kStepBoxW, kMenuRowH - 16, at_max ? 11 : 0);
        const int cy = top + kMenuRowH / 2;
        metalio_panel_fill_rect(kMinusX + kStepBoxW / 2 - 14, cy - 2, 28, 4, at_min ? 11 : 0);
        metalio_panel_fill_rect(kPlusX + kStepBoxW / 2 - 14, cy - 2, 28, 4, at_max ? 11 : 0);
        metalio_panel_fill_rect(kPlusX + kStepBoxW / 2 - 2, cy - 14, 4, 28, at_max ? 11 : 0);
        const char* v = cfg.ValueText(s);
        ui_.DrawLine(v, kMinusX + kStepBoxW + (kValueW - ui_.MeasureLine(v)) / 2, base);
    }

    // The text's tone: Độ đậm  − v +   |   Tương phản  − v +
    for (int i = 0; i < 2; ++i) {
        const Setting s = kToneRow[i];
        const int top = kMenuToneTop;
        const int mx = ToneMinusX(i), px = TonePlusX(i), cy = top + kMenuRowH / 2;
        ui::Text(UiSize::kSmall, i == 0 ? "Độ đậm" : "Tương phản", i == 0 ? kChromeX : kW / 2 - 8, cy + 9);
        const bool at_min = cfg.Index(s) == 0, at_max = cfg.Index(s) == cfg.Choices(s) - 1;
        Box(mx, top + 12, kToneBoxW, kMenuRowH - 24, at_min ? 11 : 0);
        Box(px, top + 12, kToneBoxW, kMenuRowH - 24, at_max ? 11 : 0);
        metalio_panel_fill_rect(mx + kToneBoxW / 2 - 11, cy - 2, 22, 4, at_min ? 11 : 0);
        metalio_panel_fill_rect(px + kToneBoxW / 2 - 11, cy - 2, 22, 4, at_max ? 11 : 0);
        metalio_panel_fill_rect(px + kToneBoxW / 2 - 2, cy - 11, 4, 22, at_max ? 11 : 0);
        ui::TextCenter(UiSize::kSmallBold, cfg.ValueText(s), mx + kToneBoxW + kToneValueW / 2, cy + 9);
    }

    // Five buttons that cycle: alignment, indent, paragraph spacing, font, smoothing.
    const int tcell = (kW - 2 * kRowX) / kToggleCount;
    for (int i = 0; i < kToggleCount; ++i) {
        const Setting s = kToggles[i];
        const int x = kRowX + i * tcell;
        Box(x + 4, kMenuToggleTop + 6, tcell - 8, kMenuRowH + 20, 6);
        // Label small on top, value under it.
        const char* label = s == Setting::kAlign ? "Căn lề" : s == Setting::kIndent ? "Thụt dòng"
                          : s == Setting::kTextSmooth ? "Làm mịn" : cfg.Label(s);
        ui::TextCenter(UiSize::kCaption, label, x + tcell / 2, kMenuToggleTop + 44, ui::kInk2, ui::kWhite, tcell - 10);
        const std::string v = s == Setting::kFontFamily && !cfg.FontName().empty() ? cfg.FontName() : std::string(cfg.ValueText(s));
        ui::TextCenter(UiSize::kSmallBold, v, x + tcell / 2, kMenuToggleTop + 90, ui::kBlack, ui::kWhite, tcell - 12);
    }
}

bool ReaderView::HitBookmarkCorner(int x, int y) {
    return x >= kW - kCornerW && y < kCornerH;
}

void ReaderView::ToggleBookmark() {
    if (bookmarks_ == nullptr || !bookmarks_->Enabled()) return;
    bookmarks_->Toggle(Position(), page_end_);
    const bool marked = bookmarks_->Has(Position(), page_end_);
    ESP_LOGI(TAG, "bookmark %s at byte %u", marked ? "added" : "removed", static_cast<unsigned>(Position()));
    if (menu_open_) {
        Show(METALIO_REFRESH_GRAY);
        return;
    }
    // Only the ribbon changes: redraw and refresh that corner.
    metalio_panel_fill_rect(kRibbonX - 2, 0, kRibbonW + 4, kRibbonH + 2, 15);
    if (marked) DrawRibbon(kRibbonX, 0, kRibbonW, kRibbonH, true);
    metalio_panel_refresh_area(METALIO_REFRESH_GRAY, kRibbonX - 2, 0, kRibbonW + 4, kRibbonH + 2);
}

bool ReaderView::FindCover(int* w, int* h, uint32_t* offset) const {
    // The cover the EPUB package names, else the first picture at the start
    // of a line in the book's first 64 KB (covers come first, on a page of
    // their own).
    const std::string& mark = book_->CoverMark();
    if (!mark.empty() && ParseImageMark(mark.data(), mark.data() + mark.size(), w, h, offset)) return true;
    size_t base = 0;
    const std::string& text = book_->Window(0, 64 * 1024, &base);
    if (base != 0) return false;
    const size_t n = std::min<size_t>(text.size(), 64 * 1024);
    for (size_t i = 0; i < n;) {
        if (ParseImageMark(text.data() + i, text.data() + n, w, h, offset)) return true;
        const size_t nl = text.find('\n', i);
        if (nl == std::string::npos) break;
        i = nl + 1;
    }
    return false;
}

Thumbnail ReaderView::MakeThumbnail(int max_w, int max_h) const {
    int iw = 0, ih = 0;
    uint32_t offset = 0;
    if (book_ == nullptr || !FindCover(&iw, &ih, &offset)) return {};
    const size_t bytes = static_cast<size_t>((iw + 1) / 2) * ih;
    std::vector<uint8_t> data(bytes);
    if (!book_->ReadImage(offset, bytes, data.data())) return {};
    return Thumbnail::FromPicture(data.data(), iw, ih, max_w, max_h);
}

void ReaderView::ShowSleepScreen(const std::string& extra, const char* hint, bool refresh) {
    constexpr int kAreaX = 72, kAreaY = 72, kAreaW = kW - 2 * kAreaX, kAreaH = 820;
    metalio_panel_clear();
    int iw = 0, ih = 0;
    uint32_t offset = 0;
    if (FindCover(&iw, &ih, &offset)) {
        // Scale to the area keeping the shape (also up: small covers fill it).
        int dw = kAreaW, dh = ih * kAreaW / iw;
        if (dh > kAreaH) {
            dh = kAreaH;
            dw = iw * kAreaH / ih;
        }
        const int x = kAreaX + (kAreaW - dw) / 2, y = kAreaY + (kAreaH - dh) / 2;
        body_.DrawImage(x, y, iw, ih, dw, dh, offset);
        Box(x - 12, y - 12, dw + 24, dh + 24, 0);
        Box(x - 11, y - 11, dw + 22, dh + 22, 0);
    } else {
        // No cover: the title, centred in a frame, a few words per line.
        Box(kAreaX, kAreaY, kAreaW, kAreaH, 0);
        Box(kAreaX + 10, kAreaY + 10, kAreaW - 20, kAreaH - 20, 8);
        std::vector<std::string> lines;
        std::string line, word;
        const std::string title = book_->Title() + " ";
        for (char c : title) {
            if (c != ' ') {
                word += c;
                continue;
            }
            if (word.empty()) continue;
            const std::string tried = line.empty() ? word : line + " " + word;
            if (!line.empty() && ui_.MeasureLine(tried.c_str()) > kAreaW - 100) {
                lines.push_back(line);
                line = word;
            } else {
                line = tried;
            }
            word.clear();
        }
        if (!line.empty()) lines.push_back(line);
        const int step = ui_.Ascender() + 24;
        int y = kAreaY + kAreaH / 2 - static_cast<int>(lines.size()) * step / 2 + ui_.Ascender();
        for (const std::string& l : lines) {
            ui_.DrawLine(l.c_str(), (kW - ui_.MeasureLine(l.c_str())) / 2, y);
            y += step;
        }
    }

    const size_t total = book_->Size();
    const unsigned pct = total == 0 ? 0 : static_cast<unsigned>(static_cast<uint64_t>(Position()) * 100 / total);
    int y = kAreaY + kAreaH + 80;
    const std::string title = EllipsizeLine(ui_, book_->Title(), kW - 2 * kChromeX);
    ui_.DrawLine(title.c_str(), (kW - ui_.MeasureLine(title.c_str())) / 2, y);
    y += 56;
    char read[32];
    snprintf(read, sizeof(read), "Đã đọc %u%%", pct);
    const int rw = ui_.MeasureLine(read);
    const metalio_battery_t battery = metalio_battery();
    const int bw = battery.level >= 0 ? 110 : 0; // battery icon and its %
    const int x0 = (kW - rw - (bw ? bw + 32 : 0)) / 2;
    ui_.DrawLine(read, x0, y);
    if (bw) DrawBattery(ui_, x0 + rw + 32, y);
    if (!extra.empty()) {
        y += 52;
        ui_.DrawLine(extra.c_str(), (kW - ui_.MeasureLine(extra.c_str())) / 2, y);
    }
    const char* kHint = hint ? hint : "Đang nghỉ · bấm nút nguồn để tiếp tục";
    metalio_panel_fill_rect(kChromeX, kFooterBaseline - ui_.Ascender() - 14, kW - 2 * kChromeX, 1, 8);
    ui_.DrawLine(kHint, (kW - ui_.MeasureLine(kHint)) / 2, kFooterBaseline);
    if (refresh) metalio_panel_refresh(METALIO_REFRESH_FULL);
}

void ReaderView::OpenMenu() {
    if (menu_open_) return;
    menu_open_ = true;
    Show(METALIO_REFRESH_GRAY);
}

void ReaderView::CloseMenu() {
    if (!menu_open_) return;
    menu_open_ = false;
    Show(METALIO_REFRESH_GRAY);
}

size_t ReaderView::ParagraphStart(size_t offset) const {
    // Back to the start of the paragraph (at most 4 KB back), so a jump
    // never lands inside a word or a UTF-8 sequence.
    const size_t from = offset > 4096 ? offset - 4096 : 0;
    size_t base = 0;
    const std::string& text = book_->Window(from, offset + 1, &base);
    if (offset < base || offset > base + text.size()) return offset;
    const size_t lowest = from > base ? from - base : 0;
    size_t i = offset - base;
    while (i > lowest && text[i - 1] != '\n') --i;
    if (i > 0 && text[i - 1] != '\n') { // a very long paragraph: the next char boundary
        i = offset - base;
        while (i < text.size() && (static_cast<uint8_t>(text[i]) & 0xC0) == 0x80) ++i;
    }
    return base + i;
}

void ReaderView::Restart(size_t offset) {
    starts_.assign(1, offset);
    index_ = 0;
    at_end_ = false;
}

ReaderView::MenuResult ReaderView::MenuTouch(int x, int y) {
    if (y < kMenuTop) { // the page above: close
        CloseMenu();
        return MenuResult::Closed;
    }
    Settings& cfg = Settings::Get();
    const size_t total = book_->Size();
    if (y >= kMenuBarY - kMenuBarTouch && y <= kMenuBarY + kMenuBarTouch) { // jump on the track
        constexpr int kTrackW = kW - 2 * kChromeX;
        const int at = std::min(kTrackW, std::max(0, x - kChromeX));
        const size_t offset = static_cast<size_t>(static_cast<uint64_t>(total) * at / kTrackW);
        Restart(ParagraphStart(std::min(offset, total > 0 ? total - 1 : 0)));
        Show(METALIO_REFRESH_GRAY);
        return MenuResult::Stay;
    }
    if (y < kMenuBarY - kMenuBarTouch) { // the chapter row: its right end is the bookmark button
        if (x >= kMenuMarkX - 12) {
            ToggleBookmark();
        } else if (x >= kMenuSearchX - 16) {
            menu_open_ = false;
            return MenuResult::Search;
        } else if (sync_enabled_ && x >= kMenuSyncX - 16) {
            menu_open_ = false;
            return MenuResult::Sync;
        } else if (x >= MenuAiX(sync_enabled_) - 12) {
            menu_open_ = false;
            return MenuResult::Ai;
        }
        return MenuResult::Stay;
    }
    const int cell = (kW - 2 * kRowX) / 4;
    const int col = std::min(3, std::max(0, (x - kRowX) / cell));
    if (y >= kMenuNavTop && y < kMenuNavTop + kMenuRowH) {
        if (col == 1 || col == 2) {
            menu_open_ = false;
            return col == 1 ? MenuResult::OpenToc : MenuResult::OpenBookmarks;
        }
        StepChapter(col == 3 ? 1 : -1);
        return MenuResult::Stay;
    }
    bool changed = false;
    const int tcell = (kW - 2 * kRowX) / kToggleCount;
    const int tcol = std::min(kToggleCount - 1, std::max(0, (x - kRowX) / tcell));
    if (y >= kMenuToneTop && y < kMenuToneTop + kMenuRowH) {
        const int half = x < kW / 2 ? 0 : 1;
        const Setting s = kToneRow[half];
        if (x >= TonePlusX(half) - 10) changed = cfg.Step(s, +1);
        else if (x >= ToneMinusX(half) - 16 && x < ToneMinusX(half) + kToneBoxW + 10) changed = cfg.Step(s, -1);
    } else if (y >= kMenuStepTop && y < kMenuStepTop + 3 * kMenuRowH) {
        const Setting s = kStepRows[(y - kMenuStepTop) / kMenuRowH];
        if (x >= kPlusX - 16) changed = cfg.Step(s, +1);
        else if (x >= kMinusX - 24 && x < kMinusX + kStepBoxW + 8) changed = cfg.Step(s, -1);
    } else if (y >= kMenuToggleTop && kToggles[tcol] == Setting::kFontFamily) {
        // Bitter -> Lexend -> each family on the card -> Bitter.
        const std::vector<std::string>& card = SdFonts::Get().Families();
        const auto at = std::find(card.begin(), card.end(), cfg.FontName());
        if (!cfg.FontName().empty() && at != card.end() && at + 1 != card.end()) {
            cfg.SetFontName(*(at + 1));
        } else if (!cfg.FontName().empty()) { // the last card family (or one gone): back to Bitter
            cfg.SetFontName("");
            while (cfg.Index(Setting::kFontFamily) != 0) cfg.Cycle(Setting::kFontFamily);
        } else if (cfg.Index(Setting::kFontFamily) == 0) {
            cfg.Cycle(Setting::kFontFamily); // Lexend
        } else if (!card.empty()) {
            cfg.SetFontName(card.front());
        } else {
            cfg.Cycle(Setting::kFontFamily); // back to Bitter
        }
        changed = true;
    } else if (y >= kMenuToggleTop) {
        cfg.Cycle(kToggles[tcol]);
        changed = true;
    }
    if (changed) {
        SetLayout(cfg.Layout());
        body_.SetTone(cfg.TextDarkness(), cfg.TextContrast(), cfg.TextSmooth()); // the page shows it at once
        Show(METALIO_REFRESH_GRAY);
    }
    return MenuResult::Stay;
}

bool ReaderView::StepChapter(int dir) {
    // Previous: the start of this chapter, or of the one before when already
    // there; next: the first chapter after the page.
    const size_t pos = Position();
    const TocEntry* target = nullptr;
    for (const TocEntry& e : book_->Toc()) {
        if (dir > 0 && e.offset > pos && (target == nullptr || e.offset < target->offset)) target = &e;
        if (dir < 0 && e.offset < pos && (target == nullptr || e.offset > target->offset)) target = &e;
    }
    if (target == nullptr) return false;
    Restart(target->offset);
    Show(METALIO_REFRESH_GRAY);
    return true;
}

void ReaderView::Turn(int delta) {
    if (delta > 0) {
        if (at_end_) return;
        ++index_;
    } else {
        if (index_ == 0 && !AddPagesBefore()) return;
        --index_;
    }
    ++turns_;
    const bool clean = clean_every_ > 0 && turns_ % clean_every_ == 0;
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

size_t ReaderView::NoteAt(int x, int y) const {
    constexpr int kSlop = 24; // fingers are wider than a "[1]"
    for (const TextPage::NoteHit& h : body_.NoteHits()) {
        if (x >= h.x - kSlop && x <= h.x + h.w + kSlop && y >= h.y - kSlop && y <= h.y + h.h + kSlop) {
            return book_->NoteTarget(page_base_ + h.offset);
        }
    }
    return static_cast<size_t>(-1);
}

void ReaderView::ShowNote(size_t offset) {
    // A framed box over the lower part of the page with the note's text
    // (as much as fits); any touch or key closes it.
    constexpr int kTop = METALIO_LOGICAL_H / 2 - 60;
    constexpr TextBox page = {kChromeX, kPageTop, kW - 2 * kChromeX, kPageH}; // whatever the text's margin
    const TextBox box = {page.x + 16, kTop + 24, page.w - 32, METALIO_LOGICAL_H - 90 - kTop - 40};
    metalio_panel_fill_rect(page.x - 12, kTop - 12, page.w + 24, METALIO_LOGICAL_H - 90 - kTop + 12, 15);
    metalio_panel_fill_rect(page.x - 12, kTop - 12, page.w + 24, 3, 0);
    metalio_panel_fill_rect(page.x - 12, METALIO_LOGICAL_H - 93, page.w + 24, 3, 0);
    metalio_panel_fill_rect(page.x - 12, kTop - 12, 3, METALIO_LOGICAL_H - 90 - kTop + 12, 0);
    metalio_panel_fill_rect(page.x + page.w + 9, kTop - 12, 3, METALIO_LOGICAL_H - 90 - kTop + 12, 0);
    size_t base = 0;
    const std::string& text = book_->Window(offset, offset + 4096, &base);
    if (offset >= base && offset < base + text.size()) {
        PageStyle style = style_;
        style.first_line_indent = 0;
        // The page's highlights are offsets into its window: only valid if this is the same one.
        if (base != page_base_) body_.SetMarks({});
        body_.DrawPage(text, offset - base, box, style);
    }
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
    note_open_ = true;
    ESP_LOGI(TAG, "note at byte %u", static_cast<unsigned>(offset));
}

// The dictionary box: the lower part of the page, framed like a note.
constexpr int kDefTop = METALIO_LOGICAL_H / 2 - 160;
constexpr int kDefBottom = METALIO_LOGICAL_H - 96;
constexpr int kDefButtonH = 70;

void ReaderView::ShowDefinition(const std::string& title, const std::string& text, bool can_save, bool saved) {
    constexpr TextBox page = {kChromeX, kPageTop, kW - 2 * kChromeX, kPageH};
    const int x0 = page.x - 12, w = page.w + 24, h = kDefBottom - kDefTop;
    metalio_panel_fill_rect(x0, kDefTop, w, h, 15);
    Box(x0, kDefTop, w, h, 0);
    Box(x0 + 1, kDefTop + 1, w - 2, h - 2, 0);
    const std::string head = EllipsizeLine(ui_, title, page.w - 8);
    ui_.DrawLine(head.c_str(), page.x + 4, kDefTop + 52);
    metalio_panel_fill_rect(page.x, kDefTop + 74, page.w, 2, 8);
    // The entry in the book font, as much as fits above the buttons.
    PageStyle style = style_;
    style.first_line_indent = 0;
    style.justify = false;
    style.paragraph_gap = 6;
    const TextBox box = {page.x + 4, kDefTop + 96, page.w - 8, h - 96 - kDefButtonH - 24};
    body_.SetMarks({}); // the page's highlights and selection are offsets into its window, not this text
    const size_t shown = body_.DrawPage(text, 0, box, style);
    if (shown < text.size()) ui_.DrawLine("…", page.x + page.w - 30, kDefBottom - kDefButtonH - 16);
    // Buttons: "Lưu từ" (or "Đã lưu") on the left, "Đóng" on the right.
    const int by = kDefBottom - kDefButtonH - 10;
    metalio_panel_fill_rect(page.x, by - 8, page.w, 1, 10);
    save_button_ = can_save;
    if (can_save || saved) {
        const char* label = can_save ? "Lưu từ" : "Đã lưu";
        const int lw = ui_.MeasureLine(label);
        if (can_save) Box(page.x, by, lw + 40, kDefButtonH - 8, 0);
        ui_.DrawLine(label, page.x + 20, by + kDefButtonH / 2 + ui_.Ascender() / 2 - 4);
    }
    constexpr const char* kClose = "Đóng";
    ui_.DrawLine(kClose, page.x + page.w - ui_.MeasureLine(kClose) - 20, by + kDefButtonH / 2 + ui_.Ascender() / 2 - 4);
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
    note_open_ = true;
    definition_open_ = true;
}

bool ReaderView::HitSaveWord(int x, int y) const {
    return DefinitionOpen() && save_button_ && x < kW / 2 && y >= kDefBottom - kDefButtonH - 24 && y < kDefBottom;
}

std::string ReaderView::PlainText(size_t begin, size_t end) const {
    if (book_ == nullptr || end <= begin) return {};
    size_t base = 0;
    const std::string& w = book_->Window(begin, end, &base);
    if (begin < base || end > base + w.size()) return {};
    std::string s = BookPlainText(w.data() + (begin - base), w.data() + (end - base));
    for (char& c : s) {
        if (c == '\n') c = ' ';
    }
    return s;
}

void ReaderView::CloseNote() {
    if (!note_open_) return;
    // The note's window may have replaced the page's: Show reloads it.
    Show(METALIO_REFRESH_GRAY);
}

bool ReaderView::WordRangeAt(int x0, int y0, int x1, int y1, size_t* begin, size_t* end) const {
    // The word nearest to a point (distance to its box), within kWordSlop.
    auto nearest = [this](int x, int y) -> const TextPage::WordHit* {
        const TextPage::WordHit* best = nullptr;
        int best_d = kWordSlop * kWordSlop + 1;
        for (const TextPage::WordHit& w : body_.WordHits()) {
            const int dx = x < w.x ? w.x - x : (x > w.x + w.w ? x - w.x - w.w : 0);
            const int dy = y < w.y ? w.y - y : (y > w.y + w.h ? y - w.y - w.h : 0);
            const int d = dx * dx + dy * dy;
            if (d < best_d) {
                best_d = d;
                best = &w;
            }
        }
        return best;
    };
    const TextPage::WordHit* a = nearest(x0, y0);
    if (a == nullptr) return false;
    const TextPage::WordHit* b = nearest(x1, y1);
    if (b == nullptr) b = a;
    if (b->begin < a->begin) std::swap(a, b);
    *begin = page_base_ + a->begin;
    *end = page_base_ + b->end;
    return true;
}

void ReaderView::ShowSelection(size_t begin, size_t end, bool can_remove) {
    selecting_ = true;
    can_remove_ = can_remove;
    sel_begin_ = begin;
    sel_end_ = end;
    ESP_LOGI(TAG, "selection %u..%u", static_cast<unsigned>(begin), static_cast<unsigned>(end));
    Show(METALIO_REFRESH_GRAY);
}

ReaderView::SelectionAction ReaderView::SelectionHit(int x, int y) const {
    if (!selecting_ || y < kBarTop) return SelectionAction::None;
    BarButton buttons[6];
    const int n = BarButtons(can_remove_, buttons);
    const int i = std::min(n - 1, std::max(0, x * n / METALIO_LOGICAL_W));
    return buttons[i].action;
}

void ReaderView::EndSelection(bool redraw) {
    if (!selecting_) return;
    selecting_ = false;
    if (redraw) Show(METALIO_REFRESH_GRAY);
}

void ReaderView::JumpTo(size_t offset) {
    selecting_ = false;
    // A place from elsewhere (a bookmark saved for an older text, a synced
    // percentage) may lie past the end or inside a character.
    const size_t total = book_->Size();
    if (offset >= total) {
        offset = total > 0 ? ParagraphStart(total - 1) : 0;
    } else {
        size_t base = 0;
        const std::string& w = book_->Window(offset, offset + 4, &base);
        while (offset >= base && offset - base < w.size() && (static_cast<uint8_t>(w[offset - base]) & 0xC0) == 0x80) {
            ++offset;
        }
    }
    starts_.assign(1, offset);
    index_ = 0;
    at_end_ = false;
    Show(METALIO_REFRESH_CLEAN);
}
