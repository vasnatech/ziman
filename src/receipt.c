/* src/receipt.c -- `ziman --receipt FILE`: the evidence of what a run touched. See receipt.h for
 * the hooks and docs/syntax/system.md, "Receipts", for the format and every decision in it. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* on_exit */
#endif
#include "receipt.h"

int receipt_on = 0;

#ifdef __EMSCRIPTEN__
/* **The browser build has no receipts**: no file to write one to, no signals, no OpenSSL for the
 * hashes (Makefile, WASM_ABSENT). `--receipt` says so there rather than writing nothing. */
#include <stdio.h>
int receipt_begin(const char *path, int record_args, long max_entries, char *err, size_t err_size) {
    (void)path; (void)record_args; (void)max_entries;
    snprintf(err, err_size, "--receipt is not available in the browser build");
    return -1;
}
void receipt_set_mode(const char *mode) { (void)mode; }
void receipt_set_program_args(int count, char **args) { (void)count; (void)args; }
void receipt_set_entry(const char *path) { (void)path; }
void receipt_source(const char *path, const char *text) { (void)path; (void)text; }
void receipt_note(int cap, const char *operation, const char *target, int refused) { (void)cap; (void)operation; (void)target; (void)refused; }
void *receipt_native_slot(const char *native_symbol, int caps) { (void)native_symbol; (void)caps; return NULL; }
void receipt_count(void *slot) { (void)slot; }
int receipt_counted_classes(void) { return 0; }
void receipt_note_process(const char *program, char **argv, int argc) { (void)program; (void)argv; (void)argc; }
void receipt_note_env(const char *operation, const char *name, const char *value) { (void)operation; (void)name; (void)value; }
void receipt_note_error(const char *phase, const char *file, int line, int col, const char *message) {
    (void)phase; (void)file; (void)line; (void)col; (void)message;
}
void receipt_note_returned(void) {}
void receipt_note_exit_call(int code) { (void)code; }
#else

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <openssl/evp.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#include "capability.h"
#include "error.h"
#include "xalloc.h"

/* **Where the exit status comes from.** glibc's `on_exit` hands the hook the status of every
 * `exit`, whoever called it. musl (the static release binary) and macOS have no `on_exit`, so
 * there the hook is `atexit`'s, and the status is what the code at the exit said it would be:
 * `main` returning (0), `os.exit(n)`, `--lint`/`--coverage` (receipt_note_exit_call), an error
 * (1), a signal (128 + n). Every other `exit` in the interpreter after the receipt begins is
 * `exit(1)` -- out of memory, a collector limit -- and is reported as 1. `ZIMAN_RECEIPT_NO_ON_EXIT`
 * forces that path on glibc, so the test suite can be run against it. Here, after the C library's
 * headers, because they and not the compiler define __GLIBC__. */
#if defined(__GLIBC__) && !defined(ZIMAN_RECEIPT_NO_ON_EXIT)
#define RECEIPT_ON_EXIT 1
#else
#define RECEIPT_ON_EXIT 0
#endif

#ifndef ZIMAN_VERSION
#define ZIMAN_VERSION "dev"
#endif

/* The format's version: bumped when a field changes meaning or goes away, not when one is added. */
#define RECEIPT_FORMAT_VERSION 1
/* At most this many distinct crossings by default (`--receipt-max-entries=N`); past it, a new one
 * is folded into its capability's and operation's overflow entry, so the receipt stays bounded
 * even for a program that touches a million different files. */
#define RECEIPT_DEFAULT_MAX_ENTRIES 100000
/* Environment values shorter than this are not scrubbed: "1", "en", "/tmp" would cut every
 * message and path to pieces while hiding nothing a secret is made of. */
#define SCRUB_MIN 6
#define SCRUB_MAX 1024

/* -------------------------------------------------------------------------------------------- */

static void sha256_hex(const void *data, size_t n, char out[65]) {
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    EVP_Digest(data, n, md, &len, EVP_sha256(), NULL);
    for (unsigned int i = 0; i < len && i < 32; i++) snprintf(out + 2 * i, 3, "%02x", md[i]);
    out[64] = '\0';
}

