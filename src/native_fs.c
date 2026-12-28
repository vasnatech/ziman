/* POSIX with XSI rather than bare POSIX, for one function: `realpath` is an XSI interface, so bare
 * POSIX hides it on glibc, on musl (the wasm32 build) and on macOS alike, and only the default
 * Linux build -- which passes -D_GNU_SOURCE -- would have seen it. _XOPEN_SOURCE 700 is the one
 * spelling all three read the same way, and it implies POSIX.1-2008. */
#define _XOPEN_SOURCE 700
#include "native_fs.h"

#ifdef ZIMAN_GC
#include <gc.h>
#endif
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "capability.h"
#include "iter.h"
#include "native.h"
#include "utf8.h"
#include "value.h"
#include "xalloc.h"

/* Every failing filesystem call is an expected condition (missing file,
 * permissions, full disk), so each one returns a Result with the OS's own
 * message -- never a fatal ziman_error. */
static Type string_type(void) { return type_scalar(TY_STRING); }

/* The part of `errno` a caller can actually branch on, as the category prefix fs.zm splits off. The same
 * "category|message" convention native_net.c uses for NetError, and for the same reason: classifying here
 * keeps one errno switch in C while the enum itself stays declared in Ziman, so neither side has to build
 * the other's values. Everything not worth its own branch is `other`, which keeps the OS's message. */
static const char *errno_category(void) {
    switch (errno) {
        case ENOENT: return "notfound";
        case EACCES:
        case EPERM: return "denied";
        case EISDIR: return "isdir";
        case ENOTDIR: return "notdir";
        case EEXIST: return "exists";
        default: return "other";
    }
}

static Value fs_err(Type ok_type, const char *what, const char *path) {
    char msg[1024];
    snprintf(msg, sizeof(msg), "%s|%s '%s': %s", errno_category(), what, path, strerror(errno));
    return value_result(type_ref(type_result(ok_type, string_type())), result_obj_new(0, value_string(ziman_xstrdup(msg))));
}

static Value fs_ok_int(int64_t n) {
    return value_result(type_ref(type_result(type_scalar(TY_INT), string_type())), result_obj_new(1, value_int(n)));
}

/* The path a native uses: `v` itself, or under --allow-write/--allow-read the resolved path, after
 * refusing one outside the roots (src/capability.h). With no root in force this is `value_cstr(v)`
 * and nothing else, so a run without the flags is unchanged. */
static const char *fs_path(Value v, const char *op, int access, int line, int col) {
    return capability_fs_path(op, value_cstr(v), access, line, col);
}

static Value fs_ok_unit(void) {
    return value_result(type_ref(type_result(type_scalar(TY_UNIT), string_type())), result_obj_new(1, value_unit()));
}

static Value fs_write(Value *args, const char *path, const char *mode, const char *what) {
    FILE *f = fopen(path, mode);
    if (f == NULL) return fs_err(type_scalar(TY_INT), what, path);
    size_t n = fwrite(args[1].as.str.ptr, 1, args[1].as.str.len, f);
    int failed = n != args[1].as.str.len;
    if (fclose(f) != 0) failed = 1;
    if (failed) return fs_err(type_scalar(TY_INT), what, path);
    return fs_ok_int((int64_t)n);
}

static Value native_fs_write_text(Value *args, int argc, int line, int col) {
    (void)argc;
    return fs_write(args, fs_path(args[0], "fs.write_text", CAP_PATH_WRITE, line, col), "wb", "cannot write");
}

static Value native_fs_append_text(Value *args, int argc, int line, int col) {
    (void)argc;
    return fs_write(args, fs_path(args[0], "fs.append_text", CAP_PATH_WRITE, line, col), "ab", "cannot append to");
}

static Value native_fs_exists(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    struct stat st;
    return value_bool(stat(fs_path(args[0], "fs.exists", CAP_PATH_READ, line, col), &st) == 0);
}

static Value native_fs_is_dir(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    struct stat st;
    return value_bool(stat(fs_path(args[0], "fs.is_dir", CAP_PATH_READ, line, col), &st) == 0 && S_ISDIR(st.st_mode));
}

