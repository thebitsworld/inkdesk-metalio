# pokemon_core: platform-independent game logic from xteink-pokemon-game
# (lib/Pokemon, MIT). No UI, no storage: see README.md. The data tables are
# generated from data/*.csv at build time.
set(PC "${CMAKE_CURRENT_LIST_DIR}")
set(PC_GEN "${CMAKE_CURRENT_BINARY_DIR}/generated")

file(MAKE_DIRECTORY "${PC_GEN}")  # include dir must exist at configure time
file(GLOB PC_SRCS "${PC}/src/*.cpp")

idf_component_register(
    SRCS ${PC_SRCS}
    INCLUDE_DIRS "src" "${PC_GEN}"
)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
file(GLOB PC_GEN_DEPS "${PC}/gen/*.py" "${PC}/data/*.csv")
set(PC_GEN_STAMP "${PC_GEN}/.stamp")
add_custom_command(
    OUTPUT "${PC_GEN_STAMP}"
    COMMAND ${Python3_EXECUTABLE} "${PC}/gen/gen_headers.py" "${PC_GEN}"
    COMMAND ${CMAKE_COMMAND} -E touch "${PC_GEN_STAMP}"
    DEPENDS ${PC_GEN_DEPS}
    COMMENT "Generating Pokemon data tables"
    VERBATIM
)
add_custom_target(pokemon_core_gen DEPENDS "${PC_GEN_STAMP}")
add_dependencies(${COMPONENT_LIB} pokemon_core_gen)

# Every source and header is guarded by this macro (the game's feature toggle).
target_compile_definitions(${COMPONENT_LIB} PUBLIC CROSSINK_ENABLE_POKEMON=1)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-variable -Wno-unused-function)
