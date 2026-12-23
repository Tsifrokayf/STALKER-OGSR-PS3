/* PlayStation 3 libstdc++ C++20 threading runtime symbols (GCC ps3toolchain built single-threaded).
 * Provides std::thread, std::condition_variable, std::call_once, and std::__future_base::_Result_base
 * backed by PSL1GHT pthreads-embedded (libpthread.a).
 * Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team
 */
#define _GLIBCXX_THREAD_IMPL 1
#include <condition_variable>
#include <future>
#include <mutex>
#include <system_error>
#include <thread>
#include <pthread.h>
#include <cerrno>
#include <cstdint>

namespace
{
struct Ps3ThreadEntry
{
    uint64_t  id;
    pthread_t pt;
    bool      used;
};

static pthread_mutex_t g_thr_map_mx = PTHREAD_MUTEX_INITIALIZER;
static Ps3ThreadEntry  g_thr_map[128] = {};

static void ps3_thr_register(uint64_t id, pthread_t pt)
{
    pthread_mutex_lock(&g_thr_map_mx);
    for (auto& e : g_thr_map)
    {
        if (!e.used)
        {
            e.id   = id;
            e.pt   = pt;
            e.used = true;
            break;
        }
    }
    pthread_mutex_unlock(&g_thr_map_mx);
}

static bool ps3_thr_take(uint64_t id, pthread_t* out)
{
    bool found = false;
    pthread_mutex_lock(&g_thr_map_mx);
    for (auto& e : g_thr_map)
    {
        if (e.used && e.id == id)
        {
            *out   = e.pt;
            e.used = false;
            found  = true;
            break;
        }
    }
    pthread_mutex_unlock(&g_thr_map_mx);
    return found;
}

static void* ps3_std_thread_trampoline(void* arg)
{
    std::unique_ptr<std::thread::_State> state(static_cast<std::thread::_State*>(arg));
    state->_M_run();
    return nullptr;
}
} // namespace

namespace std _GLIBCXX_VISIBILITY(default)
{
_GLIBCXX_BEGIN_NAMESPACE_VERSION

/* ---- std::thread ---- */
thread::_State::~_State() = default;

void thread::_M_start_thread(_State_ptr state, void (*)())
{
    pthread_t pt{};
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 512u * 1024u);
    void* raw = state.get();
    const int err = pthread_create(&pt, &attr, &ps3_std_thread_trampoline, raw);
    pthread_attr_destroy(&attr);
    if (err != 0)
        __throw_system_error(err);
    state.release();
    const uint64_t tid = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(pt.p));
    ps3_thr_register(tid, pt);
    _M_id = id(tid);
}

void thread::join()
{
    int err = EINVAL;
    if (_M_id != id())
    {
        if (_M_id == this_thread::get_id())
        {
            err = EDEADLK;
        }
        else
        {
            pthread_t pt{};
            if (ps3_thr_take(_M_id._M_thread, &pt))
                err = pthread_join(pt, nullptr);
            else
                err = ESRCH;
        }
    }
    if (err != 0)
        __throw_system_error(err);
    _M_id = id();
}

void thread::detach()
{
    int err = EINVAL;
    if (_M_id != id())
    {
        pthread_t pt{};
        if (ps3_thr_take(_M_id._M_thread, &pt))
            err = pthread_detach(pt);
        else
            err = ESRCH;
    }
    if (err != 0)
        __throw_system_error(err);
    _M_id = id();
}

unsigned int thread::hardware_concurrency() noexcept
{
    return 2; /* Cell Broadband Engine PPU: 2 hardware SMT threads */
}

/* ---- std::condition_variable ---- */
condition_variable::condition_variable() noexcept = default;
condition_variable::~condition_variable() noexcept = default;

void condition_variable::notify_one() noexcept
{
    _M_cond.notify_one();
}

void condition_variable::notify_all() noexcept
{
    _M_cond.notify_all();
}

void condition_variable::wait(unique_lock<mutex>& __lock)
{
    _M_cond.wait(*__lock.mutex());
}

/* ---- std::call_once (non-TLS fallback) ---- */
function<void()> __once_functor;

static unique_lock<mutex>* g_once_lock_ptr = nullptr;

mutex& __get_once_mutex()
{
    static mutex s_once_mutex;
    return s_once_mutex;
}

void __set_once_functor_lock_ptr(unique_lock<mutex>* p)
{
    g_once_lock_ptr = p;
}

extern "C" void __once_proxy()
{
    function<void()> call = std::move(__once_functor);
    if (unique_lock<mutex>* lk = g_once_lock_ptr)
    {
        g_once_lock_ptr = nullptr;
        lk->unlock();
    }
    call();
}

/* ---- std::__future_base::_Result_base & _Make_ready ---- */
__future_base::_Result_base::_Result_base() = default;
__future_base::_Result_base::~_Result_base() = default;

void __future_base::_State_baseV2::_Make_ready::_M_set()
{
    if (auto sp = _M_shared_state.lock())
        sp->_M_set_result([]() { return _Ptr_type{}; }, true);
}

_GLIBCXX_END_NAMESPACE_VERSION
} // namespace std

