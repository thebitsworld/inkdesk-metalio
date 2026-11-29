#include "note_editor.h"

#include <cstdlib>

#include "fonts.h"
#include "metalio_bsp.h"
#include "suggest.h"
#include "Utf8.h"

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
// Special keys (characters are typed as their code point).
constexpr uint32_t kKeyShift = 1, kKeyBack = 2, kKeyLayer = 3, kKeyMore = 5;

// Layers as on Gboard: letters, "?123" (digits, common symbols), "=\<" (more).
const char* const kRow0[] = {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p"};
const char* const kRow0Up[] = {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P"};
const char* const kRow1[] = {"a", "s", "d", "f", "g", "h", "j", "k", "l"};
const char* const kRow1Up[] = {"A", "S", "D", "F", "G", "H", "J", "K", "L"};
const char* const kRow2[] = {"z", "x", "c", "v", "b", "n", "m"};
const char* const kRow2Up[] = {"Z", "X", "C", "V", "B", "N", "M"};
const char* const kSymA0[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"};
const char* const kSymA1[] = {"@", "#", "₫", "_", "&", "-", "+", "(", ")", "/"};
const char* const kSymA2[] = {"*", "\"", "'", ":", ";", "!", "?"};
// The UI font has no π ™ ✓ (Gboard's): … “ ” – take their places.
const char* const kSymB0[] = {"~", "`", "|", "•", "√", "…", "÷", "×", "§", "∆"};
const char* const kSymB1[] = {"$", "€", "£", "¥", "^", "°", "=", "{", "}", "\\"};
const char* const kSymB2[] = {"%", "“", "”", "–", "©", "[", "]"};

uint32_t CodeOf(const char* label) {
    const auto* s = reinterpret_cast<const unsigned char*>(label);
    return utf8NextCodepoint(&s);
}

void Frame(int x, int y, int w, int h, uint8_t gray) {
    metalio_panel_fill_rect(x, y, w, 1, gray);
    metalio_panel_fill_rect(x, y + h - 1, w, 1, gray);
    metalio_panel_fill_rect(x, y, 1, h, gray);
    metalio_panel_fill_rect(x + w - 1, y, 1, h, gray);
}

// Icons drawn with lines (the UI font has no arrows), centred on cx, cy.
constexpr int kStroke = 3;

void Dot(int x, int y) { metalio_panel_fill_rect(x, y, kStroke, kStroke, 0); }

// Shift: an arrow up; filled while the next letter is a capital, with a bar
// under it while caps lock is on.
void DrawShiftIcon(int cx, int cy, bool filled, bool lock) {
    constexpr int kHead = 14, kStem = 7, kStemH = 13;
    const int top = cy - 17;
    for (int r = 0; r <= kHead; ++r) {
        if (filled) metalio_panel_fill_rect(cx - r, top + r, 2 * r + 1, 1, 0);
        else {
            Dot(cx - r - 1, top + r);
            Dot(cx + r - 1, top + r);
        }
    }
    const int base = top + kHead;
    if (filled) {
        metalio_panel_fill_rect(cx - kStem, base, 2 * kStem + 1, kStemH, 0);
    } else {
        metalio_panel_fill_rect(cx - kHead - 1, base, kHead - kStem + 1, kStroke, 0);
        metalio_panel_fill_rect(cx + kStem, base, kHead - kStem + 2, kStroke, 0);
        metalio_panel_fill_rect(cx - kStem, base, kStroke, kStemH, 0);
        metalio_panel_fill_rect(cx + kStem - 1, base, kStroke, kStemH, 0);
        metalio_panel_fill_rect(cx - kStem, base + kStemH - kStroke, 2 * kStem + 2, kStroke, 0);
    }
    if (lock) metalio_panel_fill_rect(cx - kStem - 2, base + kStemH + 5, 2 * kStem + 5, kStroke, 0);
}

// Backspace: a key cap pointing left with an x in it.
void DrawBackIcon(int cx, int cy) {
    constexpr int kHalf = 13;
    const int left = cx - 22, body = cx - 22 + kHalf, right = cx + 20;
    for (int r = 0; r <= kHalf; ++r) {
        Dot(left + r, cy - r);
        Dot(left + r, cy + r - 1);
    }
    metalio_panel_fill_rect(body, cy - kHalf, right - body, kStroke, 0);
    metalio_panel_fill_rect(body, cy + kHalf - 1, right - body, kStroke, 0);
    metalio_panel_fill_rect(right - kStroke, cy - kHalf, kStroke, 2 * kHalf + 2, 0);
    for (int r = -5; r <= 5; ++r) {
        Dot(cx + 3 + r - 1, cy + r - 1);
        Dot(cx + 3 + r - 1, cy - r - 1);
    }
}

// Enter: a line down on the right turning into an arrow to the left.
void DrawEnterIcon(int cx, int cy) {
    const int right = cx + 16, y = cy + 6;
    metalio_panel_fill_rect(right - kStroke, cy - 14, kStroke, 20 + kStroke, 0);
    metalio_panel_fill_rect(cx - 10, y, right - (cx - 10), kStroke, 0);
    for (int c = 0; c <= 10; ++c) metalio_panel_fill_rect(cx - 20 + c, y + 1 - c, 1, 2 * c + 1, 0);
}

} // namespace

NoteEditor::NoteEditor() : ui_(UiFont()) {}

void NoteEditor::Open(const std::string& quote, const std::string& note, const char* title, const char* save,
                      bool hint, bool plain) {
    after_.clear();
    quote_ = quote;
    title_ = title;
    save_ = save;
    hint_ = hint;
    for (char& c : quote_) {
        if (c == '\n') c = ' ';
    }
    telex_.Reset(note);
    telex_.SetPlain(plain); // passwords: as typed
    shift_ = false;
    caps_ = false;
    layer_ = 0;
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
    const bool up = shift_ || caps_;
    const bool letters = layer_ == 0;
    for (int i = 0; i < 10; ++i) {
        const char* l = layer_ == 1 ? kSymA0[i] : layer_ == 2 ? kSymB0[i] : up ? kRow0Up[i] : kRow0[i];
        out[n++] = {2 + i * 68, y0, 68, kKeyH, l, CodeOf(l)};
    }
    if (letters) { // nine keys, half a key in
        for (int i = 0; i < 9; ++i) {
            const char* l = up ? kRow1Up[i] : kRow1[i];
            out[n++] = {36 + i * 68, y1, 68, kKeyH, l, CodeOf(l)};
        }
    } else { // ten symbols
        for (int i = 0; i < 10; ++i) {
            const char* l = layer_ == 1 ? kSymA1[i] : kSymB1[i];
            out[n++] = {2 + i * 68, y1, 68, kKeyH, l, CodeOf(l)};
        }
    }
    // Shift on letters; on symbols the key to the other symbol page.
    if (letters) out[n++] = {0, y2, 102, kKeyH, "Shift", kKeyShift};
    else out[n++] = {0, y2, 102, kKeyH, layer_ == 1 ? "=\\<" : "?123", kKeyMore};
    for (int i = 0; i < 7; ++i) {
        const char* l = layer_ == 1 ? kSymA2[i] : layer_ == 2 ? kSymB2[i] : up ? kRow2Up[i] : kRow2[i];
        out[n++] = {102 + i * 68, y2, 68, kKeyH, l, CodeOf(l)};
    }
    out[n++] = {578, y2, 106, kKeyH, "Back", kKeyBack};
    out[n++] = {0, y3, 120, kKeyH, letters ? "?123" : "ABC", kKeyLayer};
    out[n++] = {120, y3, 68, kKeyH, layer_ == 2 ? "<" : ",", layer_ == 2 ? '<' : ','};
    out[n++] = {188, y3, 320, kKeyH, "Telex", ' '};
    out[n++] = {508, y3, 68, kKeyH, layer_ == 2 ? ">" : ".", layer_ == 2 ? '>' : '.'};
    out[n++] = {576, y3, 108, kKeyH, "Enter", '\n'};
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

void NoteEditor::NextLayerKeyCenter(int* x, int* y) const {
    KeyCenter(layer_ == 1 ? kKeyMore : kKeyLayer, x, y); // letters -> ?123 -> =\< -> letters
}

std::string NoteEditor::SuggestionAt(int slot, int* x, int* y) const {
    const int cell = kW / kSuggestions;
    *x = slot * cell + cell / 2;
    *y = kBarTop + kBarH / 2;
    return slot < suggestion_count_ ? suggestions_[slot] : std::string();
}

void NoteEditor::DrawKeyboard() {
    metalio_panel_fill_rect(0, kKbTop - 4, kW, kH - kKbTop + 4, 15);
    Key keys[40];
    const int n = Keys(keys);
    for (int i = 0; i < n; ++i) {
        const Key& k = keys[i];
        Frame(k.x + 3, k.y + 3, k.w - 6, k.h - 6, 6);
        const int cx = k.x + k.w / 2, cy = k.y + k.h / 2;
        if (k.code == kKeyShift) {
            DrawShiftIcon(cx, cy, shift_ || caps_, caps_);
            continue;
        }
        if (k.code == kKeyBack) {
            DrawBackIcon(cx, cy);
            continue;
        }
        if (k.code == '\n') {
            DrawEnterIcon(cx, cy);
            continue;
        }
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
    const std::string text = telex_.Text() + "|" + after_; // "|": the cursor
    // Show the end of a note longer than the box: start after enough spaces.
    size_t start = 0;
    while (ui_.MeasurePage(text, start, kTextBox, style) < text.size()) {
        const size_t next = text.find_first_of(" \n", start);
        if (next == std::string::npos) break;
        start = next + 1;
    }
    ui_.DrawPage(text, start, kTextBox, style);
    shown_ = text;

    // Only the cursor's line changes while typing, plus the line it came
    // from (a word moving down, a backspace back up). A scroll changes all.
    int top = kTextTop, bottom = kTextBottom;
    if (!ui_.WordHits().empty()) {
        const TextPage::WordHit& last = ui_.WordHits().back(); // the word with the cursor
        top = last.y - 8;
        bottom = last.y + last.h + 8;
    }
    // The cursor inside the text: the lines after it may change too.
    const bool scrolled = start != shown_start_ || !after_.empty();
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
    ui_.DrawLine(save_, kW - kMarginX - ui_.MeasureLine(save_), kHeaderBaseline);
    ui_.DrawLine(title_, (kW - ui_.MeasureLine(title_)) / 2, kHeaderBaseline);
    metalio_panel_fill_rect(kMarginX, kHeaderBottom, kW - 2 * kMarginX, 3, 0);
    metalio_panel_fill_rect(kMarginX, kQuoteBaseline - ui_.Ascender() - 4, 6, ui_.Ascender() + 16, 10);
    const std::string quote = EllipsizeLine(ui_, hint_ ? quote_ : "“" + quote_ + "”", kW - 2 * kMarginX - 20);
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
    if (y >= kTextTop && y < kTextBottom) {
        PlaceCursor(x, y);
        return Result::None;
    }
    if (y < kBarTop) return Result::None;
    // No x correction: scaling x by 0.95, then 0.975 (from a typing test
    // where touches landed right of the key, m +30 px) turned x into z on
    // the owner's unit; the suggestion bar fixes slips instead.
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
    if (hit == nullptr) return Result::None;
    if (hit->code == kKeyShift) { // off -> one capital -> caps lock -> off
        if (caps_) {
            caps_ = false;
        } else if (shift_) {
            shift_ = false;
            caps_ = true;
        } else {
            shift_ = true;
        }
        keyboard_dirty_ = true;
    } else if (hit->code == kKeyLayer || hit->code == kKeyMore) {
        layer_ = hit->code == kKeyMore ? (layer_ == 1 ? 2 : 1) : (layer_ == 0 ? 1 : 0);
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

void NoteEditor::PlaceCursor(int x, int y) {
    if (shown_ != telex_.Text() + "|" + after_) {
        // Keys of the same batch changed the text after it was drawn: the
        // word boxes would point into the old text (and could split a
        // character). Lay it out as it is now; Flush redraws the whole box.
        DrawText();
        shown_start_ = std::string::npos;
    }
    const std::vector<TextPage::WordHit>& hits = ui_.WordHits();
    if (hits.empty() || shown_.empty()) return;
    const size_t mark = telex_.Text().size(); // the cursor's place in shown_ ("|" there)
    // The word on the touched line nearest to x; below the last line: the end.
    const TextPage::WordHit* best = nullptr;
    int best_d = 1 << 30;
    for (const TextPage::WordHit& h : hits) {
        if (y < h.y - 6 || y >= h.y + h.h + 6) continue;
        const int d = x < h.x ? h.x - x : (x > h.x + h.w ? x - h.x - h.w : 0);
        if (d < best_d) {
            best_d = d;
            best = &h;
        }
    }
    size_t at = shown_.size();
    if (best == nullptr) {
        // Above the first line shown: its start (the box may show the end
        // of a long note), or the very start when nothing is above it.
        if (y < hits.front().y) {
            at = hits.front().begin;
            if (shown_.find_first_not_of(" \n") >= at) at = 0;
        }
    } else {
        // The letter boundary inside the word nearest to x.
        at = best->begin;
        int at_d = 1 << 30;
        for (size_t b = best->begin; b <= best->end && b <= shown_.size(); ++b) {
            if (b < shown_.size() && b > best->begin && (static_cast<uint8_t>(shown_[b]) & 0xC0) == 0x80) continue;
            const int w = ui_.MeasureLine(shown_.substr(best->begin, b - best->begin).c_str());
            const int d = std::abs(best->x + w - x);
            if (d < at_d) {
                at_d = d;
                at = b;
            }
        }
        // A word boundary at its right end: after the space too, as typed.
        if (at == best->end && at < shown_.size() && shown_[at] == ' ' && x > best->x + best->w + 4) ++at;
    }
    // Back to the text without the mark.
    size_t pos = at <= mark ? at : at - 1;
    const std::string full = Text();
    pos = std::min(pos, full.size());
    if (pos == mark) return;
    telex_.Reset(full.substr(0, pos));
    after_ = full.substr(pos);
    ++pending_keys_; // drawn by Flush
}
