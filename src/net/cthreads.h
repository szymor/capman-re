/* C11 <threads.h> where the C library has it; otherwise (mingw-w64) the few calls the
 * port uses, over POSIX threads (winpthreads). Also clock_gettime and nanosleep. */
#ifndef CAPMAN_NET_CTHREADS_H
#define CAPMAN_NET_CTHREADS_H

#include <time.h>

#if __has_include(<threads.h>)
#include <threads.h>
#else
#include <pthread.h>
#include <pthread_time.h>
#include <stdint.h>
#include <stdlib.h>

typedef pthread_t thrd_t;
typedef pthread_mutex_t mtx_t;
typedef int (*thrd_start_t)(void *);
enum { thrd_success = 0, thrd_error = 2 };
enum { mtx_plain = 0 };

typedef struct CthrdStart {
    thrd_start_t fn;
    void *arg;
} CthrdStart;

static inline void *cthrd_trampoline(void *p)
{
    CthrdStart s = *(CthrdStart *)p;
    free(p);
    return (void *)(intptr_t)s.fn(s.arg);
}

static inline int thrd_create(thrd_t *t, thrd_start_t fn, void *arg)
{
    CthrdStart *s = malloc(sizeof *s);
    if (!s) return thrd_error;
    *s = (CthrdStart){ fn, arg };
    if (pthread_create(t, NULL, cthrd_trampoline, s) != 0) {
        free(s);
        return thrd_error;
    }
    return thrd_success;
}

static inline int thrd_join(thrd_t t, int *res)
{
    void *r;
    if (pthread_join(t, &r) != 0) return thrd_error;
    if (res) *res = (int)(intptr_t)r;
    return thrd_success;
}

static inline int thrd_sleep(const struct timespec *d, struct timespec *rem) { return nanosleep(d, rem); }

static inline int mtx_init(mtx_t *m, int type)
{
    (void)type;
    return pthread_mutex_init(m, NULL) == 0 ? thrd_success : thrd_error;
}
static inline int mtx_lock(mtx_t *m) { return pthread_mutex_lock(m) == 0 ? thrd_success : thrd_error; }
static inline int mtx_unlock(mtx_t *m) { return pthread_mutex_unlock(m) == 0 ? thrd_success : thrd_error; }
static inline void mtx_destroy(mtx_t *m) { pthread_mutex_destroy(m); }
#endif

#endif