static Value native_fs_size(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = fs_path(args[0], "fs.size", CAP_PATH_READ, line, col);
    struct stat st;
    if (stat(path, &st) != 0) return fs_err(type_scalar(TY_INT), "cannot stat", path);
    return fs_ok_int((int64_t)st.st_size);
}

static Value native_fs_remove(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = fs_path(args[0], "fs.remove", CAP_PATH_WRITE | CAP_PATH_NOFOLLOW, line, col);
    if (remove(path) != 0) return fs_err(type_scalar(TY_UNIT), "cannot remove", path);
    return fs_ok_unit();
}

/* Recursive delete, the counterpart `make_dirs` had none of.
 *
 * **In C, and specifically for `lstat`.** The obvious Ziman implementation is `is_dir(p)` then
 * recurse over `list_dir(p)`, and it is wrong in a way that matters for a destructive operation:
 * `is_dir` calls `stat`, which *follows* symbolic links, so a link inside the tree pointing at a
 * directory outside it would be descended into and its contents deleted. `lstat` answers about
 * the link itself, so a link is unlinked and never followed -- the same care `walk` already
 * takes (and for the same reason, a cycle cannot loop).
 *
 * Depth-first, children before parents, because `rmdir` needs an empty directory. A failure stops
 * and reports the path that failed rather than carrying on: a partial delete the caller does not
 * know about is worse than a reported one, and there is no sensible "mostly deleted" answer.
 *
 * Missing is not an error -- `remove_all` of a path that is not there has already achieved what
 * it was asked for, which is what makes it usable as the idempotent cleanup the fixtures want. */
