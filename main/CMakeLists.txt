idf_component_register(
    SRCS "app_main.cc" "text_page.cc" "fonts.cc"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "assets/sample_vi.txt"
    REQUIRES metalio_bsp crossink_text nvs_flash esp_timer
)
