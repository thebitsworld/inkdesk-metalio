#pragma once

// StarDict dictionaries on the card (as CrossInk and DuoReader use): put the
// .ifo, .idx and .dict (or dictzip'ed .dict.dz) files of one or more
// dictionaries in /sd/dict (each in its own folder or side by side). A word
// is looked up in each dictionary in turn, as written, in lower case, then
// as English base forms (books -> book, studied -> study, running -> run).
//
// The .idx is sorted (StarDict order: ASCII case-insensitive, then bytes).
// The first lookup scans it once and keeps every 32nd headword with its
// offset (also saved next to the book caches, so later starts read that
// instead); a lookup is then a binary search over those and a short scan.

#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#ifndef INKDESK_DICT_DIR
#define INKDESK_DICT_DIR "/sd/dict"
#endif

class Dictionary {
public:
    struct Result {
        std::string headword;   // as in the dictionary
        std::string text;       // plain text, '\n' between lines
        std::string dictionary; // its name (bookname)
    };

    Dictionary();
    ~Dictionary();
    Dictionary(Dictionary&&) noexcept;
    Dictionary& operator=(Dictionary&&) noexcept;

    /** Find the dictionaries in INKDESK_DICT_DIR (cheap; files are opened on the first lookup). */
    void Scan();
    bool Available() const { return !books_.empty(); }

    /** Look `word` up (a selection: punctuation around it is dropped). */
    bool Lookup(const std::string& word, Result* out);

    /** The word as looked up: trimmed of punctuation and spaces. */
    static std::string Clean(const std::string& selection);
    /** Spellings tried for `word`: itself, lower case, English base forms. */
    static std::vector<std::string> Variants(const std::string& word);
    /** Plain text from a StarDict entry of type `type` ('m' text, 'h' HTML, 'x' XDXF, 'g' Pango). */
    static std::string PlainEntry(char type, const std::string& data);

private:
    struct Book;
    std::vector<std::unique_ptr<Book>> books_;
};
