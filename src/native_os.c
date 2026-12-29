#ifdef __APPLE__
/* macOS keeps the BSD extensions this file needs -- `getloadavg`, `struct kinfo_proc` and the
 * `p_starttime` inside it -- behind _DARWIN_C_SOURCE, and asking for bare POSIX *hides* them.
 * The other 44 files here ask for POSIX and get what they need; this one reaches for the machine,
 * and the machine is exactly where the platforms stop agreeing. */
#define _DARWIN_C_SOURCE 1
#else
#define _POSIX_C_SOURCE 200809L
#endif
#include "native_os.h"

#ifdef ZIMAN_GC
#include <gc.h>
#endif
#include <dirent.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <time.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __APPLE__
#include <fcntl.h>      /* F_GETFD, to ask one descriptor at a time whether it is open */
#include <libproc.h>    /* proc_pidinfo: resident bytes and threads, where Linux reads /proc/self/status */
#include <mach/mach.h>  /* host_statistics: CPU ticks and free pages, for /proc/stat and /proc/meminfo */
#include <sys/sysctl.h> /* hw.memsize, kern.boottime, KERN_PROC_PID */
#include <sys/time.h>   /* struct timeval, which both of those boot/start instants arrive in */
#endif

#include "interpreter.h"
#include "native.h"
#include "capability.h"
#include "receipt.h"
#include "value.h"
#include "xalloc.h"

/* os.getenv_raw(name) -> Result<string, string>: Ok(value) if the variable
 * is set (an empty value included -- set-but-empty is not the same as
 * unset), Err("") if it isn't. Ziman wraps this into an Option<string>;
 * a native can't build an Option (a user-declared enum) itself, since it
 * would need the loader's qualified name for it. */
static Value native_os_getenv_raw(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    Type str = type_scalar(TY_STRING);
    Type result_type = type_result(str, str);
    const char *v = getenv(value_cstr(args[0]));
    receipt_note_env("read", value_cstr(args[0]), v);
    if (v == NULL) return value_result(type_ref(result_type), result_obj_new(0, value_string(ziman_xstrdup(""))));
    return value_result(type_ref(result_type), result_obj_new(1, value_string(ziman_xstrdup(v))));
}

static int g_prog_argc = 0;
static char **g_prog_argv = NULL;

void ziman_set_program_args(int count, char **args) {
    g_prog_argc = count;
    g_prog_argv = args;
}

int ziman_program_arg_count(void) { return g_prog_argc; }
char **ziman_program_args(void) { return g_prog_argv; }

/* os.args() -> [string]: the program's own arguments (those after `--`). */
static Value native_os_args(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
    Value *items = ziman_xmalloc((size_t)(g_prog_argc > 0 ? g_prog_argc : 1) * sizeof(Value));
    for (int i = 0; i < g_prog_argc; i++) items[i] = value_string(ziman_xstrdup(g_prog_argv[i]));
    return value_array(type_ref(type_array(type_scalar(TY_STRING))), array_obj_new(items, g_prog_argc));
}

/* os.cwd_raw() -> Result<string, string>: the current directory. */
static Value native_os_cwd(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
    Type str = type_scalar(TY_STRING);
    char buf[4096];
    if (getcwd(buf, sizeof buf) == NULL) {
        return value_result(type_ref(type_result(str, str)), result_obj_new(0, value_string(ziman_xstrdup(strerror(errno)))));
    }
    return value_result(type_ref(type_result(str, str)), result_obj_new(1, value_string(ziman_xstrdup(buf))));
}

static Value native_os_pid(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
    return value_int((int64_t)getpid());
}

/* os.set_env(name, value) -> bool: sets a variable for this process and its children. */
static Value native_os_set_env(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    receipt_note_env("set", value_cstr(args[0]), value_cstr(args[1]));
    return value_bool(setenv(value_cstr(args[0]), value_cstr(args[1]), 1) == 0);
}

