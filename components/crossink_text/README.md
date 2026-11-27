# crossink_text

Font and UTF-8 libraries from **xteink-pokemon-game** (CrossInk / CrossPoint
Reader, MIT; see `licenses/`), copied from commit `ddc76f7b2` (see
`SOURCE_COMMIT`). They build on plain ESP-IDF for the ESP32-S31, where
arduino-esp32 is not available.

| Directory | Source (`lib/...`) | Use |
| --- | --- | --- |
| `EpdFont/` | `EpdFont/EpdFont.*`, `EpdFontData.h`, `FontDecompressor.*` | Glyph lookup, kerning, ligatures, compressed glyph groups |
| `Utf8/` | `Utf8/` | UTF-8 decoding, NFC composition (decomposed Vietnamese input) |
| `InflateReader/`, `uzlib/` | `InflateReader/`, `uzlib/src/` | DEFLATE for compressed font groups |
| `Memory/Memory.h` | `Memory/` | Heap helpers used by `FontDecompressor` |
| `fonts/lexenddeca_14_regular.h` | `EpdFont/builtinFonts/` | Lexend Deca 14 pt, 2-bit, compressed (OFL) |
| `fonts/fontconvert.py` | `EpdFont/scripts/` | Generates more fonts/sizes (needs `freetype-py`) |
| `compat/` | new | `Arduino.h` (`millis`/`micros`) and `Logging.h` (`LOG_*` to `ESP_LOG*`) shims |

Only change to copied code: `Memory/Memory.h` calls `::aligned_alloc`
(no `std::aligned_alloc` in the ESP-IDF C library), marked `inkdesk:`.

`GfxRenderer` was **not** ported: it is built around the Xteink's 1-bit SPI
panels (black/white frame plus LSB/MSB gray planes). inkdesk draws the
2-bit glyphs straight into the Metalio's 16-level framebuffer instead
(`main/text_page.cc`).

## What the full reader will need

Counted on 27 November 2026 in `lib/Epub`, `lib/Txt`, `lib/ZipFile`:
20 includes of `HalStorage.h`, 13 of `FsHelpers.h`, 10 of `Print.h`,
8 of `Arduino.h`, 3 of `BufferedFile.h`. Porting them means an inkdesk
`HalStorage` on top of the SD card (not in the BSP yet) and a small `Print`
shim, not arduino-esp32.
