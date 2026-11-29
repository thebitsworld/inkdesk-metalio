# Lua 5.4.7

PUC Lua 5.4.7 (MIT, see LICENSE), taken unchanged from
[xteink-pokemon-game](https://github.com/thebitsworld/xteink-pokemon-game)'s
`lib/Lua`, where it runs the "smudge" app engine that came from
[CrossSmudge](https://github.com/Mumfee/CrossSmudge) (MIT). `luaconf.h` sets
`LUA_32BITS`, so apps behave as on the Xteink readers (32-bit integers and
floats). inkdesk runs it in `main/lua_runner.cc`.
