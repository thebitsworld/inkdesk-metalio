# PUC Lua 5.4.7 (MIT, Lua.org), as vendored by xteink-pokemon-game for its
# "smudge" app engine (from CrossSmudge, MIT). Built with LUA_32BITS (see
# src/luaconf.h): integers and floats are 32-bit, as on the Xteink readers.
# The standalone interpreter and compiler (lua.c, luac.c) are not included;
# the libraries an app may use are chosen in main/lua_runner.cc.
file(GLOB LUA_SRCS "src/*.c")
idf_component_register(SRCS ${LUA_SRCS} INCLUDE_DIRS "src")
target_compile_options(${COMPONENT_LIB} PRIVATE -w -O2)
