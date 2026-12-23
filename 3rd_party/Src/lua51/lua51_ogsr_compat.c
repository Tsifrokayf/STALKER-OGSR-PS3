/* OGSR LuaJIT 2.1 extension shims + BitOp + table.new/clear + jit stub over pure-C Lua 5.1.5 (PS3).
 * Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team
 */
#define linit_c
#define LUA_LIB

#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"
#include "luajit.h"

#include <stdint.h>
#include <stdio.h>

/* ---- BitOp library (bit.band / bor / bxor / bnot / lshift / rshift / arshift / rol / ror / bswap / tobit / tohex) ---- */
static uint32_t barg(lua_State* L, int idx)
{
    double d = luaL_checknumber(L, idx);
    int64_t i = (int64_t)d;
    return (uint32_t)i;
}

static int bret(lua_State* L, uint32_t b)
{
    lua_pushnumber(L, (lua_Number)(int32_t)b);
    return 1;
}

static int bit_tobit(lua_State* L)  { return bret(L, barg(L, 1)); }
static int bit_bnot(lua_State* L)   { return bret(L, ~barg(L, 1)); }
static int bit_band(lua_State* L)   { uint32_t b = barg(L, 1); int i, n = lua_gettop(L); for (i = 2; i <= n; ++i) b &= barg(L, i); return bret(L, b); }
static int bit_bor(lua_State* L)    { uint32_t b = barg(L, 1); int i, n = lua_gettop(L); for (i = 2; i <= n; ++i) b |= barg(L, i); return bret(L, b); }
static int bit_bxor(lua_State* L)   { uint32_t b = barg(L, 1); int i, n = lua_gettop(L); for (i = 2; i <= n; ++i) b ^= barg(L, i); return bret(L, b); }
static int bit_lshift(lua_State* L) { uint32_t b = barg(L, 1), s = barg(L, 2) & 31u; return bret(L, b << s); }
static int bit_rshift(lua_State* L) { uint32_t b = barg(L, 1), s = barg(L, 2) & 31u; return bret(L, b >> s); }
static int bit_arshift(lua_State* L){ int32_t  b = (int32_t)barg(L, 1); uint32_t s = barg(L, 2) & 31u; return bret(L, (uint32_t)(b >> s)); }
static int bit_rol(lua_State* L)    { uint32_t b = barg(L, 1), s = barg(L, 2) & 31u; return bret(L, s ? ((b << s) | (b >> (32u - s))) : b); }
static int bit_ror(lua_State* L)    { uint32_t b = barg(L, 1), s = barg(L, 2) & 31u; return bret(L, s ? ((b >> s) | (b << (32u - s))) : b); }
static int bit_bswap(lua_State* L)  { uint32_t b = barg(L, 1); return bret(L, __builtin_bswap32(b)); }
static int bit_tohex(lua_State* L)
{
    uint32_t b = barg(L, 1);
    int32_t n = lua_isnone(L, 2) ? 8 : (int32_t)barg(L, 2);
    const char* hexdigits = "0123456789abcdef";
    char buf[8];
    int i;
    if (n < 0) { n = -n; hexdigits = "0123456789ABCDEF"; }
    if (n > 8) n = 8;
    for (i = n - 1; i >= 0; --i) { buf[i] = hexdigits[b & 15u]; b >>= 4; }
    lua_pushlstring(L, buf, (size_t)n);
    return 1;
}

static const luaL_Reg bit_funcs[] = {
    {"tobit", bit_tobit}, {"bnot", bit_bnot}, {"band", bit_band}, {"bor", bit_bor},
    {"bxor", bit_bxor}, {"lshift", bit_lshift}, {"rshift", bit_rshift}, {"arshift", bit_arshift},
    {"rol", bit_rol}, {"ror", bit_ror}, {"bswap", bit_bswap}, {"tohex", bit_tohex},
    {NULL, NULL}
};

