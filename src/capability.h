#ifndef ZIMAN_CAPABILITY_H
#define ZIMAN_CAPABILITY_H

#include <stddef.h>

/* **What a native can reach beyond the values it is given, and the policy a run sets on it.**
 *
 * Every registered native has a class -- or none, which means it is pure -- in the one table in
 * capability.c. `ziman --deny net,fs-write file.zm` refuses, before the program starts, a program
 * that can reach a native of a denied class, and the interpreter refuses the native again at the
 * call if anything got past that. `--allow-write DIR` and `--allow-read DIR` hold the file-system
 * natives to directories instead. See docs/syntax/system.md, "Capabilities". */

enum {
    CAP_NET = 1 << 0,
    CAP_PROCESS = 1 << 1,
    CAP_FS_WRITE = 1 << 2,
    CAP_FS_READ = 1 << 3,
    CAP_ENV = 1 << 4,
    CAP_SYSINFO = 1 << 5,
    CAP_UI = 1 << 6,
    CAP_CLOCK = 1 << 7,
    CAP_RANDOM = 1 << 8,
    CAP_ALL = (1 << 9) - 1,
    /* A registered native the table does not name. Never a class anyone denies by name: it is
     * refused whenever any policy is in force, so a native nobody classified cannot slip past a
     * deny by being forgotten. `ziman --capabilities` exits 1 while one exists, and the gate runs it. */
    CAP_UNCLASSIFIED = 1 << 30,
};

/* The class bits of the native registered as `qualified_name`, from the table; CAP_UNCLASSIFIED
 * when the table does not name it. */
int capability_of_native(const char *qualified_name);

/* The classes, in order: `count` of them, each a name (`fs-write`) and its bit. */
int capability_class_count(void);
const char *capability_class_name(int index);
int capability_class_bit(int index);
/* One bit's name, or "unclassified". */
const char *capability_name_of_bit(int bit);
/* What a native of this class does, as a phrase after "it": "reaches the network". */
const char *capability_does(int bit);

/* `--deny LIST`: a comma-separated list of class names, or `all`. Answers 0 and sets `*mask`, or
 * answers -1 with the first name it did not know in `bad`. */
int capability_parse_list(const char *list, int *mask, char *bad, size_t bad_size);

/* The policy for this run. Set from main.c before anything is loaded -- a generator runs Ziman at
 * load time, and it is held to the policy too. */
void capability_deny(int mask, int named_all);
/* `--allow-write`/`--allow-read DIR[,DIR...]`: answers 0, or -1 with a message in `err`. Each
 * directory must exist; it is resolved once, here, through every symlink. */
int capability_add_roots(const char *list, int write, char *err, size_t err_size);

/* Whether any policy is in force. With none, nothing below costs anything and nothing changes. */
int capability_policy_active(void);
/* The classes the static check and the call-time check refuse: what --deny named, less a class an
 * --allow-* flag turned into a directory rule, plus CAP_UNCLASSIFIED whenever a policy is active. */
int capability_refused(void);
/* The flag a message should name for a refused bit: "--deny net" or "--deny all". */
const char *capability_denied_by(int bit, char *buf, size_t size);
/* How to allow a refused bit, as a sentence: "drop 'net' from --deny to allow it". */
const char *capability_how_to_allow(int bit, char *buf, size_t size);

/* The call-time refusal of a native whose class is refused (interpreter.c, at the native's first
 * resolution). Never returns. */
_Noreturn void capability_refuse_native(const char *native_name, int caps, int line, int col);

/* How a file-system native uses a path. */
enum {
    CAP_PATH_READ = 1,
    CAP_PATH_WRITE = 2,
    /* The operation acts on the directory entry itself and not on what a symlink there points
     * to (remove, rename, read_link, is_symlink, make_symlink's link): resolve the parent, keep the
     * last name as written. */
    CAP_PATH_NOFOLLOW = 4,
};

/* **The path a file-system native should use, held to --allow-read/--allow-write.** With no root
 * of the kind `access` asks for, answers `path` itself, unchanged. Otherwise resolves it -- relative
 * to the working directory, through `..` and every symlink, and for a name that does not exist yet
 * through its nearest existing ancestor -- and answers that resolved path, refusing at run time
 * (`op` names the operation in the message) when it lies outside every root. Operating on the
 * resolved path rather than the one written means a symlink is followed once, here, where it is
 * checked. */
const char *capability_fs_path(const char *op, const char *path, int access, int line, int col);

/* `make_symlink(target, link)`: under write roots, a link may only point inside them. `link` has
 * been through capability_fs_path already. */
void capability_check_symlink_target(const char *target, const char *link, int line, int col);

/* Whether write roots (or read roots) are in force. sqlite uses this to forbid ATTACH. */
int capability_has_write_roots(void);
int capability_has_read_roots(void);

/* The policy as set, for a receipt (src/receipt.h): what --deny named, and each kind of root. */
int capability_denied_mask(void);
int capability_root_count(int write);
const char *capability_root_at(int write, int i);

/* **A path a native used, for the receipt**, with no check: for a native whose path is not held to
 * the roots but is still a crossing (a TLS certificate, a child's output file). Resolved the way
 * capability_fs_path resolves one. `op` names it as capability_fs_path's does. */
void capability_fs_note(const char *op, const char *path, int access);

/* `ziman --capabilities`: every registered native and its class; exit status 1 if one is
 * unclassified or the table names a native twice. */
typedef struct {
    const char *name;
    int caps;
} CapabilityListing;
int capability_report(const CapabilityListing *natives, int count);

#endif
