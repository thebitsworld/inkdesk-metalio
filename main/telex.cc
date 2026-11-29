#include "telex.h"

#include "Utf8.h"
#include "vn_legacy.h"

namespace {

constexpr uint32_t kACirc = 0x00E2, kECirc = 0x00EA, kOCirc = 0x00F4, kABreve = 0x0103, kOHorn = 0x01A1,
                   kUHorn = 0x01B0, kDStroke = 0x0111;
constexpr uint32_t kToneMarks[6] = {0, 0x0301, 0x0300, 0x0309, 0x0303, 0x0323}; // none s f r x j

bool IsVowel(uint32_t b) {
    switch (b) {
    case 'a': case 'e': case 'i': case 'o': case 'u': case 'y':
    case kACirc: case kECirc: case kOCirc: case kABreve: case kOHorn: case kUHorn:
        return true;
    default:
        return false;
    }
}

bool IsShaped(uint32_t b) {
    return b == kACirc || b == kECirc || b == kOCirc || b == kABreve || b == kUHorn;
}

uint32_t Upper(uint32_t b) {
    if (b < 0x80) return b - 0x20;
    switch (b) {
    case kACirc: return 0x00C2;
    case kECirc: return 0x00CA;
    case kOCirc: return 0x00D4;
    case kABreve: return 0x0102;
    case kOHorn: return 0x01A0;
    case kUHorn: return 0x01AF;
    case kDStroke: return 0x0110;
    default: return b;
    }
}

int ToneOfKey(uint32_t lc) {
    switch (lc) {
    case 's': return 1;
    case 'f': return 2;
    case 'r': return 3;
    case 'x': return 4;
    case 'j': return 5;
    default: return 0;
    }
}

bool IsAsciiLetter(uint32_t c) { return c < 0x80 && ((c | 0x20) >= 'a' && (c | 0x20) <= 'z'); }

} // namespace

void TelexComposer::Reset(const std::string& text) {
    committed_ = text;
    word_.clear();
    tone_ = 0;
    raw_ = false;
    keys_.clear();
}

void TelexComposer::ReplaceWord(const std::string& word) {
    word_.clear();
    tone_ = 0;
    raw_ = false;
    keys_.clear();
    committed_ += word;
}

bool TelexComposer::HasVowel() const {
    for (const Letter& l : word_) {
        if (IsVowel(l.base)) return true;
    }
    return false;
}

void TelexComposer::Push(uint32_t lower, bool upper) { word_.push_back({lower, upper}); }

void TelexComposer::VowelCluster(size_t* first, size_t* end) const {
    size_t e = word_.size();
    while (e > 0 && !IsVowel(word_[e - 1].base)) --e;
    size_t s = e;
    while (s > 0 && IsVowel(word_[s - 1].base)) --s;
    // The u of "qu" and the i of "gi" belong to the consonant.
    if (e - s > 1 && s > 0 &&
        ((word_[s - 1].base == 'q' && word_[s].base == 'u') || (word_[s - 1].base == 'g' && word_[s].base == 'i'))) {
        ++s;
    }
    *first = s;
    *end = e;
}

int TelexComposer::TonePosition() const {
    size_t s, e;
    VowelCluster(&s, &e);
    if (s == e) return -1;
    for (size_t i = s; i < e; ++i) {
        if (word_[i].base == kOHorn) return static_cast<int>(i); // ươ: on the ơ
    }
    for (size_t i = s; i < e; ++i) {
        if (IsShaped(word_[i].base)) return static_cast<int>(i);
    }
    const size_t n = e - s;
    if (n == 1) return static_cast<int>(s);
    if (e < word_.size()) return static_cast<int>(e - 1); // a final consonant: hoàng, toán
    return static_cast<int>(n == 2 ? s : s + 1);            // hòa, thủy; ngoài, khuỷu
}

std::string TelexComposer::RenderWord() const {
    std::string out;
    const int at = tone_ ? TonePosition() : -1;
    for (size_t i = 0; i < word_.size(); ++i) {
        uint32_t cp = word_[i].upper ? Upper(word_[i].base) : word_[i].base;
        if (static_cast<int>(i) == at) {
            if (const uint32_t c = ComposeVietnamese(cp, kToneMarks[tone_])) cp = c;
        }
        utf8AppendCodepoint(cp, out);
    }
    return out;
}

void TelexComposer::Commit() {
    committed_ += RenderWord();
    word_.clear();
    tone_ = 0;
    raw_ = false;
    keys_.clear();
}

std::string TelexComposer::Text() const { return committed_ + RenderWord(); }

