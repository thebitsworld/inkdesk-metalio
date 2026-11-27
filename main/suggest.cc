#include "suggest.h"

#include "Utf8.h"
#include "telex.h"
#include "vn_legacy.h"
#include "vn_syllables.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace {

constexpr int kMaxLetters = 12;
// Score = the word's level (4 per doubling of its count) minus these.
constexpr int kSlipCost = 16;      // a neighbour key instead of the one typed
constexpr int kExtraKeyCost = 20;  // a key too many or one missing
constexpr int kCompleteCost = 3;   // the word is longer than what was typed...
constexpr int kWholeCost = 16;     // ...when what was typed is already a syllable ("chin": chín before chính)
constexpr int kPerLetterCost = 2;  // ...per letter it adds

// Shapes a letter can have besides its tone.
enum : uint8_t { kPlain = 0, kCirc, kBreve, kHorn, kStroke };

// A letter as (ASCII base, shape, tone 0..5), packed: base | shape << 8 | tone << 12.
// Direct tables for U+0000..01FF and U+1EA0..1EFF, built on first use.
uint16_t g_low[0x200];
uint16_t g_ext[0x60];
bool g_ready = false;

uint16_t Pack(char base, uint8_t shape, int tone) {
    return static_cast<uint16_t>(static_cast<uint8_t>(base) | shape << 8 | tone << 12);
}

void Store(uint32_t cp, uint16_t v) {
    if (cp < 0x200) g_low[cp] = v;
    else if (cp >= 0x1EA0 && cp < 0x1F00) g_ext[cp - 0x1EA0] = v;
}

void BuildTables() {
    if (g_ready) return;
    struct Base {
        uint32_t cp;
        char ascii;
        uint8_t shape;
    };
    constexpr Base kVowels[] = {{'a', 'a', kPlain}, {0x0103, 'a', kBreve}, {0x00E2, 'a', kCirc},
                                {'e', 'e', kPlain}, {0x00EA, 'e', kCirc},  {'i', 'i', kPlain},
                                {'o', 'o', kPlain}, {0x00F4, 'o', kCirc},  {0x01A1, 'o', kHorn},
                                {'u', 'u', kPlain}, {0x01B0, 'u', kHorn},  {'y', 'y', kPlain}};
    constexpr uint32_t kToneMarks[6] = {0, 0x0301, 0x0300, 0x0309, 0x0303, 0x0323};
    for (char c = 'a'; c <= 'z'; ++c) Store(static_cast<uint32_t>(c), Pack(c, kPlain, 0));
    Store(0x0111, Pack('d', kStroke, 0));
    for (const Base& b : kVowels) {
        Store(b.cp, Pack(b.ascii, b.shape, 0));
        for (int t = 1; t <= 5; ++t) {
            if (const uint32_t cp = ComposeVietnamese(b.cp, kToneMarks[t])) Store(cp, Pack(b.ascii, b.shape, t));
        }
    }
    g_ready = true;
}

uint16_t Lookup(uint32_t cp) {
    if (cp < 0x200) return g_low[cp];
    if (cp >= 0x1EA0 && cp < 0x1F00) return g_ext[cp - 0x1EA0];
    return 0;
}

// A lower-case word split into letters.
struct Parsed {
    char fold[kMaxLetters + 1];
    uint8_t shape[kMaxLetters];
    int len = 0;
    int tone = 0;
};

bool Parse(const char* utf8, Parsed* p) {
    p->len = 0;
    p->tone = 0;
    const auto* s = reinterpret_cast<const unsigned char*>(utf8);
    while (*s) {
        const uint16_t v = Lookup(utf8NextCodepoint(&s));
        if (v == 0 || p->len == kMaxLetters) return false;
        p->fold[p->len] = static_cast<char>(v & 0xFF);
        p->shape[p->len] = (v >> 8) & 0xF;
        if (v >> 12) p->tone = v >> 12;
        ++p->len;
    }
    p->fold[p->len] = '\0';
    return p->len > 0;
}

std::string Compose(const std::string& keys) {
    TelexComposer t;
    t.Reset("");
    for (char k : keys) t.Key(static_cast<unsigned char>(k));
    return t.Text();
}

// Keys around each letter key (the a..l row sits half a key right of q..p,
// z..m one key and a half).
const char* Neighbours(char c) {
    switch (c) {
    case 'q': return "wa";
    case 'w': return "qeas";
    case 'e': return "wrsd";
    case 'r': return "etdf";
    case 't': return "ryfg";
    case 'y': return "tugh";
    case 'u': return "yihj";
    case 'i': return "uojk";
    case 'o': return "ipkl";
    case 'p': return "ol";
    case 'a': return "qwsz";
    case 's': return "adwezx";
    case 'd': return "sferxc";
    case 'f': return "dgrtcv";
    case 'g': return "fhtyvb";
    case 'h': return "gjyubn";
    case 'j': return "hkuinm";
    case 'k': return "jliom";
    case 'l': return "kop";
    case 'z': return "asx";
    case 'x': return "zcsd";
    case 'c': return "xvdf";
    case 'v': return "cbfg";
    case 'b': return "vngh";
    case 'n': return "bmhj";
    case 'm': return "njk";
    default: return "";
    }
}

