/* Configuration shared by every file that compiles or calls the vendored
 * decoders (TJpgDec, pngle, miniz's tinfl).
 *
 * The ESP32-S31 mask ROM exports jd_prepare, jd_decomp, tinfl_decompress and
 * mz_adler32 by direct linker-script assignment (esp32s31.rom.ld), which
 * overrides object-file definitions: without these renames the firmware
 * would silently call ROM builds with other configurations and struct
 * layouts. Same lesson as FreeInkBook's MinizConfig.h. */
#pragma once

#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_ARCHIVE_WRITING_APIS
#define MINIZ_NO_DEFLATE_APIS
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES

#define tinfl_decompress inkdesk_tinfl_decompress
#define tinfl_decompress_mem_to_heap inkdesk_tinfl_decompress_mem_to_heap
#define tinfl_decompress_mem_to_mem inkdesk_tinfl_decompress_mem_to_mem
#define tinfl_decompress_mem_to_callback inkdesk_tinfl_decompress_mem_to_callback
#define mz_crc32 inkdesk_mz_crc32
#define mz_adler32 inkdesk_mz_adler32
#define mz_free inkdesk_mz_free

#define jd_prepare inkdesk_jd_prepare
#define jd_decomp inkdesk_jd_decomp

/* Relative paths: ESP-IDF ships a ROM miniz.h with the same include guard
 * but a different struct layout. */
#include "../third_party/miniz/miniz.h"
#include "../third_party/tjpgd/tjpgd.h"
