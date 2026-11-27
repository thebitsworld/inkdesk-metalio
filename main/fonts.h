#pragma once

#include "EpdFontData.h"

/** Book text: Bitter 14 pt (serif, OFL), 2-bit, compressed. */
const EpdFontData* ReaderFont();

/** Chapter headings in books: Bitter 16 pt bold (OFL). */
const EpdFontData* HeadingFont();

/** Interface text (library, footer, messages): Lexend Deca 14 pt (OFL). */
const EpdFontData* UiFont();
