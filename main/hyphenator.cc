#include "hyphenator.h"

#include <algorithm>
#include <cctype>
#include <cstring>

#include <esp_heap_caps.h>

extern const char hyph_en_us_start[] asm("_binary_hyph_en_us_pat_txt_start");
extern const char hyph_en_us_end[] asm("_binary_hyph_en_us_pat_txt_end");

namespace {

void* Alloc(size_t bytes) {
    void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
}

} // namespace

const Hyphenator& Hyphenator::English() {
    static Hyphenator instance;
    return instance;
}

Hyphenator::Hyphenator() {
    // A pattern like "a1b2c" becomes letters "abc" and digits {0,1,2,0}.
    const char* src = hyph_en_us_start;
    const char* end = hyph_en_us_end;
    while (end > src && end[-1] == '\0') --end; // EMBED_TXTFILES adds a NUL
    size_t lines = 0;
    for (const char* p = src; p < end; ++p) lines += *p == '\n';
    ++lines;
    // Each pattern needs at most 2 * length + 2 bytes.
    char* data = static_cast<char*>(Alloc(static_cast<size_t>(end - src) * 2 + lines * 2));
    Entry* entries = static_cast<Entry*>(Alloc(sizeof(Entry) * lines));
    if (data == nullptr || entries == nullptr) {
        heap_caps_free(data);
        heap_caps_free(entries);
        return; // no hyphenation
    }
    size_t used = 0, n = 0;
    for (const char* p = src; p < end;) {
        const char* e = p;
        while (e < end && *e != '\n' && *e != '\r') ++e;
        if (e > p) {
            const uint32_t letters_at = static_cast<uint32_t>(used);
            uint8_t digits[16] = {};
            int nl = 0;
            for (const char* c = p; c < e && nl < 15; ++c) {
                if (*c >= '0' && *c <= '9') {
                    digits[nl] = static_cast<uint8_t>(*c - '0');
                } else {
                    data[used++] = *c;
                    ++nl;
                }
            }
            data[used++] = '\0';
            entries[n].letters = letters_at;
            entries[n].digits = static_cast<uint32_t>(used);
            for (int i = 0; i <= nl; ++i) data[used++] = static_cast<char>(digits[i]);
            ++n;
        }
        p = e;
        while (p < end && (*p == '\n' || *p == '\r')) ++p;
    }
    std::sort(entries, entries + n,
              [data](const Entry& a, const Entry& b) { return strcmp(data + a.letters, data + b.letters) < 0; });
    data_ = data;
    entries_ = entries;
    count_ = n;
}

bool Hyphenator::Breaks(const char* word, size_t len, bool* points) const {
    if (count_ == 0 || len < 5 || len > kMaxWord) return false;
    char w[kMaxWord + 3];
    w[0] = '.';
    for (size_t i = 0; i < len; ++i) {
        const unsigned char c = static_cast<unsigned char>(word[i]);
        if (!isalpha(c) || c >= 0x80) return false;
        w[i + 1] = static_cast<char>(tolower(c));
    }
    w[len + 1] = '.';
    const size_t n = len + 2;
    uint8_t prio[kMaxWord + 3] = {};
    char key[16];
    for (size_t i = 0; i < n; ++i) {
        for (size_t j = i + 1; j <= n && j - i < sizeof(key); ++j) {
            memcpy(key, w + i, j - i);
            key[j - i] = '\0';
            const Entry* lo = entries_;
            const Entry* hi = entries_ + count_;
            while (lo < hi) { // binary search for an exact match
                const Entry* mid = lo + (hi - lo) / 2;
                const int c = strcmp(data_ + mid->letters, key);
                if (c == 0) {
                    const uint8_t* d = reinterpret_cast<const uint8_t*>(data_ + mid->digits);
                    for (size_t k = 0; k <= j - i; ++k) prio[i + k] = std::max(prio[i + k], d[k]);
                    break;
                }
                if (c < 0) {
                    lo = mid + 1;
                } else {
                    hi = mid;
                }
            }
        }
    }
    // prio[k] is the priority between w[k-1] and w[k]; letter i is w[i+1],
    // so a break after letter i is prio[i + 2]. Odd = allowed.
    // hyphenmins: at least 2 letters before (i >= 1) and 3 after a break.
    for (size_t i = 0; i < len; ++i) points[i] = i >= 1 && len - i - 1 >= 3 && (prio[i + 2] & 1);
    return true;
}