/* os.collect_garbage(): run a collection and the finalizers it queues (sockets and connections
 * nobody references any more are closed). A no-op without the collector.
 *
 * Runs ziman_force_collect() (this thread's own Phase 3 GcHeap, docs/MEMORY.md) *before* Boehm's
 * own GC_gcollect(), not after or not at all: gc_heap_sweep zeroes a reclaimed object's own bytes
 * (src/gc_heap.c's own comment on why), which matters here specifically because this thread's
 * GcHeap arena is registered with Boehm as an additional scanned range (arena_create_scanned) --
 * without sweeping first, a disguised native-handle address sitting in an already-dead, not-yet-
 * reclaimed gc_heap object (e.g. net.Socket's own wrapper, once struct_obj_new started allocating
 * it there) would still look like a live reference to Boehm's own scan, keeping the underlying
 * resource open well past the point nothing in the program can still reach it -- an explicit
 * request to collect garbage should not leave that behind for Boehm to misread. */
static Value native_os_collect_garbage(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
#ifdef ZIMAN_GC
    ziman_force_collect();
    GC_gcollect();
    GC_invoke_finalizers();
#endif
    return value_int(0);
}

/* os.collector_enabled() -> bool: whether this build has the garbage collector. */
static Value native_os_collector_enabled(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
#ifdef ZIMAN_GC
    return value_bool(1);
#else
    return value_bool(0);
#endif
}

/* os.open_descriptors() -> int: how many file descriptors this process has open (Linux: the
 * entries of /proc/self/fd; macOS: `proc_pidinfo`), or -1 where that cannot be counted.
 *
 * **This one was left answering -1 on macOS, on the stated grounds that no fixture asks it for a
 * number.** That was wrong: `net_dropped_socket_reclaimed` asks it twice and compares the two, so
 * -1 made `after > before` false and the fixture failed for a reason that had nothing to do with
 * the collector reclaiming sockets, which is what it is about. A reader that answers "cannot tell"
 * is only harmless until something subtracts two of them. */
static Value native_os_open_descriptors(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
#ifdef __APPLE__
    /* Ask each descriptor number whether it is open. `F_GETFD` fails with EBADF for a number that
     * is not, and succeeds for one that is, which makes this exact rather than approximate.
     *
     * **It replaces `proc_pidinfo(.., PROC_PIDLISTFDS, 0, NULL, 0)`**, whose documented behaviour
     * is to answer how many bytes the full list would need. That is the idiom everywhere, and it
     * did not work: the fixture that needs this went on reporting the same `-1` after the change,
     * so the call was answering <= 0 on a NULL buffer. Sizing a buffer, calling again and dividing
     * would be the next thing to try, and it would be another guess verified only by a CI run on a
     * machine this one cannot build for. `F_GETFD` has nothing to be wrong about.
     *
     * The cost is a syscall per possible descriptor rather than one call. `os.open_descriptors` is
     * documented for diagnostics and tests, and the limit is clamped below, so the worst case is a
     * few milliseconds -- which is the right trade for a number that is either exact or absent. */
    long limit = sysconf(_SC_OPEN_MAX);
    if (limit < 1) limit = 256;             /* no answer: the historical minimum */
    if (limit > 65536) limit = 65536;       /* an unlimited RLIMIT_NOFILE is not an invitation */
    int open_now = 0;
    for (long fd = 0; fd < limit; fd++) {
        if (fcntl((int)fd, F_GETFD) != -1) open_now++;
    }
    return value_int((int64_t)open_now);
#else
    DIR *d = opendir("/proc/self/fd");
    if (d == NULL) return value_int(-1);
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) if (e->d_name[0] != '.') n++;
    closedir(d);
    return value_int(n - 1); /* not counting the descriptor opendir itself used */
#endif
}

/* os.exit(code): flush stdout/stderr and leave the process with `code`. */
static Value native_os_exit(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    fflush(stdout);
    fflush(stderr);
    receipt_note_exit_call((int)args[0].as.i);
    exit((int)args[0].as.i);
    return value_int(0);
}

/* os.write_stdout(text): text to stdout, no newline added, flushed.
 *
 * **The gap `print` leaves.** `print` appends a newline, which for a screenful of escape sequences
 * means a scroll per frame -- so a TUI could not paint at all without this. Symmetric with
 * `write_stderr` below in every respect, including going through the same stdio stream `print`
 * uses: a native writing to descriptor 1 directly would interleave wrongly with a buffered
 * `print` in the same program. */
static Value native_os_write_stdout(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    fwrite(args[0].as.str.ptr, 1, args[0].as.str.len, stdout);
    fflush(stdout);
    return value_int(0);
}

