# crossink_text: font and UTF-8 libraries from xteink-pokemon-game (CrossInk,
# MIT), unchanged apart from the shims in compat/. See README.md.
set(CT "${CMAKE_CURRENT_LIST_DIR}")

idf_component_register(
    SRCS
        "EpdFont/EpdFont.cpp"
        "EpdFont/FontDecompressor.cpp"
        "Utf8/Utf8.cpp"
        "InflateReader/InflateReader.cpp"
        "uzlib/tinflate.c"
        "uzlib/uzlib_checksums.c"
        "Epub/htmlEntities.cpp"
    INCLUDE_DIRS "EpdFont" "Utf8" "InflateReader" "uzlib" "Memory" "compat" "fonts" "Epub"
    REQUIRES esp_timer log heap
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-variable -Wno-unused-function)
