/* PlayStation Vita (vitaSDK / newlib) libc & LuaJIT compatibility shims for OGSR Engine.
 * Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fnmatch.h>
#ifndef FNM_CASEFOLD
#define FNM_CASEFOLD 0x10
#endif
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <psp2/io/devctl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>

/* Reserve 306 MB for newlib heap + 2 MB main thread stack (ATTRIBUTE2=12 unlocks ~335 MB usable LPDDR2,
 * leaving ~17 MB SysRAM for 768 KB worker stacks, Vita OS, and vitaGL's 12 MB RAM pool!). */
unsigned int _newlib_heap_size_user = 306u * 1024u * 1024u;
unsigned int sceUserMainThreadStackSize = 2u * 1024u * 1024u;

/* Ensure every pthread / std::thread worker gets at least 768 KB stack (VitaSDK defaults to 64 KB,
 * which overflows on xrServer::SendUpdatesToAll()'s 25 KB NET_Packet frame + Lua/ODE recursion!). */
extern int __real_pthread_create(pthread_t* t, const pthread_attr_t* a, void* (*fn)(void*), void* arg);
int __wrap_pthread_create(pthread_t* t, const pthread_attr_t* a, void* (*fn)(void*), void* arg)
{
    const size_t kMinStack = 768u * 1024u;
    pthread_attr_t na;
    size_t sz = 0;
    if (a)
    {
        na = *a;
        pthread_attr_getstacksize(&na, &sz);
    }
    else
    {
        pthread_attr_init(&na);
    }
    if (sz < kMinStack)
        pthread_attr_setstacksize(&na, kMinStack);
    int rc = __real_pthread_create(t, &na, fn, arg);
    if (!a)
        pthread_attr_destroy(&na);
    return rc;
}

/* Force-keep libpthread core symbols so GCC libstdc++ __gthread_active_p() (which tests weak
 * &pthread_cancel) ALWAYS returns 1 under static linking + --gc-sections! */
void* const _vita_force_pthread_refs[] __attribute__((used)) = {
    (void*)&pthread_cancel,
    (void*)&pthread_create,
    (void*)&pthread_join,
    (void*)&pthread_detach,
    (void*)&pthread_once,
    (void*)&pthread_key_create,
    (void*)&pthread_getspecific,
    (void*)&pthread_setspecific,
    (void*)&pthread_mutex_init,
    (void*)&pthread_mutex_lock,
    (void*)&pthread_mutex_unlock,
    (void*)&pthread_cond_init,
    (void*)&pthread_cond_wait,
    (void*)&pthread_cond_signal,
    (void*)&pthread_cond_broadcast,
    (void*)&pthread_rwlock_init,
};

/* ---- Timing / IO telemetry stubs (used by xr_platform_nx_mman.h) ---- */
unsigned long long xr_nx_ticks(void)
{
    return (unsigned long long)sceKernelGetProcessTimeWide();
}

void xr_nx_io_note(int kind, unsigned long long bytes, unsigned long long wait_ticks, unsigned long long read_ticks)
{
    (void)kind;
    (void)bytes;
    (void)wait_ticks;
    (void)read_ticks;
}

void xr_nx_io_dump(const char* tag)
{
    (void)tag;
}

/* ---- Positional I/O (pread / pwrite) for libsquashfs on newlib ---- */
#define XR_VITA_FD_STRIPES 32
static pthread_mutex_t g_vita_pio[XR_VITA_FD_STRIPES] = {
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER,
    PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER, PTHREAD_MUTEX_INITIALIZER
};

