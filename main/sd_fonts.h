#pragma once

// Reading fonts from the card, in CrossInk's .cpfont v4 format (all four
// styles of one size in a file, 2-bit bitmaps, uncompressed): put
// <Name>_<size>.cpfont files in /sd/fonts. CrossInk's SD font packs work, as
// do files made with its fontconvert_sdcard.py (see tools/fonts/README.md;
// use an interval set with Vietnamese, e.g. "reading" or "builtin").
//
// Each style's data is read into its own PSRAM block (styles start at any
// byte in the file; the glyph table needs 4-byte alignment) and used in
// place as EpdFontData (the layout matches). Only the size in use (and the
// next size up, for headings) is kept.

#include <cstdint>
#include <string>
#include <vector>

#include "fonts.h"

#ifndef INKDESK_FONT_DIR
#define INKDESK_FONT_DIR "/sd/fonts"
#endif

class SdFonts {
public:
    static SdFonts& Get();

    /** Find the families and sizes in INKDESK_FONT_DIR. */
    void Scan();
    /** Family names, sorted. */
    const std::vector<std::string>& Families() const { return families_; }

    /**
     * Fonts of `family` at `size` (or the nearest size there is); the
     * heading is the bold of the next size up (or this size's bold). The
     * pointers stay valid until the next Load. False if the family is gone
     * or a file cannot be read.
     */
    bool Load(const std::string& family, int size, ReaderFontSet* out);

private:
    struct File {
        std::string path;
        uint8_t* data[4] = {}; // each style's block
        EpdFontData styles[4] = {}; // regular, bold, italic, bold italic
        bool has[4] = {};
        bool Open(const std::string& path);
        void Close();
        const EpdFontData* Style(int id) const; // with fallbacks
    };
    struct Entry {
        std::string family;
        int size;
        std::string path;
    };
    std::vector<Entry> entries_;
    std::vector<std::string> families_;
    File body_, heading_;
};
