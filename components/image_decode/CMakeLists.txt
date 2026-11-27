# image_decode: JPEG (TJpgDec R0.03, ChaN) and PNG (pngle, MIT, with miniz's
# inflate, MIT) to dithered 16-level gray for the reader. Vendored from
# FreeInkBook's third_party/ (see README.md); decoder_config.h renames the
# symbols the ESP32-S31 ROM also exports.
idf_component_register(
    SRCS "src/image_gray.cc" "src/vendor_decoders.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    PRIV_REQUIRES heap
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-function -Wno-unused-variable -Wno-error)