/* ---- C++ -> C linkage bridges for PSL1GHT <pthread.h> (which lacks extern "C") ---- */
namespace
{
extern "C" {
int       _ps3c_pthread_join(pthread_t, void**) asm("pthread_join");
int       _ps3c_pthread_once(pthread_once_t*, void (*)(void)) asm("pthread_once");
pthread_t _ps3c_pthread_self(void) asm("pthread_self");
int       _ps3c_pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*) asm("__wrap_pthread_create");
int       _ps3c_pthread_detach(pthread_t) asm("pthread_detach");
int       _ps3c_pthread_attr_init(pthread_attr_t*) asm("pthread_attr_init");
int       _ps3c_pthread_attr_destroy(pthread_attr_t*) asm("pthread_attr_destroy");
int       _ps3c_pthread_attr_setstacksize(pthread_attr_t*, size_t) asm("pthread_attr_setstacksize");
int       _ps3c_pthread_cond_init(pthread_cond_t*, const pthread_condattr_t*) asm("pthread_cond_init");
int       _ps3c_pthread_cond_destroy(pthread_cond_t*) asm("pthread_cond_destroy");
int       _ps3c_pthread_cond_wait(pthread_cond_t*, pthread_mutex_t*) asm("pthread_cond_wait");
int       _ps3c_pthread_cond_timedwait(pthread_cond_t*, pthread_mutex_t*, const struct timespec*) asm("pthread_cond_timedwait");
int       _ps3c_pthread_cond_signal(pthread_cond_t*) asm("pthread_cond_signal");
int       _ps3c_pthread_cond_broadcast(pthread_cond_t*) asm("pthread_cond_broadcast");
int       _ps3c_pthread_mutex_init(pthread_mutex_t*, const pthread_mutexattr_t*) asm("pthread_mutex_init");
int       _ps3c_pthread_mutex_destroy(pthread_mutex_t*) asm("pthread_mutex_destroy");
int       _ps3c_pthread_mutex_lock(pthread_mutex_t*) asm("pthread_mutex_lock");
int       _ps3c_pthread_mutex_trylock(pthread_mutex_t*) asm("pthread_mutex_trylock");
int       _ps3c_pthread_mutex_unlock(pthread_mutex_t*) asm("pthread_mutex_unlock");
int       _ps3c_pthread_mutexattr_init(pthread_mutexattr_t*) asm("pthread_mutexattr_init");
int       _ps3c_pthread_mutexattr_destroy(pthread_mutexattr_t*) asm("pthread_mutexattr_destroy");
int       _ps3c_pthread_mutexattr_settype(pthread_mutexattr_t*, int) asm("pthread_mutexattr_settype");
}
} // namespace

int       pthread_join(pthread_t t, void** r)                                                  { return _ps3c_pthread_join(t, r); }
int       pthread_once(pthread_once_t* o, void (*f)(void))                                     { return _ps3c_pthread_once(o, f); }
pthread_t pthread_self(void)                                                                   { return _ps3c_pthread_self(); }
int       pthread_create(pthread_t* t, const pthread_attr_t* a, void* (*f)(void*), void* arg)  { return _ps3c_pthread_create(t, a, f, arg); }
int       pthread_detach(pthread_t t)                                                          { return _ps3c_pthread_detach(t); }
int       pthread_attr_init(pthread_attr_t* a)                                                 { return _ps3c_pthread_attr_init(a); }
int       pthread_attr_destroy(pthread_attr_t* a)                                              { return _ps3c_pthread_attr_destroy(a); }
int       pthread_attr_setstacksize(pthread_attr_t* a, size_t sz)                              { return _ps3c_pthread_attr_setstacksize(a, sz); }
int       pthread_cond_init(pthread_cond_t* c, const pthread_condattr_t* a)                    { return _ps3c_pthread_cond_init(c, a); }
int       pthread_cond_destroy(pthread_cond_t* c)                                              { return _ps3c_pthread_cond_destroy(c); }
int       pthread_cond_wait(pthread_cond_t* c, pthread_mutex_t* m)                             { return _ps3c_pthread_cond_wait(c, m); }
int       pthread_cond_timedwait(pthread_cond_t* c, pthread_mutex_t* m, const struct timespec* ts) { return _ps3c_pthread_cond_timedwait(c, m, ts); }
int       pthread_cond_signal(pthread_cond_t* c)                                               { return _ps3c_pthread_cond_signal(c); }
int       pthread_cond_broadcast(pthread_cond_t* c)                                            { return _ps3c_pthread_cond_broadcast(c); }
int       pthread_mutex_init(pthread_mutex_t* m, const pthread_mutexattr_t* a)                 { return _ps3c_pthread_mutex_init(m, a); }
int       pthread_mutex_destroy(pthread_mutex_t* m)                                            { return _ps3c_pthread_mutex_destroy(m); }
int       pthread_mutex_lock(pthread_mutex_t* m)                                               { return _ps3c_pthread_mutex_lock(m); }
int       pthread_mutex_trylock(pthread_mutex_t* m)                                            { return _ps3c_pthread_mutex_trylock(m); }
int       pthread_mutex_unlock(pthread_mutex_t* m)                                             { return _ps3c_pthread_mutex_unlock(m); }
int       pthread_mutexattr_init(pthread_mutexattr_t* a)                                       { return _ps3c_pthread_mutexattr_init(a); }
int       pthread_mutexattr_destroy(pthread_mutexattr_t* a)                                    { return _ps3c_pthread_mutexattr_destroy(a); }
int       pthread_mutexattr_settype(pthread_mutexattr_t* a, int k)                             { return _ps3c_pthread_mutexattr_settype(a, k); }