static int remove_tree(const char *path, const char **failed_at) {
    struct stat st;
    if (lstat(path, &st) != 0) {
        if (errno == ENOENT) return 0; /* already gone */
        *failed_at = path;
        return -1;
    }
    if (!S_ISDIR(st.st_mode)) {
        if (unlink(path) != 0) { *failed_at = path; return -1; }
        return 0;
    }
    DIR *d = opendir(path);
    if (d == NULL) { *failed_at = path; return -1; }
    struct dirent *e;
    int rc = 0;
    while (rc == 0 && (e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        size_t n = strlen(path) + 1 + strlen(e->d_name) + 1;
        char *child = ziman_xmalloc(n);
        snprintf(child, n, "%s/%s", path, e->d_name);
        const char *child_failed = NULL;
        rc = remove_tree(child, &child_failed);
        /* The failing path is reported by the top-level caller, which owns a stable buffer for
         * it; this frame's `child` is about to go, so only the fact of failure travels up. */
        (void)child_failed;
        free(child);
    }
    closedir(d);
    if (rc != 0) { *failed_at = path; return -1; }
    if (rmdir(path) != 0) { *failed_at = path; return -1; }
    return 0;
}

static Value native_fs_remove_all(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = fs_path(args[0], "fs.remove_all", CAP_PATH_WRITE | CAP_PATH_NOFOLLOW, line, col);
    const char *failed_at = NULL;
    errno = 0;
    if (remove_tree(path, &failed_at) != 0) {
        return fs_err(type_scalar(TY_UNIT), "cannot remove", failed_at != NULL ? failed_at : path);
    }
    return fs_ok_unit();
}

static Value native_fs_make_dir(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = fs_path(args[0], "fs.make_dir", CAP_PATH_WRITE, line, col);
    if (mkdir(path, 0777) != 0) return fs_err(type_scalar(TY_UNIT), "cannot create directory", path);
    return fs_ok_unit();
}

static Value native_fs_rename(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *from = fs_path(args[0], "fs.rename (from)", CAP_PATH_WRITE | CAP_PATH_NOFOLLOW, line, col);
    const char *to = fs_path(args[1], "fs.rename (to)", CAP_PATH_WRITE | CAP_PATH_NOFOLLOW, line, col);
    if (rename(from, to) != 0) return fs_err(type_scalar(TY_UNIT), "cannot rename", from);
    return fs_ok_unit();
}

/* Reads the whole file. A NUL byte can't live in a string, so a file that
 * has one is an error rather than a silently truncated string. */
static Value native_fs_read_text(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = fs_path(args[0], "fs.read_text", CAP_PATH_READ, line, col);
    Type str = string_type();
    FILE *f = fopen(path, "rb");
    if (f == NULL) return fs_err(str, "cannot read", path);
    size_t cap = 4096, n = 0;
    char *buf = zalloc_atomic(cap + 1);
    for (;;) {
        size_t got = fread(buf + n, 1, cap - n, f);
        n += got;
        if (n < cap) break;
        cap *= 2;
        char *bigger = zalloc_atomic(cap + 1);
        memcpy(bigger, buf, n);
        buf = bigger;
    }
    int failed = ferror(f);
    fclose(f);
    if (failed) return fs_err(str, "cannot read", path);
    buf[n] = '\0';
    if (strlen(buf) != n) {
        char msg[1024];
        snprintf(msg, sizeof(msg), "cannot read '%s': file contains a NUL byte", path);
        return value_result(type_ref(type_result(str, str)), result_obj_new(0, value_string(ziman_xstrdup(msg))));
    }
    /* **The bytes have to be text before this answers Ok.** A string whose bytes are not UTF-8 is
     * one that `chars` raises on, so returning one here moved the failure to whoever first read a
     * character -- which for a Latin-1 log or a Java .properties file (ISO-8859-1 by
     * specification) is a long way from `read_text`. The NUL check above was the same problem
     * found one byte at a time. Costs one pass over a buffer that `strlen` has just walked. */
    size_t bad = 0;
    if (!ziman_utf8_valid((const uint8_t *)buf, n, &bad)) {
        char msg[1024];
        snprintf(msg, sizeof(msg),
                 "cannot read '%s': the file is not valid UTF-8 (invalid sequence at byte %zu) -- "
                 "fs.read_text_in reads a file in a named charset",
                 path, bad);
        return value_result(type_ref(type_result(str, str)), result_obj_new(0, value_string(ziman_xstrdup(msg))));
    }
    return value_result(type_ref(type_result(str, str)), result_obj_new(1, value_string(buf)));
}

static int compare_names(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* Names only (no "." / ".."), sorted so the result doesn't depend on the
 * directory's on-disk order. */
static Value native_fs_list_dir(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = fs_path(args[0], "fs.list_dir", CAP_PATH_READ, line, col);
    Type list_type = type_array(string_type());
    DIR *d = opendir(path);
    if (d == NULL) return fs_err(list_type, "cannot list", path);
    int cap = 16, n = 0;
    char **names = ziman_xmalloc((size_t)cap * sizeof(char *));
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        if (n == cap) {
            cap *= 2;
            names = ziman_xrealloc(names, (size_t)cap * sizeof(char *));
        }
        names[n++] = ziman_xstrdup(e->d_name);
    }
    closedir(d);
    qsort(names, (size_t)n, sizeof(char *), compare_names);
    Value *items = ziman_xmalloc((size_t)(n > 0 ? n : 1) * sizeof(Value));
    for (int i = 0; i < n; i++) items[i] = value_string(names[i]);
    free(names);
    Value arr = value_array(type_ref(list_type), array_obj_new(items, n));
    return value_result(type_ref(type_result(list_type, string_type())), result_obj_new(1, arr));
}

/* ---- bytes, directories, copying, atomic writes -------------------------------------- */
static Value fs_ok_bytes(uint8_t *buf, size_t n) {
    Type bt = type_array(type_scalar(TY_BYTE));
    return value_result(type_ref(type_result(bt, string_type())), result_obj_new(1, value_byte_array(buf, n)));
}

static Value native_fs_read_bytes(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = fs_path(args[0], "fs.read_bytes", CAP_PATH_READ, line, col);
    Type bt = type_array(type_scalar(TY_BYTE));
    FILE *f = fopen(path, "rb");
    if (f == NULL) return fs_err(bt, "cannot read", path);
    size_t cap = 4096, n = 0;
    uint8_t *buf = ziman_xmalloc(cap);
    for (;;) {
        size_t got = fread(buf + n, 1, cap - n, f);
        n += got;
        if (n < cap) break;
        cap *= 2;
        buf = ziman_xrealloc(buf, cap);
    }
    int failed = ferror(f);
    fclose(f);
    if (failed) { free(buf); return fs_err(bt, "cannot read", path); }
    Value v = fs_ok_bytes(buf, n);
    free(buf);
    return v;
}

static Value fs_write_bytes(Value *args, const char *path, const char *mode, const char *what) {
    int n = 0;
    uint8_t *data = array_copy_bytes(args[1].as.arr, &n);
    FILE *f = fopen(path, mode);
    if (f == NULL) { free(data); return fs_err(type_scalar(TY_INT), what, path); }
    size_t wrote = n > 0 ? fwrite(data, 1, (size_t)n, f) : 0;
    int failed = wrote != (size_t)n;
    if (fclose(f) != 0) failed = 1;
    free(data);
    if (failed) return fs_err(type_scalar(TY_INT), what, path);
    return fs_ok_int((int64_t)n);
}

static Value native_fs_write_bytes(Value *args, int argc, int line, int col) {
    (void)argc;
    return fs_write_bytes(args, fs_path(args[0], "fs.write_bytes", CAP_PATH_WRITE, line, col), "wb", "cannot write");
}

static Value native_fs_append_bytes(Value *args, int argc, int line, int col) {
    (void)argc;
    return fs_write_bytes(args, fs_path(args[0], "fs.append_bytes", CAP_PATH_WRITE, line, col), "ab", "cannot append to");
}

/* Writes to a temporary file in the same directory, then renames it over `path`, so a reader
 * (or a crash) sees the old contents or the new, never half of the new. */
static Value native_fs_write_text_atomic(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = fs_path(args[0], "fs.write_text_atomic", CAP_PATH_WRITE, line, col);
    char tmp[4096];
    snprintf(tmp, sizeof tmp, "%s.tmp%d", path, (int)getpid());
    FILE *f = fopen(tmp, "wb");
    if (f == NULL) return fs_err(type_scalar(TY_INT), "cannot write", path);
    size_t n = fwrite(args[1].as.str.ptr, 1, args[1].as.str.len, f);
    int failed = n != args[1].as.str.len;
    if (fflush(f) != 0 || fsync(fileno(f)) != 0) failed = 1;
    if (fclose(f) != 0) failed = 1;
    if (failed || rename(tmp, path) != 0) {
        int saved = errno;
        remove(tmp);
        errno = saved;
        return fs_err(type_scalar(TY_INT), "cannot write", path);
    }
    return fs_ok_int((int64_t)n);
}

/* Like the atomic write above, except the file only its owner can read.
 *
 * **Created private rather than made private**, which is the whole point: writing the file and
 * then changing its mode leaves it world-readable in between, and that window is exactly when
 * something reading every new file under a home directory would find a token. `open` with the mode
 * in the call has no such window.
 *
 * `O_EXCL` on the temporary name is what refuses a symlink somebody else planted there. The name
 * carries this process's pid, so an existing one is this program's own leftover from a crash at
 * precisely this point: removed once and retried once, and a second failure is reported.
 *
 * The rename carries the mode with it, so the file at `path` is 0600 whether or not it existed. */
static Value native_fs_write_text_private(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = fs_path(args[0], "fs.write_text_private", CAP_PATH_WRITE, line, col);
    char tmp[4096];
    snprintf(tmp, sizeof tmp, "%s.tmp%d", path, (int)getpid());
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR);
    if (fd < 0 && errno == EEXIST) {
        remove(tmp);
        fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR);
    }
    if (fd < 0) return fs_err(type_scalar(TY_INT), "cannot write", path);
    size_t len = args[1].as.str.len;
    size_t done = 0;
    int failed = 0;
    while (done < len) {
        ssize_t put = write(fd, args[1].as.str.ptr + done, len - done);
        if (put < 0) {
            if (errno == EINTR) continue;
            failed = 1;
            break;
        }
        done += (size_t)put;
    }
    if (!failed && fsync(fd) != 0) failed = 1;
    if (close(fd) != 0) failed = 1;
    if (failed || rename(tmp, path) != 0) {
        int saved = errno;
        remove(tmp);
        errno = saved;
        return fs_err(type_scalar(TY_INT), "cannot write", path);
    }
    return fs_ok_int((int64_t)done);
}

