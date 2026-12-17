#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "stack.h"

#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef __EMSCRIPTEN__
#include <emscripten/stack.h>
#endif
#ifdef __APPLE__
#include <pthread.h>
#endif

#include "error.h"

__thread char *ziman_stack_limit = NULL;
static __thread size_t t_stack_size = 0;
static __thread char *t_stack_low = NULL;
static __thread int t_is_main = 0;

static long g_main_mb = 0, g_thread_mb = 0, g_threads = 0; /* from the options */

void ziman_stack_mark_main(void) { t_is_main = 1; }
int ziman_stack_is_main(void) { return t_is_main; }

size_t ziman_stack_remaining(void) {
    char probe;
    if (ziman_stack_limit == NULL) ziman_stack_slow();
    return &probe > ziman_stack_limit ? (size_t)(&probe - ziman_stack_limit) : 0;
}

/* The margin kept below the limit: room to raise the error and unwind, and for a native that was mid-recursion when the check tripped. */
static size_t margin_for(size_t stack_size) {
    size_t margin = stack_size / 50;
    return margin > 262144 ? margin : 262144;
}

static void measure_this_thread(void) {
    void *low = NULL;
    size_t size = 0;
#ifdef __EMSCRIPTEN__
    /* **A browser has no pthread_getattr_np**, so without this the limit stayed NULL, every
     * ZIMAN_STACK_CHECK fell through, and deep recursion in the playground ended as the host's
     * own RangeError rather than as "stack depth exceeded". Emscripten knows where the stack is:
     * `_get_base` is its high address and `_get_end` its low one, which is the order
     * pthread_attr_getstack reports and the opposite of how the names read.
     *
     * What this measures is the *linear-memory* stack, sized by -sSTACK_SIZE (see make/wasm.mk).
     * That is not the only stack in play -- a wasm frame also uses the host engine's own call
     * stack, which V8 caps at about a megabyte and nothing here can see or raise -- so the guard
     * is only the one that fires first if the linear-memory stack is the smaller of the two. */
    low = (void *)emscripten_stack_get_end();
    size = (size_t)(emscripten_stack_get_base() - emscripten_stack_get_end());
    if (size == 0) return;
#elif defined(__APPLE__)
    /* **macOS has no `pthread_getattr_np`.** It answers the same two numbers through a different
     * pair, and from the other end: `pthread_get_stackaddr_np` is the *high* address, where
     * pthread_attr_getstack reports the low one. Subtracting the size is the whole conversion. */
    size = pthread_get_stacksize_np(pthread_self());
    void *high = pthread_get_stackaddr_np(pthread_self());
    if (high == NULL || size == 0) return; /* cannot measure: no limit rather than a wrong one */
    low = (char *)high - size;
#else
    pthread_attr_t attr;
    if (pthread_getattr_np(pthread_self(), &attr) != 0) return; /* cannot measure: no limit rather than a wrong one */
    pthread_attr_getstack(&attr, &low, &size);
    pthread_attr_destroy(&attr);
#endif
    t_stack_size = size;
    t_stack_low = (char *)low;
    size_t margin = margin_for(size);
    ziman_stack_limit = size > 2 * margin ? (char *)low + margin : (char *)low + size / 2;
}

int ziman_stack_bounds(char **out_low, char **out_high) {
    if (t_stack_low == NULL) measure_this_thread();
    if (t_stack_low == NULL) return 0; /* could not measure -- see measure_this_thread's own comment */
    *out_low = t_stack_low;
    *out_high = t_stack_low + t_stack_size;
    return 1;
}

/* 1 only while ziman_stack_slow is reporting an overflow; see there. */
static __thread int t_reporting_overflow = 0;

int ziman_stack_reporting_overflow(void) { return t_reporting_overflow; }

/* Cleared by error.c at each point an error report leaves by longjmp. It used to be cleared after
 * the ziman_error call above, which has been unreachable since that function became _Noreturn (the
 * 2026-10-14 review's 2.7) -- so after one *recovered* stack overflow the flag stayed 1 for the
 * life of the thread and --locals was silently suppressed for every later error on it. The
 * recovered case is real rather than theoretical: a generator that overflows unwinds to
 * ziman_call_in_module's thread boundary, which answers 0 and lets the compiler carry on. */
void ziman_stack_clear_reporting_overflow(void) { t_reporting_overflow = 0; }