ssize_t pread(int fd, void* buf, size_t n, off_t off)
{
    pthread_mutex_t* lk = &g_vita_pio[(unsigned)fd % XR_VITA_FD_STRIPES];
    pthread_mutex_lock(lk);
    const off_t saved = lseek(fd, 0, SEEK_CUR);
    ssize_t res = -1;
    if (lseek(fd, off, SEEK_SET) >= 0) {
        size_t done = 0;
        while (done < n) {
            const ssize_t r = read(fd, (char*)buf + done, n - done);
            if (r < 0) {
                res = done ? (ssize_t)done : -1;
                break;
            }
            if (r == 0) {
                res = (ssize_t)done;
                break;
            }
            done += (size_t)r;
            res = (ssize_t)done;
        }
    }
    if (saved >= 0)
        lseek(fd, saved, SEEK_SET);
    pthread_mutex_unlock(lk);
    return res;
}

ssize_t pwrite(int fd, const void* buf, size_t n, off_t off)
{
    pthread_mutex_t* lk = &g_vita_pio[(unsigned)fd % XR_VITA_FD_STRIPES];
    pthread_mutex_lock(lk);
    const off_t saved = lseek(fd, 0, SEEK_CUR);
    ssize_t res = -1;
    if (lseek(fd, off, SEEK_SET) >= 0)
        res = write(fd, buf, n);
    if (saved >= 0)
        lseek(fd, saved, SEEK_SET);
    pthread_mutex_unlock(lk);
    return res;
}

long sysconf(int name)
{
    switch (name) {
    case _SC_PAGESIZE:
        return 4096;
    case _SC_NPROCESSORS_ONLN:
    case _SC_NPROCESSORS_CONF:
        return 3; /* PS Vita grants user apps 3 ARM Cortex-A9 cores */
    default:
        errno = EINVAL;
        return -1;
    }
}

char* getlogin(void)
{
    return "stalker";
}

int gethostname(char* name, size_t len)
{
    if (!name || len == 0)
        return -1;
    strncpy(name, "psvita", len - 1);
    name[len - 1] = 0;
    return 0;
}

/* ---- Free memory query for xrCore / xrMemory ---- */
void xr_vita_get_mem_info(uint64_t* total_ram, uint64_t* free_ram, uint64_t* free_cdram)
{
    SceKernelFreeMemorySizeInfo info;
    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    if (sceKernelGetFreeMemorySize(&info) >= 0) {
        if (free_ram) *free_ram = (uint64_t)info.size_user;
        if (free_cdram) *free_cdram = (uint64_t)info.size_cdram;
    } else {
        if (free_ram) *free_ram = 128ull * 1024ull * 1024ull;
        if (free_cdram) *free_cdram = 64ull * 1024ull * 1024ull;
    }
    if (total_ram) *total_ram = 330ull * 1024ull * 1024ull; /* extended memory mode usable LPDDR2 */
}

/* ---- OGSR custom LuaJIT 2.1 GC extension shims over stock VitaSDK libluajit-5.1.a ---- */
typedef struct lua_State lua_State;
extern void* lua_newuserdata(lua_State* L, size_t sz);
extern int lua_gc(lua_State* L, int what, int data);

void* luaJIT_newuserdata_nofinalizer(lua_State* L, size_t size)
{
    return lua_newuserdata(L, size);
}

int luaJIT_gcstep_capped(lua_State* L, int kb, int max_us)
{
    (void)max_us;
    return lua_gc(L, 5 /* LUA_GCSTEP */, kb);
}

size_t luaJIT_gcdebt(lua_State* L)
{
    (void)L;
    return 0;
}

int luaJIT_gcprof(lua_State* L, int enable, double* sum_us, double* max_us, unsigned* n, size_t* maxcost)
{
    (void)L; (void)enable;
    if (sum_us) *sum_us = 0.0;
    if (max_us) *max_us = 0.0;
    if (n) *n = 0;
    if (maxcost) *maxcost = 0;
    return 0;
}

