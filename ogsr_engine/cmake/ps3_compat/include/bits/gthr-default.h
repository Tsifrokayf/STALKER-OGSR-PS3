/* PlayStation 3 (PSL1GHT pthreads-embedded) GCC gthread backend for libstdc++ C++20 threading.
 * Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team
 */
#ifndef _GLIBCXX_GCC_GTHR_POSIX_H
#define _GLIBCXX_GCC_GTHR_POSIX_H

#define __GTHREADS 1
#define __GTHREADS_CXX0X 1

#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>

#ifdef __cplusplus
extern "C" {
#endif

/* pthreads-embedded defines pthread_t as a 16-byte struct (pte_handle_t { void* p; unsigned int x; }).
 * Use a scalar uint64_t handle (carrying p) for __gthread_t so std::thread::id supports ==, <=>, hash, <<. */
typedef uint64_t         __gthread_t;
typedef pthread_key_t    __gthread_key_t;
typedef pthread_once_t   __gthread_once_t;
typedef pthread_mutex_t  __gthread_mutex_t;
typedef pthread_mutex_t  __gthread_recursive_mutex_t;
typedef pthread_cond_t   __gthread_cond_t;
typedef struct timespec  __gthread_time_t;

#define __GTHREAD_HAS_COND 1
#define __GTHREAD_ONCE_INIT PTHREAD_ONCE_INIT
#define __GTHREAD_TIME_INIT { 0, 0 }

/* Use init functions instead of static pointer-cast initializers (PTHREAD_*_INITIALIZER is (void*)-1,
 * which is not a C++20 constexpr and skips explicit destroy). */
#define __GTHREAD_MUTEX_INIT_FUNCTION __gthread_mutex_init_function
#define __GTHREAD_RECURSIVE_MUTEX_INIT_FUNCTION __gthread_recursive_mutex_init_function
#define __GTHREAD_COND_INIT_FUNCTION __gthread_cond_init_function

static inline int __gthread_active_p(void)
{
    return 1;
}

static inline int __gthread_once(__gthread_once_t* __once, void (*__func)(void))
{
    return pthread_once(__once, __func);
}

static inline int __gthread_key_create(__gthread_key_t* __key, void (*__dtor)(void*))
{
    return pthread_key_create(__key, __dtor);
}

static inline int __gthread_key_delete(__gthread_key_t __key)
{
    return pthread_key_delete(__key);
}

static inline void* __gthread_getspecific(__gthread_key_t __key)
{
    return pthread_getspecific(__key);
}

static inline int __gthread_setspecific(__gthread_key_t __key, const void* __ptr)
{
    return pthread_setspecific(__key, __ptr);
}

static inline void __gthread_mutex_init_function(__gthread_mutex_t* __mutex)
{
    pthread_mutex_init(__mutex, NULL);
}

static inline int __gthread_mutex_destroy(__gthread_mutex_t* __mutex)
{
    return pthread_mutex_destroy(__mutex);
}

static inline int __gthread_mutex_lock(__gthread_mutex_t* __mutex)
{
    return pthread_mutex_lock(__mutex);
}

static inline int __gthread_mutex_trylock(__gthread_mutex_t* __mutex)
{
    return pthread_mutex_trylock(__mutex);
}

static inline int __gthread_mutex_timedlock(__gthread_mutex_t* __mutex, const __gthread_time_t* __abs_timeout)
{
    return pthread_mutex_timedlock(__mutex, __abs_timeout);
}

static inline int __gthread_mutex_unlock(__gthread_mutex_t* __mutex)
{
    return pthread_mutex_unlock(__mutex);
}

static inline int __gthread_recursive_mutex_init_function(__gthread_recursive_mutex_t* __mutex)
{
    pthread_mutexattr_t __attr;
    int __r = pthread_mutexattr_init(&__attr);
    if (!__r) __r = pthread_mutexattr_settype(&__attr, PTHREAD_MUTEX_RECURSIVE);
    if (!__r) __r = pthread_mutex_init(__mutex, &__attr);
    int __r2 = pthread_mutexattr_destroy(&__attr);
    return __r ? __r : __r2;
}

static inline int __gthread_recursive_mutex_lock(__gthread_recursive_mutex_t* __mutex)
{
    return pthread_mutex_lock(__mutex);
}

static inline int __gthread_recursive_mutex_trylock(__gthread_recursive_mutex_t* __mutex)
{
    return pthread_mutex_trylock(__mutex);
}

static inline int __gthread_recursive_mutex_timedlock(__gthread_recursive_mutex_t* __mutex, const __gthread_time_t* __abs_timeout)
{
    return pthread_mutex_timedlock(__mutex, __abs_timeout);
}

static inline int __gthread_recursive_mutex_unlock(__gthread_recursive_mutex_t* __mutex)
{
    return pthread_mutex_unlock(__mutex);
}

static inline int __gthread_recursive_mutex_destroy(__gthread_recursive_mutex_t* __mutex)
{
    return pthread_mutex_destroy(__mutex);
}

static inline void __gthread_cond_init_function(__gthread_cond_t* __cond)
{
    pthread_cond_init(__cond, NULL);
}

static inline int __gthread_cond_broadcast(__gthread_cond_t* __cond)
{
    return pthread_cond_broadcast(__cond);
}

static inline int __gthread_cond_signal(__gthread_cond_t* __cond)
{
    return pthread_cond_signal(__cond);
}

static inline int __gthread_cond_wait(__gthread_cond_t* __cond, __gthread_mutex_t* __mutex)
{
    return pthread_cond_wait(__cond, __mutex);
}

static inline int __gthread_cond_timedwait(__gthread_cond_t* __cond, __gthread_mutex_t* __mutex,
                                           const __gthread_time_t* __abs_timeout)
{
    return pthread_cond_timedwait(__cond, __mutex, __abs_timeout);
}

static inline int __gthread_cond_wait_recursive(__gthread_cond_t* __cond, __gthread_recursive_mutex_t* __mutex)
{
    return pthread_cond_wait(__cond, __mutex);
}

static inline int __gthread_cond_destroy(__gthread_cond_t* __cond)
{
    return pthread_cond_destroy(__cond);
}

static inline int __gthread_equal(__gthread_t __t1, __gthread_t __t2)
{
    return __t1 == __t2;
}

static inline __gthread_t __gthread_self(void)
{
    pthread_t __self = pthread_self();
    return (uint64_t)(uintptr_t)__self.p;
}

static inline int __gthread_yield(void)
{
    return sched_yield();
}

#ifdef __cplusplus
}
#endif

#endif /* _GLIBCXX_GCC_GTHR_POSIX_H */