void ziman_stack_slow(void) {
    if (ziman_stack_limit == NULL) {
        measure_this_thread();
        if (ziman_stack_limit == NULL) return;
        char probe;
        if (&probe >= ziman_stack_limit) return;
    }
    /* Past the limit. Lower it for the error itself (it needs some stack) -- the program is ending, or the error is being recovered from by unwinding.
     * Nothing restores it here: ziman_error is _Noreturn, so there is no "after". It needs no
     * restoring either, because the next ziman_stack_slow on this thread finds it NULL and
     * re-derives it through measure_this_thread. */
    ziman_stack_limit = NULL;
    /* Set while the overflow is being reported, so the error path can tell that it is running on a
     * stack that has already run out and skip anything stack-hungry. error.c's --locals renderer
     * asks: walking values recursively is exactly what there is no room for here, and doing it
     * anyway re-trips the check inside value_display and raises this error again from within its own
     * report. Note that ziman_stack_remaining() cannot be used to make that judgement -- with the
     * limit NULL it calls back into this function and re-raises, which is how this flag came to
     * exist. */
    t_reporting_overflow = 1;
    /* To the nearest megabyte, not up. A thread given exactly 8 MiB has 8 MiB under glibc and
     * 8 MiB plus a guard page under musl, and rounding up turned the second into "your 9 MB
     * stack" -- a number nobody asked for, in the message that tells someone which number to
     * raise. Measured: musl reported one more than glibc for every stack size the suite uses. */
    size_t mb = (t_stack_size + 524288) / 1048576;
#ifdef __EMSCRIPTEN__
    /* The usual advice is wrong here and worth not giving: a wasm build's stack is fixed at link
     * time by -sSTACK_SIZE (make/wasm.mk), and --stack-mb cannot change it, because the flag works
     * by starting a thread with a bigger stack and this build has no threads to start. */
    ziman_error("runtime", 0, 0,
                "stack depth exceeded: this %s thread's %zu MB stack is used up (deep or endless recursion?); the size is fixed when the compiler is built for the browser, so --stack-mb cannot raise it",
                t_is_main ? "main" : "spawned", mb);
#else
    ziman_error("runtime", 0, 0,
                "stack depth exceeded: this %s thread's %zu MB stack is used up (deep or endless recursion?); raise it with %s, or plan for fewer threads with --threads=N / ZIMAN_THREADS",
                t_is_main ? "main" : "spawned", mb,
                t_is_main ? "--stack-mb=N / ZIMAN_STACK_MB" : "--thread-stack-mb=N / ZIMAN_THREAD_STACK_MB");
#endif
}

/* ---------------------------------------------------------------- sizing */

static long env_long(const char *name) {
    const char *v = getenv(name);
    if (v == NULL || v[0] == '\0') return 0;
    char *end = NULL;
    long n = strtol(v, &end, 10);
    return (end != NULL && *end == '\0' && n > 0) ? n : 0;
}

/* The largest stack (main or spawned) that is accepted or computed. The bundled garbage collector aborts ("Too many retries in GC_allocobj") once a thread's stack is
 * near 1 GB -- measured: 768 MB works, 900 MB does not -- so a bigger request is refused rather than crashing later. */
#define MAX_STACK_MB 768

static void refuse_size(const char *what, long mb) {
    fprintf(stderr, "ziman: %s %ld MB is out of range (1 to %d MB; a larger stack makes the garbage collector fail)\n", what, mb,
            MAX_STACK_MB);
    exit(2);
}

void ziman_stack_configure(long main_mb, long thread_mb, long threads) {
    g_main_mb = main_mb > 0 ? main_mb : env_long("ZIMAN_STACK_MB");
    g_thread_mb = thread_mb > 0 ? thread_mb : env_long("ZIMAN_THREAD_STACK_MB");
    g_threads = threads > 0 ? threads : env_long("ZIMAN_THREADS");
    if (g_main_mb > MAX_STACK_MB) refuse_size("the main stack of", g_main_mb);
    if (g_thread_mb > MAX_STACK_MB) refuse_size("the spawned-thread stack of", g_thread_mb);
    if (g_threads > 1000000) g_threads = 1000000;
}

/* The number after `key` in a /proc/meminfo-style text, in bytes (the file counts kB); -1 when absent. */
static int64_t meminfo_bytes(const char *key) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (f == NULL) return -1;
    char line[256];
    int64_t found = -1;
    size_t n = strlen(key);
    while (fgets(line, sizeof line, f) != NULL) {
        if (strncmp(line, key, n) == 0) {
            found = (int64_t)strtoll(line + n, NULL, 10) * 1024;
            break;
        }
    }
    fclose(f);
    return found;
}

