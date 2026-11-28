# pokemon_store: the game's save files (A/B snapshots with CRC) on the SD card
# and the PokemonService that joins them with the rules, from
# xteink-pokemon-game src/pokemon (MIT). Changes: the save directory
# (/.inkdesk/pokemon), HalStorage/Logging replaced by the small stdio versions
# in include/, and device_service.cpp instead of the game's Arduino singleton
# (POKEMON_SERVICE_HOST_TEST switches that one off). See README.md.
file(GLOB PS_SRCS "${CMAKE_CURRENT_LIST_DIR}/src/*.cpp")

idf_component_register(
    SRCS ${PS_SRCS}
    INCLUDE_DIRS "src" "include"
    REQUIRES pokemon_core log esp_hw_support
)
target_compile_definitions(${COMPONENT_LIB} PUBLIC POKEMON_SERVICE_HOST_TEST=1)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-variable -Wno-unused-function)
