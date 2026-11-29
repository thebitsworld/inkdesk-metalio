#include "vn_legacy.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include "Utf8.h"
#include "vn_legacy_tables.h"

namespace {

constexpr uint32_t kGrave = 0x0300, kAcute = 0x0301, kCircumflex = 0x0302, kTilde = 0x0303, kBreve = 0x0306,
                   kHook = 0x0309, kDotBelow = 0x0323;

bool IsToneMark(uint32_t cp) {
    return cp == kGrave || cp == kAcute || cp == kTilde || cp == kHook || cp == kDotBelow;
}

// â ê ô ă (and capitals) as plain vowel + shape mark: the dot below goes
// between them (ậ = ạ + circumflex), since Utf8's composition does not reorder.
bool SplitShape(uint32_t cp, uint32_t* base, uint32_t* shape) {
    switch (cp) {
    case 0x00E2: *base = 'a'; *shape = kCircumflex; return true;
    case 0x00C2: *base = 'A'; *shape = kCircumflex; return true;
    case 0x00EA: *base = 'e'; *shape = kCircumflex; return true;
    case 0x00CA: *base = 'E'; *shape = kCircumflex; return true;
    case 0x00F4: *base = 'o'; *shape = kCircumflex; return true;
    case 0x00D4: *base = 'O'; *shape = kCircumflex; return true;
    case 0x0103: *base = 'a'; *shape = kBreve; return true;
    case 0x0102: *base = 'A'; *shape = kBreve; return true;
    default: return false;
    }
}

// VNI Windows: a vowel byte followed by one of these modifier bytes. Small
// letters for small vowels, the same letter minus 0x20 for capitals; files
// mix them, so either case is accepted after either vowel. `shape` is 0 for
// a tone alone.
struct VniModifier {
    uint8_t byte; // small-letter form
    uint32_t shape, tone;
};
constexpr VniModifier kVniModifiers[] = {
    {0xF9, 0, kAcute},           {0xF8, 0, kGrave},           {0xFB, 0, kHook},
    {0xF5, 0, kTilde},           {0xEF, 0, kDotBelow},        {0xE2, kCircumflex, 0},
    {0xE1, kCircumflex, kAcute}, {0xE0, kCircumflex, kGrave}, {0xE5, kCircumflex, kHook},
    {0xE3, kCircumflex, kTilde}, {0xE4, kCircumflex, kDotBelow}, {0xEA, kBreve, 0},
    {0xE9, kBreve, kAcute},      {0xE8, kBreve, kGrave},      {0xFA, kBreve, kHook},
    {0xFC, kBreve, kTilde},      {0xEB, kBreve, kDotBelow},
};

const VniModifier* FindVniModifier(uint8_t b, uint32_t vowel) {
    if (b >= 0xC0 && b <= 0xDF) b += 0x20;
    for (const VniModifier& m : kVniModifiers) {
        if (m.byte != b) continue;
        const uint32_t v = vowel | 0x20; // ASCII lower case (ơ/ư are never ASCII)
        if (m.shape == kCircumflex && v != 'a' && v != 'e' && v != 'o') return nullptr;
        if (m.shape == kBreve && v != 'a') return nullptr;
        return &m;
    }
    return nullptr;
}

// VNI letters that are one byte: đ, ơ, ư and the toned i, ĩ ... and ỵ.
uint32_t VniSingle(uint8_t b) {
    switch (b) {
    case 0xF1: return 0x0111; case 0xD1: return 0x0110; // đ Đ
    case 0xF4: return 0x01A1; case 0xD4: return 0x01A0; // ơ Ơ
    case 0xF6: return 0x01B0; case 0xD6: return 0x01AF; // ư Ư
    case 0xED: return 0x00ED; case 0xCD: return 0x00CD; // í Í
    case 0xEC: return 0x00EC; case 0xCC: return 0x00CC; // ì Ì
    case 0xE6: return 0x1EC9; case 0xC6: return 0x1EC8; // ỉ Ỉ
    case 0xF3: return 0x0129; case 0xD3: return 0x0128; // ĩ Ĩ
    case 0xF2: return 0x1ECB; case 0xD2: return 0x1ECA; // ị Ị
    case 0xEE: return 0x1EF5; case 0xCE: return 0x1EF4; // ỵ Ỵ
    default: return 0;
    }
}

bool IsVniVowel(uint32_t cp) {
    switch (cp | (cp < 0x80 ? 0x20 : 0)) {
    case 'a': case 'e': case 'o': case 'u': case 'y': return true;
    default: return cp == 0x01A1 || cp == 0x01A0 || cp == 0x01B0 || cp == 0x01AF;
    }
}

// TCVN3 (TCVN 5712 VN1) capitals in the C0 range, where no other room was
// left: Ú Ụ Ừ Ử Ữ Ứ Ự Ỳ Ỷ Ỹ Ý Ỵ (as glibc's TCVN5712-1). 0: a control code.
constexpr uint16_t kTcvn3Low[0x18] = {
    0, 0x00DA, 0x1EE4, 0, 0x1EEA, 0x1EEC, 0x1EEE, 0,                   // 00
    0, 0,      0,      0, 0,      0,      0,      0,                   // 08 (tab, newlines kept)
    0, 0x1EE8, 0x1EF0, 0x1EF2, 0x1EF6, 0x1EF8, 0x00DD, 0x1EF4,          // 10
};

// ---- detection --------------------------------------------------------------

// Common Vietnamese words with diacritics: a right decoding is full of them,
// a wrong one has almost none.
constexpr const char* kCommonWords[] = {
    "của", "và", "là", "người", "không", "một", "có", "những", "được", "trong", "đã", "này", "cho", "với",
    "các", "tôi", "đến", "nói", "thì", "lại", "như", "ông", "đó", "mà", "nhưng", "cũng", "đi", "vào", "đây",
    "nó", "sẽ", "mình", "phải", "rồi", "gì", "thế", "lên", "bị", "để", "từ", "nhiều", "biết", "nhà", "năm",
    "về", "ở", "hơn", "còn", "chỉ", "làm", "thấy", "ngày", "đầu", "bà", "trên", "nào", "vì", "chúng", "nhìn",
    "mới", "muốn", "hỏi", "việc", "chưa", "đang", "cô", "hết", "giờ", "ấy", "họ", "vẫn", "sự", "trước", "mắt",
    "thể", "nước", "thời", "cả", "lúc", "đứng", "tiếng", "đâu", "bạn", "điều", "cười", "chết", "cậu",
};

uint32_t ToLowerVi(uint32_t cp) {
    if (cp < 0x80) return (cp >= 'A' && cp <= 'Z') ? cp + 0x20 : cp;
    if (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) return cp + 0x20;
    if (cp == 0x0102 || cp == 0x0110 || cp == 0x0128 || cp == 0x0168 || cp == 0x01A0) return cp + 1;
    if (cp == 0x01AF) return 0x01B0;
    if (cp >= 0x1EA0 && cp <= 0x1EF9 && (cp & 1) == 0) return cp + 1;
    return cp;
}

bool IsWordChar(uint32_t cp) {
    if (cp < 0x80) return (cp | 0x20) >= 'a' && (cp | 0x20) <= 'z';
    return (cp >= 0xC0 && cp <= 0x24F && cp != 0xD7 && cp != 0xF7) || (cp >= 0x1E00 && cp <= 0x1EFF) ||
           (cp >= 0x0300 && cp <= 0x036F);
}

const std::vector<std::string>& CommonWords() {
    static const std::vector<std::string> words = [] {
        std::vector<std::string> w(std::begin(kCommonWords), std::end(kCommonWords));
        std::sort(w.begin(), w.end());
        return w;
    }();
    return words;
}

size_t CountCommonWords(const std::string& text) {
    const auto& words = CommonWords();
    size_t hits = 0;
    std::string word;
    auto end_word = [&] {
        if (!word.empty() && std::binary_search(words.begin(), words.end(), word)) ++hits;
        word.clear();
    };
    const auto* p = reinterpret_cast<const unsigned char*>(text.c_str());
    while (*p) {
        const uint32_t cp = utf8NextCodepoint(&p);
        if (cp == 0) break;
        if (IsWordChar(cp)) {
            utf8AppendCodepoint(ToLowerVi(cp), word);
        } else {
            end_word();
        }
    }
    end_word();
    return hits;
}

// Length of the valid UTF-8 sequence at p (2..4), or 0.
size_t Utf8SequenceLength(const uint8_t* p, size_t left) {
    const uint8_t c = p[0];
    size_t n;
    uint32_t cp;
    if (c >= 0xC2 && c <= 0xDF) n = 2, cp = c & 0x1F;
    else if (c >= 0xE0 && c <= 0xEF) n = 3, cp = c & 0x0F;
    else if (c >= 0xF0 && c <= 0xF4) n = 4, cp = c & 0x07;
    else return 0;
    if (left < n) return 0;
    for (size_t i = 1; i < n; ++i) {
        if ((p[i] & 0xC0) != 0x80) return 0;
        cp = cp << 6 | (p[i] & 0x3F);
    }
    if ((n == 3 && cp < 0x800) || (n == 4 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp <= 0xDFFF)) {
        return 0;
    }
    return n;
}

} // namespace

