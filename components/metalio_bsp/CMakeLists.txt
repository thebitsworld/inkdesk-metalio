# metalio_bsp: board support for the Metalio E-INK4 Plus (ESP32-S31).
# Drivers come from CloudZao's firmware v2.0.83 (see README.md for provenance).
set(BSP "${CMAKE_CURRENT_LIST_DIR}")

# Same source set as the vendor build: lut.S is not compiled there either.
file(GLOB BSP_SRCS
    "${BSP}/src/*.cc"
    "${BSP}/util/*.c"
    "${BSP}/util/*.cc"
    "${BSP}/bus/*.c"
    "${BSP}/display/*.c"
    "${BSP}/display/*.cc"
    "${BSP}/display/waveforms/*.c"
    "${BSP}/display/output_lcd/*.c"
    "${BSP}/display/output_common/*.c"
    "${BSP}/input/*.cc"
    "${BSP}/periph/*.cc"
    "${BSP}/power/*.c"
    "${BSP}/power/*.cc"
    "${BSP}/sensor/*.cc"
)
if(NOT CONFIG_METALIO_BSP_TOUCH_UPGRADE)
    list(FILTER BSP_SRCS EXCLUDE REGEX "metalio_touch_upgrade[.]cc$")
    set(BSP_EMBED "")
else()
    set(BSP_EMBED "display/firmware/ft6336u_v04_app.bin")
endif()

idf_component_register(
    SRCS ${BSP_SRCS}
    INCLUDE_DIRS
        "include"
        "board"
        "bus"
        "display"
        "display/waveforms"
        "display/output_lcd"
        "display/output_common"
        "input"
        "periph"
        "power"
        "sensor"
        "sleep"
        "util"
    EMBED_FILES ${BSP_EMBED}
    REQUIRES
        driver esp_driver_gpio esp_driver_i2c esp_driver_ledc esp_driver_uart
        fatfs sdmmc esp_driver_sdmmc esp_lcd esp_hal_lcd esp_hal_i2s esp_hal_rmt esp_driver_i2s esp_driver_rmt esp_driver_dma
        esp_hw_support esp_mm esp_timer esp_adc esp_pm nvs_flash log freertos
    PRIV_REQUIRES
        esp_psram esp_rom heap espressif__esp_tinyusb
)

# Vendor ESP32-S31 sleep fixes: wraps pmu_sleep_start etc. and backports the
# PMU PSRAM clock handoff into esp_hw_support.
if(CONFIG_IDF_TARGET_ESP32S31)
    include("${BSP}/sleep/s31_sleep_sdk.cmake")
endif()

# A panel waveform needs uninterrupted PSRAM/cache access: every NVS call waits
# for the panel (display/epd_nvs_guard.cc, vendor design).
foreach(_nvs_fn nvs_open nvs_open_from_partition nvs_close nvs_commit
    nvs_set_i8 nvs_set_u8 nvs_set_i16 nvs_set_u16 nvs_set_i32 nvs_set_u32 nvs_set_i64 nvs_set_u64
    nvs_set_float nvs_set_double nvs_set_str nvs_set_blob
    nvs_get_i8 nvs_get_u8 nvs_get_i16 nvs_get_u16 nvs_get_i32 nvs_get_u32 nvs_get_i64 nvs_get_u64
    nvs_get_float nvs_get_double nvs_get_str nvs_get_blob nvs_find_key
    nvs_erase_key nvs_erase_all nvs_purge_all nvs_get_stats nvs_get_used_entry_count
    nvs_entry_find nvs_entry_find_in_handle nvs_entry_next nvs_entry_info nvs_release_iterator
    nvs_flash_init nvs_flash_init_partition nvs_flash_init_partition_ptr
    nvs_flash_deinit nvs_flash_deinit_partition nvs_flash_erase nvs_flash_erase_partition
    nvs_flash_erase_partition_ptr nvs_flash_secure_init nvs_flash_secure_init_partition
    nvs_flash_generate_keys nvs_flash_read_security_cfg
    nvs_flash_generate_keys_v2 nvs_flash_read_security_cfg_v2)
    target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${_nvs_fn}")
endforeach()
if(CONFIG_NVS_BDL_STACK)
    target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=nvs_flash_init_partition_bdl")
endif()

# Vendor code relies on these being warnings, not errors.
target_compile_options(${COMPONENT_LIB} PRIVATE
    -Wno-error=format-truncation
    -Wno-error=unused-function
    -Wno-error=maybe-uninitialized
    -Wno-missing-field-initializers
    -Wno-format
)