static Value native_fs_is_file(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    struct stat st;
    return value_bool(stat(fs_path(args[0], "fs.is_file", CAP_PATH_READ, line, col), &st) == 0 && S_ISREG(st.st_mode));
}

/* fs.is_symlink(path): `lstat`, which answers about the link itself where `stat` -- and so
 * `exists`, `is_dir` and `is_file` -- answers about what it points at. A dangling link is a link. */
static Value native_fs_is_symlink(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    struct stat st;
    return value_bool(lstat(fs_path(args[0], "fs.is_symlink", CAP_PATH_READ | CAP_PATH_NOFOLLOW, line, col), &st) == 0 &&
                      S_ISLNK(st.st_mode));
}

static Value fs_ok_string(const char *text, size_t n) {
    char *copy = zalloc_atomic(n + 1);
    memcpy(copy, text, n);
    copy[n] = '\0';
    return value_result(type_ref(type_result(string_type(), string_type())), result_obj_new(1, value_string(copy)));
}

/* fs.read_link(path): the target a symbolic link holds, exactly as written -- relative or absolute,
 * and whether or not anything is there.
 *
 * **`readlink` does not say how long the target is and does not terminate what it writes**, so the
 * buffer grows until an answer comes back shorter than the room it was given: a result that fills
 * the buffer may have been cut off, and is not to be trusted. `PATH_MAX` is not the bound, because
 * a link's target is not a path the kernel has resolved and nothing stops one being longer. */
