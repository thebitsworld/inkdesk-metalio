idf_component_register(
    SRCS "app_main.cc" "text_page.cc" "fonts.cc" "txt_book.cc" "reader_view.cc" "library_view.cc" "usb_view.cc" "epub_text.cc" "toc_view.cc" "battery_icon.cc" "settings.cc" "settings_view.cc" "clock_view.cc" "reading_stats.cc" "stats_view.cc" "dictionary.cc" "book_search.cc" "sd_fonts.cc" "thumbnail.cc" "wifi.cc" "wifi_view.cc" "book_server.cc" "http.cc" "net_util.cc" "md5.cc" "kosync.cc" "kosync_map.cc" "opds.cc" "panel_view.cc" "ttf_font.cc" "hyphenator.cc" "vn_legacy.cc" "highlights.cc" "bookmarks.cc" "highlights_view.cc" "telex.cc" "suggest.cc" "note_editor.cc" "ui.cc" "gesture.cc" "explore_view.cc" "quick_panel.cc" "home_view.cc" "desk_view.cc" "desk_service.cc" "key_map.cc" "safe_file.cc" "updater.cc" "logbook.cc" "file_ops.cc" "files_view.cc" "pokemon_view.cc" "pokemon_art.cc" "pokemon_app.cc" "pokemon_battle.cc" "pokemon_move_effect.cc" "pokemon_reading.cc"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "assets/hyph-en-us.pat.txt"
    REQUIRES metalio_bsp crossink_text image_decode nvs_flash esp_timer heap vfs esp_wifi esp_netif esp_event esp_http_server esp_http_client mbedtls stb_truetype desk app_update esp_app_format qrcodegen pokemon_store
)