static int luaopen_bit(lua_State* L)
{
    luaL_register(L, "bit", bit_funcs);
    return 1;
}

/* ---- jit stub table (interpreter-only PS3) ---- */
static int jit_noop(lua_State* L)   { (void)L; return 0; }
static int jit_status(lua_State* L) { lua_pushboolean(L, 0); return 1; }
static int luaopen_jit(lua_State* L)
{
    lua_newtable(L);
    lua_pushcfunction(L, jit_noop);   lua_setfield(L, -2, "on");
    lua_pushcfunction(L, jit_noop);   lua_setfield(L, -2, "off");
    lua_pushcfunction(L, jit_noop);   lua_setfield(L, -2, "flush");
    lua_pushcfunction(L, jit_status); lua_setfield(L, -2, "status");
    lua_pushstring(L, LUAJIT_VERSION); lua_setfield(L, -2, "version");
    lua_pushinteger(L, LUAJIT_VERSION_NUM); lua_setfield(L, -2, "version_num");
    lua_pushstring(L, "PS3");         lua_setfield(L, -2, "os");
    lua_pushstring(L, "ppc64");       lua_setfield(L, -2, "arch");
    lua_pushvalue(L, -1);
    lua_setglobal(L, "jit");
    return 1;
}

/* ---- table.new & table.clear LuaJIT helpers ---- */
static int table_new(lua_State* L)
{
    int narr = luaL_optint(L, 1, 0);
    int nrec = luaL_optint(L, 2, 0);
    lua_createtable(L, narr < 0 ? 0 : narr, nrec < 0 ? 0 : nrec);
    return 1;
}

static int table_clear(lua_State* L)
{
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_pushnil(L);
    while (lua_next(L, 1) != 0)
    {
        lua_pop(L, 1);
        lua_pushvalue(L, -1);
        lua_pushnil(L);
        lua_rawset(L, 1);
    }
    return 0;
}