/* os.write_stderr(text): text to stderr, unbuffered, no newline added. */
static Value native_os_write_stderr(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    fwrite(args[0].as.str.ptr, 1, args[0].as.str.len, stderr);
    fflush(stderr);
    return value_int(0);
}

/* `volatile sig_atomic_t` is what C11 7.14.1.1p5 guarantees a handler may write and ordinary code
 * may read, and that guarantee is why this was correct before. It is accessed through the atomic
 * builtins anyway, for a reason worth writing down rather than rediscovering: a thread sanitizer
 * cannot see that guarantee -- there is nothing in the program text that says this object is
 * shared, only a type whose meaning lives in the standard -- so it reported the handler's write
 * against `accept`'s read as a data race on three fixtures, and a tool that cries wolf on correct
 * code is a tool nobody runs (docs/reviews/tasks/ A24). Relaxed ordering: this is a flag whose
 * only transition is 0 -> 1 and nothing is published with it, and `sig_atomic_t` is lock-free, so
 * the handler stays signal-safe. */
static volatile sig_atomic_t g_shutdown_requested = 0;

int ziman_shutdown_requested(void) {
    return __atomic_load_n(&g_shutdown_requested, __ATOMIC_RELAXED);
}

static void on_shutdown_signal(int sig) {
    (void)sig;
    /* Saved and restored because a handler runs between any two instructions of the thread it
     * interrupts: anything it leaves in errno would be read there as the result of a call this
     * handler had nothing to do with. Nothing below sets errno today, which is exactly why the
     * save is here rather than in a comment saying it is not needed yet. */
    int saved_errno = errno;
    __atomic_store_n(&g_shutdown_requested, 1, __ATOMIC_RELAXED);
    errno = saved_errno;
}

/* os.install_shutdown_handler(): SIGINT and SIGTERM set a flag instead of
 * killing the process. No SA_RESTART, but nothing relies on EINTR either:
 * the signal can land on any thread, so blocked calls that need to notice it
 * (accept) poll the flag on a short timeout instead. */
static Value native_os_install_shutdown_handler(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_shutdown_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    return value_int(0);
}

static Value native_os_shutdown_requested(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
    return value_bool(ziman_shutdown_requested()); /* the one reader of the flag; see it for why */
}


/* ---------------------------------------------------------------------
 * The machine and the process: CPUs, memory, disks, load, uptime. Linux reads /proc. macOS has no
 * /proc at all, so each reader has a second door below -- `sysctl` for the machine's fixed facts,
 * Mach for its live counters, `libproc` for this process -- and the two paths answer the same
 * question rather than approximately the same one. Where neither can answer, the function returns
 * Err("not supported here: ..."), never a made-up number.
 * --------------------------------------------------------------------- */

static Value os_ok_int(int64_t n) {
    return value_result(type_ref(type_result(type_scalar(TY_INT), type_scalar(TY_STRING))), result_obj_new(1, value_int(n)));
}

static Value os_err_int(const char *message) {
    return value_result(type_ref(type_result(type_scalar(TY_INT), type_scalar(TY_STRING))), result_obj_new(0, value_string(ziman_xstrdup(message))));
}

static Value os_ok_float(double x) {
    return value_result(type_ref(type_result(type_scalar(TY_FLOAT), type_scalar(TY_STRING))), result_obj_new(1, value_float(x)));
}

static Value os_err_float(const char *message) {
    return value_result(type_ref(type_result(type_scalar(TY_FLOAT), type_scalar(TY_STRING))), result_obj_new(0, value_string(ziman_xstrdup(message))));
}

#ifndef __APPLE__
/* The whole of a small /proc file into `buf` (NUL-terminated); 0 when it cannot be read. */
static int os_read_small(const char *path, char *buf, size_t size) {
    FILE *f = fopen(path, "r");
    if (f == NULL) return 0;
    size_t n = fread(buf, 1, size - 1, f);
    fclose(f);
    buf[n] = '\0';
    return 1;
}

/* The number after `key` (`VmRSS:`, `MemTotal:`) in a /proc text, times `scale`; -1 when the key is absent. */
static int64_t os_proc_value(const char *text, const char *key, int64_t scale) {
    const char *at = strstr(text, key);
    if (at == NULL) return -1;
    at += strlen(key);
    while (*at == ' ' || *at == '\t') at++;
    return (int64_t)strtoll(at, NULL, 10) * scale;
}
#endif /* !__APPLE__ */