const char* TextEncodingName(TextEncoding enc) {
    switch (enc) {
    case TextEncoding::Utf8: return "UTF-8";
    case TextEncoding::Cp1258: return "Windows-1258";
    case TextEncoding::Tcvn3: return "TCVN3";
    case TextEncoding::Vni: return "VNI";
    }
    return "?";
}

TextEncoding DetectTextEncoding(const char* data, size_t len, bool at_eof) {
    const auto* p = reinterpret_cast<const uint8_t*>(data);
    size_t valid = 0, invalid = 0;
    for (size_t i = 0; i < len;) {
        if (p[i] < 0x80) {
            ++i;
            continue;
        }
        const size_t n = Utf8SequenceLength(p + i, len - i);
        if (n > 0) {
            ++valid;
            i += n;
        } else if (!at_eof && len - i < 4) {
            break; // probably a sequence cut by the end of the sample
        } else {
            ++invalid;
            ++i;
        }
    }
    // UTF-8 with a few broken bytes stays UTF-8.
    if (invalid == 0 || valid >= 20 * invalid) return TextEncoding::Utf8;

    constexpr size_t kSample = 32 * 1024;
    const size_t n = std::min(len, kSample);
    TextEncoding best = TextEncoding::Cp1258;
    size_t best_hits = 0;
    for (TextEncoding enc : {TextEncoding::Cp1258, TextEncoding::Tcvn3, TextEncoding::Vni}) {
        LegacyDecoder dec(enc, false); // control bytes say nothing about the encoding
        std::string text;
        dec.Decode(data, n, text);
        dec.Finish(text);
        const size_t hits = CountCommonWords(text);
        if (hits > best_hits) {
            best_hits = hits;
            best = enc;
        }
    }
    return best;
}

