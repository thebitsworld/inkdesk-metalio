idf_component_register(
    SRCS "app_main.cc" "text_page.cc" "fonts.cc" "txt_book.cc" "reader_view.cc" "library_view.cc" "usb_view.cc" "epub_text.cc" "toc_view.cc" "battery_icon.cc" "settings.cc" "settings_view.cc" "clock_view.cc" "reading_stats.cc" "stats_view.cc" "dictionary.cc" "book_search.cc" "sd_fonts.cc" "thumbnail.cc" "hyphenator.cc" "vn_legacy.cc" "highlights.cc" "bookmarks.cc" "highlights_view.cc" "telex.cc" "suggest.cc" "note_editor.cc"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "assets/sample_vi.txt" "assets/hyph-en-us.pat.txt"
    REQUIRES metalio_bsp crossink_text image_decode nvs_flash esp_timer heap vfs
)