#ifdef __APPLE__
/* The macOS doors. Each answers 1 on success and 0 on failure; every caller turns a 0 into the
 * same Err("not supported here: ...") the /proc path produces, so a platform that cannot say is
 * distinguishable from one that says zero. */

/* A `sysctl` name holding one uint64_t (`hw.memsize`). */
static int os_sysctl_u64(const char *name, uint64_t *out) {
    uint64_t v = 0;
    size_t len = sizeof v;
    if (sysctlbyname(name, &v, &len, NULL, 0) != 0 || len != sizeof v) return 0;
    *out = v;
    return 1;
}

/* This process's resident bytes and live thread count, both out of one call. */
static int os_mac_task_info(struct proc_taskinfo *out) {
    int n = proc_pidinfo(getpid(), PROC_PIDTASKINFO, 0, out, (int)sizeof *out);
    return n == (int)sizeof *out;
}

/* What the machine could hand out without swapping: free plus inactive. Inactive pages are
 * reclaimable and `vm_stat` counts them the same way, which makes this the analogue of Linux's
 * MemAvailable rather than of MemFree -- free alone understates it by gigabytes on a machine that
 * has been up a while, and os_machine asserts total > available > 0. */
static int os_mac_memory_available(uint64_t *out) {
    mach_port_t host = mach_host_self();
    vm_statistics64_data_t vm;
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    kern_return_t rc = host_statistics64(host, HOST_VM_INFO64, (host_info64_t)&vm, &count);
    mach_port_deallocate(mach_task_self(), host);
    if (rc != KERN_SUCCESS) return 0;
    *out = ((uint64_t)vm.free_count + (uint64_t)vm.inactive_count) * (uint64_t)getpagesize();
    return 1;
}

/* Busy and total CPU ticks since boot over every CPU -- what /proc/stat's `cpu` line gives.
 * `mach_host_self` hands out a send right per call and `cpu_usage(ms)` samples twice, so the port
 * is deallocated rather than leaked once per sample forever. */
static int os_mac_cpu_ticks(long long *busy, long long *total) {
    mach_port_t host = mach_host_self();
    host_cpu_load_info_data_t info;
    mach_msg_type_number_t count = HOST_CPU_LOAD_INFO_COUNT;
    kern_return_t rc = host_statistics(host, HOST_CPU_LOAD_INFO, (host_info_t)&info, &count);
    mach_port_deallocate(mach_task_self(), host);
    if (rc != KERN_SUCCESS) return 0;
    *busy = (long long)info.cpu_ticks[CPU_STATE_USER] + (long long)info.cpu_ticks[CPU_STATE_SYSTEM] +
            (long long)info.cpu_ticks[CPU_STATE_NICE];
    *total = *busy + (long long)info.cpu_ticks[CPU_STATE_IDLE];
    return 1;
}

/* Linux reads an elapsed figure (/proc/uptime) and a tick count (/proc/self/stat); macOS reports
 * two wall-clock instants, so getting back to the same answer means subtracting from now. */
static int os_mac_seconds_since(const struct timeval *tv, int64_t *out) {
    time_t now = time(NULL);
    if (now == (time_t)-1 || tv->tv_sec <= 0) return 0;
    int64_t elapsed = (int64_t)now - (int64_t)tv->tv_sec;
    *out = elapsed < 0 ? 0 : elapsed;
    return 1;
}

static int os_mac_boottime(int64_t *out) {
    struct timeval tv;
    size_t len = sizeof tv;
    if (sysctlbyname("kern.boottime", &tv, &len, NULL, 0) != 0) return 0;
    return os_mac_seconds_since(&tv, out);
}

static int os_mac_process_uptime(int64_t *out) {
    struct kinfo_proc kp;
    size_t len = sizeof kp;
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()};
    memset(&kp, 0, sizeof kp);
    if (sysctl(mib, 4, &kp, &len, NULL, 0) != 0 || len == 0) return 0;
    return os_mac_seconds_since(&kp.kp_proc.p_starttime, out);
}
#endif /* __APPLE__ */