static Value native_fs_read_link(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = fs_path(args[0], "fs.read_link", CAP_PATH_READ | CAP_PATH_NOFOLLOW, line, col);
    size_t cap = 256;
    for (;;) {
        char *buf = zalloc_atomic(cap);
        ssize_t n = readlink(path, buf, cap);
        if (n < 0) return fs_err(string_type(), "cannot read the link", path);
        if ((size_t)n < cap) return fs_ok_string(buf, (size_t)n);
        if (cap > ((size_t)1 << 24)) {
            errno = ENAMETOOLONG;
            return fs_err(string_type(), "cannot read the link", path);
        }
        cap *= 2;
    }
}

/* fs.make_symlink(target, link): a new symbolic link at `link` holding `target`, which is stored as
 * given and need not exist. */
static Value native_fs_make_symlink(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *link = fs_path(args[1], "fs.make_symlink", CAP_PATH_WRITE | CAP_PATH_NOFOLLOW, line, col);
    capability_check_symlink_target(value_cstr(args[0]), link, line, col);
    if (symlink(value_cstr(args[0]), link) != 0) return fs_err(type_scalar(TY_UNIT), "cannot create the link", link);
    return fs_ok_unit();
}

/* fs.real_path(path): absolute, with every `.`, `..` and symbolic link resolved -- POSIX `realpath`.
 *
 * **Into a buffer of our own rather than `realpath(path, NULL)`**, whose answer comes from libc's
 * `malloc`: tools/check_libc_free.py says why a block the collector did not hand out must not be
 * released through the redirected `free`. `PATH_MAX` is the bound POSIX gives this call. */
#ifndef PATH_MAX
#define PATH_MAX 4096
#endif
static Value native_fs_real_path(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = fs_path(args[0], "fs.real_path", CAP_PATH_READ, line, col);
    char *buf = zalloc_atomic(PATH_MAX + 1);
    if (realpath(path, buf) == NULL) return fs_err(string_type(), "cannot resolve", path);
    return fs_ok_string(buf, strlen(buf));
}

/* mkdir -p: creates every missing directory on the path; Ok(unit) if it already exists as a directory. */
static Value native_fs_make_dirs(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = fs_path(args[0], "fs.make_dirs", CAP_PATH_WRITE, line, col);
    char buf[4096];
    if (strlen(path) >= sizeof buf) { errno = ENAMETOOLONG; return fs_err(type_scalar(TY_UNIT), "cannot create directory", path); }
    strcpy(buf, path);
    for (char *p = buf + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(buf, 0777) != 0 && errno != EEXIST) return fs_err(type_scalar(TY_UNIT), "cannot create directory", path);
        *p = '/';
    }
    if (mkdir(buf, 0777) != 0) {
        struct stat st;
        if (errno == EEXIST && stat(buf, &st) == 0 && S_ISDIR(st.st_mode)) return fs_ok_unit();
        return fs_err(type_scalar(TY_UNIT), "cannot create directory", path);
    }
    return fs_ok_unit();
}