/* **A list of strings, hashed as one**: each followed by a NUL byte, so `a b` and `ab` differ and
 * a person can check it with `printf '%s\0' "$@" | sha256sum`. */
static void sha256_strings_hex(char **items, int n, char out[65]) {
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    EVP_DigestInit_ex(ctx, EVP_sha256(), NULL);
    for (int i = 0; i < n; i++) EVP_DigestUpdate(ctx, items[i], strlen(items[i]) + 1);
    EVP_DigestFinal_ex(ctx, md, &len);
    EVP_MD_CTX_free(ctx);
    for (unsigned int i = 0; i < len && i < 32; i++) snprintf(out + 2 * i, 3, "%02x", md[i]);
    out[64] = '\0';
}

static int sha256_file_hex(const char *path, char out[65]) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) return -1;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha256(), NULL);
    unsigned char buf[65536];
    size_t got;
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) EVP_DigestUpdate(ctx, buf, got);
    fclose(f);
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    EVP_DigestFinal_ex(ctx, md, &len);
    EVP_MD_CTX_free(ctx);
    for (unsigned int i = 0; i < len && i < 32; i++) snprintf(out + 2 * i, 3, "%02x", md[i]);
    out[64] = '\0';
    return 0;
}

static int64_t mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

/* -------------------------------------------------------------------------------------------- */
/* The run. */

static char *g_path;      /* FILE, as given */
static char *g_tmp_path;  /* FILE.tmp.<pid>, beside it, renamed over it at the end */
static int g_record_args;
static long g_max_entries = RECEIPT_DEFAULT_MAX_ENTRIES;
static const char *g_mode = "run";
static char *g_entry;
static int64_t g_start_mono;
static struct timespec g_start_wall;
static char g_cwd[PATH_MAX];
static char g_binary[PATH_MAX];
static char g_binary_sha[65];
static int g_args_count;
static char **g_args;
static char g_args_sha[65];

typedef struct {
    char *path;
    char sha[65];
    size_t bytes;
} Source;
static Source *g_sources;
static int g_n_sources, g_cap_sources;

/* **Every crossing, one entry per key.** The key is capability, operation, target, refused, and
 * for a process its argv hash. Entries are never freed or moved (the table holds pointers), so a
 * counted native keeps a pointer to its own and adds to it without the lock. */
typedef struct {
    int cap;
    const char *operation;
    char *target;
    int refused;
    int overflow;
    char argv_sha[65]; /* a process start: its whole argv, hashed */
    int argv_count;
    char **argv;       /* the same, kept only under --receipt-args */
    int64_t count;     /* atomic */
    int64_t first_ns;
    int64_t last_ns;   /* atomic */
    char *key;
    uint64_t hash;
} Entry;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static Entry **g_slots; /* open addressing, a power of two */
static size_t g_n_slots;
static Entry **g_order; /* insertion order, for a receipt that reads in the order things happened */
static size_t g_n_entries, g_cap_order;
static long g_overflowed;
static int g_used_process;

/* Values the program read or set in the environment: never written, only scrubbed out. */
typedef struct {
    char *name;
    char *value;
} Scrub;
static Scrub g_scrub[SCRUB_MAX];
static int g_n_scrub;

/* How it ended. */
enum { END_NONE, END_RETURNED, END_EXIT, END_ERROR, END_SIGNAL };
static int g_end_kind = END_NONE;
static char *g_end_phase, *g_end_file, *g_end_message;
static int g_end_line, g_end_col, g_end_signal, g_exit_code;
static int g_written;

/* -------------------------------------------------------------------------------------------- */
/* The table. */