static int open_table_ext(lua_State* L)
{
    lua_getglobal(L, "table");
    if (lua_istable(L, -1))
    {
        lua_pushcfunction(L, table_new);   lua_setfield(L, -2, "new");
        lua_pushcfunction(L, table_clear); lua_setfield(L, -2, "clear");
    }
    lua_pop(L, 1);
    /* Register package.preload['table.new'] and ['table.clear'] too */
    lua_getglobal(L, "package");
    if (lua_istable(L, -1))
    {
        lua_getfield(L, -1, "preload");
        if (lua_istable(L, -1))
        {
            lua_pushcfunction(L, table_new);
            lua_setfield(L, -2, "table.new");
            lua_pushcfunction(L, table_clear);
            lua_setfield(L, -2, "table.clear");
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return 0;
}

/* ---- Replacement luaL_openlibs (replaces linit.c in this build) ---- */
static const luaL_Reg lualibs[] = {
    {"", luaopen_base},
    {LUA_LOADLIBNAME, luaopen_package},
    {LUA_TABLIBNAME, luaopen_table},
    {LUA_IOLIBNAME, luaopen_io},
    {LUA_OSLIBNAME, luaopen_os},
    {LUA_STRLIBNAME, luaopen_string},
    {LUA_MATHLIBNAME, luaopen_math},
    {LUA_DBLIBNAME, luaopen_debug},
    {"bit", luaopen_bit},
    {"jit", luaopen_jit},
    {NULL, NULL}
};

LUALIB_API void luaL_openlibs(lua_State* L)
{
    const luaL_Reg* lib = lualibs;
    for (; lib->func; lib++)
    {
        lua_pushcfunction(L, lib->func);
        lua_pushstring(L, lib->name);
        lua_call(L, 1, 0);
    }
    open_table_ext(L);
}

/* ---- OGSR LuaJIT GC / userdata extension shims ---- */
LUA_API int luaJIT_setmode(lua_State* L, int idx, int mode)
{
    (void)L; (void)idx; (void)mode;
    return 1;
}

LUA_API void* luaJIT_newuserdata_nofinalizer(lua_State* L, size_t size)
{
    return lua_newuserdata(L, size);
}

LUA_API int luaJIT_gcstep_capped(lua_State* L, int kb, int max_us)
{
    (void)max_us;
    return lua_gc(L, LUA_GCSTEP, kb);
}

LUA_API size_t luaJIT_gcdebt(lua_State* L)
{
    (void)L;
    return 0;
}

LUA_API int luaJIT_gcprof(lua_State* L, int enable, double* sum_us, double* max_us, unsigned* n, size_t* maxcost)
{
    (void)L; (void)enable;
    if (sum_us) *sum_us = 0.0;
    if (max_us) *max_us = 0.0;
    if (n) *n = 0;
    if (maxcost) *maxcost = 0;
    return 0;
}

LUA_API unsigned luaJIT_gcprof_cycle(double* atomic_us, size_t* atomic_sz, unsigned* grayagain_n,
                                     double* mark_us, unsigned* mark_steps, size_t* heap, double* strresize_us)
{
    if (atomic_us) *atomic_us = 0.0;
    if (atomic_sz) *atomic_sz = 0;
    if (grayagain_n) *grayagain_n = 0;
    if (mark_us) *mark_us = 0.0;
    if (mark_steps) *mark_steps = 0;
    if (heap) *heap = 0;
    if (strresize_us) *strresize_us = 0.0;
    return 0;
}

LUA_API void luaJIT_gc_udmove(int on) { (void)on; }
LUA_API void luaJIT_gc_udsettle(int on) { (void)on; }

LUA_API void luaJIT_gc_udlist_stats(unsigned* visited, unsigned* moved, double* walk_us,
                                    unsigned* settled, unsigned* prewalk_visits)
{
    if (visited) *visited = 0;
    if (moved) *moved = 0;
    if (walk_us) *walk_us = 0.0;
    if (settled) *settled = 0;
    if (prewalk_visits) *prewalk_visits = 0;
}

LUA_API unsigned luaJIT_gc_udlist_walk(lua_State* L,
                                       void (*cb)(void* ctx, void* payload, const void* mt, int pending),
                                       void* ctx)
{
    (void)L; (void)cb; (void)ctx;
    return 0;
}

/* Lua 5.2 / LuaJIT 2.1 luaL_traceback backport for Lua 5.1.5 */
LUALIB_API void luaL_traceback(lua_State* L, lua_State* L1, const char* msg, int level)
{
    luaL_Buffer b;
    lua_Debug ar;
    int first = 1;
    luaL_buffinit(L, &b);
    if (msg)
    {
        luaL_addstring(&b, msg);
        luaL_addchar(&b, '\n');
    }
    luaL_addstring(&b, "stack traceback:");
    while (lua_getstack(L1, level++, &ar))
    {
        if (level > 40)
        {
            luaL_addstring(&b, "\n\t...");
            break;
        }
        lua_getinfo(L1, "Snl", &ar);
        luaL_addstring(&b, "\n\t");
        luaL_addstring(&b, ar.short_src);
        luaL_addchar(&b, ':');
        if (ar.currentline > 0)
        {
            char num[24];
            snprintf(num, sizeof(num), "%d:", ar.currentline);
            luaL_addstring(&b, num);
        }
        if (*ar.namewhat != '\0')
        {
            luaL_addstring(&b, " in function '");
            luaL_addstring(&b, ar.name ? ar.name : "?");
            luaL_addchar(&b, '\'');
        }
        else if (*ar.what == 'm')
            luaL_addstring(&b, " in main chunk");
        else if (*ar.what == 'C' || *ar.what == 't')
            luaL_addstring(&b, " ?");
        else
        {
            char loc[48];
            snprintf(loc, sizeof(loc), " in function <%s:%d>", ar.short_src, ar.linedefined);
            luaL_addstring(&b, loc);
        }
        (void)first;
    }
    luaL_pushresult(&b);
}