/* A single number from a small file (a cgroup counter), or -1 for a missing file, `max` or an absurdly large "no limit" value. */
static int64_t file_number(const char *path) {
    FILE *f = fopen(path, "r");
    if (f == NULL) return -1;
    char buf[64];
    int64_t v = -1;
    if (fgets(buf, sizeof buf, f) != NULL && buf[0] >= '0' && buf[0] <= '9') v = (int64_t)strtoll(buf, NULL, 10);
    fclose(f);
    return v > ((int64_t)1 << 60) ? -1 : v;
}

/* The memory the process may still use: what the machine has available, and what its container (cgroup v2 or v1) allows less what it already uses. */
static int64_t usable_memory(void) {
    int64_t usable = meminfo_bytes("MemAvailable:");
    int64_t limit = file_number("/sys/fs/cgroup/memory.max");
    int64_t used = file_number("/sys/fs/cgroup/memory.current");
    if (limit < 0) {
        limit = file_number("/sys/fs/cgroup/memory/memory.limit_in_bytes");
        used = file_number("/sys/fs/cgroup/memory/memory.usage_in_bytes");
    }
    if (limit > 0) {
        int64_t left = used > 0 && used < limit ? limit - used : limit;
        if (usable < 0 || left < usable) usable = left;
    }
    return usable > 0 ? usable : (int64_t)4 << 30; /* unreadable (not Linux): assume 4 GB */
}

static int64_t clamp64(int64_t v, int64_t lo, int64_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

static size_t round_up(size_t v, size_t unit) { return (v + unit - 1) / unit * unit; }

#define MB ((int64_t)1 << 20)


/* An eighth of the usable memory is the budget for thread stacks; the main thread takes a quarter of it (8 to 512 MB) and the rest is shared between the
 * threads the program plans for (1 to 64 MB each). Stacks are reserved address space and only the pages a thread touches are memory, so these are ceilings. */
static void compute(size_t *main_bytes, size_t *spawn_bytes) {
    int64_t budget = usable_memory() / 8;
    int64_t threads = g_threads > 0 ? g_threads : 64;
    int64_t main_size = clamp64(budget / 4, 8 * MB, 512 * MB);
    int64_t spare = budget > main_size ? budget - main_size : 0;
    int64_t spawn_size = clamp64(spare / threads, 1 * MB, 64 * MB);
    *main_bytes = (size_t)main_size;
    *spawn_bytes = (size_t)spawn_size;
}

size_t ziman_main_stack_bytes(void) {
    if (g_main_mb > 0) return round_up((size_t)g_main_mb * 1048576, 65536);
    size_t m, s;
    compute(&m, &s);
    return round_up(m, 65536);
}

static pthread_mutex_t g_refresh_lock = PTHREAD_MUTEX_INITIALIZER;
static size_t g_spawn_cached = 0;
static time_t g_spawn_cached_at = 0;

size_t ziman_spawn_stack_bytes(void) {
    if (g_thread_mb > 0) return round_up((size_t)g_thread_mb * 1048576, 65536);
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    pthread_mutex_lock(&g_refresh_lock);
    if (g_spawn_cached == 0 || now.tv_sec != g_spawn_cached_at) { /* at most once a second */
        size_t m, s;
        compute(&m, &s);
        g_spawn_cached = round_up(s, 65536);
        g_spawn_cached_at = now.tv_sec;
    }
    size_t result = g_spawn_cached;
    pthread_mutex_unlock(&g_refresh_lock);
    return result;
}

/* ---------------------------------------------------------------- threads */

void *ziman_run_on_big_stack(void *(*fn)(void *), void *arg) {
    size_t size = ziman_main_stack_bytes();
    for (;;) {
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_t thread;
        int made = pthread_attr_setstacksize(&attr, size) == 0 && pthread_create(&thread, &attr, fn, arg) == 0;
        pthread_attr_destroy(&attr);
        if (made) {
            void *result = NULL;
            pthread_join(thread, &result);
            return result;
        }
        if (size <= 16 * (size_t)MB) break; /* the system would not give even that much */
        size /= 2;
    }
    return fn(arg); /* run on the calling thread, whatever stack it has (measured like any other) */
}

int ziman_spawn_thread(void *(*fn)(void *), void *arg) {
    size_t size = ziman_spawn_stack_bytes();
    int status = EAGAIN;
    while (size >= 256 * 1024) {
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        pthread_t thread;
        status = pthread_attr_setstacksize(&attr, size);
        if (status == 0) status = pthread_create(&thread, &attr, fn, arg);
        pthread_attr_destroy(&attr);
        if (status == 0) return 0;
        size /= 2; /* memory is tight: try a smaller stack */
    }
    return status;
}