unsigned luaJIT_gcprof_cycle(double* atomic_us, size_t* atomic_sz, unsigned* grayagain_n,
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

void luaJIT_gc_udmove(int on) { (void)on; }
void luaJIT_gc_udsettle(int on) { (void)on; }

void luaJIT_gc_udlist_stats(unsigned* visited, unsigned* moved, double* walk_us,
                            unsigned* settled, unsigned* prewalk_visits)
{
    if (visited) *visited = 0;
    if (moved) *moved = 0;
    if (walk_us) *walk_us = 0.0;
    if (settled) *settled = 0;
    if (prewalk_visits) *prewalk_visits = 0;
}

unsigned luaJIT_gc_udlist_walk(lua_State* L,
                               void (*cb)(void* ctx, void* payload, const void* mt, int pending),
                               void* ctx)
{
    (void)L; (void)cb; (void)ctx;
    return 0;
}

/* ---- POSIX newlib shims (flock, fnmatch, dlopen/dlsym/dlclose/dlerror for LuaJIT FFI) ---- */
int flock(int fd, int operation)
{
    (void)fd;
    (void)operation;
    return 0;
}

static int vita_fnmatch_impl(const char* pattern, const char* string, int flags)
{
    const int nocase = (flags & FNM_CASEFOLD) != 0;
    const int pathname = (flags & FNM_PATHNAME) != 0;
    const int noescape = (flags & FNM_NOESCAPE) != 0;
    while (*pattern) {
        unsigned char pc = (unsigned char)*pattern++;
        if (pc == '?') {
            if (!*string || (pathname && *string == '/'))
                return FNM_NOMATCH;
            string++;
        } else if (pc == '*') {
            while (*pattern == '*')
                pattern++;
            if (!*pattern) {
                if (pathname && strchr(string, '/'))
                    return FNM_NOMATCH;
                return 0;
            }
            for (; *string; string++) {
                if (vita_fnmatch_impl(pattern, string, flags) == 0)
                    return 0;
                if (pathname && *string == '/')
                    break;
            }
            return vita_fnmatch_impl(pattern, string, flags);
        } else if (pc == '[') {
            if (!*string || (pathname && *string == '/'))
                return FNM_NOMATCH;
            unsigned char sc = (unsigned char)*string;
            if (nocase) sc = (unsigned char)tolower(sc);
            int negate = 0, match = 0;
            if (*pattern == '!' || *pattern == '^') { negate = 1; pattern++; }
            while (*pattern && *pattern != ']') {
                unsigned char c1 = (unsigned char)*pattern++;
                if (nocase) c1 = (unsigned char)tolower(c1);
                if (pattern[0] == '-' && pattern[1] && pattern[1] != ']') {
                    pattern++;
                    unsigned char c2 = (unsigned char)*pattern++;
                    if (nocase) c2 = (unsigned char)tolower(c2);
                    if (sc >= c1 && sc <= c2) match = 1;
                } else {
                    if (sc == c1) match = 1;
                }
            }
            if (*pattern == ']') pattern++;
            if (match == negate)
                return FNM_NOMATCH;
            string++;
        } else {
            if (pc == '\\' && !noescape && *pattern)
                pc = (unsigned char)*pattern++;
            unsigned char sc = (unsigned char)*string;
            if (nocase) {
                pc = (unsigned char)tolower(pc);
                sc = (unsigned char)tolower(sc);
            }
            if (pc != sc)
                return FNM_NOMATCH;
            string++;
        }
    }
    return *string == '\0' ? 0 : FNM_NOMATCH;
}

int fnmatch(const char* pattern, const char* string, int flags)
{
    if (!pattern || !string)
        return FNM_NOMATCH;
    return vita_fnmatch_impl(pattern, string, flags);
}

void* dlopen(const char* filename, int flag)
{
    (void)filename;
    (void)flag;
    return NULL;
}

void* dlsym(void* handle, const char* symbol)
{
    (void)handle;
    (void)symbol;
    return NULL;
}

int dlclose(void* handle)
{
    (void)handle;
    return 0;
}

char* dlerror(void)
{
    return "dynamic loading unsupported on PS Vita";
}