/* os.cpu_count() -> int: the logical CPUs online (at least 1). */
static Value native_os_cpu_count(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return value_int(n < 1 ? 1 : (int64_t)n);
}

/* os.hostname() -> string ("" when it cannot be read). */
static Value native_os_hostname(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
    char buf[256];
    if (gethostname(buf, sizeof buf) != 0) return value_string(ziman_xstrdup(""));
    buf[sizeof buf - 1] = '\0';
    return value_string(ziman_xstrdup(buf));
}

/* os.os_name() -> string: `linux`, `macos`, ... (the kernel's name, lower case, `darwin` as `macos`). */
static Value native_os_os_name(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
    struct utsname u;
    if (uname(&u) != 0) return value_string(ziman_xstrdup("unknown"));
    char name[64];
    size_t i = 0;
    for (; u.sysname[i] != '\0' && i < sizeof name - 1; i++) {
        char c = u.sysname[i];
        name[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    name[i] = '\0';
    if (strcmp(name, "darwin") == 0) return value_string(ziman_xstrdup("macos"));
    return value_string(ziman_xstrdup(name));
}

/* os.os_arch() -> string: `x86_64`, `aarch64`, ... */
static Value native_os_os_arch(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
    struct utsname u;
    if (uname(&u) != 0) return value_string(ziman_xstrdup("unknown"));
    return value_string(ziman_xstrdup(u.machine));
}

/* os.load_average() -> Result<[float], string>: the 1, 5 and 15 minute load averages. */
static Value native_os_load_average(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
    Type result_type = type_result(type_array(type_scalar(TY_FLOAT)), type_scalar(TY_STRING));
    double a = 0, b = 0, c = 0;
#ifdef __APPLE__
    /* getloadavg(3) is the same three numbers /proc/loadavg's first three fields hold. */
    double la[3] = {0, 0, 0};
    if (getloadavg(la, 3) != 3) {
        return value_result(type_ref(result_type), result_obj_new(0, value_string(ziman_xstrdup("not supported here: getloadavg failed"))));
    }
    a = la[0];
    b = la[1];
    c = la[2];
#else
    char buf[256];
    if (!os_read_small("/proc/loadavg", buf, sizeof buf) || sscanf(buf, "%lf %lf %lf", &a, &b, &c) != 3) {
        return value_result(type_ref(result_type), result_obj_new(0, value_string(ziman_xstrdup("not supported here: cannot read /proc/loadavg"))));
    }
#endif
    Value *items = ziman_xmalloc(3 * sizeof(Value));
    items[0] = value_float(a);
    items[1] = value_float(b);
    items[2] = value_float(c);
    return value_result(type_ref(result_type), result_obj_new(1, value_array(type_ref(type_array(type_scalar(TY_FLOAT))), array_obj_new(items, 3))));
}

/* os.memory_total() / os.memory_available() -> Result<int, string>: the machine's memory, in bytes. */
#ifndef __APPLE__
static Value os_meminfo(const char *key) {
    char buf[8192];
    if (!os_read_small("/proc/meminfo", buf, sizeof buf)) return os_err_int("not supported here: cannot read /proc/meminfo");
    int64_t v = os_proc_value(buf, key, 1024);
    return v < 0 ? os_err_int("not supported here: no such line in /proc/meminfo") : os_ok_int(v);
}
#endif /* !__APPLE__ */

static Value native_os_memory_total(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
#ifdef __APPLE__
    uint64_t v = 0;
    if (!os_sysctl_u64("hw.memsize", &v)) return os_err_int("not supported here: sysctl hw.memsize failed");
    return os_ok_int((int64_t)v);
#else
    return os_meminfo("MemTotal:");
#endif
}

static Value native_os_memory_available(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
#ifdef __APPLE__
    uint64_t v = 0;
    if (!os_mac_memory_available(&v)) return os_err_int("not supported here: host_statistics64 failed");
    return os_ok_int((int64_t)v);
#else
    return os_meminfo("MemAvailable:");
#endif
}

/* os.process_memory() -> Result<int, string>: this process's resident memory, in bytes. */
static Value native_os_process_memory(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
#ifdef __APPLE__
    struct proc_taskinfo ti;
    if (!os_mac_task_info(&ti)) return os_err_int("not supported here: proc_pidinfo failed");
    return os_ok_int((int64_t)ti.pti_resident_size);
#else
    char buf[8192];
    if (!os_read_small("/proc/self/status", buf, sizeof buf)) return os_err_int("not supported here: cannot read /proc/self/status");
    int64_t v = os_proc_value(buf, "VmRSS:", 1024);
    return v < 0 ? os_err_int("not supported here: no VmRSS in /proc/self/status") : os_ok_int(v);
#endif
}

/* os.thread_count() -> int: this process's threads (-1 where that cannot be read). */
static Value native_os_thread_count(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
#ifdef __APPLE__
    struct proc_taskinfo ti;
    if (!os_mac_task_info(&ti)) return value_int(-1);
    return value_int((int64_t)ti.pti_threadnum);
#else
    char buf[8192];
    if (!os_read_small("/proc/self/status", buf, sizeof buf)) return value_int(-1);
    return value_int(os_proc_value(buf, "Threads:", 1));
#endif
}

/* os.disk_total / disk_free / disk_used(path) -> Result<int, string>: the filesystem `path` is on, in bytes. `free` is what an
 * ordinary user can still use, `used` is total minus what is free to anyone. */
static Value os_disk(Value *args, int which, int line, int col) {
    struct statvfs st;
    /* A path the program names, held to --allow-read: the answer says whether it exists. */
    const char *path = capability_fs_path("os.disk", value_cstr(args[0]), CAP_PATH_READ, line, col);
    if (statvfs(path, &st) != 0) {
        char msg[1024];
        snprintf(msg, sizeof msg, "cannot read the disk of '%s': %s", path, strerror(errno));
        return os_err_int(msg);
    }
    int64_t unit = (int64_t)st.f_frsize;
    if (which == 0) return os_ok_int((int64_t)st.f_blocks * unit);
    if (which == 1) return os_ok_int((int64_t)st.f_bavail * unit);
    return os_ok_int(((int64_t)st.f_blocks - (int64_t)st.f_bfree) * unit);
}

static Value native_os_disk_total(Value *args, int argc, int line, int col) {
    (void)argc;
    return os_disk(args, 0, line, col);
}

static Value native_os_disk_free(Value *args, int argc, int line, int col) {
    (void)argc;
    return os_disk(args, 1, line, col);
}

static Value native_os_disk_used(Value *args, int argc, int line, int col) {
    (void)argc;
    return os_disk(args, 2, line, col);
}

/* os.cpu_times_raw() -> Result<[int], string>: `[busy, total]` CPU ticks of all CPUs since boot (from /proc/stat). */
static Value native_os_cpu_times_raw(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
    Type result_type = type_result(type_array(type_scalar(TY_INT)), type_scalar(TY_STRING));
    long long busy = 0, total = 0;
#ifdef __APPLE__
    if (!os_mac_cpu_ticks(&busy, &total)) {
        return value_result(type_ref(result_type), result_obj_new(0, value_string(ziman_xstrdup("not supported here: host_statistics failed"))));
    }
#else
    char buf[4096];
    long long v[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    if (!os_read_small("/proc/stat", buf, sizeof buf) ||
        sscanf(buf, "cpu %lld %lld %lld %lld %lld %lld %lld %lld", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) < 4) {
        return value_result(type_ref(result_type), result_obj_new(0, value_string(ziman_xstrdup("not supported here: cannot read /proc/stat"))));
    }
    for (int i = 0; i < 8; i++) total += v[i];
    busy = total - (v[3] + v[4]); /* idle and iowait */
#endif
    Value *items = ziman_xmalloc(2 * sizeof(Value));
    items[0] = value_int((int64_t)busy);
    items[1] = value_int((int64_t)total);
    return value_result(type_ref(result_type), result_obj_new(1, value_array(type_ref(type_array(type_scalar(TY_INT))), array_obj_new(items, 2))));
}

/* os.process_cpu_seconds() -> Result<float, string>: the CPU time this process has used, all threads. */
static Value native_os_process_cpu_seconds(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) return os_err_float("not supported here: no process CPU clock");
    return os_ok_float((double)ts.tv_sec + (double)ts.tv_nsec / 1e9);
}

/* os.uptime_seconds() -> Result<int, string>: how long the machine has been up. */
static Value native_os_uptime_seconds(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
#ifdef __APPLE__
    int64_t up_s = 0;
    if (!os_mac_boottime(&up_s)) return os_err_int("not supported here: sysctl kern.boottime failed");
    return os_ok_int(up_s);
#else
    char buf[256];
    double up = 0;
    if (!os_read_small("/proc/uptime", buf, sizeof buf) || sscanf(buf, "%lf", &up) != 1) return os_err_int("not supported here: cannot read /proc/uptime");
    return os_ok_int((int64_t)up);
#endif
}

/* os.process_uptime_seconds() -> Result<int, string>: how long this process has been running (start time from /proc/self/stat). */
static Value native_os_process_uptime_seconds(Value *args, int argc, int line, int col) {
    (void)args; (void)argc; (void)line; (void)col;
#ifdef __APPLE__
    int64_t running_s = 0;
    if (!os_mac_process_uptime(&running_s)) return os_err_int("not supported here: sysctl KERN_PROC_PID failed");
    return os_ok_int(running_s);
#else
    char buf[4096], up_buf[256];
    double up = 0;
    if (!os_read_small("/proc/uptime", up_buf, sizeof up_buf) || sscanf(up_buf, "%lf", &up) != 1 ||
        !os_read_small("/proc/self/stat", buf, sizeof buf)) {
        return os_err_int("not supported here: cannot read /proc");
    }
    const char *after = strrchr(buf, ')'); /* the command name may hold spaces; the fields follow its `)` */
    if (after == NULL) return os_err_int("not supported here: unexpected /proc/self/stat");
    after++;
    unsigned long long start_ticks = 0;
    /* the fields after `)` start at field 3 (state); the start time is field 22, the 20th of them */
    if (sscanf(after, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %*u %*u %*d %*d %*d %*d %*d %*d %llu", &start_ticks) != 1) {
        return os_err_int("not supported here: unexpected /proc/self/stat");
    }
    long hz = sysconf(_SC_CLK_TCK);
    if (hz < 1) hz = 100;
    double running = up - (double)start_ticks / (double)hz;
    return os_ok_int(running < 0 ? 0 : (int64_t)running);
#endif
}

void native_os_register(void) {
    native_register("os::getenv_raw", native_os_getenv_raw);
    native_register("os::exit", native_os_exit);
    native_register("os::args", native_os_args);
    native_register("os::cwd_raw", native_os_cwd);
    native_register("os::pid", native_os_pid);
    native_register("os::process_uptime_seconds", native_os_process_uptime_seconds);
    native_register("os::uptime_seconds", native_os_uptime_seconds);
    native_register("os::process_cpu_seconds", native_os_process_cpu_seconds);
    native_register("os::cpu_times_raw", native_os_cpu_times_raw);
    native_register("os::disk_used", native_os_disk_used);
    native_register("os::disk_free", native_os_disk_free);
    native_register("os::disk_total", native_os_disk_total);
    native_register("os::thread_count", native_os_thread_count);
    native_register("os::process_memory", native_os_process_memory);
    native_register("os::memory_available", native_os_memory_available);
    native_register("os::memory_total", native_os_memory_total);
    native_register("os::load_average", native_os_load_average);
    /* **`os::name`/`os::arch`, matching the declarations** (2026-10-24, was `os::os_name`).
     * These take no arguments, so the world-prefix fallback cannot help: it derives a symbol from
     * parameter one's type and there is no parameter. A zero-argument native's registration has to
     * carry the declared name exactly. */
    native_register("os::arch", native_os_os_arch);
    native_register("os::name", native_os_os_name);
    native_register("os::hostname", native_os_hostname);
    native_register("os::cpu_count", native_os_cpu_count);
    native_register("os::collect_garbage", native_os_collect_garbage);
    native_register("os::open_descriptors", native_os_open_descriptors);
    native_register("os::collector_enabled", native_os_collector_enabled);
    native_register("os::set_env", native_os_set_env);
    native_register("os::write_stdout", native_os_write_stdout);
    native_register("os::write_stderr", native_os_write_stderr);
    native_register("os::install_shutdown_handler", native_os_install_shutdown_handler);
    native_register("os::shutdown_requested", native_os_shutdown_requested);
}