void TelexComposer::Key(uint32_t c) {
    if (plain_) { // as typed: committed at once, no word being composed
        utf8AppendCodepoint(c, committed_);
        return;
    }
    if (!IsAsciiLetter(c)) {
        Commit();
        utf8AppendCodepoint(c, committed_);
        return;
    }
    const bool up = c < 'a';
    const uint32_t lc = c | 0x20;
    keys_ += static_cast<char>(c);
    if (raw_) {
        Push(lc, up);
        return;
    }

    // Tones (only once the word has a vowel).
    const int tone = ToneOfKey(lc);
    if ((tone || lc == 'z') && HasVowel()) {
        if (lc == 'z') {
            if (tone_) {
                tone_ = 0;
            } else {
                Push(lc, up);
            }
        } else if (tone_ == tone) { // twice: undo, keep the letter
            tone_ = 0;
            Push(lc, up);
            raw_ = true;
            raw_at_ = word_.size() - 1; // the letter just pushed
        } else {
            tone_ = tone;
        }
        return;
    }

    // The last run of vowels: the letters a shape key can change.
    size_t run_end = word_.size();
    while (run_end > 0 && !IsVowel(word_[run_end - 1].base)) --run_end;
    size_t run = run_end;
    while (run > 0 && IsVowel(word_[run - 1].base)) --run;

    if (lc == 'a' || lc == 'e' || lc == 'o') { // aa ee oo: circumflex
        const uint32_t circ = lc == 'a' ? kACirc : lc == 'e' ? kECirc : kOCirc;
        for (size_t i = run_end; i-- > run;) {
            if (word_[i].base == lc) {
                word_[i].base = circ;
                return;
            }
            if (word_[i].base == circ) { // undo
                word_[i].base = lc;
                Push(lc, up);
                raw_ = true;
                raw_at_ = word_.size() - 1; // the letter just pushed
                return;
            }
        }
        Push(lc, up);
        return;
    }

    if (lc == 'w') {
        // uo -> ươ (and ươ + w undoes it)
        for (size_t i = run; i + 1 < run_end; ++i) {
            const uint32_t a = word_[i].base, b = word_[i + 1].base;
            if ((a == 'u' || a == kUHorn) && (b == 'o' || b == kOHorn)) {
                if (a == kUHorn && b == kOHorn) {
                    word_[i].base = 'u';
                    word_[i + 1].base = 'o';
                    Push(lc, up);
                    raw_ = true;
                    raw_at_ = word_.size() - 1; // the letter just pushed
                } else {
                    word_[i].base = kUHorn;
                    word_[i + 1].base = kOHorn;
                }
                return;
            }
        }
        for (size_t i = run_end; i-- > run;) {
            uint32_t& b = word_[i].base;
            const uint32_t plain = b == kOHorn ? 'o' : b == kUHorn ? 'u' : b == kABreve ? 'a' : 0;
            if (plain) { // undo
                b = plain;
                Push(lc, up);
                raw_ = true;
                raw_at_ = word_.size() - 1; // the letter just pushed
                return;
            }
            if (b == 'o' || b == 'u' || b == 'a') {
                b = b == 'o' ? kOHorn : b == 'u' ? kUHorn : kABreve;
                return;
            }
        }
        Push(run == run_end ? kUHorn : lc, up); // no vowel yet: w alone is ư
        return;
    }

    if (lc == 'd' && word_.size() == 1) { // dd: đ
        if (word_[0].base == 'd') {
            word_[0].base = kDStroke;
            return;
        }
        if (word_[0].base == kDStroke) { // undo
            word_[0].base = 'd';
            Push(lc, up);
            raw_ = true;
            raw_at_ = word_.size() - 1; // the letter just pushed
            return;
        }
    }
    Push(lc, up);
}

void TelexComposer::Respell() {
    keys_.clear();
    // After an undo: the letters before it re-spelled, the undo as its key
    // twice ("ass" -> "as", "aaa" -> "aa"), the rest as typed.
    const size_t spelled = raw_ ? raw_at_ : word_.size();
    for (size_t i = 0; i < spelled; ++i) {
        const Letter& l = word_[i];
        const char* k;
        switch (l.base) {
        case kACirc: k = "aa"; break;
        case kECirc: k = "ee"; break;
        case kOCirc: k = "oo"; break;
        case kABreve: k = "aw"; break;
        case kOHorn: k = "ow"; break;
        case kUHorn: k = "uw"; break;
        case kDStroke: k = "dd"; break;
        default: k = nullptr; break;
        }
        const char first = static_cast<char>(k ? k[0] : l.base);
        keys_ += l.upper ? static_cast<char>(first - 0x20) : first;
        if (k) keys_ += k[1];
    }
    if (tone_) keys_ += "sfrxj"[tone_ - 1];
    if (raw_) {
        for (size_t i = raw_at_; i < word_.size(); ++i) {
            const char k = static_cast<char>(word_[i].upper ? word_[i].base - 0x20 : word_[i].base); // ASCII here
            keys_ += k;
            if (i == raw_at_) keys_ += k;
        }
    }
}

void TelexComposer::Backspace() {
    if (!word_.empty()) {
        // The tone goes with the letter that shows it.
        if (tone_ && TonePosition() == static_cast<int>(word_.size()) - 1) tone_ = 0;
        word_.pop_back();
        if (!HasVowel()) tone_ = 0;
        // The letter an undo left is gone: Telex works again on what is left
        // ("ass" -> "as", backspace -> "a", then s -> "á").
        if (word_.size() <= raw_at_) raw_ = false;
        Respell();
        return;
    }
    // A finished character: drop its UTF-8 bytes.
    while (!committed_.empty() && (static_cast<uint8_t>(committed_.back()) & 0xC0) == 0x80) committed_.pop_back();
    if (!committed_.empty()) committed_.pop_back();
}
