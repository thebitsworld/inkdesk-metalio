#pragma once

// TrueType / OpenType reading fonts from the card. A .ttf/.otf family in
// /sd/fonts ("Literata-Regular.ttf", "Literata-Bold.ttf", ...) is rasterized
// with stb_truetype into CrossInk's .cpfont v4 (the four styles, 2-bit), the
// same way CrossInk's fontconvert.py renders: size in points at 150 dpi,
// unhinted advances in 1/16 px, the darker anti-aliasing thresholds of its
// reader fonts. The result is cached on the card and loaded like any
// .cpfont (sd_fonts.h). Latin, Vietnamese and common punctuation only;
// no kerning or ligatures.

#include <string>

/** The files of a family's styles: regular, bold, italic, bold italic ("" when missing). */
struct TtfFamily {
    std::string path[4];
};

/** Style id (0 regular, 1 bold, 2 italic, 3 bold italic) and family name from a font file name; false if not .ttf/.otf. */
bool ParseTtfName(const std::string& file_name, std::string* family, int* style);

/** Write a .cpfont v4 of `family` at `size` pt to `out_path`; false (with a reason) on failure. */
bool TtfToCpfont(const TtfFamily& family, int size, const std::string& out_path, std::string* error);
