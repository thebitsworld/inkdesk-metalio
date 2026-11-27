#pragma once

// Reading fonts from the card (/sd/fonts and its subfolders). TrueType/OpenType families (.ttf/.otf, one
// file per style: "Name-Regular.ttf", "Name-Bold.ttf", "Name-Italic.ttf",
// "Name-BoldItalic.ttf") are turned into .cpfont files for each size when
// first used (ttf_font.h) and kept in /sd/fonts/.cache.
// CrossInk's .cpfont v4 format (all four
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
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "fonts.h"
#include "ttf_font.h"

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

    /** Called with a message before a .ttf size is built (it takes a few seconds). */
    void SetBusyCallback(std::function<void(const std::string&)> cb) { busy_ = std::move(cb); }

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
    std::map<std::string, TtfFamily> ttf_; // families from .ttf/.otf files
    std::function<void(const std::string&)> busy_;
    File body_, heading_;
    /** The cached .cpfont of a .ttf family at `size`, built if missing; empty on failure. */
    std::string TtfSize(const std::string& family, int size);
    void ScanDir(const std::string& dir, int depth);
};