static Value native_fs_copy_file(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *from = fs_path(args[0], "fs.copy_file (from)", CAP_PATH_READ, line, col);
    const char *to = fs_path(args[1], "fs.copy_file (to)", CAP_PATH_WRITE, line, col);
    FILE *in = fopen(from, "rb");
    if (in == NULL) return fs_err(type_scalar(TY_INT), "cannot read", from);
    FILE *out = fopen(to, "wb");
    if (out == NULL) { int saved = errno; fclose(in); errno = saved; return fs_err(type_scalar(TY_INT), "cannot write", to); }
    char chunk[65536];
    size_t total = 0, got;
    int failed = 0;
    while ((got = fread(chunk, 1, sizeof chunk, in)) > 0) {
        if (fwrite(chunk, 1, got, out) != got) { failed = 1; break; }
        total += got;
    }
    if (ferror(in)) failed = 1;
    fclose(in);
    if (fclose(out) != 0) failed = 1;
    if (failed) return fs_err(type_scalar(TY_INT), "cannot copy to", to);
    return fs_ok_int((int64_t)total);
}

/* Last modification time, in seconds since the Unix epoch. */
static Value native_fs_modified_seconds(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = fs_path(args[0], "fs.modified_seconds", CAP_PATH_READ, line, col);
    struct stat st;
    if (stat(path, &st) != 0) return fs_err(type_scalar(TY_INT), "cannot stat", path);
    return fs_ok_int((int64_t)st.st_mtime);
}


/* fs.lines(path): a lazy iterator over the lines of a file. Each item is a Result<string, string>:
 * the line without its "\n" or "\r\n", or an Err for a line that cannot be a string (a NUL byte) or a
 * read error, after which the iteration ends. The file is read a buffer at a time, so a file of any
 * size uses memory for one line. */
static Value line_item(int ok, Value v) {
    Type str = string_type();
    return value_result(type_ref(type_result(str, str)), result_obj_new(ok, v));
}

static int lines_next(IterObj *it, Value *out) {
    LineSource *ls = it->state;
    const char *line;
    size_t len;
    int64_t number;
    char err[256];
    int r = line_source_next(ls, &line, &len, &number, err, sizeof err);
    if (r == 0) return 0;
    if (r < 0) {
        *out = line_item(0, value_string(ziman_xstrdup(err)));
        return 1;
    }
    if (memchr(line, '\0', len) != NULL) {
        char msg[128];
        snprintf(msg, sizeof(msg), "line %lld contains a NUL byte", (long long)number);
        *out = line_item(0, value_string(ziman_xstrdup(msg)));
        return 1;
    }
    *out = line_item(1, value_string_copy(line, len));
    return 1;
}

static void lines_release(IterObj *it) { line_source_close(it->state); }

static Value native_fs_lines(Value *args, int argc, int line, int col) {
    (void)argc;
    (void)line;
    (void)col;
    const char *path = fs_path(args[0], "fs.lines", CAP_PATH_READ, line, col);
    Type iter_type = type_struct("Iter");
    LineSource *ls = line_source_open(path);
    if (ls == NULL) return fs_err(iter_type, "cannot read", path);
    IterObj *it = ziman_xcalloc(1, sizeof(IterObj));
    it->next = lines_next;
    it->release = lines_release;
    it->state = ls;
    return value_result(type_ref(type_result(iter_type, string_type())), result_obj_new(1, iter_make(it)));
}


/* fs.chunks(path, size): a lazy iterator over the bytes of a file in blocks of `size` (the last one may
 * be shorter). Each item is a Result<[byte], string>; a read error is a last Err item. */
typedef struct {
    FILE *file;
    size_t size;
    uint8_t *buf;
    int failed;
} ChunksState;

static Value chunk_item(int ok, Value v) {
    Type bt = type_array(type_scalar(TY_BYTE));
    return value_result(type_ref(type_result(bt, string_type())), result_obj_new(ok, v));
}

