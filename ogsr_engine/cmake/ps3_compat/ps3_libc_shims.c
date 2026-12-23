/* PlayStation 3 (PSL1GHT / LV2 / newlib) libc & process shims for OGSR Engine.
 * Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <malloc.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <lv2/syscalls.h>
#include <ppu-lv2.h>
#include <sys/process.h>
#include <sys/systime.h>
#include <sys/thread.h>

/* Configure PS3 LV2 main PPU thread priority (1001 = normal) and 1 MB main stack */
SYS_PROCESS_PARAM(1001, 0x100000);

/* Ensure every pthread / std::thread worker gets at least 512 KB stack (LV2 default is 64 KB) */
extern int __real_pthread_create(pthread_t* t, const pthread_attr_t* a, void* (*fn)(void*), void* arg);
int __wrap_pthread_create(pthread_t* t, const pthread_attr_t* a, void* (*fn)(void*), void* arg)
{
    const size_t kMinStack = 512u * 1024u;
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

/* Force-keep libpthread core symbols so GCC libstdc++ __gthread_active_p() returns 1 under static link */
void* const _ps3_force_pthread_refs[] __attribute__((used)) = {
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

/* ---- Monotonic microsecond ticks & POSIX clock_gettime ---- */
int clock_gettime(int clk_id, struct timespec* tp)
{
    (void)clk_id;
    if (!tp) { errno = EINVAL; return -1; }
    u64 sec = 0, nsec = 0;
    sysGetCurrentTime(&sec, &nsec);
    tp->tv_sec  = (time_t)sec;
    tp->tv_nsec = (long)nsec;
    return 0;
}

void quick_exit(int status)
{
    _exit(status);
}

unsigned long long xr_nx_ticks(void)
{
    u64 sec = 0, nsec = 0;
    sysGetCurrentTime(&sec, &nsec);
    return (unsigned long long)(sec * 1000000ull + nsec / 1000ull);
}

void xr_nx_io_note(int kind, unsigned long long bytes, unsigned long long wait_ticks, unsigned long long read_ticks)
{
    (void)kind; (void)bytes; (void)wait_ticks; (void)read_ticks;
}

void xr_nx_io_dump(const char* tag) { (void)tag; }

/* ---- Free XDR memory query via LV2 syscall 352 (sys_memory_get_user_memory_size) ---- */
typedef struct {
    u32 total_user_memory;
    u32 available_user_memory;
} ps3_mem_info_t;

static inline s32 ps3_get_user_mem(ps3_mem_info_t* info)
{
    lv2syscall1(SYSCALL_MEMORY_GET_USER_MEMORY_SIZE, (u64)info);
    return_to_user_prog(s32);
}

static uint64_t g_ps3_free_vram = 249ull * 1024ull * 1024ull;

void xr_ps3_set_vram_free(uint64_t free_vram)
{
    g_ps3_free_vram = free_vram;
}

void xr_ps3_get_mem_info(uint64_t* total_ram, uint64_t* free_ram, uint64_t* free_vram)
{
    ps3_mem_info_t mi = {0, 0};
    if (ps3_get_user_mem(&mi) == 0 && mi.total_user_memory > 0)
    {
        if (total_ram) *total_ram = (uint64_t)mi.total_user_memory;
        if (free_ram)  *free_ram  = (uint64_t)mi.available_user_memory;
    }
    else
    {
        if (total_ram) *total_ram = 213ull * 1024ull * 1024ull;
        if (free_ram)  *free_ram  = 160ull * 1024ull * 1024ull;
    }
    if (free_vram) *free_vram = g_ps3_free_vram;
}

/* ---- Lock-free ref-counted dup() / close() shim (PSL1GHT newlib dup() returns ENOSYS) ---- */
extern int __real_close(int fd);
static int g_ps3_dup_extra_refs[1024];

int __wrap_dup(int fd)
{
    if (fd < 0 || fd >= 1024)
    {
        errno = EBADF;
        return -1;
    }
    __atomic_fetch_add(&g_ps3_dup_extra_refs[fd], 1, __ATOMIC_ACQ_REL);
    return fd;
}

int __wrap_close(int fd)
{
    if (fd >= 0 && fd < 1024)
    {
        int cur = __atomic_load_n(&g_ps3_dup_extra_refs[fd], __ATOMIC_ACQUIRE);
        while (cur > 0)
        {
            if (__atomic_compare_exchange_n(&g_ps3_dup_extra_refs[fd], &cur, cur - 1, 0,
                                            __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
                return 0;
        }
    }
    return __real_close(fd);
}

/* ---- Positional I/O (pread / pwrite) for libsquashfs on newlib ---- */
#define XR_PS3_FD_STRIPES 32
static pthread_mutex_t g_ps3_pio[XR_PS3_FD_STRIPES] = {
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
    pthread_mutex_t* lk = &g_ps3_pio[(unsigned)fd % XR_PS3_FD_STRIPES];
    pthread_mutex_lock(lk);
    const off_t saved = lseek(fd, 0, SEEK_CUR);
    ssize_t res = -1;
    if (lseek(fd, off, SEEK_SET) >= 0) {
        size_t done = 0;
        while (done < n) {
            const ssize_t r = read(fd, (char*)buf + done, n - done);
            if (r < 0) { res = done ? (ssize_t)done : -1; break; }
            if (r == 0) { res = (ssize_t)done; break; }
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
    pthread_mutex_t* lk = &g_ps3_pio[(unsigned)fd % XR_PS3_FD_STRIPES];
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
        return 2; /* Cell PPU has 2 hardware SMT threads */
    default:
        errno = EINVAL;
        return -1;
    }
}

char* getlogin(void) { return "stalker"; }

int gethostname(char* name, size_t len)
{
    if (!name || len == 0) return -1;
    strncpy(name, "ps3", len - 1);
    name[len - 1] = 0;
    return 0;
}

int flock(int fd, int operation) { (void)fd; (void)operation; return 0; }

#ifndef FNM_NOMATCH
#define FNM_NOMATCH 1
#endif
#ifndef FNM_PATHNAME
#define FNM_PATHNAME (1 << 0)
#endif
#ifndef FNM_NOESCAPE
#define FNM_NOESCAPE (1 << 1)
#endif
#ifndef FNM_CASEFOLD
#define FNM_CASEFOLD (1 << 4)
#endif

static int ps3_fnmatch_impl(const char* pattern, const char* string, int flags)
{
    const int nocase = (flags & FNM_CASEFOLD) != 0;
    const int pathname = (flags & FNM_PATHNAME) != 0;
    const int noescape = (flags & FNM_NOESCAPE) != 0;
    while (*pattern) {
        unsigned char pc = (unsigned char)*pattern++;
        if (pc == '?') {
            if (!*string || (pathname && *string == '/')) return FNM_NOMATCH;
            string++;
        } else if (pc == '*') {
            while (*pattern == '*') pattern++;
            if (!*pattern) return (pathname && strchr(string, '/')) ? FNM_NOMATCH : 0;
            for (; *string; string++) {
                if (ps3_fnmatch_impl(pattern, string, flags) == 0) return 0;
                if (pathname && *string == '/') break;
            }
            return ps3_fnmatch_impl(pattern, string, flags);
        } else if (pc == '[') {
            if (!*string || (pathname && *string == '/')) return FNM_NOMATCH;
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
                } else if (sc == c1) match = 1;
            }
            if (*pattern == ']') pattern++;
            if (match == negate) return FNM_NOMATCH;
            string++;
        } else {
            if (pc == '\\' && !noescape && *pattern) pc = (unsigned char)*pattern++;
            if (!*string) return FNM_NOMATCH;
            unsigned char sc = (unsigned char)*string++;
            if (nocase) { pc = (unsigned char)tolower(pc); sc = (unsigned char)tolower(sc); }
            if (pc != sc) return FNM_NOMATCH;
        }
    }
    return *string ? FNM_NOMATCH : 0;
}

int fnmatch(const char* pattern, const char* string, int flags)
{
    return ps3_fnmatch_impl(pattern ? pattern : "", string ? string : "", flags);
}

void* dlopen(const char* filename, int flags) { (void)filename; (void)flags; return NULL; }
void* dlsym(void* handle, const char* symbol) { (void)handle; (void)symbol; return NULL; }
int   dlclose(void* handle) { (void)handle; return 0; }
char* dlerror(void) { return "dlopen unsupported on PS3"; }

long pathconf(const char* path, int name)
{
    (void)path;
    switch (name) {
    case _PC_PATH_MAX: return 4096;
    case _PC_NAME_MAX: return 255;
    default: return 4096;
    }
}

FILE* popen(const char* command, const char* type)
{
    (void)command; (void)type;
    errno = ENOSYS;
    return NULL;
}

int pclose(FILE* stream)
{
    (void)stream;
    errno = ENOSYS;
    return -1;
}

/* PSL1GHT pthreads-embedded pte_osSemaphoreCancellablePend busy-spins forever in
 * sys_semaphore_trywait + sys_ppu_thread_yield (~1.6B syscalls/2min), burning 100% PPU
 * for every idle std::condition_variable::wait() thread! Redirect directly to the true
 * blocking kernel syscall pte_osSemaphorePend (sys_semaphore_wait) since OGSR never uses
 * pthread_cancel(). */
extern int pte_osSemaphorePend(uint32_t handle, unsigned int* pTimeout);
int __wrap_pte_osSemaphoreCancellablePend(uint32_t handle, unsigned int* pTimeout)
{
    return pte_osSemaphorePend(handle, pTimeout);
}

/* Zero-syscall atomic pthread_rwlock_* replacement for PS3 CellOS LV2.
 * PSL1GHT's pthread_rwlock_init allocates multiple kernel sys_semaphores per rwlock,
 * exhausting LV2's ~32K semaphore table when thousands of objects (CDB tiles, NPC vision,
 * skeletons, particles) embed std::shared_mutex. Store atomic state directly inside the
 * 64-bit pthread_rwlock_t slot (0 or (uintptr_t)-1 = unlocked, 1..N = readers, bit31 = writer). */
#define PS3_RW_WRITER 0x80000000ULL
#define PS3_RW_INIT   ((uintptr_t)-1)

static inline uintptr_t ps3_rw_norm(uintptr_t v) { return (v == PS3_RW_INIT) ? 0ULL : v; }

int __wrap_pthread_rwlock_init(pthread_rwlock_t* rw, const pthread_rwlockattr_t* attr)
{
    (void)attr;
    if (!rw) return EINVAL;
    __atomic_store_n((uintptr_t*)rw, 0ULL, __ATOMIC_RELEASE);
    return 0;
}

int __wrap_pthread_rwlock_destroy(pthread_rwlock_t* rw)
{
    if (!rw) return EINVAL;
    __atomic_store_n((uintptr_t*)rw, 0ULL, __ATOMIC_RELEASE);
    return 0;
}

int __wrap_pthread_rwlock_rdlock(pthread_rwlock_t* rw)
{
    if (!rw) return EINVAL;
    uintptr_t* slot = (uintptr_t*)rw;
    for (;;)
    {
        uintptr_t raw = __atomic_load_n(slot, __ATOMIC_RELAXED);
        uintptr_t cur = ps3_rw_norm(raw);
        if (!(cur & PS3_RW_WRITER))
        {
            if (__atomic_compare_exchange_n(slot, &raw, cur + 1ULL, 1, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return 0;
            continue;
        }
        sysThreadYield();
    }
}

int __wrap_pthread_rwlock_tryrdlock(pthread_rwlock_t* rw)
{
    if (!rw) return EINVAL;
    uintptr_t* slot = (uintptr_t*)rw;
    for (;;)
    {
        uintptr_t raw = __atomic_load_n(slot, __ATOMIC_RELAXED);
        uintptr_t cur = ps3_rw_norm(raw);
        if (cur & PS3_RW_WRITER)
            return EBUSY;
        if (__atomic_compare_exchange_n(slot, &raw, cur + 1ULL, 1, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
            return 0;
    }
}

int __wrap_pthread_rwlock_wrlock(pthread_rwlock_t* rw)
{
    if (!rw) return EINVAL;
    uintptr_t* slot = (uintptr_t*)rw;
    for (;;)
    {
        uintptr_t raw = __atomic_load_n(slot, __ATOMIC_RELAXED);
        uintptr_t cur = ps3_rw_norm(raw);
        if (cur == 0ULL)
        {
            if (__atomic_compare_exchange_n(slot, &raw, PS3_RW_WRITER, 1, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return 0;
            continue;
        }
        sysThreadYield();
    }
}

int __wrap_pthread_rwlock_trywrlock(pthread_rwlock_t* rw)
{
    if (!rw) return EINVAL;
    uintptr_t* slot = (uintptr_t*)rw;
    uintptr_t raw = __atomic_load_n(slot, __ATOMIC_RELAXED);
    if (ps3_rw_norm(raw) != 0ULL)
        return EBUSY;
    if (__atomic_compare_exchange_n(slot, &raw, PS3_RW_WRITER, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return 0;
    return EBUSY;
}

int __wrap_pthread_rwlock_unlock(pthread_rwlock_t* rw)
{
    if (!rw) return EINVAL;
    uintptr_t* slot = (uintptr_t*)rw;
    for (;;)
    {
        uintptr_t raw = __atomic_load_n(slot, __ATOMIC_RELAXED);
        uintptr_t cur = ps3_rw_norm(raw);
        if (cur == 0ULL)
            return 0;
        uintptr_t next = (cur & PS3_RW_WRITER) ? 0ULL : (cur - 1ULL);
        if (__atomic_compare_exchange_n(slot, &raw, next, 1, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
            return 0;
    }
}

/* Zero-allocation, zero-leak, zero-syscall atomic pthread_mutex_* replacement for PS3.
 * PSL1GHT pthreads-embedded allocates heap memory + a kernel sys_semaphore on first lock
 * of any PTHREAD_MUTEX_INITIALIZER mutex, while GCC libstdc++ std::mutex::~mutex() is
 * trivial (= default, never calls pthread_mutex_destroy). Every temporary std::future
 * (thousands/min from TTAPI) therefore leaked XDR RAM + kernel semaphores until OOM!
 * Packing {owner:16, depth:16, recursive:1} directly into the 64-bit pthread_mutex_t
 * eliminates 230,000+ syscalls and 100% of the leak while preserving full recursive
 * mutex semantics and compatibility with PSL1GHT pthread_cond_wait(). */
#define PS3_MTX_REC   (1ULL << 32)
#define PS3_MTX_NORM_INIT ((uintptr_t)-1)
#define PS3_MTX_REC_INIT  ((uintptr_t)-2)
#define PS3_MTX_ERR_INIT  ((uintptr_t)-3)

static uint32_t s_ps3_tid_gen = 0;
static __thread uint16_t s_ps3_my_tid = 0;

static inline uint16_t ps3_self_tid(void)
{
    uint16_t t = s_ps3_my_tid;
    if (__builtin_expect(t == 0, 0))
    {
        do {
            t = (uint16_t)(__atomic_add_fetch(&s_ps3_tid_gen, 1u, __ATOMIC_RELAXED) & 0xFFFFu);
        } while (t == 0);
        s_ps3_my_tid = t;
    }
    return t;
}

static inline uint64_t ps3_mtx_norm(uint64_t raw)
{
    if (raw == (uint64_t)PS3_MTX_NORM_INIT || raw == (uint64_t)PS3_MTX_ERR_INIT)
        return 0ULL;
    if (raw == (uint64_t)PS3_MTX_REC_INIT)
        return PS3_MTX_REC;
    return raw;
}

int __wrap_pthread_mutex_init(pthread_mutex_t* mtx, const pthread_mutexattr_t* attr)
{
    if (!mtx) return EINVAL;
    int type = PTHREAD_MUTEX_NORMAL;
    if (attr)
        pthread_mutexattr_gettype(attr, &type);
    const uint64_t initVal = (type == PTHREAD_MUTEX_RECURSIVE) ? PS3_MTX_REC : 0ULL;
    __atomic_store_n((uint64_t*)mtx, initVal, __ATOMIC_RELEASE);
    return 0;
}

int __wrap_pthread_mutex_destroy(pthread_mutex_t* mtx)
{
    if (!mtx) return EINVAL;
    __atomic_store_n((uint64_t*)mtx, 0ULL, __ATOMIC_RELEASE);
    return 0;
}

int __wrap_pthread_mutex_trylock(pthread_mutex_t* mtx)
{
    if (!mtx) return EINVAL;
    uint64_t* slot = (uint64_t*)mtx;
    const uint64_t me = (uint64_t)ps3_self_tid();
    for (;;)
    {
        uint64_t raw = __atomic_load_n(slot, __ATOMIC_RELAXED);
        uint64_t cur = ps3_mtx_norm(raw);
        uint64_t owner = cur & 0xFFFFULL;
        if (owner == 0ULL)
        {
            const uint64_t want = (cur & PS3_MTX_REC) | me | (1ULL << 16);
            if (__atomic_compare_exchange_n(slot, &raw, want, 1, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return 0;
            continue;
        }
        if (owner == me && (cur & PS3_MTX_REC))
        {
            const uint64_t want = cur + (1ULL << 16);
            if (__atomic_compare_exchange_n(slot, &raw, want, 1, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return 0;
            continue;
        }
        return EBUSY;
    }
}

int __wrap_pthread_mutex_lock(pthread_mutex_t* mtx)
{
    if (!mtx) return EINVAL;
    uint64_t* slot = (uint64_t*)mtx;
    const uint64_t me = (uint64_t)ps3_self_tid();
    int spins = 0;
    for (;;)
    {
        uint64_t raw = __atomic_load_n(slot, __ATOMIC_RELAXED);
        uint64_t cur = ps3_mtx_norm(raw);
        uint64_t owner = cur & 0xFFFFULL;
        if (owner == 0ULL)
        {
            const uint64_t want = (cur & PS3_MTX_REC) | me | (1ULL << 16);
            if (__atomic_compare_exchange_n(slot, &raw, want, 1, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return 0;
            continue;
        }
        if (owner == me && (cur & PS3_MTX_REC))
        {
            const uint64_t want = cur + (1ULL << 16);
            if (__atomic_compare_exchange_n(slot, &raw, want, 1, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return 0;
            continue;
        }
        if (++spins < 64)
            sysThreadYield();
        else
            usleep(50);
    }
}

int __wrap_pthread_mutex_timedlock(pthread_mutex_t* mtx, const struct timespec* abstime)
{
    if (!mtx) return EINVAL;
    for (;;)
    {
        if (__wrap_pthread_mutex_trylock(mtx) == 0)
            return 0;
        if (abstime)
        {
            u64 sec = 0, nsec = 0;
            sysGetCurrentTime(&sec, &nsec);
            if ((time_t)sec > abstime->tv_sec || ((time_t)sec == abstime->tv_sec && (long)nsec >= abstime->tv_nsec))
                return ETIMEDOUT;
        }
        usleep(50);
    }
}

int __wrap_pthread_mutex_unlock(pthread_mutex_t* mtx)
{
    if (!mtx) return EINVAL;
    uint64_t* slot = (uint64_t*)mtx;
    uint64_t raw = __atomic_load_n(slot, __ATOMIC_RELAXED);
    uint64_t cur = ps3_mtx_norm(raw);
    uint64_t depth = (cur >> 16) & 0xFFFFULL;
    if (depth == 0ULL)
        return 0;
    const uint64_t next = (depth > 1ULL) ? (cur - (1ULL << 16)) : (cur & PS3_MTX_REC);
    __atomic_store_n(slot, next, __ATOMIC_RELEASE);
    return 0;
}

/* Zero-allocation, zero-leak, zero-syscall atomic pthread_cond_* replacement for PS3.
 * PSL1GHT pthreads-embedded pthread_cond_init creates 4 kernel sys_semaphores + heap
 * memory for every std::future / std::condition_variable (10.7M syscalls over 2.68M
 * frames and thousands of leaked kernel semaphores). Storing a 64-bit generation counter
 * directly inside pthread_cond_t eliminates all kernel semaphore churn and leaks while
 * keeping sub-millisecond wakeup latency for TTAPI / second-thread frame sync. */
#define PS3_COND_INIT ((uint64_t)(uintptr_t)-1)

static inline uint64_t ps3_cond_norm(uint64_t raw)
{
    return (raw == PS3_COND_INIT) ? 0ULL : raw;
}

int __wrap_pthread_cond_init(pthread_cond_t* cond, const pthread_condattr_t* attr)
{
    (void)attr;
    if (!cond) return EINVAL;
    __atomic_store_n((uint64_t*)cond, 0ULL, __ATOMIC_RELEASE);
    return 0;
}

int __wrap_pthread_cond_destroy(pthread_cond_t* cond)
{
    if (!cond) return EINVAL;
    __atomic_store_n((uint64_t*)cond, 0ULL, __ATOMIC_RELEASE);
    return 0;
}

int __wrap_pthread_cond_signal(pthread_cond_t* cond)
{
    if (!cond) return EINVAL;
    uint64_t* slot = (uint64_t*)cond;
    for (;;)
    {
        uint64_t raw = __atomic_load_n(slot, __ATOMIC_RELAXED);
        uint64_t next = ps3_cond_norm(raw) + 1ULL;
        if (next == PS3_COND_INIT) next = 1ULL;
        if (__atomic_compare_exchange_n(slot, &raw, next, 1, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
            return 0;
    }
}

int __wrap_pthread_cond_broadcast(pthread_cond_t* cond)
{
    return __wrap_pthread_cond_signal(cond);
}

int __wrap_pthread_cond_wait(pthread_cond_t* cond, pthread_mutex_t* mtx)
{
    if (!cond || !mtx) return EINVAL;
    uint64_t* slot = (uint64_t*)cond;
    const uint64_t gen = ps3_cond_norm(__atomic_load_n(slot, __ATOMIC_ACQUIRE));
    __wrap_pthread_mutex_unlock(mtx);
    int spins = 0;
    while (ps3_cond_norm(__atomic_load_n(slot, __ATOMIC_ACQUIRE)) == gen)
    {
        if (++spins < 32)
            sysThreadYield();
        else if (spins < 128)
            usleep(100);
        else
            usleep(500);
    }
    __wrap_pthread_mutex_lock(mtx);
    return 0;
}

int __wrap_pthread_cond_timedwait(pthread_cond_t* cond, pthread_mutex_t* mtx, const struct timespec* abstime)
{
    if (!cond || !mtx) return EINVAL;
    uint64_t* slot = (uint64_t*)cond;
    const uint64_t gen = ps3_cond_norm(__atomic_load_n(slot, __ATOMIC_ACQUIRE));
    __wrap_pthread_mutex_unlock(mtx);
    int spins = 0;
    int rc = 0;
    while (ps3_cond_norm(__atomic_load_n(slot, __ATOMIC_ACQUIRE)) == gen)
    {
        if (abstime)
        {
            u64 sec = 0, nsec = 0;
            sysGetCurrentTime(&sec, &nsec);
            if ((time_t)sec > abstime->tv_sec || ((time_t)sec == abstime->tv_sec && (long)nsec >= abstime->tv_nsec))
            {
                rc = ETIMEDOUT;
                break;
            }
        }
        if (++spins < 32)
            sysThreadYield();
        else if (spins < 128)
            usleep(100);
        else
            usleep(500);
    }
    __wrap_pthread_mutex_lock(mtx);
    return rc;
}

/* Unified malloc/calloc/realloc/free wrappers for PS3:
 * - On XDR OOM, malloc/calloc/realloc spill cleanly into RSX GDDR3 VRAM down to 1 MB reserve
 *   so libc, RmlUi, FreeType, libvorbis & loose-file readers never fail with ENOMEM.
 * - Any raw C free()/realloc() on a GDDR3 spillover pointer routes safely to the RSX heap. */
extern int   xr_ps3_is_vram_ptr(const void* p);
extern void* xr_ps3_vram_alloc_emergency(size_t sz);
extern void  xr_ps3_vram_free(void* p);
extern void* xr_ps3_vram_realloc(void* p, size_t new_sz);
extern void* __real_malloc(size_t sz);
extern void* __real_calloc(size_t nmemb, size_t sz);
extern void  __real_free(void* p);
extern void* __real_realloc(void* p, size_t sz);

void* __wrap_malloc(size_t sz)
{
    void* p = __real_malloc(sz);
    if (p || sz == 0)
        return p;
    return xr_ps3_vram_alloc_emergency(sz);
}

void* __wrap_calloc(size_t nmemb, size_t sz)
{
    void* p = __real_calloc(nmemb, sz);
    if (p)
        return p;
    const size_t total = nmemb * sz;
    if (total == 0)
        return NULL;
    p = xr_ps3_vram_alloc_emergency(total);
    if (p)
        memset(p, 0, total);
    return p;
}

void __wrap_free(void* p)
{
    if (!p)
        return;
    if (xr_ps3_is_vram_ptr(p))
        xr_ps3_vram_free(p);
    else
        __real_free(p);
}

void* __wrap_realloc(void* p, size_t sz)
{
    if (!p)
        return __wrap_malloc(sz);
    if (sz == 0)
    {
        __wrap_free(p);
        return NULL;
    }
    if (xr_ps3_is_vram_ptr(p))
        return xr_ps3_vram_realloc(p, sz);
    void* np = __real_realloc(p, sz);
    if (np)
        return np;
    const size_t oldSz = malloc_usable_size(p);
    np = xr_ps3_vram_alloc_emergency(sz);
    if (np)
    {
        if (oldSz > 0)
            memcpy(np, p, oldSz < sz ? oldSz : sz);
        __real_free(p);
    }
    return np;
}

/* Log caller PC if abort() is ever triggered so crash diagnostics are never silent */
extern void __real_abort(void) __attribute__((noreturn));
void __wrap_abort(void)
{
    fprintf(stderr, "[ogsr/ps3] abort() called from lr=%p\n", __builtin_return_address(0));
    fflush(stderr);
    __real_abort();
}
