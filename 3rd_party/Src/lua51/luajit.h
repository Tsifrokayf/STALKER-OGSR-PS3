/* Compatibility header for OGSR / Luabind when built with pure-C Lua 5.1.5 on PS3 (PPC64 Big-Endian).
 * Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team
 */
#ifndef _LUAJIT_H
#define _LUAJIT_H

#include "lua.h"
#include <stddef.h>

#define LUAJIT_VERSION     "Lua 5.1.5 (OGSR PS3)"
#define LUAJIT_VERSION_NUM 20100
#define LUAJIT_COPYRIGHT   "Copyright (C) Lua.org, PUC-Rio"
#define LUAJIT_URL         "https://www.lua.org/"

#define LUAJIT_MODE_MASK   0x00ff
enum {
    LUAJIT_MODE_ENGINE,
    LUAJIT_MODE_DEBUG,
    LUAJIT_MODE_FUNC,
    LUAJIT_MODE_ALLFUNC,
    LUAJIT_MODE_ALLSUBFUNC,
    LUAJIT_MODE_TRACE,
    LUAJIT_MODE_WRAPCFUNC = 0x10,
    LUAJIT_MODE_MAX
};
#define LUAJIT_MODE_OFF    0x0000
#define LUAJIT_MODE_ON     0x0100
#define LUAJIT_MODE_FLUSH  0x0200

#ifdef __cplusplus
extern "C" {
#endif

LUA_API int      luaJIT_setmode(lua_State* L, int idx, int mode);
LUA_API void*    luaJIT_newuserdata_nofinalizer(lua_State* L, size_t size);
LUA_API int      luaJIT_gcstep_capped(lua_State* L, int kb, int max_us);
LUA_API size_t   luaJIT_gcdebt(lua_State* L);
LUA_API int      luaJIT_gcprof(lua_State* L, int enable, double* sum_us, double* max_us, unsigned* n, size_t* maxcost);
LUA_API unsigned luaJIT_gcprof_cycle(double* atomic_us, size_t* atomic_sz, unsigned* grayagain_n,
                                     double* mark_us, unsigned* mark_steps, size_t* heap, double* strresize_us);
LUA_API void     luaJIT_gc_udmove(int on);
LUA_API void     luaJIT_gc_udsettle(int on);
LUA_API void     luaJIT_gc_udlist_stats(unsigned* visited, unsigned* moved, double* walk_us,
                                        unsigned* settled, unsigned* prewalk_visits);
LUA_API unsigned luaJIT_gc_udlist_walk(lua_State* L,
                                       void (*cb)(void* ctx, void* payload, const void* mt, int pending),
                                       void* ctx);

#ifdef __cplusplus
}
#endif

#endif