static int chunks_next(IterObj *it, Value *out) {
    ChunksState *st = it->state;
    if (st->file == NULL || st->failed) return 0;
    size_t got = fread(st->buf, 1, st->size, st->file);
    if (got == 0) {
        if (ferror(st->file)) {
            st->failed = 1;
            char item_msg[512];
            snprintf(item_msg, sizeof item_msg, "%s|%s", errno_category(), strerror(errno));
            *out = chunk_item(0, value_string(ziman_xstrdup(item_msg)));
            return 1;
        }
        return 0;
    }
    uint8_t *copy = ziman_xmalloc(got);
    memcpy(copy, st->buf, got);
    *out = chunk_item(1, value_byte_array(copy, got));
    free(copy);
    return 1;
}

static void chunks_release(IterObj *it) {
    ChunksState *st = it->state;
    if (st->file != NULL) fclose(st->file);
    st->file = NULL;
    free(st->buf);
    st->buf = NULL;
}

static Value native_fs_chunks(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = fs_path(args[0], "fs.chunks", CAP_PATH_READ, line, col);
    Type iter_type = type_struct("Iter");
    int64_t size = args[1].as.i;
    if (size < 1 || size > (int64_t)1 << 30) {
        char msg[128];
        snprintf(msg, sizeof msg, "chunk size %lld is out of range (1 to 1073741824)", (long long)size);
        return value_result(type_ref(type_result(iter_type, string_type())), result_obj_new(0, value_string(ziman_xstrdup(msg))));
    }
    FILE *f = fopen(path, "rb");
#ifdef ZIMAN_GC
    if (f == NULL && (errno == EMFILE || errno == ENFILE)) {
        GC_gcollect();
        GC_invoke_finalizers();
        f = fopen(path, "rb");
    }
#endif
    if (f == NULL) return fs_err(iter_type, "cannot read", path);
    ChunksState *st = ziman_xcalloc(1, sizeof(ChunksState));
    st->file = f;
    st->size = (size_t)size;
    st->buf = ziman_xmalloc(st->size);
    IterObj *it = ziman_xcalloc(1, sizeof(IterObj));
    it->next = chunks_next;
    it->release = chunks_release;
    it->state = st;
    return value_result(type_ref(type_result(iter_type, string_type())), result_obj_new(1, iter_make(it)));
}

/* fs.walk(dir): a lazy, depth-first iterator over the files under `dir`, each directory in sorted
 * order. Every item is a Result<string, string>: a path (`dir` joined with the names below it) of
 * something that is not a directory, or an Err for a subdirectory that cannot be read, after which
 * the walk carries on. A symbolic link to a directory is a path, not followed, so a cycle cannot loop. */
typedef struct {
    char *path;
    char **names;
    int count;
    int next;
} WalkFrame;

typedef struct {
    WalkFrame *frames;
    int depth;
    int capacity;
} WalkState;

static char *join_path(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *out = ziman_xmalloc(dl + nl + 2);
    memcpy(out, dir, dl);
    size_t at = dl;
    if (dl > 0 && dir[dl - 1] != '/') out[at++] = '/';
    memcpy(out + at, name, nl);
    out[at + nl] = '\0';
    return out;
}

/* Reads and sorts the entries of `path` into a new frame on top of the stack; returns 0 with errno set
 * when it cannot be opened. */
static int walk_push(WalkState *st, const char *path) {
    DIR *d = opendir(path);
    if (d == NULL) return 0;
    int cap = 16, n = 0;
    char **names = ziman_xmalloc((size_t)cap * sizeof(char *));
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        if (n == cap) {
            cap *= 2;
            names = ziman_xrealloc(names, (size_t)cap * sizeof(char *));
        }
        names[n++] = ziman_xstrdup(e->d_name);
    }
    closedir(d);
    qsort(names, (size_t)n, sizeof(char *), compare_names);
    if (st->depth == st->capacity) {
        st->capacity = st->capacity > 0 ? st->capacity * 2 : 8;
        st->frames = ziman_xrealloc(st->frames, (size_t)st->capacity * sizeof(WalkFrame));
    }
    st->frames[st->depth++] = (WalkFrame){ziman_xstrdup(path), names, n, 0};
    return 1;
}