void LegacyDecoder::Flush(std::string& out) {
    if (pending_ != 0) utf8AppendCodepoint(pending_, out);
    pending_ = 0;
    vni_vowel_ = false;
}

void LegacyDecoder::Emit(uint32_t cp, std::string& out) {
    Flush(out);
    pending_ = cp;
}

uint32_t ComposeVietnamese(uint32_t base, uint32_t mark) {
    if (const uint32_t c = utf8ComposePair(base, mark)) return c;
    uint32_t plain, shape;
    if (mark == kDotBelow && SplitShape(base, &plain, &shape)) {
        const uint32_t dotted = utf8ComposePair(plain, kDotBelow);
        return dotted ? utf8ComposePair(dotted, shape) : 0;
    }
    return 0;
}

void LegacyDecoder::AddMark(uint32_t mark, std::string& out) {
    if (pending_ != 0) {
        if (const uint32_t c = ComposeVietnamese(pending_, mark)) {
            pending_ = c;
            return;
        }
    }
    Flush(out); // no letter to put it on: keep the mark as it is
    utf8AppendCodepoint(mark, out);
}

void LegacyDecoder::Decode(const char* data, size_t len, std::string& out) {
    const auto* p = reinterpret_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i) {
        const uint8_t b = p[i];
        if (enc_ == TextEncoding::Tcvn3 && control_capitals_ && b < sizeof(kTcvn3Low) / sizeof(kTcvn3Low[0]) &&
            kTcvn3Low[b] != 0) {
            Emit(kTcvn3Low[b], out); // a capital TCVN3 puts among the control codes
            continue;
        }
        if (b < 0x80) {
            Emit(b, out);
            vni_vowel_ = enc_ == TextEncoding::Vni && IsVniVowel(b);
            continue;
        }
        if (enc_ == TextEncoding::Vni) {
            if (vni_vowel_) {
                if (const VniModifier* m = FindVniModifier(b, pending_)) {
                    // Utf8 composes in order: dot below first, other tones after the shape.
                    if (m->tone == kDotBelow) AddMark(kDotBelow, out);
                    if (m->shape) AddMark(m->shape, out);
                    if (m->tone && m->tone != kDotBelow) AddMark(m->tone, out);
                    vni_vowel_ = false;
                    continue;
                }
            }
            const uint32_t single = VniSingle(b);
            Emit(single ? single : kCp1252High[b - 0x80], out);
            vni_vowel_ = single != 0 && IsVniVowel(single); // ơ ư take a tone byte
            continue;
        }
        const uint32_t cp = (enc_ == TextEncoding::Tcvn3 ? kTcvn3High : kCp1258High)[b - 0x80];
        if (cp == 0xFFFD) continue; // undefined byte
        if (IsToneMark(cp)) {
            AddMark(cp, out);
        } else {
            Emit(cp, out);
        }
    }
}

void LegacyDecoder::Finish(std::string& out) { Flush(out); }
