#ifndef ZIMAN_RECEIPT_H
#define ZIMAN_RECEIPT_H

#include <stddef.h>

/* **A run's receipt: what it actually touched, written when it ends.**
 *
 * `ziman --receipt FILE prog.zm` writes FILE as JSON when the run ends -- by returning, by
 * `os.exit`, by an error of any phase, or by SIGINT, SIGTERM or SIGHUP -- through a temporary file
 * in the same directory and a rename, so FILE is whole or absent. It holds the binary's hash, the
 * policy, every source file's hash, the arguments (hashed unless `--receipt-args`) and one entry
 * per (capability, operation, target) the program crossed, with a count, never one per call. See
 * docs/syntax/system.md, "Receipts", and docs/syntax/receipt.schema.json.
 *
 * Recorded at the two choke points src/capability.h made: `capability_fs_path`, which every file
 * path a native uses passes through, and `call_function`'s native branch, which every
 * capability-bearing native call passes through; plus the natives whose target only they know
 * (a host and port, an argv, a variable's name). With no `--receipt`, every hook below is one load
 * and one test of `receipt_on`. */

extern int receipt_on;
static inline int receipt_active(void) { return receipt_on; }

/* From main.c, before anything is loaded: answers 0, or -1 with a message in `err` (the directory
 * FILE would go in does not exist or cannot be written). `record_args` is `--receipt-args`. */
int receipt_begin(const char *path, int record_args, long max_entries, char *err, size_t err_size);
/* "run", "check" or "lint": what the run was asked to do. */
void receipt_set_mode(const char *mode);
/* The program's own arguments (those after `--`). */
void receipt_set_program_args(int count, char **args);
/* The entry file as named on the command line. */
void receipt_set_entry(const char *path);

/* A user source file the loader read from disk, and its text as loaded. */
void receipt_source(const char *path, const char *text);

/* **A crossing.** `cap` is one class bit (src/capability.h); `operation` a short verb ("read",
 * "connect", "call"); `target` what it reached -- a canonical path, a host:port, a variable name, a
 * native's name. `refused` when the policy refused it: its own entry, beside any allowed ones. */
void receipt_note(int cap, const char *operation, const char *target, int refused);

/* The entry a counted native (clock, random, sysinfo, ui) adds to on every call: looked up once,
 * at the native's first call, and kept on its declaration so later calls skip the table. */
void *receipt_native_slot(const char *native_symbol, int caps);
void receipt_count(void *slot);
/* The classes a native's calls are counted for by `call_function` alone; every other class is
 * recorded inside its natives, where the target is known. */
int receipt_counted_classes(void);

/* `process.start`: the program as given and its whole argv, hashed (and kept in full only under
 * --receipt-args). */
void receipt_note_process(const char *program, char **argv, int argc);
/* `os.getenv` / `os.set_env`: the name is recorded; the value never is. It is remembered, in
 * memory only, so that a receipt string the program controls (an error message, a target, an
 * argv) never carries it: see receipt.c, "scrubbing". */
void receipt_note_env(const char *operation, const char *name, const char *value);

/* How the run ended, as far as the code at the exit knows it. With glibc the exit status itself
 * comes from the C library (on_exit), so an `exit` nobody annotated still gets one; without it
 * (musl, macOS) the `code` given here is the status -- see receipt.c's first comment. */
void receipt_note_error(const char *phase, const char *file, int line, int col, const char *message);
void receipt_note_returned(void);
void receipt_note_exit_call(int code);

#endif
