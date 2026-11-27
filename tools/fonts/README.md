# Fonts

## TrueType / OpenType from the card (easiest)

Copy the font's files to `/sd/fonts` (over USB, or "Gửi sách" on the Wi-Fi
screen), one file per style:

    /sd/fonts/Literata-Regular.ttf
    /sd/fonts/Literata-Bold.ttf
    /sd/fonts/Literata-Italic.ttf
    /sd/fonts/Literata-BoldItalic.ttf

Only the regular file is needed; missing styles fall back to it. The family
appears in the reader menu's "Kiểu chữ" (cycle past Bitter and Lexend). The
first time a size is used the reader builds it (a few seconds, "Đang dựng
phông …") into `/sd/fonts/.cache/<Family>_<size>-<stamp>.cpfont`; later it
loads at once. Fonts up to 8 MB per file; Latin, Vietnamese and common
punctuation are built, without kerning (main/ttf_font.cc).

# Fonts

## Built-in fonts

`make-reader-fonts.sh` regenerates the fonts compiled into the firmware
(Bitter and Lexend Deca, 12-20 pt) with CrossInk's `fontconvert.py`. See the
comments at its top. Each built-in font adds to the app's size, so new
families should go on the card instead.

## Fonts on the SD card

The reader also uses CrossInk's `.cpfont` v4 files from `/sd/fonts`. Each
file holds one size, with up to four styles. The file name is
`<Name>_<size>.cpfont`: the family is `<Name>` and the size is in points.
In the reader menu, "Kiểu chữ" goes through Bitter, Lexend, and then each
family on the card. The size used is the nearest size the family has, and
headings use the bold of the next size up.

CrossInk's own SD font packs work if they contain Vietnamese. To make your
own from TTF/OTF files, use CrossInk's converter (in WSL `~/ref/CrossInk`,
with the venv that `make-reader-fonts.sh` creates). Use an interval set
that covers Vietnamese, such as `builtin` or `reading`:

```bash
SC=~/ref/CrossInk/lib/EpdFont/scripts/fontconvert_sdcard.py
~/.venvs/fontconvert/bin/python $SC --intervals builtin --darken-aa \
  --sizes 12,14,16,18,20 --name Literata \
  --regular Literata-Regular.ttf --bold Literata-Bold.ttf \
  --italic Literata-Italic.ttf --bolditalic Literata-BoldItalic.ttf \
  --output-dir out/
# then copy out/Literata_*.cpfont to /sd/fonts
```

Notes:

- A family with only some styles still works. A missing bold falls back to
  the regular style.
- A size takes roughly 0.1-0.4 MB of PSRAM while it is in use. Only the
  current size and the next one up are loaded.
- Check that the font actually has Vietnamese glyphs. `--intervals` only
  selects which characters to take, so letters missing from the TTF stay
  missing in the `.cpfont`.