static Value walk_item(int ok, char *text) {
    Type str = string_type();
    return value_result(type_ref(type_result(str, str)), result_obj_new(ok, value_string(text)));
}

static int walk_next(IterObj *it, Value *out) {
    WalkState *st = it->state;
    while (st->depth > 0) {
        WalkFrame *top = &st->frames[st->depth - 1];
        if (top->next >= top->count) {
            st->depth--;
            continue;
        }
        char *full = join_path(top->path, top->names[top->next++]);
        struct stat sb;
        if (lstat(full, &sb) == 0 && S_ISDIR(sb.st_mode)) {
            if (!walk_push(st, full)) {
                char msg[1024];
                snprintf(msg, sizeof msg, "%s|cannot list '%s': %s", errno_category(), full, strerror(errno));
                *out = walk_item(0, ziman_xstrdup(msg));
                return 1;
            }
            continue;
        }
        *out = walk_item(1, full);
        return 1;
    }
    return 0;
}

static void walk_release(IterObj *it) {
    WalkState *st = it->state;
    st->depth = 0;
    free(st->frames);
    st->frames = NULL;
    st->capacity = 0;
}

static Value native_fs_walk(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    const char *path = value_cstr(args[0]);
    /* Checked, but walked from the path as given: the entries it answers are built from it, and a
     * run under --allow-read must not see them spelled differently. It descends only into real
     * directories (`lstat`), so nothing under a root leads out of it. */
    (void)fs_path(args[0], "fs.walk", CAP_PATH_READ, line, col);
    Type iter_type = type_struct("Iter");
    WalkState *st = ziman_xcalloc(1, sizeof(WalkState));
    if (!walk_push(st, path)) return fs_err(iter_type, "cannot list", path);
    IterObj *it = ziman_xcalloc(1, sizeof(IterObj));
    it->next = walk_next;
    it->release = walk_release;
    it->state = st;
    return value_result(type_ref(type_result(iter_type, string_type())), result_obj_new(1, iter_make(it)));
}

void native_fs_register(void) {
    /* `_raw` because fs.zm wraps each of these in a public function that turns the "category|message"
     * string below into an FsError (see its own comment, and native_net.c for the same arrangement). The
     * three predicates further down return a plain bool and need no wrapper, so they keep their names. */
    native_register("fs::read_text_raw", native_fs_read_text);
    native_register("fs::lines_raw", native_fs_lines);
    native_register("fs::chunks_raw", native_fs_chunks);
    native_register("fs::walk_raw", native_fs_walk);
    native_register("fs::write_text_raw", native_fs_write_text);
    native_register("fs::append_text_raw", native_fs_append_text);
    native_register("fs::exists", native_fs_exists);
    native_register("fs::is_dir", native_fs_is_dir);
    native_register("fs::size_raw", native_fs_size);
    native_register("fs::remove_raw", native_fs_remove);
    native_register("fs::remove_all_raw", native_fs_remove_all);
    native_register("fs::make_dir_raw", native_fs_make_dir);
    native_register("fs::rename_raw", native_fs_rename);
    native_register("fs::list_dir_raw", native_fs_list_dir);
    native_register("fs::read_bytes_raw", native_fs_read_bytes);
    native_register("fs::write_bytes_raw", native_fs_write_bytes);
    native_register("fs::append_bytes_raw", native_fs_append_bytes);
    native_register("fs::write_text_atomic_raw", native_fs_write_text_atomic);
    native_register("fs::write_text_private_raw", native_fs_write_text_private);
    native_register("fs::is_file", native_fs_is_file);
    native_register("fs::make_dirs_raw", native_fs_make_dirs);
    native_register("fs::copy_file_raw", native_fs_copy_file);
    native_register("fs::modified_seconds_raw", native_fs_modified_seconds);
    native_register("fs::is_symlink", native_fs_is_symlink);
    native_register("fs::read_link_raw", native_fs_read_link);
    native_register("fs::make_symlink_raw", native_fs_make_symlink);
    native_register("fs::real_path_raw", native_fs_real_path);
}