struct Pick {
    int index;
    int score;
};

// Every word extending `keys` (as Telex text) with the marks typed: score it.
// Keys with a slip (cost > 0) match only words of their own length.
void Match(const std::string& keys, int cost, std::vector<Pick>* picks) {
    Parsed typed;
    if (!Parse(Compose(keys).c_str(), &typed)) return;
    const VnSyllable* begin = kVnSyllables;
    const VnSyllable* end = kVnSyllables + kVnSyllableCount;
    const VnSyllable* it = std::lower_bound(
        begin, end, typed.fold, [](const VnSyllable& s, const char* f) { return std::strcmp(s.fold, f) < 0; });
    const size_t n = static_cast<size_t>(typed.len);
    const int complete_cost = it != end && std::strcmp(it->fold, typed.fold) == 0 ? kWholeCost : kCompleteCost;
    for (; it != end && std::strncmp(it->fold, typed.fold, n) == 0; ++it) {
        Parsed word;
        if (!Parse(it->word, &word)) continue;
        // A slip and a completion at once is two guesses ("xhin" -> "hình"): too far.
        if (cost > 0 && word.len > typed.len) break;
        if (typed.tone && typed.tone != word.tone) continue;
        bool ok = true;
        for (int i = 0; i < typed.len && ok; ++i) ok = typed.shape[i] == kPlain || typed.shape[i] == word.shape[i];
        if (!ok) continue;
        int score = it->level - cost;
        if (word.len > typed.len) score -= complete_cost + kPerLetterCost * (word.len - typed.len);
        const int index = static_cast<int>(it - begin);
        auto found = std::find_if(picks->begin(), picks->end(), [&](const Pick& p) { return p.index == index; });
        if (found == picks->end()) picks->push_back({index, score});
        else found->score = std::max(found->score, score);
    }
}

uint32_t UpperLetter(uint32_t cp) {
    if (cp >= 'a' && cp <= 'z') return cp - 0x20;
    if (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7) return cp - 0x20;
    switch (cp) {
    case 0x0103: case 0x0111: case 0x0129: case 0x0169: case 0x01A1: return cp - 1;
    case 0x01B0: return 0x01AF;
    default: break;
    }
    if (cp >= 0x1EA0 && cp <= 0x1EF9) return cp & ~1u;
    return cp;
}

std::string Capitalize(const char* word, bool all) {
    std::string out;
    const auto* s = reinterpret_cast<const unsigned char*>(word);
    bool first = true;
    while (*s) {
        const uint32_t cp = utf8NextCodepoint(&s);
        utf8AppendCodepoint(first || all ? UpperLetter(cp) : cp, out);
        first = false;
    }
    return out;
}

} // namespace

int SuggestWords(const std::string& keys, std::string* out, int max) {
    if (keys.empty() || keys.size() > kMaxLetters || max <= 0) return 0;
    BuildTables();
    std::string lower = keys;
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c | 0x20);
        if (c < 'a' || c > 'z') return 0;
    }

    std::vector<Pick> picks;
    Match(lower, 0, &picks);
    const size_t n = lower.size();
    for (size_t i = 0; i < n; ++i) {
        std::string k = lower;
        for (const char* nb = Neighbours(lower[i]); *nb; ++nb) {
            k[i] = *nb;
            Match(k, kSlipCost, &picks);
        }
        if (n > 1) Match(lower.substr(0, i) + lower.substr(i + 1), kExtraKeyCost, &picks);
        // A missing key before this one (a missing last key is a completion).
        for (char c = 'a'; c <= 'z'; ++c) Match(lower.substr(0, i) + c + lower.substr(i), kExtraKeyCost, &picks);
    }

    std::stable_sort(picks.begin(), picks.end(), [](const Pick& a, const Pick& b) { return a.score > b.score; });
    const std::string typed = Compose(lower);
    const bool first_up = keys[0] >= 'A' && keys[0] <= 'Z';
    const bool all_up = n > 1 && std::all_of(keys.begin(), keys.end(), [](char c) { return c >= 'A' && c <= 'Z'; });
    int count = 0;
    for (const Pick& p : picks) {
        if (count == max) break;
        const char* word = kVnSyllables[p.index].word;
        if (typed == word) continue; // already on the screen
        out[count++] = first_up ? Capitalize(word, all_up) : std::string(word);
    }
    return count;
}
