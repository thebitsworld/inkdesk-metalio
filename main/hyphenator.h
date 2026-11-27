#pragma once

// English hyphenation with Liang's algorithm and the hyph-en-us patterns
// (assets/hyph-en-us.pat.txt, hyph-utf8, permissive license). The patterns
// are packed once into PSRAM and searched by binary search: no internal RAM.

#include <cstddef>
#include <cstdint>

class Hyphenator {
public:
    /** The pattern set embedded in the firmware (built on first use). */
    static const Hyphenator& English();

    /**
     * Break opportunities in a word of ASCII letters: points[i] is true when
     * a hyphen may follow letter i (0-based). Keeps 2 letters before and 3
     * after a break (en-US hyphenmins). Returns false for words it does not
     * handle (non-letters, shorter than 5, longer than 48).
     */
    bool Breaks(const char* word, size_t len, bool* points) const;

    static constexpr size_t kMaxWord = 48;

private:
    Hyphenator();
    struct Entry {
        uint32_t letters; // offset of the NUL-terminated letters in data_
        uint32_t digits;  // offset of strlen(letters)+1 priority digits
    };
    const char* data_ = nullptr;
    const Entry* entries_ = nullptr;
    size_t count_ = 0;
};
