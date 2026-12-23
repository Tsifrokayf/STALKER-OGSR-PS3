# Pure ISO C Lua 5.1.5 + OGSR LuaJIT API compatibility layer (for 64-bit Big-Endian PS3 PPU)
# Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

set(LUA51_SOURCES
    lapi.c lcode.c ldebug.c ldo.c ldump.c lfunc.c lgc.c llex.c
    lmem.c lobject.c lopcodes.c lparser.c lstate.c lstring.c ltable.c
    ltm.c lundump.c lvm.c lzio.c
    lauxlib.c lbaselib.c ldblib.c liolib.c lmathlib.c loslib.c
    ltablib.c lstrlib.c loadlib.c
    lua51_ogsr_compat.c
)

add_library(luajit STATIC ${LUA51_SOURCES})
target_include_directories(luajit PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(luajit PRIVATE LUA_USE_POSIX=0)
target_link_libraries(luajit PUBLIC m)
