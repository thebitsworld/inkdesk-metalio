#pragma once

#include "EpdFontData.h"

/** Book text: Bitter 14 pt (serif, OFL), 2-bit, compressed. */
const EpdFontData* ReaderFont();

/** Book text in italic, bold and bold italic (Bitter 14 pt, same settings). */
const EpdFontData* ReaderItalicFont();
const EpdFontData* ReaderBoldFont();
const EpdFontData* ReaderBoldItalicFont();

/** Chapter headings in books: Bitter 16 pt bold (OFL). */
const EpdFontData* HeadingFont();

/** Book fonts of one size (12-20 pt); the heading is the bold of the next size up. */
struct ReaderFontSet {
    int size;
    const EpdFontData* regular;
    const EpdFontData* italic;
    const EpdFontData* bold;
    const EpdFontData* bold_italic;
    const EpdFontData* heading;
};
/** Family 0 Bitter (serif), 1 Lexend Deca (sans); size 12, 14, 16, 18, 20 (14 for any other). */
const ReaderFontSet& ReaderFonts(int family, int size);

/** Interface text (library, footer, messages): Lexend Deca 14 pt (OFL). */
const EpdFontData* UiFont();

/** Sizes of the interface (Lexend Deca, OFL). The digit sizes hold only "0-9 : % ° - – ." and a space. */
enum class UiSize {
    kCaption,   // 10 pt: section labels, notes
    kSmall,     // 12 pt: secondary lines, tab labels
    kSmallBold, // 12 pt bold
    kBody,      // 14 pt: rows
    kBodyBold,  // 14 pt bold
    kLarge,     // 16 pt
    kLargeBold, // 18 pt bold: card titles
    kTitle,     // 20 pt bold: screen titles
    kHuge,      // 22 pt bold
    kDigits,    // 36 pt bold digits: the clock on Hôm nay, temperatures
    kClock,     // 96 pt bold digits: the Desk clock
};
const EpdFontData* UiFontOf(UiSize size);
