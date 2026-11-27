# image_decode

JPEG and PNG pictures from EPUB books to the panel's 16 gray levels
(`include/image_gray.h`): decode, scale down by area averaging while
decoding, compose transparency over white, Floyd-Steinberg dither, pack two
pixels per byte.

| Path | Source | License |
|---|---|---|
| `third_party/tjpgd/` | TJpgDec R0.03 by ChaN, via FreeInkBook (grayscale output configured in `tjpgdcnf.h`) | ChaN's free license (notice kept in `tjpgd.c`) |
| `third_party/pngle/` | pngle by kikuchan, via FreeInkBook | MIT (`LICENSE`) |
| `third_party/miniz/` | miniz (inflate only is compiled), via FreeInkBook | MIT (`LICENSE`) |
| `src/` | inkdesk | project license |

FreeInkBook lives in `freeink-sdk/libs/book/FreeInkBook/third_party/` of the
xteink-pokemon-game checkout.

`src/decoder_config.h` renames `jd_prepare`, `jd_decomp`, `tinfl_*` and
`mz_*`: the ESP32-S31 ROM exports those names by direct assignment in
`esp32s31.rom.ld`, which would otherwise win over our objects and run ROM
builds with other configurations. Baseline JPEG only (TJpgDec does not do
progressive JPEG).
