# gb_emu: the Game Boy (Peanut-GB) and Game Boy Color (Walnut-CGB) cores, both
# MIT (licences in cores/*/), behind one C API (include/gb_emu.h). No UI, no
# storage: the game screen is main/gb_*.cc. See README.md.
idf_component_register(
    SRCS "gb_emu.c" "gb_peanut.c" "gb_walnut.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES heap
)

# The cores are single headers with unused helpers and the odd unused variable.
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-unused-variable -Wno-unused-function -Wno-unused-but-set-variable
                       -Wno-unused-parameter -Wno-type-limits -Wno-sign-compare -Wno-implicit-fallthrough -Wno-array-bounds)
