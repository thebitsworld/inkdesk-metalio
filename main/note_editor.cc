#include "note_editor.h"

#include "fonts.h"
#include "metalio_bsp.h"
#include "suggest.h"

#include <algorithm>

#include <esp_log.h>
#include <esp_timer.h>

#define TAG "NoteEditor"

namespace {

constexpr int kW = METALIO_LOGICAL_W, kH = METALIO_LOGICAL_H;
constexpr int kMarginX = 40;
constexpr int kHeaderBaseline = 84;
constexpr int kHeaderBottom = 114;
constexpr int kQuoteBaseline = 170;
constexpr int kKeyH = 96;
constexpr int kKbTop = kH - 4 * kKeyH - 24;
constexpr int kTextTop = 204;
constexpr int kBarH = 72; // suggestion bar
constexpr int kBarTop = kKbTop - 12 - kBarH;
constexpr int kTextBottom = kBarTop - 12;
constexpr TextBox kTextBox = {kMarginX + 16, kTextTop + 20, kW - 2 * kMarginX - 32, kTextBottom - kTextTop - 40};
constexpr int kGrayEvery = 20; // fast updates of the text box before a gray one clears the ghosts
constexpr int kTouchScaleXPercent = 95; // keyboard touch x correction (see ApplyTouch)

// Special keys (characters are typed as their code).
constexpr uint32_t kKeyShift = 1, kKeyBack = 2, kKeyLayer = 3, kKeyNone = 4;

const char* const kRow0[] = {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p"};
const char* const kRow0Up[] = {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P"};
const char* const kRow1[] = {"a", "s", "d", "f", "g", "h", "j", "k", "l"};
const char* const kRow1Up[] = {"A", "S", "D", "F", "G", "H", "J", "K", "L"};
const char* const kRow2[] = {"z", "x", "c", "v", "b", "n", "m"};
const char* const kRow2Up[] = {"Z", "X", "C", "V", "B", "N", "M"};
const char* const kSym0[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"};
const char* const kSym1[] = {"-", "/", ":", ";", "(", ")", "\"", "'", "!"};
const char* const kSym2[] = {"?", "@", "&", "%", "+", "=", "*"};

void Frame(int x, int y, int w, int h, uint8_t gray) {
    metalio_panel_fill_rect(x, y, w, 1, gray);
    metalio_panel_fill_rect(x, y + h - 1, w, 1, gray);
    metalio_panel_fill_rect(x, y, 1, h, gray);
    metalio_panel_fill_rect(x + w - 1, y, 1, h, gray);
}

} // namespace

NoteEditor::NoteEditor() : ui_(UiFont()) {}

void NoteEditor::Open(const std::string& quote, const std::string& note) {
    quote_ = quote;
    for (char& c : quote_) {
        if (c == '\n') c = ' ';
    }
    telex_.Reset(note);
    shift_ = false;
    symbols_ = false;
    fast_updates_ = 0;
    pending_keys_ = 0;
    keyboard_dirty_ = false;
    suggestion_count_ = 0;
    Show();
}

bool NoteEditor::UpdateSuggestions() {
    std::string next[kSuggestions];
    const int n = SuggestWords(telex_.WordKeys(), next, kSuggestions);
    bool same = n == suggestion_count_;
    for (int i = 0; i < n && same; ++i) same = next[i] == suggestions_[i];
    if (same) return false;
    for (int i = 0; i < n; ++i) suggestions_[i] = next[i];
    suggestion_count_ = n;
    return true;
}

void NoteEditor::DrawBar() {
    metalio_panel_fill_rect(0, kBarTop, kW, kBarH, 15);
    const int cell = kW / kSuggestions;
    for (int i = 0; i < suggestion_count_; ++i) {
        const std::string label = EllipsizeLine(ui_, suggestions_[i], cell - 16);
        const int w = ui_.MeasureLine(label.c_str());
        ui_.DrawLine(label.c_str(), i * cell + (cell - w) / 2, kBarTop + kBarH / 2 + ui_.Ascender() / 2);
        if (i > 0) metalio_panel_fill_rect(i * cell, kBarTop + 14, 2, kBarH - 28, 8);
    }
}

int NoteEditor::Keys(Key* out) const {
    int n = 0;
    const int y0 = kKbTop, y1 = kKbTop + kKeyH, y2 = kKbTop + 2 * kKeyH, y3 = kKbTop + 3 * kKeyH;
    const bool up = shift_;
    for (int i = 0; i < 10; ++i) {
        const char* l = symbols_ ? kSym0[i] : up ? kRow0Up[i] : kRow0[i];
        out[n++] = {2 + i * 68, y0, 68, kKeyH, l, static_cast<uint32_t>(l[0])};
    }
    for (int i = 0; i < 9; ++i) {
        const char* l = symbols_ ? kSym1[i] : up ? kRow1Up[i] : kRow1[i];
        out[n++] = {36 + i * 68, y1, 68, kKeyH, l, static_cast<uint32_t>(l[0])};
    }
    out[n++] = {0, y2, 102, kKeyH, symbols_ ? "" : "Hoa", symbols_ ? kKeyNone : kKeyShift};
    for (int i = 0; i < 7; ++i) {
        const char* l = symbols_ ? kSym2[i] : up ? kRow2Up[i] : kRow2[i];
        out[n++] = {102 + i * 68, y2, 68, kKeyH, l, static_cast<uint32_t>(l[0])};
    }
    out[n++] = {578, y2, 106, kKeyH, "Xoá", kKeyBack};
    out[n++] = {0, y3, 120, kKeyH, symbols_ ? "ABC" : "?123", kKeyLayer};
    out[n++] = {120, y3, 68, kKeyH, ",", ','};
    out[n++] = {188, y3, 320, kKeyH, "Telex", ' '};
    out[n++] = {508, y3, 68, kKeyH, ".", '.'};
    out[n++] = {576, y3, 108, kKeyH, "Dòng", '\n'};
    return n;
}

bool NoteEditor::KeyCenter(uint32_t code, int* x, int* y) const {
    Key keys[40];
    const int n = Keys(keys);
    for (int i = 0; i < n; ++i) {
        if (keys[i].code == code) {
            *x = keys[i].x + keys[i].w / 2;
            *y = keys[i].y + keys[i].h / 2;
            return true;
        }
    }
    return false;
}

void NoteEditor::LayerKeyCenter(int* x, int* y) const { KeyCenter(kKeyLayer, x, y); }

std::string NoteEditor::SuggestionAt(int slot, int* x, int* y) const {
    const int cell = kW / kSuggestions;
    *x = (slot * cell + cell / 2) * 100 / kTouchScaleXPercent; // ApplyTouch scales x back
    *y = kBarTop + kBarH / 2;
    return slot < suggestion_count_ ? suggestions_[slot] : std::string();
}

void NoteEditor::DrawKeyboard() {
    metalio_panel_fill_rect(0, kKbTop - 4, kW, kH - kKbTop + 4, 15);
    Key keys[40];
    const int n = Keys(keys);
    for (int i = 0; i < n; ++i) {
        const Key& k = keys[i];
        if (k.code == kKeyShift && shift_) metalio_panel_fill_rect(k.x + 4, k.y + 4, k.w - 8, k.h - 8, 11);
        Frame(k.x + 3, k.y + 3, k.w - 6, k.h - 6, 6);
        const int w = ui_.MeasureLine(k.label);
        ui_.DrawLine(k.label, k.x + (k.w - w) / 2, k.y + k.h / 2 + ui_.Ascender() / 2);
    }
}

void NoteEditor::DrawText(int* changed_top, int* changed_bottom) {
    metalio_panel_fill_rect(kMarginX + 1, kTextTop + 1, kW - 2 * kMarginX - 2, kTextBottom - kTextTop - 2, 15);
    Frame(kMarginX, kTextTop, kW - 2 * kMarginX, kTextBottom - kTextTop, 6);
    PageStyle style;
    style.justify = false;
    style.first_line_indent = 0;
    style.paragraph_gap = 4;
    const std::string text = telex_.Text() + "|"; // "|": the cursor, always at the end
    // Show the end of a note longer than the box: start after enough spaces.
    size_t start = 0;
    while (ui_.MeasurePage(text, start, kTextBox, style) < text.size()) {
        const size_t next = text.find_first_of(" \n", start);
        if (next == std::string::npos) break;
        start = next + 1;
    }
    ui_.DrawPage(text, start, kTextBox, style);

    // Only the cursor's line changes while typing, plus the line it came
    // from (a word moving down, a backspace back up). A scroll changes all.
    int top = kTextTop, bottom = kTextBottom;
    if (!ui_.WordHits().empty()) {
        const TextPage::WordHit& last = ui_.WordHits().back(); // the word with the cursor
        top = last.y - 8;
        bottom = last.y + last.h + 8;
    }
    const bool scrolled = start != shown_start_;
    if (changed_top && changed_bottom) {
        *changed_top = scrolled ? kTextTop : std::min(top, cursor_top_);
        *changed_bottom = scrolled ? kTextBottom : std::max(bottom, cursor_bottom_);
    }
    shown_start_ = start;
    cursor_top_ = top;
    cursor_bottom_ = bottom;
}

void NoteEditor::Show() {
    metalio_panel_clear();
    ui_.DrawLine("‹ Huỷ", kMarginX, kHeaderBaseline);
    constexpr const char* kSave = "Lưu ›";
    ui_.DrawLine(kSave, kW - kMarginX - ui_.MeasureLine(kSave), kHeaderBaseline);
    constexpr const char* kTitle = "Ghi chú";
    ui_.DrawLine(kTitle, (kW - ui_.MeasureLine(kTitle)) / 2, kHeaderBaseline);
    metalio_panel_fill_rect(kMarginX, kHeaderBottom, kW - 2 * kMarginX, 3, 0);
    metalio_panel_fill_rect(kMarginX, kQuoteBaseline - ui_.Ascender() - 4, 6, ui_.Ascender() + 16, 10);
    const std::string quote = EllipsizeLine(ui_, "“" + quote_ + "”", kW - 2 * kMarginX - 20);
    ui_.DrawLine(quote.c_str(), kMarginX + 20, kQuoteBaseline);
    DrawText();
    UpdateSuggestions();
    DrawBar();
    DrawKeyboard();
    metalio_panel_refresh(METALIO_REFRESH_FULL);
    fast_updates_ = 0;
}

void NoteEditor::Refresh(int y, int h, bool fast) {
    metalio_panel_refresh_area(fast ? METALIO_REFRESH_FAST : METALIO_REFRESH_GRAY, 0, y, kW, h);
}

NoteEditor::Result NoteEditor::Touch(int x, int y) {
    const Result r = ApplyTouch(x, y);
    if (r == Result::None) Flush();
    return r;
}

NoteEditor::Result NoteEditor::ApplyTouch(int x, int y) {
    if (y < kHeaderBottom + 8) return x < kW / 2 ? Result::Cancel : Result::Save;
    if (y < kBarTop) return Result::None;
    // Typing tests on the owner's unit: touches land right of the key aimed
    // at by about 5 % of x (a: -2 px, h: +20, m: +30), so near the right edge
    // one key too far ("m" typed "Xoá"). Scale x back.
    x = x * kTouchScaleXPercent / 100;
    if (y < kKbTop - 4) { // the suggestion bar: the word as shown there replaces the one typed
        const int slot = std::min(kSuggestions - 1, std::max(0, x * kSuggestions / kW));
        ESP_LOGD(TAG, "press %d,%d -> suggestion %d", x, y, slot);
        if (slot >= suggestion_count_) return Result::None;
        telex_.ReplaceWord(suggestions_[slot]);
        telex_.Key(' ');
        ++pending_keys_;
        return Result::None;
    }
    // The key of the touched row nearest to x: a row has no dead space, so a
    // touch in the margin of the a..l row still types a or l.
    Key keys[40];
    const int n = Keys(keys);
    const int row_top = kKbTop + std::min(3, std::max(0, (y - kKbTop) / kKeyH)) * kKeyH;
    const Key* hit = nullptr;
    int best = 1 << 30;
    for (int i = 0; i < n; ++i) {
        if (keys[i].y != row_top) continue;
        const int d = x < keys[i].x ? keys[i].x - x : (x >= keys[i].x + keys[i].w ? x - keys[i].x - keys[i].w + 1 : 0);
        if (d < best) {
            best = d;
            hit = &keys[i];
        }
    }
    // Where the finger landed against the key's centre (to tune the correction).
    ESP_LOGD(TAG, "press %d,%d -> %s (%+d,%+d from centre)", x, y, hit ? hit->label : "-",
             hit ? x - (hit->x + hit->w / 2) : 0, hit ? y - (hit->y + hit->h / 2) : 0);
    if (hit == nullptr || hit->code == kKeyNone) return Result::None;
    if (hit->code == kKeyShift) {
        shift_ = !shift_;
        keyboard_dirty_ = true;
    } else if (hit->code == kKeyLayer) {
        symbols_ = !symbols_;
        shift_ = false;
        keyboard_dirty_ = true;
    } else {
        if (hit->code == kKeyBack) {
            telex_.Backspace();
        } else {
            telex_.Key(hit->code); // the label already has the shifted letter
        }
        if (shift_) { // one capital only
            shift_ = false;
            keyboard_dirty_ = true;
        }
        ++pending_keys_;
    }
    return Result::None;
}

void NoteEditor::Flush() {
    if (pending_keys_ > 0) {
        const int64_t t0 = esp_timer_get_time();
        int top = kTextTop, bottom = kTextBottom;
        DrawText(&top, &bottom);
        // A refresh costs the same for any height: one that spans the
        // cursor's line and the bar is cheaper than two.
        if (UpdateSuggestions()) {
            DrawBar();
            bottom = kBarTop + kBarH;
        }
        const int64_t t1 = esp_timer_get_time();
        const bool fast = ++fast_updates_ < kGrayEvery;
        if (fast) {
            Refresh(top, bottom - top, true);
        } else { // now and then a gray update of the box and the bar clears the ghosts
            fast_updates_ = 0;
            Refresh(kTextTop, kBarTop + kBarH - kTextTop, false);
        }
        ESP_LOGD(TAG, "%d key(s): draw+suggest %lld ms, refresh %lld ms%s", pending_keys_,
                 static_cast<long long>((t1 - t0) / 1000), static_cast<long long>((esp_timer_get_time() - t1) / 1000),
                 fast ? "" : " (gray)");
        pending_keys_ = 0;
    }
    if (keyboard_dirty_) {
        keyboard_dirty_ = false;
        DrawKeyboard();
        Refresh(kKbTop - 4, kH - kKbTop + 4, false);
    }
}