static uint64_t fnv1a(const char *s, size_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) {
        h ^= (unsigned char)s[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static void table_grow(void) {
    size_t n = g_n_slots == 0 ? 256 : g_n_slots * 2;
    Entry **slots = ziman_xcalloc(n, sizeof(Entry *));
    for (size_t i = 0; i < g_n_slots; i++) {
        Entry *e = g_slots[i];
        if (e == NULL) continue;
        size_t j = (size_t)e->hash & (n - 1);
        while (slots[j] != NULL) j = (j + 1) & (n - 1);
        slots[j] = e;
    }
    g_slots = slots;
    g_n_slots = n;
}

static void stamp(Entry *e, int64_t now) {
    __atomic_add_fetch(&e->count, 1, __ATOMIC_RELAXED);
    int64_t last = __atomic_load_n(&e->last_ns, __ATOMIC_RELAXED);
    while (now > last && !__atomic_compare_exchange_n(&e->last_ns, &last, now, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
    }
}

/* The entry for this key, made if new. Under g_mu. NULL after the receipt is written: a thread
 * still running while the process exits adds nothing to a file that is already closed. */
static Entry *find_or_add(int cap, const char *operation, const char *target, int refused, const char *argv_sha, int64_t now) {
    if (g_written) return NULL;
    char keybuf[512];
    int n = snprintf(keybuf, sizeof keybuf, "%d\x1f%s\x1f%d\x1f%s\x1f%s", cap, operation, refused, argv_sha != NULL ? argv_sha : "", target);
    char *key = keybuf;
    if (n >= (int)sizeof keybuf) {
        key = ziman_xmalloc((size_t)n + 1);
        snprintf(key, (size_t)n + 1, "%d\x1f%s\x1f%d\x1f%s\x1f%s", cap, operation, refused, argv_sha != NULL ? argv_sha : "", target);
    }
    uint64_t h = fnv1a(key, (size_t)n);
    if (g_n_slots == 0) table_grow();
    size_t j = (size_t)h & (g_n_slots - 1);
    for (Entry *e; (e = g_slots[j]) != NULL; j = (j + 1) & (g_n_slots - 1)) {
        if (e->hash == h && strcmp(e->key, key) == 0) return e;
    }
    /* **Bounded.** Past the limit a new target is not given an entry of its own: it is counted
     * in its capability's and operation's overflow entry, whose target is "*". */
    int overflow = 0;
    if ((long)g_n_entries >= g_max_entries && strcmp(target, "*") != 0) {
        g_overflowed++;
        Entry *o = find_or_add(cap, operation, "*", refused, NULL, now);
        if (o != NULL) o->overflow = 1;
        return o;
    }
    if (strcmp(target, "*") == 0 && (long)g_n_entries >= g_max_entries) overflow = 1;
    Entry *e = ziman_xcalloc(1, sizeof(Entry));
    e->cap = cap;
    e->operation = operation; /* always a literal */
    e->target = ziman_xstrdup(target);
    e->refused = refused;
    e->overflow = overflow;
    if (argv_sha != NULL) memcpy(e->argv_sha, argv_sha, 65);
    e->first_ns = now;
    e->last_ns = now;
    e->key = key == keybuf ? ziman_xstrdup(keybuf) : key;
    e->hash = h;
    if ((g_n_entries + 1) * 2 > g_n_slots) {
        table_grow();
        j = (size_t)h & (g_n_slots - 1);
        while (g_slots[j] != NULL) j = (j + 1) & (g_n_slots - 1);
    }
    g_slots[j] = e;
    if (g_n_entries == g_cap_order) {
        g_cap_order = g_cap_order == 0 ? 256 : g_cap_order * 2;
        g_order = ziman_xrealloc(g_order, g_cap_order * sizeof(Entry *));
    }
    g_order[g_n_entries++] = e;
    return e;
}

static int64_t g_dummy_count;

void receipt_note(int cap, const char *operation, const char *target, int refused) {
    if (!receipt_on) return;
    int64_t now = mono_ns();
    pthread_mutex_lock(&g_mu);
    Entry *e = find_or_add(cap, operation, target, refused, NULL, now);
    if (e != NULL) stamp(e, now);
    if (cap == CAP_PROCESS && !refused) g_used_process = 1;
    pthread_mutex_unlock(&g_mu);
}

int receipt_counted_classes(void) { return CAP_CLOCK | CAP_RANDOM | CAP_SYSINFO | CAP_UI; }

/* As a program would write it: `clock.now_raw`, not the registry's `clock::now_raw`. */
static void shown_name(const char *symbol, char *out, size_t size) {
    size_t j = 0;
    for (size_t i = 0; symbol[i] != '\0' && j + 1 < size; i++) {
        if (symbol[i] == ':' && symbol[i + 1] == ':') {
            out[j++] = '.';
            i++;
        } else {
            out[j++] = symbol[i];
        }
    }
    out[j] = '\0';
}

void *receipt_native_slot(const char *native_symbol, int caps) {
    int counted = caps & receipt_counted_classes();
    if (!receipt_on || counted == 0) return NULL;
    char shown[256];
    shown_name(native_symbol, shown, sizeof shown);
    int bit = counted & -counted;
    pthread_mutex_lock(&g_mu);
    Entry *e = find_or_add(bit, "call", shown, 0, NULL, mono_ns());
    pthread_mutex_unlock(&g_mu);
    /* After the receipt is written there is nothing to add to; a slot that is never NULL keeps
     * call_function's test simple, so it points at a counter nobody reads. */
    return e != NULL ? (void *)e : (void *)&g_dummy_count;
}

void receipt_count(void *slot) {
    if (slot == (void *)&g_dummy_count) return;
    stamp((Entry *)slot, mono_ns());
}

void receipt_note_process(const char *program, char **argv, int argc) {
    if (!receipt_on) return;
    char sha[65];
    sha256_strings_hex(argv, argc, sha);
    int64_t now = mono_ns();
    pthread_mutex_lock(&g_mu);
    Entry *e = find_or_add(CAP_PROCESS, "start", program, 0, sha, now);
    if (e != NULL) {
        if (e->argv_count == 0 && !e->overflow) {
            e->argv_count = argc;
            if (g_record_args) {
                e->argv = ziman_xcalloc((size_t)argc + 1, sizeof(char *));
                for (int i = 0; i < argc; i++) e->argv[i] = ziman_xstrdup(argv[i]);
            }
        }
        stamp(e, now);
    }
    g_used_process = 1;
    pthread_mutex_unlock(&g_mu);
}

void receipt_note_env(const char *operation, const char *name, const char *value) {
    if (!receipt_on) return;
    receipt_note(CAP_ENV, operation, name, 0);
    if (value == NULL || strlen(value) < SCRUB_MIN) return;
    pthread_mutex_lock(&g_mu);
    int seen = 0;
    for (int i = 0; i < g_n_scrub && !seen; i++) seen = strcmp(g_scrub[i].value, value) == 0;
    if (!seen && g_n_scrub < SCRUB_MAX) {
        g_scrub[g_n_scrub].name = ziman_xstrdup(name);
        g_scrub[g_n_scrub].value = ziman_xstrdup(value);
        g_n_scrub++;
    }
    pthread_mutex_unlock(&g_mu);
}

/* -------------------------------------------------------------------------------------------- */
/* Before the run. */

void receipt_set_mode(const char *mode) { g_mode = mode; }

void receipt_set_entry(const char *path) {
    if (!receipt_on) return;
    char resolved[PATH_MAX];
    g_entry = ziman_xstrdup(realpath(path, resolved) != NULL ? resolved : path);
}

void receipt_set_program_args(int count, char **args) {
    if (!receipt_on) return;
    g_args_count = count;
    g_args = args;
    sha256_strings_hex(args, count, g_args_sha);
}

void receipt_source(const char *path, const char *text) {
    if (!receipt_on) return;
    char resolved[PATH_MAX];
    const char *shown = realpath(path, resolved) != NULL ? resolved : path;
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < g_n_sources; i++) {
        if (strcmp(g_sources[i].path, shown) == 0) {
            pthread_mutex_unlock(&g_mu);
            return;
        }
    }
    if (g_n_sources == g_cap_sources) {
        g_cap_sources = g_cap_sources == 0 ? 16 : g_cap_sources * 2;
        g_sources = ziman_xrealloc(g_sources, (size_t)g_cap_sources * sizeof(Source));
    }
    Source *s = &g_sources[g_n_sources++];
    s->path = ziman_xstrdup(shown);
    s->bytes = strlen(text);
    sha256_hex(text, s->bytes, s->sha);
    pthread_mutex_unlock(&g_mu);
}

/* -------------------------------------------------------------------------------------------- */
/* How it ended. */

void receipt_note_error(const char *phase, const char *file, int line, int col, const char *message) {
    if (!receipt_on) return;
    pthread_mutex_lock(&g_mu);
    if (g_end_kind == END_NONE) {
        g_end_kind = END_ERROR;
        g_end_phase = ziman_xstrdup(phase);
        g_end_file = file != NULL ? ziman_xstrdup(file) : NULL;
        g_end_line = line;
        g_end_col = col;
        g_end_message = ziman_xstrdup(message);
    }
    pthread_mutex_unlock(&g_mu);
}

void receipt_note_returned(void) {
    if (!receipt_on) return;
    pthread_mutex_lock(&g_mu);
    if (g_end_kind == END_NONE) g_end_kind = END_RETURNED;
    pthread_mutex_unlock(&g_mu);
}

void receipt_note_exit_call(int code) {
    if (!receipt_on) return;
    pthread_mutex_lock(&g_mu);
    if (g_end_kind == END_NONE) {
        g_end_kind = END_EXIT;
        g_exit_code = code;
    }
    pthread_mutex_unlock(&g_mu);
}

/* -------------------------------------------------------------------------------------------- */
/* Writing it. Nothing here allocates: it runs at exit, and on the signal path in a thread of its
 * own while the program's threads may still be running. */

/* **Scrubbing.** A string the program controls -- a target, an argv, an error message -- is
 * written with every environment value the program read or set (SCRUB_MIN characters or longer)
 * replaced by `$NAME`. The env entries themselves only ever held names; this is what keeps a value
 * from arriving by another road, such as a token passed to `curl` or a file named after it. */
static const Scrub *scrub_at(const char *s) {
    for (int k = 0; k < g_n_scrub; k++) {
        size_t n = strlen(g_scrub[k].value);
        if (strncmp(s, g_scrub[k].value, n) == 0) return &g_scrub[k];
    }
    return NULL;
}

static void put_escaped_byte(FILE *f, unsigned char c) {
    switch (c) {
    case '"': fputs("\\\"", f); break;
    case '\\': fputs("\\\\", f); break;
    case '\n': fputs("\\n", f); break;
    case '\r': fputs("\\r", f); break;
    case '\t': fputs("\\t", f); break;
    default:
        if (c < 0x20) fprintf(f, "\\u%04x", c);
        else fputc(c, f);
    }
}

/* The length of the valid UTF-8 sequence at `s`, or 0. */
static int utf8_len(const unsigned char *s) {
    if (s[0] < 0x80) return 1;
    int n = (s[0] & 0xE0) == 0xC0 ? 2 : (s[0] & 0xF0) == 0xE0 ? 3 : (s[0] & 0xF8) == 0xF0 ? 4 : 0;
    if (n == 0 || (n == 2 && s[0] < 0xC2)) return 0;
    for (int i = 1; i < n; i++) {
        if ((s[i] & 0xC0) != 0x80) return 0;
    }
    return n;
}

static void put_string(FILE *f, const char *s, int scrub) {
    fputc('"', f);
    const unsigned char *p = (const unsigned char *)s;
    while (*p != '\0') {
        if (scrub) {
            const Scrub *sc = scrub_at((const char *)p);
            if (sc != NULL) {
                fputc('$', f);
                for (const char *q = sc->name; *q != '\0'; q++) put_escaped_byte(f, (unsigned char)*q);
                p += strlen(sc->value);
                continue;
            }
        }
        int n = utf8_len(p);
        if (n == 0) {
            /* JSON is text: a byte that is not UTF-8 (a path can hold one) is written as U+FFFD. */
            fputs("\\ufffd", f);
            p++;
        } else if (n == 1) {
            put_escaped_byte(f, *p++);
        } else {
            fwrite(p, 1, (size_t)n, f);
            p += n;
        }
    }
    fputc('"', f);
}

static void put_time(FILE *f, struct timespec ts) {
    struct tm tm;
    gmtime_r(&ts.tv_sec, &tm);
    char buf[64];
    strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%S", &tm);
    fprintf(f, "\"%s.%03ldZ\"", buf, ts.tv_nsec / 1000000);
}

static const char *signal_name(int sig) {
    switch (sig) {
    case SIGINT: return "SIGINT";
    case SIGTERM: return "SIGTERM";
    case SIGHUP: return "SIGHUP";
    default: return "signal";
    }
}

static void put_roots(FILE *f, int write) {
    fputc('[', f);
    for (int i = 0; i < capability_root_count(write); i++) {
        if (i > 0) fputs(", ", f);
        put_string(f, capability_root_at(write, i), 0);
    }
    fputc(']', f);
}

static void render(FILE *f, int status, int64_t end_mono) {
    struct timespec end_wall;
    clock_gettime(CLOCK_REALTIME, &end_wall);
    fprintf(f, "{\n  \"receiptVersion\": %d,\n", RECEIPT_FORMAT_VERSION);
    fputs("  \"ziman\": {\"version\": ", f);
    put_string(f, ZIMAN_VERSION, 0);
    fputs(", \"binary\": ", f);
    put_string(f, g_binary, 0);
    fputs(", \"binarySha256\": ", f);
    put_string(f, g_binary_sha, 0);
    fputs(", \"library\": \"bundled in the binary, so binarySha256 covers it\"},\n", f);
    fputs("  \"mode\": ", f);
    put_string(f, g_mode, 0);
    fputs(",\n  \"startedAt\": ", f);
    put_time(f, g_start_wall);
    fputs(",\n  \"endedAt\": ", f);
    put_time(f, end_wall);
    fprintf(f, ",\n  \"durationMs\": %lld,\n", (long long)((end_mono - g_start_mono) / 1000000));
    fputs("  \"workingDirectory\": ", f);
    put_string(f, g_cwd, 0);
    fprintf(f, ",\n  \"exitStatus\": %d,\n", status);

    fputs("  \"ending\": {\"kind\": ", f);
    switch (g_end_kind) {
    case END_RETURNED: fputs("\"returned\"", f); break;
    case END_ERROR:
        fputs("\"error\", \"phase\": ", f);
        put_string(f, g_end_phase, 0);
        if (g_end_file != NULL) {
            fputs(", \"file\": ", f);
            put_string(f, g_end_file, 0);
        }
        fprintf(f, ", \"line\": %d, \"col\": %d, \"message\": ", g_end_line, g_end_col);
        put_string(f, g_end_message, 1);
        break;
    case END_SIGNAL:
        fputs("\"signal\", \"signal\": ", f);
        put_string(f, signal_name(g_end_signal), 0);
        break;
    default: fputs("\"exit\"", f); break;
    }
    fputs("},\n", f);

    fputs("  \"policy\": {\"deny\": [", f);
    /* What is refused outright: --deny less any class an --allow-* flag turned into roots. */
    int denied = capability_refused() & CAP_ALL, first = 1;
    for (int c = 0; c < capability_class_count(); c++) {
        if (!(denied & capability_class_bit(c))) continue;
        fprintf(f, "%s\"%s\"", first ? "" : ", ", capability_class_name(c));
        first = 0;
    }
    fputs("], \"allowWrite\": ", f);
    put_roots(f, 1);
    fputs(", \"allowRead\": ", f);
    put_roots(f, 0);
    fputs("},\n", f);

    fputs("  \"program\": {\"entry\": ", f);
    if (g_entry != NULL) put_string(f, g_entry, 0);
    else fputs("null", f);
    fprintf(f, ", \"args\": {\"count\": %d, \"sha256\": \"%s\"", g_args_count, g_args_sha);
    if (g_record_args) {
        fputs(", \"values\": [", f);
        for (int i = 0; i < g_args_count; i++) {
            if (i > 0) fputs(", ", f);
            put_string(f, g_args[i], 1);
        }
        fputc(']', f);
    }
    fputs("}},\n", f);

    fputs("  \"sources\": [", f);
    for (int i = 0; i < g_n_sources; i++) {
        fputs(i == 0 ? "\n    {\"path\": " : ",\n    {\"path\": ", f);
        put_string(f, g_sources[i].path, 0);
        fprintf(f, ", \"bytes\": %zu, \"sha256\": \"%s\"}", g_sources[i].bytes, g_sources[i].sha);
    }
    fputs(g_n_sources > 0 ? "\n  ],\n" : "],\n", f);

    fputs("  \"crossings\": [", f);
    for (size_t i = 0; i < g_n_entries; i++) {
        Entry *e = g_order[i];
        fputs(i == 0 ? "\n    {\"capability\": " : ",\n    {\"capability\": ", f);
        put_string(f, capability_name_of_bit(e->cap), 0);
        fputs(", \"operation\": ", f);
        put_string(f, e->operation, 0);
        fputs(", \"target\": ", f);
        put_string(f, e->target, 1);
        fprintf(f, ", \"count\": %lld, \"firstMs\": %lld, \"lastMs\": %lld",
                (long long)__atomic_load_n(&e->count, __ATOMIC_RELAXED), (long long)((e->first_ns - g_start_mono) / 1000000),
                (long long)((__atomic_load_n(&e->last_ns, __ATOMIC_RELAXED) - g_start_mono) / 1000000));
        if (e->refused) fputs(", \"refused\": true", f);
        if (e->overflow) fputs(", \"overflow\": true", f);
        if (e->argv_sha[0] != '\0') {
            fprintf(f, ", \"argvCount\": %d, \"argvSha256\": \"%s\"", e->argv_count, e->argv_sha);
            if (e->argv != NULL) {
                fputs(", \"argv\": [", f);
                for (int k = 0; k < e->argv_count; k++) {
                    if (k > 0) fputs(", ", f);
                    put_string(f, e->argv[k], 1);
                }
                fputc(']', f);
            }
        }
        fputc('}', f);
    }
    fputs(g_n_entries > 0 ? "\n  ]" : "]", f);
    if (g_overflowed > 0) fprintf(f, ",\n  \"overflowed\": %ld", g_overflowed);
    if (g_used_process) fputs(",\n  \"childrenUnrecorded\": true", f);
    fputs("\n}\n", f);
}

/* Writes the receipt once, whichever way the run ends first. */
static void finish(int status) {
    pthread_mutex_lock(&g_mu);
    if (g_written) {
        pthread_mutex_unlock(&g_mu);
        return;
    }
    int64_t end = mono_ns();
    FILE *f = fopen(g_tmp_path, "w");
    if (f == NULL) {
        fprintf(stderr, "ziman: cannot write the receipt %s: %s\n", g_tmp_path, strerror(errno));
    } else {
        render(f, status, end);
        int bad = fflush(f) != 0 || fsync(fileno(f)) != 0;
        bad |= fclose(f) != 0;
        if (bad || rename(g_tmp_path, g_path) != 0) {
            fprintf(stderr, "ziman: cannot write the receipt %s: %s\n", g_path, strerror(errno));
            unlink(g_tmp_path);
        }
    }
    g_written = 1;
    pthread_mutex_unlock(&g_mu);
}

#if RECEIPT_ON_EXIT
/* **The status from the C library**, so every `exit` is covered, annotated or not. */
static void on_exit_hook(int status, void *arg) {
    (void)arg;
    finish(status);
}
#else
/* Without on_exit, the status is what the code at the exit said it would be; see the top. */
static void at_exit_hook(void) {
    finish(g_end_kind == END_RETURNED ? 0 : g_end_kind == END_EXIT ? g_exit_code : 1);
}
#endif

/* -------------------------------------------------------------------------------------------- */
/* **SIGINT, SIGTERM, SIGHUP.** The handler only writes the signal's number to a pipe; a thread of
 * the receipt's own, waiting on the other end, writes the receipt and then lets the signal do what
 * it would have done. Writing from the handler itself would mean taking the table's lock from
 * inside whatever the interrupted thread was doing -- including holding that lock.
 *
 * A program that calls `os.install_shutdown_handler()` replaces this handler with its own, as it
 * always did: the signal becomes a request it answers, and the receipt is written when it exits. */

static int g_sig_pipe[2] = {-1, -1};

static void on_signal(int sig) {
    int saved = errno;
    unsigned char b = (unsigned char)sig;
    ssize_t r = write(g_sig_pipe[1], &b, 1);
    (void)r;
    errno = saved;
}

static void *signal_watcher(void *arg) {
    (void)arg;
    unsigned char b = 0;
    for (;;) {
        ssize_t n = read(g_sig_pipe[0], &b, 1);
        if (n == 1) break;
        if (n < 0 && errno == EINTR) continue;
        return NULL;
    }
    int sig = b;
    pthread_mutex_lock(&g_mu);
    g_end_kind = END_SIGNAL;
    g_end_signal = sig;
    pthread_mutex_unlock(&g_mu);
    finish(128 + sig);
    signal(sig, SIG_DFL);
    kill(getpid(), sig);
    /* Not reached unless the signal is blocked everywhere; the shell convention, then. */
    _exit(128 + sig);
}

/* -------------------------------------------------------------------------------------------- */

int receipt_begin(const char *path, int record_args, long max_entries, char *err, size_t err_size) {
    /* The directory must exist and be writable now, not at the end: a receipt that could not be
     * written is found out before the program runs, not after it has done its work. */
    const char *slash = strrchr(path, '/');
    char dir[PATH_MAX];
    if (slash == NULL) snprintf(dir, sizeof dir, ".");
    else if (slash == path) snprintf(dir, sizeof dir, "/");
    else snprintf(dir, sizeof dir, "%.*s", (int)(slash - path), path);
    struct stat st;
    if (path[0] == '\0' || stat(dir, &st) != 0 || !S_ISDIR(st.st_mode) || access(dir, W_OK) != 0) {
        snprintf(err, err_size, "--receipt %s: its directory %s does not exist or cannot be written", path, dir);
        return -1;
    }
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        snprintf(err, err_size, "--receipt %s: is a directory", path);
        return -1;
    }
    g_path = ziman_xstrdup(path);
    size_t n = strlen(path) + 32;
    g_tmp_path = ziman_xmalloc(n);
    snprintf(g_tmp_path, n, "%s.tmp.%d", path, (int)getpid());
    g_record_args = record_args;
    if (max_entries > 0) g_max_entries = max_entries;
    g_start_mono = mono_ns();
    clock_gettime(CLOCK_REALTIME, &g_start_wall);
    if (getcwd(g_cwd, sizeof g_cwd) == NULL) snprintf(g_cwd, sizeof g_cwd, "?");
    sha256_strings_hex(NULL, 0, g_args_sha);

    /* **The binary, hashed whole**: the bundled library is compiled into it, so this one hash
     * covers every `use` the program made of lib/ -- each module is not hashed again. */
    g_binary[0] = '\0';
    g_binary_sha[0] = '\0';
#ifdef __APPLE__
    char found[PATH_MAX];
    uint32_t size = sizeof found;
    if (_NSGetExecutablePath(found, &size) == 0 && realpath(found, g_binary) != NULL) {
        if (sha256_file_hex(g_binary, g_binary_sha) != 0) g_binary_sha[0] = '\0';
    }
#else
    /* Hashed through /proc/self/exe rather than the name it links to, so a binary replaced on disk
     * after this one started is not the one hashed. */
    ssize_t len = readlink("/proc/self/exe", g_binary, sizeof g_binary - 1);
    if (len > 0) {
        g_binary[len] = '\0';
        if (sha256_file_hex("/proc/self/exe", g_binary_sha) != 0) g_binary_sha[0] = '\0';
    }
#endif

    receipt_on = 1;
    ziman_set_fatal_hook(receipt_note_error);
#if RECEIPT_ON_EXIT
    on_exit(on_exit_hook, NULL);
#else
    atexit(at_exit_hook);
#endif

    /* Close-on-exec, so a child the program starts does not hold the pipe. `pipe` and `fcntl`
     * rather than `pipe2`, which macOS has not got; nothing else runs yet, so nothing can fork in
     * between. */
    if (pipe(g_sig_pipe) == 0) {
        fcntl(g_sig_pipe[0], F_SETFD, FD_CLOEXEC);
        fcntl(g_sig_pipe[1], F_SETFD, FD_CLOEXEC);
        pthread_t t;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&t, &attr, signal_watcher, NULL) == 0) {
            struct sigaction sa;
            memset(&sa, 0, sizeof sa);
            sa.sa_handler = on_signal;
            sigemptyset(&sa.sa_mask);
            sa.sa_flags = SA_RESTART;
            sigaction(SIGINT, &sa, NULL);
            sigaction(SIGTERM, &sa, NULL);
            sigaction(SIGHUP, &sa, NULL);
        }
        pthread_attr_destroy(&attr);
    }
    return 0;
}

#endif
