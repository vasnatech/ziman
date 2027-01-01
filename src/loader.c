#define _POSIX_C_SOURCE 200809L
#include "loader.h"

#include "typecheck.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "corelib.h"
#include "derive.h"
#include "error.h"
#include "receipt.h"
#include "lexer.h"
#include "parser.h"
#include "prelude.h"
#include "stack.h"
#include "xalloc.h"

/* ---- small file/path helpers ---- */

/* Unsaved editor buffers (the language server): a path listed here reads as this
 * text instead of what is on disk. */
static const char **g_override_paths = NULL;
static const char **g_override_texts = NULL;
static int g_override_count = 0;

void loader_set_overrides(const char **paths, const char **texts, int count) {
    g_override_paths = paths;
    g_override_texts = texts;
    g_override_count = count;
}

static char *read_all(const char *path) {
    for (int i = 0; i < g_override_count; i++) {
        if (strcmp(g_override_paths[i], path) == 0) return ziman_xstrdup(g_override_texts[i]);
    }
    FILE *f = fopen(path, "rb");
    if (f == NULL) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = ziman_xmalloc((size_t)size + 1);
    size_t read = fread(buf, 1, (size_t)size, f);
    buf[read] = '\0';
    fclose(f);
    return buf;
}

static char *dirname_of(const char *path) {
    const char *slash = strrchr(path, '/');
    if (slash == NULL) return ziman_xstrdup("");
    size_t len = (size_t)(slash - path);
    char *dir = ziman_xmalloc(len + 1);
    memcpy(dir, path, len);
    dir[len] = '\0';
    return dir;
}

/* The bare module name a path would have if something `use`d it: its filename, minus
 * directory and ".zm". Used only to recognize an entry file that is itself one of the bundled
 * corelib modules (see its one call site below) -- every other module's name instead comes
 * straight from the `use` path text that named it, never a path computation like this one. */
static char *module_name_of(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *base = slash != NULL ? slash + 1 : path;
    size_t len = strlen(base);
    if (len > 3 && strcmp(base + len - 3, ".zm") == 0) len -= 3;
    char *name = ziman_xmalloc(len + 1);
    memcpy(name, base, len);
    name[len] = '\0';
    return name;
}

static char *resolve_file_path(const char *project_root, const char *use_path) {
    size_t len = strlen(project_root) + strlen(use_path) + 6;
    char *out = ziman_xmalloc(len);
    if (project_root[0] == '\0') {
        snprintf(out, len, "%s.zm", use_path);
    } else {
        snprintf(out, len, "%s/%s.zm", project_root, use_path);
    }
    return out;
}

/* The directory of the nearest `ziman.toml` at or above `start`, or NULL when there is none within
 * eight levels -- a bound rather than a walk to `/`, so a stray marker in a home directory cannot
 * silently claim every file beneath it, the same reasoning as lsp.c's six-level `main.zm` hunt.
 *
 * docs/roadmap/ asked for this marker so that a test under `test/` could `use` a module under `src/`,
 * and so that tooling could find a project's root without hunting for `main.zm`. The first half was
 * already solved by ZIMAN_MODULE_PATH below, so the marker does **not** introduce a second way to
 * resolve a module: its directory simply joins that same search path, which is why it is declared
 * here rather than next to the project root. One mechanism, two ways to point it at a directory --
 * an environment variable for a harness, a file in the tree for everyone else.
 *
 * **Its contents were not read until 2026-12-19**, when two keys moved into it -- see
 * `read_project_paths` below. `ziman.toml` is the name the roadmap reserved for a manifest, and
 * naming the marker first meant those keys landed in the file already marking the root instead of a
 * second file appearing beside it. An empty file is still a perfectly good marker. */
static char *find_project_marker(const char *start) {
    char *dir = ziman_xstrdup(start);
    for (int level = 0; level < 8; level++) {
        /* The "." substitution below is one byte longer than the empty `dir` it stands in for, so
         * size the buffer for what is actually written -- not for `dir`, which silently truncated
         * the probe to "./ziman.tom" and made the current-directory case fail. */
        const char *probe_dir = dir[0] == '\0' ? "." : dir;
        size_t len = strlen(probe_dir) + sizeof "/ziman.toml";
        char *probe = ziman_xmalloc(len);
        snprintf(probe, len, "%s/ziman.toml", probe_dir);
        FILE *f = fopen(probe, "rb");
        free(probe);
        if (f != NULL) {
            fclose(f);
            if (dir[0] == '\0') { /* the marker is in the current directory: return a usable path */
                free(dir);
                return ziman_xstrdup(".");
            }
            return dir;
        }
        char *slash = strrchr(dir, '/');
        if (slash == NULL) {
            /* A *relative* start -- `src/test/ziman`, which is how the README and every handwritten
             * invocation spell it -- runs out of slashes while one directory is still untried: the
             * current one. Without this the walk stopped at `src` and never probed `./ziman.toml`,
             * so the marker worked only when the entry file was named by an absolute path (which
             * always has a leading '/' to walk down to). F33 exists precisely so a project's tests
             * can import its modules, and that is the one invocation where it silently did nothing
             * (tasks.md F52). */
            if (dir[0] == '\0') break; /* "." has already been probed */
            dir[0] = '\0';
            continue;
        }
        *slash = '\0';
        if (dir[0] == '\0') break; /* reached the filesystem root */
    }
    free(dir);
    return NULL;
}

/* `use foo` looks for `foo.zm` beside the importing file and nowhere else, which is enough for a program
 * laid out in one tree and not enough for the convention every language this one borrows from uses for
 * tests: the tests in a directory of their own, importing the code they test. `src/test/ziman/calc_test.zm`
 * cannot say `use calc` when calc.zm is in `src/main/ziman/`, so the reference backend has no unit tests at
 * all -- `ziman test` works perfectly when the test file sits beside production code, which is not where
 * anyone wants to keep it.
 *
 * ZIMAN_MODULE_PATH is a colon-separated list of directories searched after the importing file's own, in
 * order, first match winning. Deliberately the same shape and spelling convention as ZIMAN_RESOURCE_PATH,
 * which already does this for resources and which the backend's own test harness already sets -- so this
 * is one more familiar variable rather than a new mechanism. The importing file's own directory is still
 * tried first, so nothing that resolves today resolves differently.
 *
 * Returns a readable path from the list, or NULL when none of them is readable (the caller then reports
 * using the project-relative name, which is the one the author wrote and expects to see). */
/* The `module_path` and `resource_path` of the nearest `ziman.toml`, as colon-separated lists made
 * absolute against the project root, or NULL for a key the file does not set.
 *
 * **Two keys and not a manifest.** `ZIMAN_MODULE_PATH` appeared 64 times across this project and its
 * two sibling applications, 11 of them in a single shell script, saying the same thing each time: a
 * project's sources live at `src/main/ziman`. That is a fact about the tree, so it belongs in the
 * file that marks the tree. Dependencies, versions and a package name are deliberately **not** here:
 * nothing can resolve them, and a field a tool ignores is a field that lies -- docs/roadmap/ keeps
 * them sequenced behind a registry.
 *
 * **The parser is as small as the job.** `key = "value"`, optional whitespace, `#` to end of line, and
 * every other line ignored -- including `[table]` headers, so a later manifest can add sections
 * without this misreading them. It is not a TOML parser and does not pretend to be one: `lib/core/
 * toml.zm` is, and cannot be used here because this runs before any Ziman does.
 *
 * **A path is relative to the marker's own directory**, which is the only reading that makes sense
 * for a file whose purpose is to mark that directory, and is what makes the same `ziman.toml` work
 * from a harness in `src/test` and from the project root. */
static char *read_project_key(const char *marker_dir, const char *want) {
    if (marker_dir == NULL) return NULL;
    size_t probe_len = strlen(marker_dir) + sizeof "/ziman.toml";
    char *probe = ziman_xmalloc(probe_len);
    snprintf(probe, probe_len, "%s/ziman.toml", marker_dir);
    FILE *f = fopen(probe, "rb");
    free(probe);
    if (f == NULL) return NULL;

    char line[1024];
    char *found = NULL;
    size_t want_len = strlen(want);
    while (found == NULL && fgets(line, sizeof line, f) != NULL) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == '\0') continue;
        if (strncmp(p, want, want_len) != 0) continue;
        p += want_len;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '=') continue;
        p++;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '"') continue;
        p++;
        char *end = strchr(p, '"');
        if (end == NULL) continue;   /* an unterminated string is not a value */
        *end = '\0';
        found = ziman_xstrdup(p);
    }
    fclose(f);
    if (found == NULL) return NULL;

    /* Each entry joined to the marker's directory, so what comes back is usable from any cwd. */
    size_t out_cap = strlen(found) + (strlen(marker_dir) + 2) * 8 + 2;
    char *out = ziman_xmalloc(out_cap);
    out[0] = '\0';
    const char *q = found;
    while (*q != '\0') {
        const char *colon = strchr(q, ':');
        size_t seg = colon != NULL ? (size_t)(colon - q) : strlen(q);
        if (seg > 0) {
            if (out[0] != '\0') strncat(out, ":", out_cap - strlen(out) - 1);
            size_t at = strlen(out);
            snprintf(out + at, out_cap - at, "%s/%.*s", marker_dir, (int)seg, q);
        }
        if (colon == NULL) break;
        q = colon + 1;
    }
    free(found);
    if (out[0] == '\0') { free(out); return NULL; }
    return out;
}

/* The first readable `<dir>/<use_path>.zm` for a colon-separated `dirs`, or NULL. Shared by the
 * file and the environment so the two cannot drift apart in how they read a list. */
static char *search_path_for(const char *dirs, const char *use_path) {
    const char *p = dirs;
    while (*p != '\0') {
        const char *colon = strchr(p, ':');
        size_t dir_len = colon != NULL ? (size_t)(colon - p) : strlen(p);
        if (dir_len > 0) {
            size_t len = dir_len + strlen(use_path) + 6;
            char *candidate = ziman_xmalloc(len);
            snprintf(candidate, len, "%.*s/%s.zm", (int)dir_len, p, use_path);
            FILE *f = fopen(candidate, "rb");
            if (f != NULL) {
                fclose(f);
                return candidate;
            }
            free(candidate);
        }
        if (colon == NULL) break;
        p = colon + 1;
    }
    return NULL;
}

static char *resolve_via_module_path(const char *use_path, const char *marker_dir,
                                     const char *file_module_path) {
    /* The project marker's own directory is tried first, before anything ZIMAN_MODULE_PATH names:
     * a file committed in the tree describes that tree better than an environment variable a
     * harness happened to export, and a harness that wants to win can still point the entry file
     * somewhere else. Both are tried only after the importing file's own directory, so nothing that
     * resolves today resolves differently. */
    if (marker_dir != NULL) {
        size_t len = strlen(marker_dir) + strlen(use_path) + 6;
        char *candidate = ziman_xmalloc(len);
        snprintf(candidate, len, "%s/%s.zm", marker_dir, use_path);
        FILE *f = fopen(candidate, "rb");
        if (f != NULL) {
            fclose(f);
            return candidate;
        }
        free(candidate);
    }
    /* Then what `ziman.toml` itself says, before the environment and for the same reason the marker's
     * own directory comes first: a file committed in the tree describes that tree better than a
     * variable a harness happened to export. */
    if (file_module_path != NULL) {
        char *hit = search_path_for(file_module_path, use_path);
        if (hit != NULL) return hit;
    }
    const char *env = getenv("ZIMAN_MODULE_PATH");
    if (env == NULL || env[0] == '\0') return NULL;
    const char *p = env;
    while (*p != '\0') {
        const char *colon = strchr(p, ':');
        size_t dir_len = colon != NULL ? (size_t)(colon - p) : strlen(p);
        if (dir_len > 0) {
            size_t len = dir_len + strlen(use_path) + 6;
            char *candidate = ziman_xmalloc(len);
            snprintf(candidate, len, "%.*s/%s.zm", (int)dir_len, p, use_path);
            FILE *f = fopen(candidate, "rb");
            if (f != NULL) {
                fclose(f);
                return candidate;
            }
            free(candidate);
        }
        if (colon == NULL) break;
        p = colon + 1;
    }
    return NULL;
}

/* "<use_path>::<bare_name>" -- the fully-qualified form every cross-module
 * reference (and every non-entry module's own declaration) is rewritten
 * to. Chosen so it can never collide with a bare (entry-module or
 * builtin) name, which never contains "::". */
static char *qualify_name(const char *use_path, const char *bare_name) {
    size_t len = strlen(use_path) + 2 + strlen(bare_name) + 1;
    char *q = ziman_xmalloc(len);
    snprintf(q, len, "%s::%s", use_path, bare_name);
    return q;
}

/* ---- the loader's module cache + in-progress stack (cycle detection) ---- */

typedef struct {
    char *use_path;
    Module *module;
} LoadedEntry;

typedef struct {
    const char *project_root;
    /* The nearest `ziman.toml`'s directory, or NULL -- see find_project_marker. Computed once per
     * load rather than per `use`, since it cannot change while a graph is loading. */
    char *marker_dir;
    /* That file's `module_path`, absolute and colon-separated, or NULL. Read once for the same
     * reason: a file cannot change while a graph is loading, and `use` is the hot path. */
    char *marker_module_path;
    LoadedEntry *loaded;
    int loaded_count;
    int loaded_cap;
    char **loading_stack;
    int loading_count;
    int loading_cap;
    /* Parsed once, up front, in load_module_graph -- see
     * resolve_type_refs's own comment for why every other module needs
     * to see this: a bare type reference to a prelude enum (`Option<T>`)
     * from *any* module, not just the entry one, needs reclassifying
     * from its provisional TY_STRUCT the same way an entry module's own
     * bare enum reference already does. */
    Module *prelude_mod;
} Loader;

static Module *find_loaded(Loader *ldr, const char *use_path) {
    for (int i = 0; i < ldr->loaded_count; i++) {
        if (strcmp(ldr->loaded[i].use_path, use_path) == 0) return ldr->loaded[i].module;
    }
    return NULL;
}

static void register_loaded(Loader *ldr, const char *use_path, Module *mod) {
    if (ldr->loaded_count == ldr->loaded_cap) {
        ldr->loaded_cap = ldr->loaded_cap == 0 ? 8 : ldr->loaded_cap * 2;
        ldr->loaded = ziman_xrealloc(ldr->loaded, (size_t)ldr->loaded_cap * sizeof(LoadedEntry));
    }
    ldr->loaded[ldr->loaded_count].use_path = ziman_xstrdup(use_path);
    ldr->loaded[ldr->loaded_count].module = mod;
    ldr->loaded_count++;
}

static int is_loading(Loader *ldr, const char *use_path) {
    for (int i = 0; i < ldr->loading_count; i++) {
        if (strcmp(ldr->loading_stack[i], use_path) == 0) return 1;
    }
    return 0;
}

static void push_loading(Loader *ldr, const char *use_path) {
    if (ldr->loading_count == ldr->loading_cap) {
        ldr->loading_cap = ldr->loading_cap == 0 ? 8 : ldr->loading_cap * 2;
        ldr->loading_stack = ziman_xrealloc(ldr->loading_stack, (size_t)ldr->loading_cap * sizeof(char *));
    }
    ldr->loading_stack[ldr->loading_count++] = (char *)use_path;
}

static void pop_loading(Loader *ldr) { ldr->loading_count--; }

/* ---- per-name imports (`use path.Name [as alias]`) ---- */

typedef enum { IMPORT_FN, IMPORT_STRUCT, IMPORT_ENUM, IMPORT_VAL } ImportKind;

/* One resolved `use path.Name [as alias]`: `local_name` is the bare name
 * usable (with no dot) in the importing module's own code, already
 * mapped to the fully-qualified name (`<path>::Name`) it actually
 * refers to -- computed once in resolve_named_imports, not re-resolved
 * at every reference the way a dotted `mod.Name` is. */
typedef struct {
    char *local_name;
    char *qualified_name;
    ImportKind kind;
} NamedImport;

/* ---- pass (a): self-qualify a module's own declarations ---- */

/* Snapshot of a module's own top-level names, taken *before* renaming them,
 * so the body-walk that follows can still recognize "this bare name is
 * mine" after the declarations themselves have already been renamed.
 * `imports`/`n_imports` are this module's resolved per-name imports (see
 * resolve_named_imports) -- checked as a fallback wherever a bare name
 * doesn't match one of the module's own declarations. Empty for the
 * entry module's own top-level names (own_fn_names etc.) when walking
 * it, since its own bare names are never rewritten -- but its imports
 * still are. */
typedef struct {
    const char *own_path;
    char **orig_fn_names;
    int n_fns;
    char **orig_struct_names;
    int n_structs;
    char **orig_enum_names;
    int n_enums;
    char **orig_val_names;
    int n_vals;
    NamedImport *imports;
    int n_imports;
    int in_lambda; /* >0 while walking a lambda body, whose locals the val-shadowing pass can't see */
} SelfQualifyCtx;

static const NamedImport *find_named_import(SelfQualifyCtx *ctx, const char *name, ImportKind kind);
static void self_qualify_stmt(Stmt *s, SelfQualifyCtx *ctx);

static const NamedImport *find_named_import(SelfQualifyCtx *ctx, const char *name, ImportKind kind) {
    for (int i = 0; i < ctx->n_imports; i++) {
        if (ctx->imports[i].kind == kind && strcmp(ctx->imports[i].local_name, name) == 0) return &ctx->imports[i];
    }
    return NULL;
}

/* parse_type() always builds a provisional TY_STRUCT for a bare TYPE_IDENT
 * reference, since the parser can't tell a struct name from an enum name
 * (both are just PascalCase identifiers) -- this is the point that can,
 * since it already has both name lists to check a same-module reference
 * against. A match against `orig_enum_names` reclassifies the Type to
 * TY_ENUM in the same step it gets qualified, so every later pass only
 * ever sees the correct kind. */
/* Reclassify a type the parser recorded as `TY_STRUCT` into the `TY_ENUM` it really is -- the
 * parser cannot tell the two apart from a bare name (see ast.h's Type comment), so several passes
 * below discover it and have to rewrite the type in place.
 *
 * Five places did this with their own copy of the same three assignments, in two different orders.
 * They are one call now, which is worth it on its own, and worth it twice over because the order
 * is a latent trap: two of the five wrote `t->enum_name = t->struct_name` *before* clearing
 * `struct_name`, which is correct only while those two fields have separate storage. An experiment
 * that unioned them (mutually exclusive by kind, so it looked free) would have silently erased the
 * name at exactly those two sites -- the experiment was reverted for unrelated reasons, see
 * docs/design/journal/, but the trap it exposed is real and now has only one place to go wrong. */
static void retype_struct_as_enum(Type *t, char *enum_name) {
    t->struct_name = NULL;
    t->enum_name = enum_name;
    t->kind = TY_ENUM;
}

static void self_qualify_type(Type *t, SelfQualifyCtx *ctx) {
    ZIMAN_STACK_CHECK();
    if (t->kind == TY_ARRAY) {
        self_qualify_type(t->elem, ctx);
        return;
    }
    if (t->kind == TY_RESULT) {
        self_qualify_type(t->elem, ctx);
        self_qualify_type(t->elem_err, ctx);
        return;
    }
    if (t->kind == TY_CHANNEL || t->kind == TY_SET) {
        self_qualify_type(t->elem, ctx);
        return;
    }
    if (t->kind == TY_MAP) {
        self_qualify_type(t->elem, ctx);
        self_qualify_type(t->elem_err, ctx);
        return;
    }
    if (t->kind == TY_FUNC) {
        for (int i = 0; i < t->type_args.count; i++) self_qualify_type(&t->type_args.items[i], ctx);
        self_qualify_type(t->elem, ctx);
        return;
    }
    if (t->kind != TY_STRUCT) return;
    /* A generic struct reference's own type arguments (`Box<other::Foo>`)
     * can themselves need self-qualifying, independent of whether `Box`
     * itself does -- visited unconditionally, before any of the
     * early-return branches below. */
    for (int i = 0; i < t->type_args.count; i++) {
        self_qualify_type(&t->type_args.items[i], ctx);
    }
    if (strchr(t->struct_name, '.') != NULL) return; /* already dotted -- pass (b)'s job */
    for (int i = 0; i < ctx->n_structs; i++) {
        if (strcmp(t->struct_name, ctx->orig_struct_names[i]) == 0) {
            t->struct_name = qualify_name(ctx->own_path, t->struct_name);
            return;
        }
    }
    for (int i = 0; i < ctx->n_enums; i++) {
        if (strcmp(t->struct_name, ctx->orig_enum_names[i]) == 0) {
            retype_struct_as_enum(t, qualify_name(ctx->own_path, t->struct_name));
            return;
        }
    }
    {
        const NamedImport *imp = find_named_import(ctx, t->struct_name, IMPORT_STRUCT);
        if (imp != NULL) {
            t->struct_name = imp->qualified_name;
            return;
        }
        imp = find_named_import(ctx, t->struct_name, IMPORT_ENUM);
        if (imp != NULL) {
            retype_struct_as_enum(t, imp->qualified_name);
            return;
        }
    }
    /* Not one of this module's own structs/enums, nor a named import --
     * leave it; typecheck reports "unknown struct or enum type" if it's
     * genuinely undefined. */
}

/* check_no_val_shadowing only sees statements, so a local declared inside a
 * lambda body (which lives in an expression) is checked here instead, while the
 * body is being walked: a local sharing a global val's name would be silently
 * rewritten to that global by the blind substitution below. */
static void forbid_global_val_name(SelfQualifyCtx *ctx, const char *name, int line, int col) {
    if (ctx->in_lambda == 0) return;
    int reserved = find_named_import(ctx, name, IMPORT_VAL) != NULL;
    for (int i = 0; i < ctx->n_vals && !reserved; i++) {
        if (strcmp(name, ctx->orig_val_names[i]) == 0) reserved = 1;
    }
    if (reserved) {
        ziman_error("module", line, col,
                    "'%s' is a global val in this module, so it can't also be used as a local name inside a lambda (rename one)", name);
    }
}

static void self_qualify_expr(Expr *e, SelfQualifyCtx *ctx) {
    for (int i = 0; i < e->fn_ref_type_args.count; i++) self_qualify_type(&e->fn_ref_type_args.items[i], ctx);
    switch (e->kind) {
        case EXPR_INT: case EXPR_FLOAT: case EXPR_BIGINT: case EXPR_DECIMAL: case EXPR_BYTE: case EXPR_STRING: case EXPR_BOOL: case EXPR_UNIT:
            break;
        /* A bare identifier is a local variable/parameter *unless* it
         * names one of this module's own global vals or a val-kind named
         * import -- checked in that order, own-declaration first. Both
         * cases get rewritten to the fully-qualified name every global
         * `val` is stored under in the one flat global Env every
         * function's own scope chains to (see typecheck.c's
         * check_global_vals / interpreter.c's init_global_vals) -- same
         * "always qualified, never scope-sensitive" treatment a bare
         * function/struct/enum reference already gets elsewhere in this
         * file. This rewrite is a blind text substitution with no scope
         * tracking, so it would be unsound if some *local*
         * val/var/parameter in this module happened to share a global
         * val's name -- check_no_val_shadowing forbids exactly that
         * (for both an own val and an imported one), so it never
         * actually happens. */
        case EXPR_IDENT: {
            int matched = 0;
            for (int i = 0; i < ctx->n_vals; i++) {
                if (strcmp(e->as.ident_name, ctx->orig_val_names[i]) == 0) {
                    e->as.ident_name = qualify_name(ctx->own_path, e->as.ident_name);
                    matched = 1;
                    break;
                }
            }
            if (!matched) {
                const NamedImport *imp = find_named_import(ctx, e->as.ident_name, IMPORT_VAL);
                if (imp != NULL) e->as.ident_name = imp->qualified_name;
                matched = imp != NULL;
            }
            if (!matched) {
                /* Maybe a function used as a value. Only a candidate: this pass
                 * cannot see local variables, and a local of the same name must
                 * win, so the type checker decides. */
                const char *bare = e->as.ident_name;
                const NamedImport *fn_imp = find_named_import(ctx, bare, IMPORT_FN);
                if (fn_imp != NULL) {
                    e->fn_ref_name = fn_imp->qualified_name;
                } else {
                    e->fn_ref_name = (char *)bare;
                    for (int i = 0; i < ctx->n_fns; i++) {
                        if (strcmp(bare, ctx->orig_fn_names[i]) == 0) {
                            e->fn_ref_name = qualify_name(ctx->own_path, bare);
                            break;
                        }
                    }
                }
            }
            break;
        }
        case EXPR_UNARY:
            self_qualify_expr(e->as.unary.operand, ctx);
            break;
        case EXPR_BINARY:
            self_qualify_expr(e->as.binary.left, ctx);
            self_qualify_expr(e->as.binary.right, ctx);
            break;
        case EXPR_CALL:
            if (strchr(e->as.call.callee, '.') == NULL) {
                int matched = 0;
                for (int i = 0; i < ctx->n_fns; i++) {
                    if (strcmp(e->as.call.callee, ctx->orig_fn_names[i]) == 0) {
                        e->as.call.callee = qualify_name(ctx->own_path, e->as.call.callee);
                        matched = 1;
                        break;
                    }
                }
                if (!matched) {
                    const NamedImport *imp = find_named_import(ctx, e->as.call.callee, IMPORT_FN);
                    if (imp != NULL) e->as.call.callee = imp->qualified_name;
                }
            }
            for (int i = 0; i < e->as.call.type_args.count; i++) self_qualify_type(&e->as.call.type_args.items[i], ctx);
            for (int i = 0; i < e->as.call.args.count; i++) self_qualify_expr(e->as.call.args.items[i], ctx);
            break;
        case EXPR_CAST:
            self_qualify_expr(e->as.cast.operand, ctx);
            self_qualify_type(&e->as.cast.target_type, ctx);
            break;
        case EXPR_ARRAY_LIT:
            for (int i = 0; i < e->as.array_lit.elements.count; i++) self_qualify_expr(e->as.array_lit.elements.items[i], ctx);
            break;
        case EXPR_INDEX:
            self_qualify_expr(e->as.index.array, ctx);
            self_qualify_expr(e->as.index.index, ctx);
            break;
        case EXPR_STRUCT_LIT:
            if (strchr(e->as.struct_lit.type_name, '.') == NULL) {
                int matched = 0;
                for (int i = 0; i < ctx->n_structs; i++) {
                    if (strcmp(e->as.struct_lit.type_name, ctx->orig_struct_names[i]) == 0) {
                        e->as.struct_lit.type_name = qualify_name(ctx->own_path, e->as.struct_lit.type_name);
                        matched = 1;
                        break;
                    }
                }
                if (!matched) {
                    const NamedImport *imp = find_named_import(ctx, e->as.struct_lit.type_name, IMPORT_STRUCT);
                    if (imp != NULL) e->as.struct_lit.type_name = imp->qualified_name;
                }
            }
            for (int i = 0; i < e->as.struct_lit.type_args.count; i++) self_qualify_type(&e->as.struct_lit.type_args.items[i], ctx);
            for (int i = 0; i < e->as.struct_lit.fields.count; i++) self_qualify_expr(e->as.struct_lit.fields.items[i].value, ctx);
            break;
        case EXPR_FIELD_ACCESS:
            self_qualify_expr(e->as.field_access.base, ctx);
            break;
        case EXPR_WITH:
            self_qualify_expr(e->as.with_expr.base, ctx);
            for (int i = 0; i < e->as.with_expr.overrides.count; i++) self_qualify_expr(e->as.with_expr.overrides.items[i].value, ctx);
            break;
        case EXPR_ENUM_ACCESS:
            /* An already-dotted `enum_name` (`mod.Option.Some(...)`,
             * written by this module against one of its own `use`s) is
             * pass (b)'s job, same as a struct literal's already-dotted
             * `type_name`. A bare one always either matches one of this
             * module's own enums, matches a named import
             * (`use json.Json`), or is genuinely undefined --
             * never something pass (b) needs to resolve. `member_name`
             * is never touched, same as a struct field name never is. */
            if (strchr(e->as.enum_access.enum_name, '.') == NULL) {
                int matched = 0;
                for (int i = 0; i < ctx->n_enums; i++) {
                    if (strcmp(e->as.enum_access.enum_name, ctx->orig_enum_names[i]) == 0) {
                        e->as.enum_access.enum_name = qualify_name(ctx->own_path, e->as.enum_access.enum_name);
                        matched = 1;
                        break;
                    }
                }
                if (!matched) {
                    const NamedImport *imp = find_named_import(ctx, e->as.enum_access.enum_name, IMPORT_ENUM);
                    if (imp != NULL) e->as.enum_access.enum_name = imp->qualified_name;
                }
            }
            for (int i = 0; i < e->as.enum_access.type_args.count; i++) self_qualify_type(&e->as.enum_access.type_args.items[i], ctx);
            for (int i = 0; i < e->as.enum_access.args.count; i++) self_qualify_expr(e->as.enum_access.args.items[i], ctx);
            break;
        case EXPR_TRY_UNWRAP:
            self_qualify_expr(e->as.try_unwrap.inner, ctx);
            break;
        case EXPR_VALUE_BLOCK:
            /* declarations inside the arms are checked against global val names like a lambda's */
            ctx->in_lambda++;
            self_qualify_stmt(e->as.value_block.inner, ctx);
            ctx->in_lambda--;
            break;
        case EXPR_LAMBDA: {
            FunctionDecl *lam = e->lambda_decl;
            ctx->in_lambda++;
            for (int i = 0; i < lam->params.count; i++) {
                self_qualify_type(&lam->params.items[i].type, ctx);
                forbid_global_val_name(ctx, lam->params.items[i].name, lam->params.items[i].line, lam->params.items[i].col);
            }
            self_qualify_type(&lam->return_type, ctx);
            self_qualify_stmt(lam->body, ctx);
            ctx->in_lambda--;
            break;
        }
    }
}

static void self_qualify_stmt(Stmt *s, SelfQualifyCtx *ctx) {
    switch (s->kind) {
        case STMT_VAL: case STMT_VAR:
            forbid_global_val_name(ctx, s->as.decl.name, s->line, s->col);
            if (s->as.decl.has_declared_type) self_qualify_type(&s->as.decl.declared_type, ctx);
            self_qualify_expr(s->as.decl.init, ctx);
            break;
        case STMT_ASSIGN:
            self_qualify_expr(s->as.assign.value, ctx);
            break;
        case STMT_INDEX_ASSIGN:
            self_qualify_expr(s->as.index_assign.target, ctx);
            self_qualify_expr(s->as.index_assign.value, ctx);
            break;
        case STMT_IF:
            self_qualify_expr(s->as.if_stmt.cond, ctx);
            self_qualify_stmt(s->as.if_stmt.then_block, ctx);
            if (s->as.if_stmt.else_block != NULL) self_qualify_stmt(s->as.if_stmt.else_block, ctx);
            break;
        case STMT_WHILE:
            self_qualify_expr(s->as.while_stmt.cond, ctx);
            self_qualify_stmt(s->as.while_stmt.body, ctx);
            break;
        case STMT_FOR:
            forbid_global_val_name(ctx, s->as.for_stmt.binder1, s->line, s->col);
            if (s->as.for_stmt.binder2 != NULL) forbid_global_val_name(ctx, s->as.for_stmt.binder2, s->line, s->col);
            if (s->as.for_stmt.is_range) {
                self_qualify_expr(s->as.for_stmt.range_start, ctx);
                self_qualify_expr(s->as.for_stmt.range_end, ctx);
            } else {
                self_qualify_expr(s->as.for_stmt.iterable, ctx);
            }
            self_qualify_stmt(s->as.for_stmt.body, ctx);
            break;
        case STMT_BREAK:
        case STMT_CONTINUE:
            break; /* no sub-expressions */
        case STMT_SPAWN:
            /* Same "dotted or not" logic EXPR_CALL's callee already gets --
             * see that case for why this checks this module's own
             * functions and its named imports the same way a call does. */
            if (strchr(s->as.spawn_stmt.callee, '.') == NULL) {
                int matched = 0;
                for (int i = 0; i < ctx->n_fns; i++) {
                    if (strcmp(s->as.spawn_stmt.callee, ctx->orig_fn_names[i]) == 0) {
                        s->as.spawn_stmt.callee = qualify_name(ctx->own_path, s->as.spawn_stmt.callee);
                        matched = 1;
                        break;
                    }
                }
                if (!matched) {
                    const NamedImport *imp = find_named_import(ctx, s->as.spawn_stmt.callee, IMPORT_FN);
                    if (imp != NULL) s->as.spawn_stmt.callee = imp->qualified_name;
                }
            }
            for (int i = 0; i < s->as.spawn_stmt.type_args.count; i++) self_qualify_type(&s->as.spawn_stmt.type_args.items[i], ctx);
            for (int i = 0; i < s->as.spawn_stmt.args.count; i++) self_qualify_expr(s->as.spawn_stmt.args.items[i], ctx);
            if (s->as.spawn_stmt.on_error != NULL) self_qualify_expr(s->as.spawn_stmt.on_error, ctx);
            break;
        case STMT_RETURN:
            if (s->as.ret.value != NULL) self_qualify_expr(s->as.ret.value, ctx);
            break;
        case STMT_EXPR:
            self_qualify_expr(s->as.expr_stmt.expr, ctx);
            break;
        case STMT_DEFER:
            self_qualify_expr(s->as.defer_stmt.call, ctx);
            break;
        case STMT_SWITCH:
            self_qualify_expr(s->as.switch_stmt.scrutinee, ctx);
            for (int i = 0; i < s->as.switch_stmt.arm_count; i++) {
                if (s->as.switch_stmt.arms[i].binder != NULL) {
                    forbid_global_val_name(ctx, s->as.switch_stmt.arms[i].binder, s->as.switch_stmt.arms[i].line, s->as.switch_stmt.arms[i].col);
                }
                self_qualify_stmt(s->as.switch_stmt.arms[i].body, ctx);
            }
            break;
        case STMT_BLOCK:
            for (int i = 0; i < s->as.block.stmts.count; i++) self_qualify_stmt(s->as.block.stmts.items[i], ctx);
            break;
        case STMT_VALUE_BLOCK:
            if (s->as.value_block.target == STMT_VAL || s->as.value_block.target == STMT_VAR) {
                forbid_global_val_name(ctx, s->as.value_block.name, s->line, s->col);
            }
            if (s->as.value_block.has_declared_type) self_qualify_type(&s->as.value_block.declared_type, ctx);
            self_qualify_stmt(s->as.value_block.inner, ctx);
            break;
        case STMT_YIELD:
            self_qualify_expr(s->as.yield_stmt.value, ctx);
            break;
    }
}

/* The body-walk half of self-qualifying a module: rewrites every bare
 * reference `ctx` recognizes (this module's own declarations, own_path
 * non-empty; its named imports, always) to a fully-qualified name.
 * Split out from self_qualify_module so the entry module -- which never
 * renames its own top-level declarations, see load_module_graph -- can
 * still run just this half, with empty own-name arrays (so only its
 * named imports actually get rewritten). */
static void self_qualify_walk_module(Module *mod, SelfQualifyCtx *ctx) {
    for (int i = 0; i < mod->functions.count; i++) {
        FunctionDecl *fn = mod->functions.items[i];
        ziman_set_error_context(fn->derived_from);
        for (int pi = 0; pi < fn->params.count; pi++) self_qualify_type(&fn->params.items[pi].type, ctx);
        self_qualify_type(&fn->return_type, ctx);
        if (fn_has_body(fn)) self_qualify_stmt(fn->body, ctx);
        ziman_set_error_context(NULL);
    }
    for (int i = 0; i < mod->structs.count; i++) {
        StructDecl *sd = mod->structs.items[i];
        for (int fi = 0; fi < sd->fields.count; fi++) self_qualify_type(&sd->fields.items[fi].type, ctx);
    }
    for (int i = 0; i < mod->enums.count; i++) {
        EnumDecl *ed = mod->enums.items[i];
        for (int vi = 0; vi < ed->variants.count; vi++) {
            if (ed->variants.items[vi].has_payload) self_qualify_type(&ed->variants.items[vi].payload_type, ctx);
        }
    }
    for (int i = 0; i < mod->vals.count; i++) {
        GlobalValDecl *v = mod->vals.items[i];
        if (v->has_declared_type) self_qualify_type(&v->type, ctx);
        self_qualify_expr(v->init, ctx);
    }
}

/* Reports whether `name` is either one of this module's own global val
 * names (`val_names`/`n_val_names`, *before* self-qualify renames them)
 * or the local name of a val-kind named import (`use mod.NAME`) -- see
 * check_no_val_shadowing below for why both need guarding against reuse
 * as a local name. */
static int is_reserved_val_name(const char *name, char **val_names, int n_val_names, NamedImport *imports, int n_imports) {
    for (int i = 0; i < n_val_names; i++) {
        if (strcmp(val_names[i], name) == 0) return 1;
    }
    for (int i = 0; i < n_imports; i++) {
        if (imports[i].kind == IMPORT_VAL && strcmp(imports[i].local_name, name) == 0) return 1;
    }
    return 0;
}

static void check_no_val_shadowing_stmt(Stmt *s, char **val_names, int n_val_names, NamedImport *imports, int n_imports) {
    switch (s->kind) {
        case STMT_VAL: case STMT_VAR:
            if (is_reserved_val_name(s->as.decl.name, val_names, n_val_names, imports, n_imports)) {
                ziman_error("module", s->line, s->col,
                            "'%s' is a global val in this module, so it can't also be used as a local name (rename one)",
                            s->as.decl.name);
            }
            break;
        case STMT_FOR:
            if (is_reserved_val_name(s->as.for_stmt.binder1, val_names, n_val_names, imports, n_imports)) {
                ziman_error("module", s->line, s->col,
                            "'%s' is a global val in this module, so it can't also be used as a loop variable name (rename one)",
                            s->as.for_stmt.binder1);
            }
            if (s->as.for_stmt.binder2 != NULL && is_reserved_val_name(s->as.for_stmt.binder2, val_names, n_val_names, imports, n_imports)) {
                ziman_error("module", s->line, s->col,
                            "'%s' is a global val in this module, so it can't also be used as a loop variable name (rename one)",
                            s->as.for_stmt.binder2);
            }
            check_no_val_shadowing_stmt(s->as.for_stmt.body, val_names, n_val_names, imports, n_imports);
            break;
        case STMT_IF:
            check_no_val_shadowing_stmt(s->as.if_stmt.then_block, val_names, n_val_names, imports, n_imports);
            if (s->as.if_stmt.else_block != NULL) check_no_val_shadowing_stmt(s->as.if_stmt.else_block, val_names, n_val_names, imports, n_imports);
            break;
        case STMT_WHILE:
            check_no_val_shadowing_stmt(s->as.while_stmt.body, val_names, n_val_names, imports, n_imports);
            break;
        case STMT_SWITCH:
            for (int i = 0; i < s->as.switch_stmt.arm_count; i++) {
                SwitchArm *arm = &s->as.switch_stmt.arms[i];
                if (arm->binder != NULL && is_reserved_val_name(arm->binder, val_names, n_val_names, imports, n_imports)) {
                    ziman_error("module", arm->line, arm->col,
                                "'%s' is a global val in this module, so it can't also be used as a switch payload name (rename one)",
                                arm->binder);
                }
                check_no_val_shadowing_stmt(arm->body, val_names, n_val_names, imports, n_imports);
            }
            break;
        case STMT_BLOCK:
            for (int i = 0; i < s->as.block.stmts.count; i++) check_no_val_shadowing_stmt(s->as.block.stmts.items[i], val_names, n_val_names, imports, n_imports);
            break;
        case STMT_VALUE_BLOCK:
            if ((s->as.value_block.target == STMT_VAL || s->as.value_block.target == STMT_VAR) &&
                is_reserved_val_name(s->as.value_block.name, val_names, n_val_names, imports, n_imports)) {
                ziman_error("module", s->line, s->col,
                            "'%s' is a global val in this module, so it can't also be used as a local name (rename one)",
                            s->as.value_block.name);
            }
            check_no_val_shadowing_stmt(s->as.value_block.inner, val_names, n_val_names, imports, n_imports);
            break;
        case STMT_ASSIGN: case STMT_INDEX_ASSIGN: case STMT_BREAK: case STMT_CONTINUE:
        case STMT_SPAWN: case STMT_RETURN: case STMT_EXPR: case STMT_DEFER: case STMT_YIELD:
            break; /* declares no new name */
    }
}

/* Every global val reference -- same-module or a val-kind named import
 * (`use mod.NAME`) -- is rewritten to its fully-qualified form at every
 * bare reference by self_qualify_expr's EXPR_IDENT case, the same
 * "always qualified, never scope-sensitive" treatment a bare function/
 * struct/enum reference already gets. That rewrite is a blind text
 * substitution with no scope tracking, so it would silently capture an
 * unrelated *local* val/var/parameter/loop-binder of the same name too
 * -- forbidding a module's own global vals and its val-kind imports from
 * being reused as any local name *anywhere* in the module (not just the
 * one scope that would actually collide) is a coarser rule than real
 * scope tracking would need, but it's simple, and matches the same non-
 * scope-aware "collides with an existing declaration" checks already
 * used elsewhere in this file. Must run on `mod`'s still-unrenamed
 * declarations, before self_qualify_module renames its own val names. */
static void check_no_val_shadowing(Module *mod, char **val_names, int n_val_names, NamedImport *imports, int n_imports) {
    if (n_val_names == 0) {
        int has_val_import = 0;
        for (int i = 0; i < n_imports; i++) {
            if (imports[i].kind == IMPORT_VAL) { has_val_import = 1; break; }
        }
        if (!has_val_import) return;
    }
    for (int i = 0; i < mod->functions.count; i++) {
        FunctionDecl *fn = mod->functions.items[i];
        for (int pi = 0; pi < fn->params.count; pi++) {
            if (is_reserved_val_name(fn->params.items[pi].name, val_names, n_val_names, imports, n_imports)) {
                ziman_error("module", fn->params.items[pi].line, fn->params.items[pi].col,
                            "'%s' is a global val in this module, so it can't also be used as a parameter name (rename one)",
                            fn->params.items[pi].name);
            }
        }
        if (fn_has_body(fn)) check_no_val_shadowing_stmt(fn->body, val_names, n_val_names, imports, n_imports);
    }
}

static void self_qualify_module(Module *mod, const char *own_path, NamedImport *imports, int n_imports) {
    int n_fns = mod->functions.count;
    int n_structs = mod->structs.count;
    int n_enums = mod->enums.count;
    int n_vals = mod->vals.count;
    char **orig_fn_names = n_fns > 0 ? ziman_xmalloc((size_t)n_fns * sizeof(char *)) : NULL;
    char **orig_struct_names = n_structs > 0 ? ziman_xmalloc((size_t)n_structs * sizeof(char *)) : NULL;
    char **orig_enum_names = n_enums > 0 ? ziman_xmalloc((size_t)n_enums * sizeof(char *)) : NULL;
    char **orig_val_names = n_vals > 0 ? ziman_xmalloc((size_t)n_vals * sizeof(char *)) : NULL;
    for (int i = 0; i < n_fns; i++) orig_fn_names[i] = mod->functions.items[i]->name;
    for (int i = 0; i < n_structs; i++) orig_struct_names[i] = mod->structs.items[i]->name;
    for (int i = 0; i < n_enums; i++) orig_enum_names[i] = mod->enums.items[i]->name;
    for (int i = 0; i < n_vals; i++) orig_val_names[i] = mod->vals.items[i]->name;

    check_no_val_shadowing(mod, orig_val_names, n_vals, imports, n_imports);

    for (int i = 0; i < n_fns; i++) {
        mod->functions.items[i]->name = qualify_name(own_path, orig_fn_names[i]);
    }
    for (int i = 0; i < n_structs; i++) {
        mod->structs.items[i]->name = qualify_name(own_path, orig_struct_names[i]);
    }
    for (int i = 0; i < n_enums; i++) {
        mod->enums.items[i]->name = qualify_name(own_path, orig_enum_names[i]);
    }
    for (int i = 0; i < n_vals; i++) {
        mod->vals.items[i]->name = qualify_name(own_path, orig_val_names[i]);
    }

    SelfQualifyCtx ctx = {own_path, orig_fn_names, n_fns, orig_struct_names, n_structs, orig_enum_names, n_enums, orig_val_names, n_vals, imports, n_imports, 0};
    self_qualify_walk_module(mod, &ctx);

    free(orig_fn_names);
    free(orig_struct_names);
    free(orig_enum_names);
    free(orig_val_names);
}

/* ---- pass (b): resolve cross-module (dotted) references, enforcing pub ---- */

typedef struct {
    Loader *ldr;
    Module *mod; /* whose `use` list gives meaning to a qualifier */
} CrossRefCtx;

/* Splits "qualifier.rest" on the first '.' into two freshly-allocated
 * strings; caller frees both. */
static void split_qualified(const char *dotted, char **qualifier_out, char **rest_out) {
    const char *dot = strchr(dotted, '.');
    size_t qlen = (size_t)(dot - dotted);
    *qualifier_out = ziman_xmalloc(qlen + 1);
    memcpy(*qualifier_out, dotted, qlen);
    (*qualifier_out)[qlen] = '\0';
    *rest_out = ziman_xstrdup(dot + 1);
}

/* Does this chain of field accesses spell exactly the dotted name `q`?
 *
 * `model.patient` arrives as field_access(ident "model", "patient") rather than as one string -- a
 * *call* keeps its callee dotted and flat, but a field access is a tree -- so recognising a dotted
 * qualifier means walking the tree against the name.
 *
 * **It walks the name, not the tree, and that is the whole point.** The first version of this built
 * the chain's string and handed it to `find_use`, which re-materialised the entire prefix at every
 * recursion level: one call on a depth-k chain copied O(k^2) bytes, and the caller below invokes it
 * once per node, so `a.b.b.b...` cost O(N^3). Measured on 2026-12-15: an 8 KB file of one such chain
 * took **6.43 s** under `--check`, against 0.00 s the day before -- a regression this function's own
 * first draft introduced, found by the C review's fuzzer two commits later. Comparing against a
 * qualifier instead is bounded by the qualifier's length, which is a handful of segments, so the
 * cost no longer depends on the chain's depth at all.
 *
 * The last segment is compared first, so a node that matches nothing -- almost every node --
 * fails on one `strcmp` and stops. */
static int chain_spells(const Expr *e, const char *q, size_t qlen) {
    if (e->kind == EXPR_IDENT) {
        size_t n = strlen(e->as.ident_name);
        return n == qlen && memcmp(e->as.ident_name, q, qlen) == 0;
    }
    if (e->kind != EXPR_FIELD_ACCESS) return 0;
    size_t cut = qlen;
    while (cut > 0 && q[cut - 1] != '.') cut--;
    if (cut == 0) return 0;                       /* no dot left: the name is shorter than the chain */
    const char *field = e->as.field_access.field_name;
    size_t flen = qlen - cut;
    if (strlen(field) != flen || memcmp(field, q + cut, flen) != 0) return 0;
    return chain_spells(e->as.field_access.base, q, cut - 1);
}

/* The import whose qualifier this whole chain spells, or NULL. The exact-match counterpart of
 * `find_use_split`, for the one place where the base *is* the qualifier. */
static UseDecl *find_use_for_chain(Module *mod, const Expr *base) {
    for (int i = 0; i < mod->uses.count; i++) {
        UseDecl *u = &mod->uses.items[i];
        if (u->qualifier == NULL) continue;
        if (chain_spells(base, u->qualifier, strlen(u->qualifier))) return u;
    }
    return NULL;
}

/* Is `prefix` a whole-segment prefix of `s`? "model" is one of "model.patient.X" and not one of
 * "models.X" -- the '.' is what stops a qualifier matching a longer name that merely starts the
 * same way, and leaving it out is how `model` would have swallowed `modelling.X`. */
static int segment_prefix(const char *prefix, const char *s) {
    size_t n = strlen(prefix);
    return strncmp(s, prefix, n) == 0 && s[n] == '.';
}

/* The import a dotted reference names, and what follows its qualifier.
 *
 * **The split is not on the first '.'**, because a qualifier may itself be dotted since the
 * `use model/patient as model.patient` form landed: `model.patient.Patient` is the `Patient` of
 * the import bound as `model.patient` where that import exists, and module `model`'s
 * `patient.Patient` where instead *that* one does. The longest qualifier wins.
 *
 * That tie-break is a formality rather than a rule anyone has to hold in their head, because
 * `refuse_overlapping_qualifiers` below rejects the only arrangement in which two imports could
 * both match -- one qualifier being a segment prefix of another's. At most one import matches
 * here; taking the longest simply keeps the function total if that check is ever relaxed.
 *
 * Returns NULL when nothing matches, having still filled the two out-parameters with the
 * first-dot split, which is the qualifier every diagnostic on this path names. */
static UseDecl *find_use_split(Module *mod, const char *dotted, char **qualifier_out, char **rest_out) {
    UseDecl *best = NULL;
    size_t best_len = 0;
    for (int i = 0; i < mod->uses.count; i++) {
        UseDecl *u = &mod->uses.items[i];
        /* A per-name `use path.Name` has qualifier == NULL -- it was never meant to be usable as a
         * `qualifier.thing` prefix, so it can never match here. */
        if (u->qualifier == NULL) continue;
        if (!segment_prefix(u->qualifier, dotted)) continue;
        size_t n = strlen(u->qualifier);
        if (best == NULL || n > best_len) { best = u; best_len = n; }
    }
    if (best != NULL) {
        *qualifier_out = ziman_xstrdup(best->qualifier);
        *rest_out = ziman_xstrdup(dotted + best_len + 1);
        return best;
    }
    split_qualified(dotted, qualifier_out, rest_out);
    return NULL;
}

/* `p.to_string()` parses as a call into a module named `p`. The most common
 * reason there is no such module is that `p` is a value and the author
 * reached for a method, which Ziman doesn't have -- so say that first, with
 * the function-call form that does work.
 *
 * Since C15 this is no longer raised for a field holding a function value: the type checker resolves
 * `p.member(...)` to that field and calls it, so the advice C9 added here about binding the field to a val
 * first has been removed again -- it described a workaround that is no longer needed. What is left is the
 * case this pass can still be sure about: the qualifier is neither an imported module nor a local with a
 * callable field, so either a free function was meant or a `use` is missing. */
/* The parsed prelude, kept for method_call_hint alone: it is the honest answer to "is there such a
 * function", the same source `--api builtins` prints from and for the same reason main.c records
 * there -- typecheck.c's BUILTINS_NO_NAMED_ARGS is the subset taking no named arguments, not the
 * builtins, and an incomplete answer to "what exists" reads as "it does not". NULL while the
 * prelude itself is being parsed (parser.c reports chained calls during its own parse), and the
 * hint then falls back to naming the call *form* exactly as it always did. */
static Module *g_prelude_for_hints = NULL;

static int prelude_has_function(const char *name) {
    if (g_prelude_for_hints == NULL) return -1;  /* unknown, not absent */
    for (int i = 0; i < g_prelude_for_hints->functions.count; i++) {
        FunctionDecl *f = g_prelude_for_hints->functions.items[i];
        if (f->visibility != VIS_PUBLIC && !fn_is_global_vocabulary(f)) continue;
        if (strcmp(f->name, name) == 0) return 1;
    }
    return 0;
}

/* The free-function form for a member a model reached for with method syntax, written against
 * `qualifier` as the receiver. Factored out of ziman_report_unknown_module_call so the chained-call
 * diagnostic (ziman_report_method_chain_call, added for F50) names the same measured functions --
 * those entries exist because naming the wrong one costs the reader a round, and that is just as
 * true when the receiver is an expression as when it is a variable. */
static int method_call_hint(const char *member, const char *qualifier, char *hint, size_t cap) {
    if (strcmp(member, "to_string") == 0 || strcmp(member, "toString") == 0 || strcmp(member, "to_str") == 0) {
        snprintf(hint, cap, "str(%s)", qualifier);
    } else if (strcmp(member, "len") == 0 || strcmp(member, "length") == 0 || strcmp(member, "size") == 0) {
        snprintf(hint, cap, "len(%s)", qualifier);
    } else if (strcmp(member, "push") == 0 || strcmp(member, "append") == 0) {
        snprintf(hint, cap, "%s = push(%s, item)", qualifier, qualifier);
        /* The names below were measured, not guessed: each is one a cold model reached for in the
         * 2026-10-09 benchmark runs, where the bare `member(qualifier, ...)` fallback below sent it
         * to a function that does not exist (`lines`) or cannot take the receiver (`join`, which is
         * a path join over strings, not a separator join over a list). A hint that names the wrong
         * function is worse than one that names none, because the reader spends a round finding out
         * (docs/reviews/llm-benchmark-2026-10-09.md, tasks.md F28). */
    } else if (strcmp(member, "lines") == 0) {
        snprintf(hint, cap, "lines(%s)", qualifier);
    } else if (strcmp(member, "join") == 0) {
        snprintf(hint, cap, "array_join(%s, sep) (the builtin 'join' is a path join over strings)", qualifier);
    } else if (strcmp(member, "sort") == 0 || strcmp(member, "sorted") == 0) {
        snprintf(hint, cap, "array_sort<T>(%s)", qualifier);
    } else if (strcmp(member, "keys") == 0) {
        snprintf(hint, cap, "map_keys(%s), which answers a Set (set_items turns it into an array)", qualifier);
    } else if (strcmp(member, "values") == 0) {
        snprintf(hint, cap, "map_values(%s)", qualifier);
    } else if (strcmp(member, "reverse") == 0 || strcmp(member, "reversed") == 0) {
        snprintf(hint, cap, "array_reverse(%s) for an array, or reverse_string(%s) for text", qualifier, qualifier);
    } else if (strcmp(member, "sum") == 0) {
        snprintf(hint, cap, "array_sum(%s) for ints, or array_fold for anything else", qualifier);
    } else {
        /* The free-function *form*, not a claim that such a function exists -- this pass has no
         * scope to look the name up in, and the measured cases above are where guessing wrong
         * actually cost something. An earlier version hedged with "if there is such a function",
         * which read as noise in the common case where the guess is right (`s.trim()`). */
        snprintf(hint, cap, "%s(%s, ...)", member, qualifier);
        /* F92: the one case where the form is not enough. Until now this named `member(q, ...)`
         * unconditionally, as "the form, not a claim that such a function exists" -- and the second
         * instance of round 2 shows what that costs when the claim is read as one: `a.iter()` was
         * answered with `iter(a, ...)`, there is no `iter`, and that run spent 194 compiler
         * invocations before concluding `Iter<T>` was "unreachable from source" when
         * `iter` exists. So the form is still named when the function is real, and the
         * absence is named when it is not. The earlier hedge this file removed ("if there is such a
         * function") was noise because it fired on the common case where the guess is right; this
         * fires only when the guess is known to be wrong. */
        return prelude_has_function(member) == 0 ? 0 : 1;
    }
    return 1;
}

/* `expr.member(...)` where the receiver is not a plain variable -- a chained method call
 * (`s.to_upper().len()`), or one on an index or a nested field (`hs[0].go(1)`, `o.inner.go(1)`).
 * Only `name.member(...)` reaches parse_primary's qualified-call path; everything else became a
 * field access that no `(` could follow, so the whole family used to fail as a bare
 * `expected ')', found '('` from several tokens away. Two of ten cold attempts in the 2026-10-10
 * benchmark wave wrote a chain and neither ever saw the "Ziman has no methods" sentence, which is
 * backwards: chaining is the *more* common shape in the training distribution, so the likelier
 * mistake was getting the worse message (tasks.md F50, F49).
 *
 * Both readings are named because the parser cannot tell them apart and both are true. If a method
 * was meant, there are none, and the fix is to nest the calls or bind each step. If `member` is a
 * field holding a function value, that is real (C15) but callable only on a plain variable today --
 * `o.inner.go(1)` and `hs[0].go(1)` are both still syntax errors -- so binding the receiver is the
 * fix for that reading too, which makes one sentence serve both. */
void ziman_report_method_chain_call(const char *member, int line, int col) {
    char hint[160];
    if (!method_call_hint(member, "v", hint, sizeof hint)) {
        /* **"There is no function named X" is only half the story, and for a field it is the wrong
         * half.** (P1-13 of docs/reviews/language-design-review-2026-12-14.md.)
         *
         * `p.band.draw(4)`, where `draw` is a `fn(int) -> int` field on `Band`, got this branch and
         * was told there is no function named 'draw' -- when `draw` is exactly what is being named,
         * the compiler knows `p.band`'s type, and the call is legal one level up (`b.draw(4)`
         * works, which is what L2 fixed). The review calls it a revert to the misleading form the
         * previous review complained about, and it is right: this pass has no types, so the first
         * reading it offered was the only one it was sure of, and that reading is false here.
         *
         * Both readings are now named in both branches. The branch below has always said it; this
         * one said only the half that happens to be checkable from the prelude's name list. */
        ziman_error("syntax", line, col,
                    "Ziman has no methods, so '.%s(...)' cannot be called on the result of an expression -- a "
                    "function takes its receiver as an argument instead, and there is no function named '%s' "
                    "either ('ziman --api builtins' lists the ones that need no 'use', and "
                    "'ziman --api <module>' a module's own). If '%s' is a struct field holding a function "
                    "value, that is callable -- but only on a plain variable, so bind the inner expression "
                    "with 'val v = ...' and write 'v.%s(...)'",
                    member, member, member, member);
    }
    ziman_error("syntax", line, col,
                "Ziman has no methods, so '.%s(...)' cannot be called on the result of an expression -- a "
                "function takes its receiver as an argument instead: bind the inner expression with "
                "'val v = ...' and write '%s', or nest the calls directly. (If '%s' is a struct field "
                "holding a function value, that is callable too, but only on a plain variable, so the same "
                "binding is the fix.)",
                member, hint, member);
}

/* **A name the library says it is also called.** A function's doc comment may end with one line,
 *
 *     // Also called: stringify, dumps, marshal.
 *
 * directly above its `pub fn`, listing names other languages give the same operation. The 2026-12-21
 * rounds 2 and 2b (docs/reviews/benchmark/runs/) lost 17 and 13 calls to `json.stringify`,
 * `dumps`, `serialize` and the like for `json.format` -- names no prefix, misspelling or shared word
 * can reach, because what the reader knows is another language's vocabulary, not this library's.
 * Only the library's author can say that two names are the same operation, so the library says it,
 * in the place `--api` and the generated reference already print. Bundled modules only; the answer
 * is the function's bare name, or NULL. */
static char *declared_alias(const char *module, const char *name) {
    char *src = corelib_whole_source_for(module);
    if (src == NULL) return NULL;
    char *answer = NULL;
    size_t name_len = strlen(name);
    static const char marker[] = "// Also called: ";
    for (const char *hit = strstr(src, marker); hit != NULL && answer == NULL; hit = strstr(hit + 1, marker)) {
        if (hit != src && hit[-1] != '\n') continue;
        const char *eol = strchr(hit, '\n');
        if (eol == NULL) break;
        /* The very next line must declare the function, or the line belongs to nothing. */
        const char *decl = eol + 1;
        if (strncmp(decl, "pub ", 4) != 0) continue;
        decl += 4;
        if (strncmp(decl, "native ", 7) == 0) decl += 7;
        if (strncmp(decl, "fn ", 3) != 0) continue;
        decl += 3;
        size_t fn_len = 0;
        while (decl[fn_len] == '_' || (decl[fn_len] >= 'a' && decl[fn_len] <= 'z') || (decl[fn_len] >= 'A' && decl[fn_len] <= 'Z') ||
               (decl[fn_len] >= '0' && decl[fn_len] <= '9'))
            fn_len++;
        for (const char *w = hit + sizeof marker - 1; w < eol;) {
            while (w < eol && (*w == ' ' || *w == ',' || *w == '.')) w++;
            const char *e = w;
            while (e < eol && *e != ',' && *e != '.' && *e != ' ') e++;
            if ((size_t)(e - w) == name_len && strncmp(w, name, name_len) == 0 && fn_len > 0) {
                answer = ziman_xmalloc(fn_len + 1);
                memcpy(answer, decl, fn_len);
                answer[fn_len] = '\0';
                break;
            }
            w = e;
        }
    }
    free(src);
    return answer;
}

/* Whether two names share one whole `_`-separated word, connectives aside. For the module-function
 * "did you mean": `encode` and `query_encode` share `encode` with `percent_encode`. */
static int is_connective(const char *w, size_t n) {
    static const char *const words[] = {"to", "of", "from", "by", "as", "is", "a", "an", "the", "get", "set",
                                        "new", "with", "for", "in", "and", "or", "on", "at", "into"};
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        if (strlen(words[i]) == n && strncmp(words[i], w, n) == 0) return 1;
    }
    return 0;
}

/* Whether `name` has the whole `_`-separated word `w` (`n` bytes). */
static int has_word(const char *name, const char *w, size_t n) {
    const char *r = name;
    while (*r) {
        const char *t = strchr(r, '_');
        size_t m = t != NULL ? (size_t)(t - r) : strlen(r);
        if (m == n && strncmp(w, r, n) == 0) return 1;
        if (t == NULL) break;
        r = t + 1;
    }
    return 0;
}

/* Whether the only thing `name` says, connectives aside, is a primitive type: `get_int`,
 * `as_string`. Every module that reads values has one, so the name does not say which module. */
static int names_only_a_primitive(const char *name) {
    static const char *const types[] = {"int", "float", "bool", "string"};
    int seen = 0;
    for (const char *p = name; *p;) {
        const char *q = strchr(p, '_');
        size_t n = q != NULL ? (size_t)(q - p) : strlen(p);
        if (n > 0 && !is_connective(p, n)) {
            int is_type = 0;
            for (size_t i = 0; i < sizeof types / sizeof types[0]; i++) {
                if (strlen(types[i]) == n && strncmp(types[i], p, n) == 0) is_type = 1;
            }
            if (!is_type) return 0;
            seen = 1;
        }
        if (q == NULL) break;
        p = q + 1;
    }
    return seen;
}

/* Whether `name` begins with the words of `guess`, wherever each of them puts its underscores:
 * `local_date` begins `localdate_of`. It must stop at the end of a word of `name`, so it does not
 * begin `localdatetime_of`. */
static int begins_with_words(const char *name, const char *guess) {
    size_t matched = 0;
    for (;;) {
        while (*guess == '_') guess++;
        if (*guess == '\0') return matched > 1 && (*name == '_' || *name == '\0');
        while (*name == '_') name++;
        if (*name != *guess) return 0;
        name++;
        guess++;
        matched++;
    }
}

/* `rare(w, n, env)` decides whether a shared word is worth offering; NULL accepts every word. */
static int shares_a_word(const char *a, const char *b, int (*rare)(const char *, size_t, void *), void *env) {
    const char *p = a;
    while (*p) {
        const char *q = strchr(p, '_');
        size_t n = q != NULL ? (size_t)(q - p) : strlen(p);
        if (n > 1 && !is_connective(p, n) && (rare == NULL || rare(p, n, env))) {
            const char *r = b;
            while (*r) {
                const char *t = strchr(r, '_');
                size_t m = t != NULL ? (size_t)(t - r) : strlen(r);
                if (m == n && strncmp(p, r, n) == 0) return 1;
                if (t == NULL) break;
                r = t + 1;
            }
        }
        if (q == NULL) break;
        p = q + 1;
    }
    return 0;
}

/* Appends " -- 'NAME' is in module 'M'" (up to three modules) when another bundled module declares
 * `pub fn NAME`. A text search over the embedded sources: it runs only on the way to an error. */
static int name_in_other_modules(const char *name, const char *except, char *out, size_t room) {
    const char *found[3];
    int n = 0;
    size_t name_len = strlen(name);
    for (int i = 0; i < corelib_module_count() && n < 3; i++) {
        const char *m = corelib_module_name(i);
        if (strcmp(m, except) == 0) continue;
        char *src = corelib_whole_source_for(m);
        if (src == NULL) continue;
        /* `pub fn NAME` or `pub native fn NAME` at the start of a line -- `encoding.base64_encode`
         * is native, and the first version of this search, reading `pub fn ` only, named `crypto`
         * for it and missed `encoding`. */
        for (const char *hit = strstr(src, "pub "); hit != NULL; hit = strstr(hit + 1, "pub ")) {
            if (hit != src && hit[-1] != '\n') continue;
            const char *nm = hit + 4;
            if (strncmp(nm, "native ", 7) == 0) nm += 7;
            if (strncmp(nm, "fn ", 3) != 0) continue;
            nm += 3;
            if (strncmp(nm, name, name_len) == 0 && (nm[name_len] == '(' || nm[name_len] == '<')) {
                found[n++] = m;
                break;
            }
        }
        free(src);
    }
    if (n == 0) return 0;
    int at = snprintf(out, room, " -- '%s' is in %s ", name, n == 1 ? "module" : "modules");
    for (int i = 0; i < n && at < (int)room; i++) {
        const char *sep = i == 0 ? "" : (i == n - 1 ? " and " : ", ");
        at += snprintf(out + at, room - at, "%s'%s'", sep, found[i]);
    }
    return at < (int)room ? at : (int)room - 1;
}

void ziman_report_unknown_module_call(const char *qualifier, const char *member, int line, int col) {
    char hint[160];
    if (!method_call_hint(member, qualifier, hint, sizeof hint)) {
        ziman_error("module", line, col,
                    "'%s.%s(...)': '%s' is not an imported module, and Ziman has no methods -- a function takes "
                    "its receiver as an argument instead, but there is no function named '%s': 'ziman --api "
                    "builtins' lists the ones that need no 'use' (and if '%s' should be a module, add 'use %s')",
                    qualifier, member, qualifier, member, qualifier, qualifier);
    }
    ziman_error("module", line, col,
                "'%s.%s(...)': '%s' is not an imported module, and Ziman has no methods -- if '%s' is a value, call a function on it instead, e.g. %s "
                "(if '%s' should be a module, add 'use %s')",
                qualifier, member, qualifier, qualifier, hint, qualifier, qualifier);
}

/* Today's whole definition of a "package" for VIS_INTERNAL visibility (see Visibility's own
 * doc comment in ast.h): the bundled standard library is one package, a project is another --
 * `Module.is_corelib`, set once in load_module/load_module_graph from the same `from_disk` check
 * that already decides whether to stamp a declaration's `source_file`. Deliberately coarse (a
 * whole project is one package today, not sub-divided by directory -- see the docs/design/journal/ entry
 * for why a directory-based boundary would have actually broken the motivating case,
 * `net.zm`/`lib/core` and `client.zm`/`lib/http` sharing internals across different
 * directories). Meant to be the one place a future manifest-based package/crate system redefines
 * -- comparing package identities instead of this one flag -- without `internal` itself, or any
 * of its call sites below, needing to change. */
static int same_package(Module *a, Module *b) { return a->is_corelib == b->is_corelib; }

static int visibility_allows(Visibility v, Module *from, Module *target) {
    if (v == VIS_PUBLIC) return 1;
    if (v == VIS_PRIVATE) return 0;
    return same_package(from, target);
}

/* Whether `target->functions.items[idx]` is the first visible function with its bare name. A
 * module's overloads are separate declarations of one name -- `toml` has three `parse` -- and the
 * module-function message counts and lists NAMES: the 2026-12-21 round 2c met "it has
 * 'default_charset', 'parse', 'parse', 'parse' and 'format'". */
static const char *bare_name_of(const char *name) {
    const char *bare = strstr(name, "::");
    return bare != NULL ? bare + 2 : name;
}

typedef struct {
    Module *target;
    Module *from;
} WordScope;

/* **A shared word says something only when few names carry it** (2026-12-22, the "hint
 * strictness" left open on 2026-12-21). `url.encode` -> `percent_encode` is right: `encode` is in
 * one of `url`'s two names. `encoding.query_encode` was offered `base2_encode`, `base16_encode`,
 * `base32_encode` and `base64_encode`, every one wrong: there `encode` is in half the module, so
 * sharing it says nothing about which. A word carried by more than two of the module's visible
 * functions is not offered, and the message falls through to the module's list or `--api`. */
static int first_of_its_name(Module *target, Module *from, int idx);
static int rare_in_module(const char *w, size_t n, void *env) {
    WordScope *scope = env;
    int carriers = 0;
    for (int i = 0; i < scope->target->functions.count; i++) {
        FunctionDecl *cand = scope->target->functions.items[i];
        if (!visibility_allows(cand->visibility, scope->from, scope->target)) continue;
        if (!first_of_its_name(scope->target, scope->from, i)) continue;
        const char *bare = strstr(cand->name, "::");
        bare = bare != NULL ? bare + 2 : cand->name;
        if (has_word(bare, w, n) && ++carriers > 2) return 0;
    }
    return 1;
}

static int first_of_its_name(Module *target, Module *from, int idx) {
    const char *bare = bare_name_of(target->functions.items[idx]->name);
    for (int j = 0; j < idx; j++) {
        FunctionDecl *other = target->functions.items[j];
        if (!visibility_allows(other->visibility, from, target)) continue;
        if (strcmp(bare_name_of(other->name), bare) == 0) return 0;
    }
    return 1;
}

/* The tail of the "is private"/"is internal" error message, past "<kind> '<name>' in module
 * '<path>' is " -- only ever called once visibility_allows has already said no, so `v` is never
 * VIS_PUBLIC here. */
static const char *visibility_violation_reason(Visibility v) {
    return v == VIS_PRIVATE ? "private (add 'pub' to export it)"
                             : "internal to its own package (not visible from a different one; add 'pub' to export it more broadly)";
}

static char *resolve_function_ref(CrossRefCtx *ctx, const char *dotted, int line, int col) {
    char *qualifier, *rest;
    UseDecl *u = find_use_split(ctx->mod, dotted, &qualifier, &rest);
    if (u == NULL) {
        ziman_report_unknown_module_call(qualifier, rest, line, col);
    }
    Module *target = find_loaded(ctx->ldr, u->path);
    char *qualified = qualify_name(u->path, rest);
    FunctionDecl *found = NULL;
    for (int i = 0; i < target->functions.count; i++) {
        if (strcmp(target->functions.items[i]->name, qualified) == 0) { found = target->functions.items[i]; break; }
    }
    if (found == NULL) {
        /* A dead end before this: the message confirmed the negative and stopped, though the
         * module's whole function list is right here. In the 2026-10-09 benchmark pilot one run
         * brute-forced eight names (`write_file`, `writeFile`, `write_string`, `save`, `put`, ...)
         * before reaching `fs.write_text`, with no other way to recover the name -- library sources
         * being off limits is the point of that measurement, and is also the position any reader
         * without the docs open is in (docs/reviews/llm-benchmark-2026-10-09.md, tasks.md F28).
         * Edit distance alone does not solve this one, which is worth recording: `write` to
         * `write_text` is five inserts, well past the "strictly less than 3" cutoff the rest of the
         * compiler uses, so the closest *name* is not the answer. What a reader has actually got
         * right is the stem, and what they are missing is this library's suffix convention
         * (`_text`, `_bytes`, `_dir`). So prefix matches come first and several are offered -- the
         * choice between `read_text` and `read_bytes` is one a reader can make, while guessing that
         * a suffix exists at all is not. Edit distance is kept as the fallback for an ordinary
         * misspelling. Visible functions only, so a suggestion cannot fail for a second reason. */
        /* Before guessing at a misspelling: the name may exist in that module and simply not be a
         * function. `mod.NAME` reaches functions only, so `number.float_min_positive` -- a `pub
         * val` -- was answered with "module 'number' has no function 'float_min_positive'", which
         * sends the reader looking for a function that was never the point. The name is right; the
         * form is wrong, and `use number.float_min_positive` then the bare name is what works. Two
         * reviews asked for this separately (docs/reviews/tasks/ C20).
         *
         * Only vals are checked here. A struct or an enum in this position never reaches the loader
         * at all -- the parser stops first with "expected '{' or '.' after 'net.Socket'", which
         * already says what to do -- so a branch for either would be dead code. Checked both forms,
         * `net.Socket` and `net.Socket(1)`.
         *
         * Qualified exactly as `collect_named_imports` does it, so the two lookups agree. */
        char *qualified_other = qualify_name(u->path, rest);
        for (int i = 0; i < target->vals.count; i++) {
            if (strcmp(target->vals.items[i]->name, qualified_other) != 0) continue;
            if (!visibility_allows(target->vals.items[i]->visibility, ctx->mod, target)) break;
            /* **The call form only.** Reading `mod.NAME` works as of 2026-12-17 (P2-4, in the
             * EXPR_FIELD_ACCESS case below), so this message no longer says a val is unreachable
             * that way -- it said so until then, and that sentence became false the moment the
             * form started working. What is wrong here is the parentheses. */
            ziman_error("module", line, col,
                        "'%s' in module '%s' is a global val, not a function -- `%s.%s` reads it, "
                        "but it cannot be called",
                        rest, u->path, u->path, rest);
        }

        /* A declared alias first: it is the library's own statement, so it outranks every guess
         * below -- `json.to_string` would otherwise be offered `to_string_map` by prefix. */
        char *alias = declared_alias(u->path, rest);
        if (alias != NULL) {
            ziman_error("module", line, col, "module '%s' has no function '%s' -- this module calls it '%s'", u->path, rest,
                        alias);
        }
        const char *prefixed[4];
        int n_prefixed = 0;
        const char *best = NULL;
        int best_distance = 3;
        size_t rest_len = strlen(rest);
        int n_visible = 0;
        for (int i = 0; i < target->functions.count; i++) {
            FunctionDecl *cand = target->functions.items[i];
            if (!visibility_allows(cand->visibility, ctx->mod, target)) continue;
            if (!first_of_its_name(target, ctx->mod, i)) continue;
            n_visible++;
            const char *bare = strstr(cand->name, "::");
            bare = bare != NULL ? bare + 2 : cand->name;
            /* The same words with the underscores elsewhere count as a prefix too: `time.local_date`
             * was offered `http_date` and `parse_http_date` for the word `date` (2026-12-21 round
             * 2c), when the module spells those two words `localdate_of`, `localdate_now`. */
            if (((rest_len > 1 && strncmp(bare, rest, rest_len) == 0) || begins_with_words(bare, rest)) && n_prefixed < 4) {
                prefixed[n_prefixed++] = bare;
                continue;
            }
            int d = ziman_name_distance(rest, bare);
            if (d < best_distance) {
                best_distance = d;
                best = bare;
            }
        }
        /* **A shared whole word, when neither a prefix nor a misspelling matched.** The 2026-12-21
         * round 2 (docs/reviews/benchmark/runs/2026-12-21-round2-claude-code/) met this message 36
         * times and it offered something 4 times. The misses were not misspellings: `url.encode`,
         * `url.query_encode` and `url.encode_query` for `percent_encode`, `mime.from_extension` for
         * `of_extension`. What the reader had right was a WORD of the name, so a candidate sharing
         * one whole `_`-separated word is offered -- connectives like `to` and `of` excepted, since
         * sharing one of those says nothing. Only when nothing closer matched, so the prefix and
         * misspelling answers above stay exactly as they were. */
        /* **The other modules are asked only when this one had no close match**: `fs.write` offers
         * `write_text` and the rest, and adding "'write' is in module 'log' and 'net'" to that
         * would be true and useless. And **an exact compound name elsewhere outranks a shared
         * word here**: `encoding.percent_encode` is answered by `url`, not by `encoding`'s
         * `base2_encode` .. `base32_encode`, which share only the word `encode`. */
        char elsewhere[512];
        elsewhere[0] = '\0';
        /* **Compound names only.** Replaying round 2's 35 misses, every useful hit from the other
         * modules was a compound name (`percent_encode`, `base64_encode`) and every misleading one a
         * single word: `json.render` was answered "'render' is in modules 'template', 'metrics' and
         * 'pdf'", `json.write` with `log` and `net`. A one-word name is in many modules for
         * unrelated reasons, and a pointer at the wrong module is worse than none. `get_int` is a
         * one-word name in this sense: `db.get_int` was sent to `properties` and `ini` in rounds 2b
         * and 2c, when `db`'s own `sql_as_int` was there to offer. */
        if (n_prefixed == 0 && best == NULL && strchr(rest, '_') != NULL && !names_only_a_primitive(rest)) {
            name_in_other_modules(rest, u->path, elsewhere, sizeof elsewhere);
        }
        if (n_prefixed == 0 && best == NULL && elsewhere[0] == '\0') {
            for (int i = 0; i < target->functions.count && n_prefixed < 4; i++) {
                FunctionDecl *cand = target->functions.items[i];
                if (!visibility_allows(cand->visibility, ctx->mod, target)) continue;
                if (!first_of_its_name(target, ctx->mod, i)) continue;
                const char *bare = strstr(cand->name, "::");
                bare = bare != NULL ? bare + 2 : cand->name;
                WordScope scope = {target, ctx->mod};
                if (shares_a_word(rest, bare, rare_in_module, &scope)) prefixed[n_prefixed++] = bare;
            }
        }

        /* One message, built up, so the in-module suggestion and the other-module one can stand
         * together. The in-module wording is unchanged from before this was a buffer. */
        char msg[1024];
        int at = snprintf(msg, sizeof msg, "module '%s' has no function '%s'", u->path, rest);
        if (n_prefixed > 0) {
            at += snprintf(msg + at, sizeof msg - at, " -- did you mean ");
            for (int i = 0; i < n_prefixed && at < (int)sizeof msg; i++) {
                const char *sep = i == 0 ? "" : (i == n_prefixed - 1 ? " or " : ", ");
                at += snprintf(msg + at, sizeof msg - at, "%s'%s'", sep, prefixed[i]);
            }
            if (at < (int)sizeof msg) at += snprintf(msg + at, sizeof msg - at, "?");
        } else if (best != NULL) {
            at += snprintf(msg + at, sizeof msg - at, " -- did you mean '%s'?", best);
        }
        /* **The right name in the wrong module** (computed above). Round 2's agent wrote
         * `encoding.percent_encode` -- the exact name -- when the function is `url.percent_encode`,
         * was told only that `encoding` lacks it, never tried `url`, and hand-wrote 66 lines of
         * percent-encoding instead. Every bundled module's source is in the binary, so this is a
         * text search, done only on the way to an error. Up to three modules are named. */
        if (at < (int)sizeof msg) at += snprintf(msg + at, sizeof msg - at, "%s", elsewhere);
        /* **Nothing matched at all**: say where the names are instead of stopping. A small module
         * is listed outright (`url` has two functions, and four guesses there got no hint); a large
         * one is pointed at `--api`, because `json.dumps`/`stringify`/`serialize` for `json.format`
         * -- 17 of round 2's misses -- share no shape a rule can match. */
        if (n_prefixed == 0 && best == NULL && elsewhere[0] == '\0' && at < (int)sizeof msg) {
            if (n_visible > 0 && n_visible <= 8) {
                at += snprintf(msg + at, sizeof msg - at, " -- it has ");
                int k = 0;
                for (int i = 0; i < target->functions.count && at < (int)sizeof msg; i++) {
                    FunctionDecl *cand = target->functions.items[i];
                    if (!visibility_allows(cand->visibility, ctx->mod, target)) continue;
                    if (!first_of_its_name(target, ctx->mod, i)) continue;
                    const char *bare = strstr(cand->name, "::");
                    bare = bare != NULL ? bare + 2 : cand->name;
                    const char *sep = k == 0 ? "" : (k == n_visible - 1 ? " and " : ", ");
                    at += snprintf(msg + at, sizeof msg - at, "%s'%s'", sep, bare);
                    k++;
                }
            } else if (n_visible > 8) {
                at += snprintf(msg + at, sizeof msg - at, " -- `ziman --api %s` lists its %d functions", u->path, n_visible);
            }
        }
        ziman_error("module", line, col, "%s", msg);
    }
    if (!visibility_allows(found->visibility, ctx->mod, target)) {
        ziman_error("module", line, col, "function '%s' in module '%s' is %s", rest, u->path, visibility_violation_reason(found->visibility));
    }
    free(qualifier);
    free(rest);
    return qualified;
}

static char *resolve_type_ref(CrossRefCtx *ctx, const char *dotted, int line, int col) {
    char *qualifier, *rest;
    UseDecl *u = find_use_split(ctx->mod, dotted, &qualifier, &rest);
    if (u == NULL) {
        ziman_error("module", line, col, "no module imported under the name '%s' (add 'use %s')", qualifier, qualifier);
    }
    Module *target = find_loaded(ctx->ldr, u->path);
    char *qualified = qualify_name(u->path, rest);
    StructDecl *found = NULL;
    for (int i = 0; i < target->structs.count; i++) {
        if (strcmp(target->structs.items[i]->name, qualified) == 0) { found = target->structs.items[i]; break; }
    }
    if (found == NULL) {
        ziman_error("module", line, col, "module '%s' has no struct '%s'", u->path, rest);
    }
    if (!visibility_allows(found->visibility, ctx->mod, target)) {
        ziman_error("module", line, col, "struct '%s' in module '%s' is %s", rest, u->path, visibility_violation_reason(found->visibility));
    }
    free(qualifier);
    free(rest);
    return qualified;
}

/* Same shape as resolve_type_ref, but looking up an enum instead of a
 * struct -- the "does the loader's qualified-reference machinery need a
 * second dot for `qualifier.EnumName.Variant`" concern this used to raise
 * (see docs/roadmap/'s "Generics" Stage 4) was actually just this: the
 * *parser* needed a second dot's worth of grammar (parse_primary now
 * has it), but once `enum_name` itself is qualified to
 * `<module_path>::EnumName` here, `check_enum_access` in typecheck.c
 * needs nothing new -- `find_enum` already looks a name up in the one
 * flat, fully-qualified Module every module gets merged into. */
static char *resolve_enum_ref(CrossRefCtx *ctx, const char *dotted, int line, int col) {
    char *qualifier, *rest;
    UseDecl *u = find_use_split(ctx->mod, dotted, &qualifier, &rest);
    if (u == NULL) {
        ziman_error("module", line, col, "no module imported under the name '%s' (add 'use %s')", qualifier, qualifier);
    }
    Module *target = find_loaded(ctx->ldr, u->path);
    char *qualified = qualify_name(u->path, rest);
    EnumDecl *found = NULL;
    for (int i = 0; i < target->enums.count; i++) {
        if (strcmp(target->enums.items[i]->name, qualified) == 0) { found = target->enums.items[i]; break; }
    }
    if (found == NULL) {
        ziman_error("module", line, col, "module '%s' has no enum '%s'", u->path, rest);
    }
    if (!visibility_allows(found->visibility, ctx->mod, target)) {
        ziman_error("module", line, col, "enum '%s' in module '%s' is %s", rest, u->path, visibility_violation_reason(found->visibility));
    }
    free(qualifier);
    free(rest);
    return qualified;
}

/* Like resolve_type_ref, but for a *type-position* reference
 * (`val x: mod.Shape`), which -- unlike a struct literal's `type_name`,
 * always struct-shaped by construction (`Name { ... }` can only ever
 * build a struct) -- might actually name an enum: the parser always
 * provisionally builds TY_STRUCT for a qualified `mod.Name` the same way
 * it does for a bare one (see ast.h's Type comment), so this is the
 * dotted case's equivalent of the bare case's own struct-vs-enum
 * reclassification a few lines below. Mutates `t` directly (to TY_ENUM,
 * if that's what it turned out to be) instead of returning a name. */
static void resolve_type_or_enum_ref(Type *t, CrossRefCtx *ctx, int line, int col) {
    char *qualifier, *rest;
    UseDecl *u = find_use_split(ctx->mod, t->struct_name, &qualifier, &rest);
    if (u == NULL) {
        ziman_error("module", line, col, "no module imported under the name '%s' (add 'use %s')", qualifier, qualifier);
    }
    Module *target = find_loaded(ctx->ldr, u->path);
    char *qualified = qualify_name(u->path, rest);
    for (int i = 0; i < target->structs.count; i++) {
        if (strcmp(target->structs.items[i]->name, qualified) == 0) {
            if (!visibility_allows(target->structs.items[i]->visibility, ctx->mod, target)) {
                ziman_error("module", line, col, "struct '%s' in module '%s' is %s", rest, u->path,
                            visibility_violation_reason(target->structs.items[i]->visibility));
            }
            t->struct_name = qualified;
            free(qualifier);
            free(rest);
            return;
        }
    }
    for (int i = 0; i < target->enums.count; i++) {
        if (strcmp(target->enums.items[i]->name, qualified) == 0) {
            if (!visibility_allows(target->enums.items[i]->visibility, ctx->mod, target)) {
                ziman_error("module", line, col, "enum '%s' in module '%s' is %s", rest, u->path,
                            visibility_violation_reason(target->enums.items[i]->visibility));
            }
            retype_struct_as_enum(t, qualified);
            free(qualifier);
            free(rest);
            return;
        }
    }
    ziman_error("module", line, col, "module '%s' has no struct or enum '%s'", u->path, rest);
}

static void resolve_type_refs(Type *t, CrossRefCtx *ctx, int line, int col) {
    ZIMAN_STACK_CHECK();
    if (t->kind == TY_ARRAY) {
        resolve_type_refs(t->elem, ctx, line, col);
        return;
    }
    if (t->kind == TY_RESULT) {
        resolve_type_refs(t->elem, ctx, line, col);
        resolve_type_refs(t->elem_err, ctx, line, col);
        return;
    }
    if (t->kind == TY_CHANNEL || t->kind == TY_SET) {
        resolve_type_refs(t->elem, ctx, line, col);
        return;
    }
    if (t->kind == TY_MAP) {
        resolve_type_refs(t->elem, ctx, line, col);
        resolve_type_refs(t->elem_err, ctx, line, col);
        return;
    }
    if (t->kind == TY_FUNC) {
        for (int i = 0; i < t->type_args.count; i++) resolve_type_refs(&t->type_args.items[i], ctx, line, col);
        resolve_type_refs(t->elem, ctx, line, col);
        return;
    }
    /* An enum reclassified by pass (a) (a same-module or named-import `Listing<mod.Item>`) still has type arguments
     * that may be dotted: they are resolved here, or the alias `mod` is looked up later in a module that does not have it. */
    if (t->kind == TY_ENUM) {
        for (int i = 0; i < t->type_args.count; i++) resolve_type_refs(&t->type_args.items[i], ctx, line, col);
        return;
    }
    if (t->kind != TY_STRUCT) return;
    /* Same reasoning as self_qualify_type: a generic reference's own type
     * arguments need resolving independent of whether the base name does. */
    for (int i = 0; i < t->type_args.count; i++) {
        resolve_type_refs(&t->type_args.items[i], ctx, line, col);
    }
    if (strchr(t->struct_name, '.') != NULL) {
        resolve_type_or_enum_ref(t, ctx, line, col);
        return;
    }
    /* Not dotted -- either a dependency's own struct/enum (already
     * qualified and, if it was actually an enum, already reclassified by
     * pass (a)'s self_qualify_type), or a same-module reference in the
     * *entry* module, which never runs pass (a) at all (see
     * load_module_graph: it keeps its own bare names, so there's nothing
     * for that pass to qualify). Either way, a bare TY_STRUCT that's still
     * unreclassified here might actually mean an enum -- the parser can't
     * tell the two apart at parse time (see ast.h's Type comment), so this
     * is the last point that reliably can for the entry-module case. */
    for (int i = 0; i < ctx->mod->enums.count; i++) {
        if (strcmp(t->struct_name, ctx->mod->enums.items[i]->name) == 0) {
            retype_struct_as_enum(t, t->struct_name);
            return;
        }
    }
    /* Or a third case the two above don't cover: a bare reference to a
     * prelude enum (`Option<T>`) from some *other* module's own
     * declaration -- `ctx->mod` above is that module's own (empty, in
     * this case) enum list, never the prelude's, since the prelude isn't
     * a dependency reached through any `use`. Checked last, after a
     * module's own enums, so a module could in principle still shadow
     * the name with its own same-named enum (not that any should).
     * `ldr->prelude_mod` is only NULL while the prelude module is
     * resolving *its own* cross-references (load_module_graph calls
     * resolve_cross_refs on it before assigning this field, since it's
     * what that very call is in the middle of producing) -- correctly a
     * no-op then, since a bare struct reference inside the prelude that
     * wasn't already found among the prelude's own enums above (`ctx->mod`
     * there being the prelude module itself, in that case) genuinely is a
     * struct (`MutableString`), not a second, redundant place to look. */
    if (ctx->ldr->prelude_mod != NULL) {
        for (int i = 0; i < ctx->ldr->prelude_mod->enums.count; i++) {
            if (strcmp(t->struct_name, ctx->ldr->prelude_mod->enums.items[i]->name) == 0) {
                retype_struct_as_enum(t, t->struct_name);
                return;
            }
        }
    }
}

static void resolve_stmt_refs(Stmt *s, CrossRefCtx *ctx);

static void resolve_expr_refs(Expr *e, CrossRefCtx *ctx) {
    for (int i = 0; i < e->fn_ref_type_args.count; i++) resolve_type_refs(&e->fn_ref_type_args.items[i], ctx, e->line, e->col);
    switch (e->kind) {
        case EXPR_INT: case EXPR_FLOAT: case EXPR_BIGINT: case EXPR_DECIMAL: case EXPR_BYTE: case EXPR_STRING: case EXPR_BOOL: case EXPR_UNIT: case EXPR_IDENT:
            break;
        case EXPR_UNARY:
            resolve_expr_refs(e->as.unary.operand, ctx);
            break;
        case EXPR_BINARY:
            resolve_expr_refs(e->as.binary.left, ctx);
            resolve_expr_refs(e->as.binary.right, ctx);
            break;
        case EXPR_CALL:
            if (strchr(e->as.call.callee, '.') != NULL) {
                /* If the qualifier is not a module this file imported, it may still be a local holding a
                 * struct with a function-typed field (`handler.run(21)`). Only the type checker knows,
                 * so the call is left exactly as written and marked; check_call either resolves it to a
                 * field or calls ziman_report_unknown_module_call itself, so the diagnostic is as good
                 * as it was before this became possible. */
                char *q, *rest;
                UseDecl *qu = find_use_split(ctx->mod, e->as.call.callee, &q, &rest);
                if (strcmp(q, "prelude") == 0 && qu == NULL) {
                    /* `prelude.format(...)` -- the one qualifier that names no module. It reaches
                     * the implicit namespace past a declaration of the author's own that has taken
                     * the bare name, which is otherwise unreachable: `self_qualify_module` has
                     * already rewritten this module's own `format` to `<path>::format`, and it
                     * skipped this node precisely because the callee was dotted, so dropping the
                     * qualifier here leaves a bare name that cannot match it. The flag is what
                     * stops the *entry* module's shadow from matching, there being no path prefix
                     * to tell the two apart there.
                     *
                     * `find_use` is still consulted first, so a module a program really did import
                     * under the name `prelude` keeps working and keeps winning. */
                    e->as.call.callee = rest;
                    e->as.call.prelude_qualified = 1;
                    rest = NULL; /* now owned by the node */
                } else if (qu == NULL) {
                    e->as.call.unresolved_qualifier = 1;
                } else {
                    e->as.call.callee = resolve_function_ref(ctx, e->as.call.callee, e->line, e->col);
                }
                free(q);
                free(rest);
            }
            for (int i = 0; i < e->as.call.type_args.count; i++) resolve_type_refs(&e->as.call.type_args.items[i], ctx, e->line, e->col);
            for (int i = 0; i < e->as.call.args.count; i++) resolve_expr_refs(e->as.call.args.items[i], ctx);
            break;
        case EXPR_CAST:
            resolve_expr_refs(e->as.cast.operand, ctx);
            resolve_type_refs(&e->as.cast.target_type, ctx, e->line, e->col);
            break;
        case EXPR_ARRAY_LIT:
            for (int i = 0; i < e->as.array_lit.elements.count; i++) resolve_expr_refs(e->as.array_lit.elements.items[i], ctx);
            break;
        case EXPR_INDEX:
            resolve_expr_refs(e->as.index.array, ctx);
            resolve_expr_refs(e->as.index.index, ctx);
            break;
        case EXPR_STRUCT_LIT:
            if (strchr(e->as.struct_lit.type_name, '.') != NULL) {
                e->as.struct_lit.type_name = resolve_type_ref(ctx, e->as.struct_lit.type_name, e->line, e->col);
            }
            for (int i = 0; i < e->as.struct_lit.type_args.count; i++) resolve_type_refs(&e->as.struct_lit.type_args.items[i], ctx, e->line, e->col);
            for (int i = 0; i < e->as.struct_lit.fields.count; i++) resolve_expr_refs(e->as.struct_lit.fields.items[i].value, ctx);
            break;
        case EXPR_FIELD_ACCESS:
            resolve_expr_refs(e->as.field_access.base, ctx);
            /* `module.name` with no call parens: maybe a public function of an
             * imported module used as a value. Only a candidate -- a local
             * variable named like the qualifier wins in the type checker, and
             * a name that isn't a function is left as ordinary field access. */
            {
                /* The whole base must be the qualifier, so this is an exact match and not the
                 * longest-prefix one `find_use_split` does: in `model.patient.helper` the base is
                 * `model.patient` and the field is the name being reached. Nothing is allocated
                 * here -- see `chain_spells` for why that matters. */
                UseDecl *u = find_use_for_chain(ctx->mod, e->as.field_access.base);
                if (u != NULL) {
                    Module *target = find_loaded(ctx->ldr, u->path);
                    char *qualified = qualify_name(u->path, e->as.field_access.field_name);
                    int found = 0, is_not_visible = 0;
                    Visibility found_vis = VIS_PRIVATE;
                    for (int i = 0; i < target->functions.count; i++) {
                        if (strcmp(target->functions.items[i]->name, qualified) == 0) {
                            found = 1;
                            found_vis = target->functions.items[i]->visibility;
                            if (visibility_allows(found_vis, ctx->mod, target)) e->fn_ref_name = qualified;
                            else is_not_visible = 1;
                            break;
                        }
                    }
                    if (!found || is_not_visible) {
                        /* Not a usable function. If the qualifier really is a
                         * local variable this is ordinary field access and the
                         * hint is never shown; if it is not, this is the
                         * message the author needs instead of "undefined
                         * variable 'util'". A leading '!' marks it as a hint. */
                        const char *field = e->as.field_access.field_name;
                        /* What the name actually is, when it is something. `mod.NAME` reaches
                         * functions only, so a `pub val` was reported as "module has no function",
                         * which sends the reader hunting for a function that was never there --
                         * `number.float_min_positive` being the live example. The name is right and
                         * the form is wrong (C20). Vals only: a struct or enum here is a parser
                         * error before this runs, with a message that already says what to do. */
                        int is_val = 0;
                        const char *val_name = NULL;
                        for (int i = 0; i < target->vals.count && !found && !is_val; i++) {
                            if (strcmp(target->vals.items[i]->name, qualified) == 0 &&
                                visibility_allows(target->vals.items[i]->visibility, ctx->mod, target)) {
                                is_val = 1;
                                val_name = target->vals.items[i]->name;
                            }
                        }
                        /* **`mod.NAME` now reaches a global val, where it used to explain itself
                         * instead.** It was the only `pub` thing `mod.` could not reach -- a
                         * function, a struct and an enum all can -- and nothing ever said why
                         * (the 2026-12-14 language-design review's P2-4). C20 improved the message
                         * and left the form refused, so `use mod.NAME` was the only way in.
                         *
                         * The rewrite is the same one a bare reference already gets: the loader
                         * merges every module into one and self-qualifies these names, so a global
                         * val *is* an identifier carrying its qualified name by the time anything
                         * downstream looks (see typecheck.c's DeprecatedVal comment, which relies
                         * on exactly that). Turning the field access into that identifier is
                         * therefore not a special case for later passes to learn -- it produces
                         * the node they already handle.
                         *
                         * Safer than the bare form, not less safe: `self_qualify_expr`'s blind text
                         * substitution is what forces `check_no_val_shadowing` to forbid reusing a
                         * global val's name as any local anywhere in the module. `mod.NAME` says
                         * which module it means, so no local can be captured by accident. */
                        if (is_val) {
                            e->kind = EXPR_IDENT;
                            e->as.ident_name = (char *)val_name;
                            break;
                        }
                        size_t n = strlen(u->path) * 2 + strlen(field) * 3 + 160;
                        char *hint = ziman_xmalloc(n);
                        if (is_not_visible) {
                            snprintf(hint, n, "!function '%s' in module '%s' is %s", field, u->path,
                                     visibility_violation_reason(found_vis));
                        } else if (is_val) {
                            snprintf(hint, n,
                                     "!'%s' in module '%s' is a global val, not a function -- write `use %s.%s` and then `%s`",
                                     field, u->path, u->path, field, field);
                        } else {
                            snprintf(hint, n, "!module '%s' has no function '%s'", u->path, field);
                        }
                        e->fn_ref_name = hint;
                    }
                }
            }
            break;
        case EXPR_WITH:
            resolve_expr_refs(e->as.with_expr.base, ctx);
            for (int i = 0; i < e->as.with_expr.overrides.count; i++) resolve_expr_refs(e->as.with_expr.overrides.items[i].value, ctx);
            break;
        case EXPR_ENUM_ACCESS:
            if (strchr(e->as.enum_access.enum_name, '.') != NULL) {
                e->as.enum_access.enum_name = resolve_enum_ref(ctx, e->as.enum_access.enum_name, e->line, e->col);
            }
            for (int i = 0; i < e->as.enum_access.type_args.count; i++) resolve_type_refs(&e->as.enum_access.type_args.items[i], ctx, e->line, e->col);
            for (int i = 0; i < e->as.enum_access.args.count; i++) resolve_expr_refs(e->as.enum_access.args.items[i], ctx);
            break;
        case EXPR_TRY_UNWRAP:
            resolve_expr_refs(e->as.try_unwrap.inner, ctx);
            break;
        case EXPR_VALUE_BLOCK:
            resolve_stmt_refs(e->as.value_block.inner, ctx);
            break;
        case EXPR_LAMBDA: {
            FunctionDecl *lam = e->lambda_decl;
            for (int i = 0; i < lam->params.count; i++) resolve_type_refs(&lam->params.items[i].type, ctx, lam->params.items[i].line, lam->params.items[i].col);
            resolve_type_refs(&lam->return_type, ctx, lam->line, lam->col);
            resolve_stmt_refs(lam->body, ctx);
            break;
        }
    }
}

static void resolve_stmt_refs(Stmt *s, CrossRefCtx *ctx) {
    switch (s->kind) {
        case STMT_VAL: case STMT_VAR:
            if (s->as.decl.has_declared_type) resolve_type_refs(&s->as.decl.declared_type, ctx, s->line, s->col);
            resolve_expr_refs(s->as.decl.init, ctx);
            break;
        case STMT_ASSIGN:
            resolve_expr_refs(s->as.assign.value, ctx);
            break;
        case STMT_INDEX_ASSIGN:
            resolve_expr_refs(s->as.index_assign.target, ctx);
            resolve_expr_refs(s->as.index_assign.value, ctx);
            break;
        case STMT_IF:
            resolve_expr_refs(s->as.if_stmt.cond, ctx);
            resolve_stmt_refs(s->as.if_stmt.then_block, ctx);
            if (s->as.if_stmt.else_block != NULL) resolve_stmt_refs(s->as.if_stmt.else_block, ctx);
            break;
        case STMT_WHILE:
            resolve_expr_refs(s->as.while_stmt.cond, ctx);
            resolve_stmt_refs(s->as.while_stmt.body, ctx);
            break;
        case STMT_FOR:
            if (s->as.for_stmt.is_range) {
                resolve_expr_refs(s->as.for_stmt.range_start, ctx);
                resolve_expr_refs(s->as.for_stmt.range_end, ctx);
            } else {
                resolve_expr_refs(s->as.for_stmt.iterable, ctx);
            }
            resolve_stmt_refs(s->as.for_stmt.body, ctx);
            break;
        case STMT_BREAK:
        case STMT_CONTINUE:
            break; /* no sub-expressions */
        case STMT_SPAWN:
            if (strchr(s->as.spawn_stmt.callee, '.') != NULL) {
                s->as.spawn_stmt.callee = resolve_function_ref(ctx, s->as.spawn_stmt.callee, s->line, s->col);
            }
            for (int i = 0; i < s->as.spawn_stmt.type_args.count; i++) resolve_type_refs(&s->as.spawn_stmt.type_args.items[i], ctx, s->line, s->col);
            for (int i = 0; i < s->as.spawn_stmt.args.count; i++) resolve_expr_refs(s->as.spawn_stmt.args.items[i], ctx);
            if (s->as.spawn_stmt.on_error != NULL) resolve_expr_refs(s->as.spawn_stmt.on_error, ctx);
            break;
        case STMT_RETURN:
            if (s->as.ret.value != NULL) resolve_expr_refs(s->as.ret.value, ctx);
            break;
        case STMT_EXPR:
            resolve_expr_refs(s->as.expr_stmt.expr, ctx);
            break;
        case STMT_DEFER:
            resolve_expr_refs(s->as.defer_stmt.call, ctx);
            break;
        case STMT_SWITCH:
            resolve_expr_refs(s->as.switch_stmt.scrutinee, ctx);
            for (int i = 0; i < s->as.switch_stmt.arm_count; i++) resolve_stmt_refs(s->as.switch_stmt.arms[i].body, ctx);
            break;
        case STMT_BLOCK:
            for (int i = 0; i < s->as.block.stmts.count; i++) resolve_stmt_refs(s->as.block.stmts.items[i], ctx);
            break;
        case STMT_VALUE_BLOCK:
            if (s->as.value_block.has_declared_type) resolve_type_refs(&s->as.value_block.declared_type, ctx, s->line, s->col);
            resolve_stmt_refs(s->as.value_block.inner, ctx);
            break;
        case STMT_YIELD:
            resolve_expr_refs(s->as.yield_stmt.value, ctx);
            break;
    }
}

static void resolve_cross_refs(Loader *ldr, Module *mod) {
    CrossRefCtx ctx = {ldr, mod};
    for (int i = 0; i < mod->functions.count; i++) {
        FunctionDecl *fn = mod->functions.items[i];
        ziman_set_error_context(fn->derived_from);
        for (int pi = 0; pi < fn->params.count; pi++) {
            resolve_type_refs(&fn->params.items[pi].type, &ctx, fn->params.items[pi].line, fn->params.items[pi].col);
        }
        resolve_type_refs(&fn->return_type, &ctx, fn->line, fn->col);
        if (fn_has_body(fn)) resolve_stmt_refs(fn->body, &ctx);
        ziman_set_error_context(NULL);
    }
    for (int i = 0; i < mod->structs.count; i++) {
        StructDecl *sd = mod->structs.items[i];
        for (int fi = 0; fi < sd->fields.count; fi++) {
            resolve_type_refs(&sd->fields.items[fi].type, &ctx, sd->fields.items[fi].line, sd->fields.items[fi].col);
        }
    }
    for (int i = 0; i < mod->enums.count; i++) {
        EnumDecl *ed = mod->enums.items[i];
        for (int vi = 0; vi < ed->variants.count; vi++) {
            if (ed->variants.items[vi].has_payload) {
                resolve_type_refs(&ed->variants.items[vi].payload_type, &ctx,
                                   ed->variants.items[vi].line, ed->variants.items[vi].col);
            }
        }
    }
    for (int i = 0; i < mod->vals.count; i++) {
        GlobalValDecl *v = mod->vals.items[i];
        if (v->has_declared_type) resolve_type_refs(&v->type, &ctx, v->line, v->col);
        resolve_expr_refs(v->init, &ctx);
    }
}

/* ---- recursive module loading ---- */

static Module *parse_file_contents(const char *source) {
    TokenList tokens = lex(source);
    return parse(tokens);
}

/* Resolves and validates every per-name `use path.Name [as alias]` in
 * `mod`, once, up front -- not re-resolved at each bare reference the
 * way a dotted `mod.Name` is. Requires every use target already loaded
 * (true by construction: the caller loads every entry in `mod->uses`,
 * whole-module or per-name, before calling this). Must run before
 * `mod`'s own declarations are renamed by self_qualify_module, since
 * the collision check below needs to see their original bare names.
 *
 * Known gap, not guarded here: an `as` alias colliding with a prelude
 * function's bare name (`use foo.bar as parse_int`) would silently
 * retarget every bare `parse_int(...)` call in this module instead of
 * failing loudly -- narrow enough (nobody writes this by accident) that
 * it's left as a documented limitation rather than plumbing the
 * prelude's/builtins' name lists in here too. */
static NamedImport *resolve_named_imports(Loader *ldr, Module *mod, const char *file, int *out_count) {
    NamedImport *imports = NULL;
    int count = 0, cap = 0;

    /* Two whole-module `use`s that bind the same qualifier used to be accepted, and the first silently won:
     * `use model/patient` then `use entity/patient` left every `patient.x` going to model's, with the second
     * line doing nothing at all. A module is referenced by its path's last segment (or its `as` alias), so
     * two files of the same name in different directories collide -- which is common enough that the
     * reference backend writes 890 whole-module aliases (351 when this was written; re-measured
     * 2026-12-15), and 458 of them are forced by a real collision rather than chosen.
     *
     * Reported rather than resolved by inventing a name from two path segments, which was the other option
     * on the table: a name the author never wrote is exactly what this module system sets out to avoid
     * ("never a bare name that silently resolves to an import"), and `as` already says it explicitly. The
     * per-name form below has always rejected its own version of this; this is the same rule for the other
     * form, where the consequence of not having it was worse -- a wrong function quietly called. */
    /* --lint: an `as` that binds the name the import would bind anyway. `use controller/admin as admin`
     * and `use json.Json as Json` are lines that do nothing -- a whole-module import's qualifier
     * is already the path's last segment, and a per-name import already binds the imported name. There
     * were 16 of the first kind in the reference backend when this rule was written; `--lint` over its
     * two entry points reported 53 on 2026-12-15, so the noise this retires grows on its own. This lives here rather than with the other
     * lint rules in typecheck.c because a module's `use` list is the loader's: it is already gone from
     * the merged Module the type checker is handed, which cost a first attempt at this rule. Reported at
     * the alias, since that is the word to delete. */
    /* `#![deprecated]` on a whole module, reported at each `use` of it -- the one line where the
     * dependency is written, and so the one line that changing it means editing. Not behind
     * `--lint`, unlike the alias rule below: a deprecation warns on every compile (tasks.md F68).
     *
     * Only from a file that is not itself a bundled module, which lands the same rule the
     * function, struct, enum and val cases use: a user file importing a deprecated module warns,
     * and one bundled module importing another stays silent, since typecheck.c's lint_same_source
     * already treats two bundled modules as the same source. The entry module is nobody's import,
     * so `#![deprecated]` on the program's own file warns nowhere -- correct, and stated here so
     * it is not later mistaken for a fault. */
    if (!mod->is_corelib) {
        for (int i = 0; i < mod->uses.count && file != NULL; i++) {
            UseDecl *u = &mod->uses.items[i];
            Module *target = find_loaded(ldr, u->path);
            if (target == NULL || !target->deprecated) continue;
            if (target->deprecated_message != NULL) {
                ziman_warning(file, u->line, u->col, "module '%s' is deprecated: %s",
                              u->path, target->deprecated_message);
            } else {
                ziman_warning(file, u->line, u->col, "module '%s' is deprecated", u->path);
            }
            typecheck_lint_note();
        }
    }
    if (typecheck_lint_enabled() && !mod->is_corelib) {
        for (int i = 0; i < mod->uses.count && file != NULL; i++) {
            UseDecl *u = &mod->uses.items[i];
            if (!u->has_alias) continue;
            const char *bound = NULL;
            if (u->qualifier != NULL) {
                const char *slash = strrchr(u->path, '/');
                const char *last = slash != NULL ? slash + 1 : u->path;
                if (strcmp(u->qualifier, last) == 0) bound = u->qualifier;
            } else if (u->local_name != NULL && u->imported_name != NULL
                       && strcmp(u->local_name, u->imported_name) == 0) {
                bound = u->local_name;
            }
            if (bound != NULL) {
                ziman_warning(file, u->alias_line, u->alias_col,
                              "'as %s' binds the name this import would bind anyway; drop it", bound);
                typecheck_lint_note();
            }
        }
    }

    for (int i = 0; i < mod->uses.count; i++) {
        UseDecl *a = &mod->uses.items[i];
        if (a->imported_name != NULL || a->qualifier == NULL) continue;
        for (int j = 0; j < i; j++) {
            UseDecl *b = &mod->uses.items[j];
            if (b->imported_name != NULL || b->qualifier == NULL) continue;
            if (strcmp(a->qualifier, b->qualifier) != 0) continue;
            if (strcmp(a->path, b->path) == 0) {
                ziman_error("module", a->line, a->col, "module '%s' is imported twice", a->path);
            }
            /* **Suggest the module's own path, dotted** -- `entity/patient` suggests
             * `entity.patient`, so the alias is read off the thing being imported rather than
             * invented for this file. Until the dotted form existed the advice here was
             * `entity_patient`, glued from the parent directory and the last segment, and the
             * reference backend took it 250 times; those names mean nothing outside the file that
             * writes them, and `patient_entity` and `entity_patient` are both in that repo for the
             * same module. The dotted suggestion is greppable across the program and identical
             * wherever it is written.
             *
             * Both halves of the collision get the same treatment, so the fix is symmetric: the
             * author aliases whichever one reads better, or both. */
            char suggestion[256];
            size_t sn = 0;
            for (const char *q = a->path; *q != '\0' && sn + 1 < sizeof suggestion; q++) {
                suggestion[sn++] = (*q == '/') ? '.' : *q;
            }
            suggestion[sn] = '\0';
            ziman_error("module", a->line, a->col,
                        "'%s' and '%s' would both be referenced as '%s' -- give one an alias, "
                        "e.g. 'use %s as %s'",
                        b->path, a->path, a->qualifier, a->path, suggestion);
        }
    }

    /* **One qualifier being a segment prefix of another's is refused**, which is what lets
     * `find_use_split` take the longest match without that choice ever being load-bearing.
     *
     * `use model` beside `use model/patient as model.patient` is the shape: `model.patient.X`
     * could be the second import's `X` or the first's `patient.X`, and both readings are
     * reasonable from the source alone. The existing rule one line up refuses two imports that
     * bind the *same* name; this is the same rule for two that bind *nested* names, and it exists
     * for the same reason -- the alternative is a reference that silently means one of two things
     * depending on an import order nobody is looking at.
     *
     * Reported at the longer qualifier, since that is the line that introduced the nesting, and
     * naming both so the author does not have to find the other one. */
    for (int i = 0; i < mod->uses.count; i++) {
        UseDecl *a = &mod->uses.items[i];
        if (a->imported_name != NULL || a->qualifier == NULL) continue;
        for (int j = 0; j < mod->uses.count; j++) {
            if (i == j) continue;
            UseDecl *b = &mod->uses.items[j];
            if (b->imported_name != NULL || b->qualifier == NULL) continue;
            if (!segment_prefix(b->qualifier, a->qualifier)) continue;
            ziman_error("module", a->line, a->col,
                        "'%s' is imported as '%s', which starts with '%s' -- the name '%s' imported "
                        "from '%s' -- so a reference like '%s.x' would name both; alias one of them "
                        "differently",
                        a->path, a->qualifier, b->qualifier, b->qualifier, b->path, a->qualifier);
        }
    }

    for (int i = 0; i < mod->uses.count; i++) {
        UseDecl *u = &mod->uses.items[i];
        if (u->imported_name == NULL) continue; /* whole-module use */

        for (int j = 0; j < count; j++) {
            if (strcmp(imports[j].local_name, u->local_name) == 0) {
                ziman_error("module", u->line, u->col, "'%s' is imported more than once under the same name", u->local_name);
            }
        }
        for (int j = 0; j < mod->functions.count; j++) {
            if (strcmp(mod->functions.items[j]->name, u->local_name) == 0) {
                ziman_error("module", u->line, u->col, "'%s' is imported here but also declared in this module", u->local_name);
            }
        }
        for (int j = 0; j < mod->structs.count; j++) {
            if (strcmp(mod->structs.items[j]->name, u->local_name) == 0) {
                ziman_error("module", u->line, u->col, "'%s' is imported here but also declared in this module", u->local_name);
            }
        }
        for (int j = 0; j < mod->enums.count; j++) {
            if (strcmp(mod->enums.items[j]->name, u->local_name) == 0) {
                ziman_error("module", u->line, u->col, "'%s' is imported here but also declared in this module", u->local_name);
            }
        }
        for (int j = 0; j < mod->vals.count; j++) {
            if (strcmp(mod->vals.items[j]->name, u->local_name) == 0) {
                ziman_error("module", u->line, u->col, "'%s' is imported here but also declared in this module", u->local_name);
            }
        }

        Module *target = find_loaded(ldr, u->path);
        char *qualified = qualify_name(u->path, u->imported_name);
        int found = 0;
        Visibility vis = VIS_PRIVATE;
        ImportKind kind = IMPORT_FN;
        for (int j = 0; j < target->functions.count && !found; j++) {
            if (strcmp(target->functions.items[j]->name, qualified) == 0) {
                found = 1;
                kind = IMPORT_FN;
                vis = target->functions.items[j]->visibility;
            }
        }
        for (int j = 0; j < target->structs.count && !found; j++) {
            if (strcmp(target->structs.items[j]->name, qualified) == 0) {
                found = 1;
                kind = IMPORT_STRUCT;
                vis = target->structs.items[j]->visibility;
            }
        }
        for (int j = 0; j < target->enums.count && !found; j++) {
            if (strcmp(target->enums.items[j]->name, qualified) == 0) {
                found = 1;
                kind = IMPORT_ENUM;
                vis = target->enums.items[j]->visibility;
            }
        }
        for (int j = 0; j < target->vals.count && !found; j++) {
            if (strcmp(target->vals.items[j]->name, qualified) == 0) {
                found = 1;
                kind = IMPORT_VAL;
                vis = target->vals.items[j]->visibility;
            }
        }
        if (!found) {
            ziman_error("module", u->line, u->col, "module '%s' has no function, struct, enum, or global val '%s'", u->path, u->imported_name);
        }
        if (!visibility_allows(vis, mod, target)) {
            ziman_error("module", u->line, u->col, "'%s' in module '%s' is %s", u->imported_name, u->path, visibility_violation_reason(vis));
        }

        if (count == cap) {
            cap = cap == 0 ? 4 : cap * 2;
            imports = ziman_xrealloc(imports, (size_t)cap * sizeof(NamedImport));
        }
        imports[count].local_name = u->local_name;
        imports[count].qualified_name = qualified;
        imports[count].kind = kind;
        count++;
    }

    *out_count = count;
    return imports;
}

/* A folder may hold its own module under its own name: `use a/b` where a/b.zm does not exist but a/b/b.zm does
 * names the module a/b/b. A file of the shorter name wins when both exist. The path is rewritten in place, before
 * anything else reads it, so a module has one name however it was written. */
/* Whether `use_path` names a readable module file, by either route a `use` may take: beside the
 * importing file (the project root) or through the marker directory / ZIMAN_MODULE_PATH.
 *
 * Both routes, not just the first, and that is the fix for a real asymmetry. Until 2026-10-14 the
 * directory-module rewrite below consulted only the project root, so `use common` found
 * common/common.zm when the entry file sat beside it and did not when the same directory was named
 * by ZIMAN_MODULE_PATH -- which is precisely the arrangement that variable exists for. The manual
 * says both mechanisms are "two ways to point one search path at a directory", so a module shape
 * that resolves by one and not the other is a bug in the loader, not a rule. It made every
 * directory module in a project unreachable from a test directory of its own; found while writing
 * the backend's first #[test] units (docs/reviews/tasks/ F134). */
static int module_file_exists(Loader *ldr, const char *use_path) {
    char *file = resolve_file_path(ldr->project_root, use_path);
    FILE *f = fopen(file, "rb");
    free(file);
    if (f != NULL) {
        fclose(f);
        return 1;
    }
    char *from_path = resolve_via_module_path(use_path, ldr->marker_dir, ldr->marker_module_path);
    if (from_path != NULL) {
        free(from_path);
        return 1;
    }
    return 0;
}

static void canonicalize_use_path(Loader *ldr, UseDecl *u) {
    if (module_file_exists(ldr, u->path)) return;
    /* `use foo` may instead name the directory module foo/foo.zm. */
    const char *slash = strrchr(u->path, '/');
    const char *last = slash != NULL ? slash + 1 : u->path;
    size_t n = strlen(u->path) + strlen(last) + 2;
    char *inner = ziman_xmalloc(n);
    snprintf(inner, n, "%s/%s", u->path, last);
    if (module_file_exists(ldr, inner)) {
        u->path = inner;
    } else {
        free(inner);
    }
}

/* `#![derive(Repository(X))]`: finds X's struct and hands it to the generator.
 *
 * **The lookup is here and the emitting is in derive.c**, because X is in another file: at the
 * point generation runs it is the loader that knows which files are loaded, and `find_loaded` is
 * the only way from a `use` path to the module it named. The generated signatures need the struct
 * itself -- `delete(conn, id: Uuid)` takes its parameter's name and type from the `#[pk]` field --
 * which is the requirement that moved generation out of the parser in the first place.
 *
 * A struct in the module's own file is allowed and needs no imports, which `NULL` says. */
/* `#![generator(X)]` claims a derive target, and the claim is checked here rather than taken on
 * trust: a module saying it generates `X` with no `generate` to call is a mistake that would
 * otherwise surface as a missing function at the first `#[derive(X)]`, in another file.
 *
 * **This is the whole argument for the attribute over the `derive_<snake(x)>` convention** -- a
 * declared link can be checked where a concatenated name can only be looked up and missed. See
 * docs/design/user-generators.md §4. */
/* **The entry point a module exports is which kind of generator it is**, rather than a second
 * argument to the attribute saying so (docs/design/meta.md §13, decided 2026-10-29). The entry
 * point has to exist either way, so a kind named in the attribute would be a second source of
 * truth that can disagree with it -- and the disagreement would be found at the first use, in
 * another file, which is the thing this check exists to prevent.
 *
 * `generate(d: Decl)` is the declaration kind, one call per `#[derive(X)]`.
 * `generate_module(t: Target)` and `generate_query(t: Target, f: Function)` are the module kind,
 * over a whole `#![derive(Repository(..))]`. Exporting both kinds is refused: nothing would say which
 * one a target meant. */
static int exports_pub_fn(Module *mod, const char *name) {
    for (int i = 0; i < mod->functions.count; i++) {
        FunctionDecl *f = mod->functions.items[i];
        if (f->name != NULL && strcmp(f->name, name) == 0 && f->visibility == VIS_PUBLIC) return 1;
    }
    return 0;
}

static void check_generator(Module *mod) {
    if (mod->generator_target == NULL) return;
    int decl_kind = exports_pub_fn(mod, "generate");
    int module_kind = exports_pub_fn(mod, "generate_module") || exports_pub_fn(mod, "generate_query");
    if (decl_kind && module_kind) {
        ziman_error("module", mod->generator_line, mod->generator_col,
                    "#![generator(%s)] declares both kinds of generator -- 'pub fn generate' takes one "
                    "declaration and 'generate_module'/'generate_query' take a whole module, and nothing "
                    "would say which one '%s' means",
                    mod->generator_target, mod->generator_target);
        return;
    }
    if (decl_kind || module_kind) return;
    ziman_error("module", mod->generator_line, mod->generator_col,
                "#![generator(%s)] says this module generates '%s', and it declares no "
                "'pub fn generate' (one declaration) or 'pub fn generate_module' (a whole module) "
                "for the compiler to call",
                mod->generator_target, mod->generator_target);
}

/* Whether `module` provides `name` as a val or a function -- what "in scope" means for the three
 * names a repository's generated code calls. `exported_only` is for an entity in another file,
 * where a private val is no use to the repository.
 *
 * **Vals as well as functions, and that is the point** (2026-10-29): two of the three names are
 * `val`s (`<snake>_meta`), and `derive.c`'s own `module_binds_name` looked at uses, functions,
 * structs and enums but not vals -- so a hand-written metamodel was invisible to it.
 */
/* A declaration read out of an **already-loaded** module carries the loader's self-qualified form
 * -- `entity/note::note_meta`, not `note_meta` -- so a comparison against a bare name has to
 * strip it. That is the same trap `bare_name_of` in derive.c exists for, and it is what made the
 * first version of this check refuse every repository whose entity was in another file. */
static const char *unqualified(const char *name) {
    if (name == NULL) return NULL;
    const char *sep = strstr(name, "::");
    return sep != NULL ? sep + 2 : name;
}

static int module_provides(Module *module, const char *name, int exported_only) {
    for (int i = 0; i < module->vals.count; i++) {
        GlobalValDecl *v = module->vals.items[i];
        if (v->name == NULL || strcmp(unqualified(v->name), name) != 0) continue;
        return !exported_only || v->visibility == VIS_PUBLIC;
    }
    for (int i = 0; i < module->functions.count; i++) {
        FunctionDecl *f = module->functions.items[i];
        if (f->name == NULL || strcmp(unqualified(f->name), name) != 0) continue;
        return !exported_only || f->visibility == VIS_PUBLIC;
    }
    return 0;
}

/* **The three names `#![derive(Repository(E))]`'s generated code calls, checked by name before any of it
 * is generated.**
 *
 * Checked here because this is the one place that holds both modules -- the repository's and the
 * entity's -- and checked *by name* rather than by asking whether the entity carries
 * `#[derive(Row, Entity)]`, which was the alternative and is wrong: a repository over hand-written
 * `<snake>_meta`, `<snake>_from_row` and `<snake>_to_params` compiles and runs, and the whole
 * feature is built on a hand-written definition winning (`Target.defined`). The derives are the
 * convenient way to supply these names, not the only one.
 *
 * Without this the failure was **nine** "use of undefined variable 'note_meta'" errors, one per
 * generated function that mentions it, each pointing at the module attribute and naming a symbol
 * the author never wrote. */
static void check_repository_names(Module *mod, Module *entity_module) {
    char *snake = ziman_pascal_to_snake(mod->repository_entity);
    const char *suffixes[] = {"_meta", "_from_row", "_to_params"};
    const char *missing[3];
    int n = 0;
    for (size_t i = 0; i < sizeof suffixes / sizeof suffixes[0]; i++) {
        char *name = ziman_xmalloc(strlen(snake) + strlen(suffixes[i]) + 1);
        sprintf(name, "%s%s", snake, suffixes[i]);
        /* The entity in another file has to *export* them; in this one, any visibility will do --
         * and by now this module's own derives have run, so a derived val is already spliced. */
        int ok = entity_module != mod ? module_provides(entity_module, name, 1)
                                      : module_provides(mod, name, 0);
        if (!ok) missing[n++] = name;
    }
    if (n == 0) return;
    char list[256];
    list[0] = '\0';
    for (int i = 0; i < n; i++) {
        if (i > 0) strncat(list, i + 1 == n ? " and " : ", ", sizeof list - strlen(list) - 1);
        strncat(list, "'", sizeof list - strlen(list) - 1);
        strncat(list, missing[i], sizeof list - strlen(list) - 1);
        strncat(list, "'", sizeof list - strlen(list) - 1);
    }
    ziman_error("type", mod->repository_line, mod->repository_col,
                "#![derive(Repository(%s))] generates functions that call %s, and nothing provides %s -- "
                "`#[derive(Row, Entity(\"<table>\"))]` on %s writes all three, or write %s by hand. "
                "This checks for the names, not for the derives",
                mod->repository_entity, list, n == 1 ? "it" : "them", mod->repository_entity,
                n == 1 ? "it" : "them");
}

/* Each `use` paired with the module it names, for anything after loading that needs to walk the
 * import list without the `Loader` -- today, generator discovery (§3 of
 * docs/design/user-generators.md). Called immediately before generation, which is the first point
 * at which every dependency is loaded to completion. */
static void link_uses(Loader *ldr, Module *mod) {
    for (int i = 0; i < mod->uses.count; i++) {
        mod->uses.items[i].resolved = find_loaded(ldr, mod->uses.items[i].path);
    }
}

static void resolve_repository(Loader *ldr, Module *mod) {
    if (mod->repository_entity == NULL) {
        /* No entity, so nothing to generate -- except that a `#[derive(Repository)]` function in such a
         * module is a body nobody will ever write, which `generate_derived_queries` refuses by
         * name. A module with neither is the overwhelmingly common case and does nothing here. */
        generate_derived_queries(mod, NULL);
        return;
    }
    for (int s = 0; s < mod->structs.count; s++) {
        if (strcmp(mod->structs.items[s]->name, mod->repository_entity) == 0) {
            check_repository_names(mod, mod);
            generate_repository_functions(mod, mod->structs.items[s], NULL);
            generate_derived_queries(mod, mod->structs.items[s]);
            return;
        }
    }
    /* A loaded module's own declarations are already self-qualified (`entity/vital_sign::VitalSign`),
     * so the comparison is against the bare name after the separator -- the attribute names the
     * type as the source does. */
    for (int i = 0; i < mod->uses.count; i++) {
        Module *target = find_loaded(ldr, mod->uses.items[i].path);
        if (target == NULL) continue;
        for (int s = 0; s < target->structs.count; s++) {
            const char *name = target->structs.items[s]->name;
            const char *sep = strstr(name, "::");
            const char *bare = sep != NULL ? sep + 2 : name;
            if (strcmp(bare, mod->repository_entity) == 0) {
                check_repository_names(mod, target);
                generate_repository_functions(mod, target->structs.items[s], mod->uses.items[i].path);
                generate_derived_queries(mod, target->structs.items[s]);
                return;
            }
        }
    }
    ziman_error("module", mod->repository_line, mod->repository_col,
                "#![derive(Repository(%s))] names a type this module cannot see -- a repository is generated from its "
                "entity's own fields, so the file has to import it (use <module>.%s)",
                mod->repository_entity, mod->repository_entity);
}

/* **One bundled module out of several files**, which is what `lib/http/server/` is: ten files
 * sharing one namespace. Each part is parsed on its own so its line numbers are its own and is
 * registered under its real path so a diagnostic inside it prints that file and its excerpt --
 * the same treatment prelude.c's ten parts get, which is where this mechanism was special-cased
 * until 2026-10-31.
 *
 * **The first part owns the module**: its `use` lines, its module-level attributes
 * (`#![experimental]`, `#![generator(X)]`) and whatever else is a property of the module rather
 * than of a file. A later part carrying a `use` is refused, for the reason a prelude part is --
 * merging N import lists asks which part owns an import, which one list never has to answer. */
static Module *parse_bundled_parts(const char *use_path, int parts) {
    Module *whole = NULL;
    for (int p = 0; p < parts; p++) {
        const char *name = corelib_part_name(use_path, p);
        const char *text = corelib_part_source(use_path, p);
        ziman_register_source(name, text);
        ziman_set_error_file(name);
        Module *part = parse_file_contents(text);
        if (p == 0) {
            whole = part;
            /* The first part's own declarations need the stamp too, so that every function in the
             * module answers the same question the same way. */
            for (int i = 0; i < part->functions.count; i++) part->functions.items[i]->origin_file = name;
            continue;
        }
        if (part->uses.count > 0) {
            ziman_error("module", part->uses.items[0].line, part->uses.items[0].col,
                        "a part of '%s' cannot `use` another module -- the imports of a multi-file "
                        "bundled module live in its first part (%s), because an import belongs to "
                        "the module and not to one of its files",
                        use_path, corelib_part_name(use_path, 0));
        }
        for (int i = 0; i < part->functions.count; i++) {
            /* Not `source_file`, which means "the user wrote this" to the lint gate and to
             * coverage; this one is for the diagnostic alone (ast.h). */
            part->functions.items[i]->origin_file = name;
            function_list_push(&whole->functions, part->functions.items[i]);
        }
        for (int i = 0; i < part->structs.count; i++) struct_list_push(&whole->structs, part->structs.items[i]);
        for (int i = 0; i < part->enums.count; i++) enum_list_push(&whole->enums, part->enums.items[i]);
        for (int i = 0; i < part->vals.count; i++) global_val_list_push(&whole->vals, part->vals.items[i]);
    }
    ziman_set_error_file(NULL);
    return whole;
}

static Module *load_module(Loader *ldr, const char *use_path, int ref_line, int ref_col) {
    Module *existing = find_loaded(ldr, use_path);
    if (existing != NULL) return existing;

    if (is_loading(ldr, use_path)) {
        ziman_error("module", ref_line, ref_col, "circular 'use' involving module '%s'", use_path);
    }
    push_loading(ldr, use_path);

    char *file_path = resolve_file_path(ldr->project_root, use_path);
    char *source = read_all(file_path);
    if (source == NULL) {
        /* Beside the importing file wins; ZIMAN_MODULE_PATH is only consulted when that misses. */
        char *from_path = resolve_via_module_path(use_path, ldr->marker_dir, ldr->marker_module_path);
        if (from_path != NULL) {
            source = read_all(from_path);
            if (source != NULL) {
                free(file_path);
                file_path = from_path;
            } else {
                free(from_path);
            }
        }
    }
    int from_disk = source != NULL;
    /* A bundled module may be several files (corelib.h). Asked before the fallback below, because
     * `corelib_source_for` deliberately answers NULL for one and the "cannot find module" error
     * must not fire for a module that exists in ten pieces. */
    int parts = from_disk ? 0 : corelib_part_count(use_path);
    if (source == NULL && parts == 0) {
        /* No project-relative file by this name -- fall back to a
         * bundled core module (see corelib.h) before giving up. A
         * project file always wins when both exist. */
        const char *core_source = corelib_source_for(use_path);
        if (core_source == NULL) {
            const char *mod_path = getenv("ZIMAN_MODULE_PATH");
            ziman_error("module", ref_line, ref_col,
                        "cannot find module '%s' (looked for %s%s%s, and it's not a bundled core module)",
                        use_path, file_path,
                        mod_path != NULL && mod_path[0] != '\0' ? ", then in ZIMAN_MODULE_PATH=" : "",
                        mod_path != NULL && mod_path[0] != '\0' ? mod_path : "");
        }
        source = ziman_xstrdup(core_source);
    }
    ziman_set_error_file(from_disk ? file_path : NULL);
    if (from_disk) {
        ziman_register_source(file_path, source);
        receipt_source(file_path, source);
    }
    Module *mod = parts > 0 ? parse_bundled_parts(use_path, parts) : parse_file_contents(source);
    /* **A one-file bundled module names its own file too**, which only the prelude's parts did
     * before 2026-10-31: `origin_file` is for the diagnostic alone (ast.h), and without it the
     * only way to lint `lib/` was to load it from disk under ZIMAN_MODULE_PATH -- which stops
     * working the moment a module is a folder of parts. `parse_bundled_parts` stamps its own. */
    if (!from_disk && parts == 0) {
        const char *own = corelib_path_for(use_path);
        if (own != NULL) {
            ziman_register_source(own, source);
            for (int i = 0; i < mod->functions.count; i++) mod->functions.items[i]->origin_file = own;
        }
    }
    /* A module found on disk is ordinarily a project's own, never part of the bundled standard
     * library -- except when its own name is also a bundled module's (see module_name_of's own
     * comment on the entry-file case this mirrors): developing the stdlib itself means its
     * modules sit on disk right next to each other, each resolving its sibling corelib imports
     * straight off disk the same way, and leaving one `is_corelib` while the one importing it
     * is corelib too (or vice versa) breaks `internal` visibility between them for no reason a
     * real cross-package boundary would ever justify. A project that deliberately shadows a
     * corelib module's exact name -- rare, and already usable as-is since this only changes same
     * vs. different *package*, never which file's declarations a `use` of that name actually
     * sees -- gets the same corelib-like internal reach its stand-in is shadowing, not a loss. */
    mod->is_corelib = !from_disk || corelib_source_for(use_path) != NULL;
    /* Set for a bundled module as well as a project one: the generated-code memo keys on it, and a
     * bundled module carries `#[derive]`s of its own. */
    mod->source_hash = ziman_hash_text(source);
    if (from_disk) {
        mod->source_file = file_path;
        for (int i = 0; i < mod->functions.count; i++) mod->functions.items[i]->source_file = file_path;
        for (int i = 0; i < mod->structs.count; i++) mod->structs.items[i]->source_file = file_path;
        for (int i = 0; i < mod->enums.count; i++) mod->enums.items[i]->source_file = file_path;
        for (int i = 0; i < mod->vals.count; i++) mod->vals.items[i]->source_file = file_path;
    }

    for (int i = 0; i < mod->uses.count; i++) {
        UseDecl *u = &mod->uses.items[i];
        ziman_set_error_file(from_disk ? file_path : NULL);
        canonicalize_use_path(ldr, u);
        load_module(ldr, u->path, u->line, u->col);
    }
    ziman_set_error_file(from_disk ? file_path : NULL);

    /* **Generation runs here, and the position is the whole point.** Every dependency above is
     * loaded to completion, including its own generated declarations, so a generator may read an
     * imported type; and named imports below are not resolved yet, so a generator may still add
     * the imports its output needs (`ensure_module_import`). Parsing is too early for the first
     * and resolution is too late for the second, which leaves exactly this line.
     *
     * **And what it adds has to be loaded**, which is the part that segfaulted on the first
     * attempt: `#[derive(Entity("t"))]` ensures a `use eql`, appended after the loop above had
     * already run, so nothing loaded `eql` and resolving the generated call dereferenced a module
     * that was never there. The loop below picks up exactly the uses generation appended. */
    check_generator(mod);
    int uses_before_derive = mod->uses.count;
    link_uses(ldr, mod);
    generate_derived_functions(mod);
    resolve_repository(ldr, mod);
    /* A project's own module generator, after `link_uses` above, because the target name is
     * resolved through this module's `use` list (user-generators.md §5c). Beside
     * `resolve_repository` rather than inside it: that one is about finding an entity, which this
     * kind of target does not have. */
    generate_project_module(mod);
    ziman_finish_errors();
    for (int i = uses_before_derive; i < mod->uses.count; i++) {
        UseDecl *u = &mod->uses.items[i];
        ziman_set_error_file(from_disk ? file_path : NULL);
        canonicalize_use_path(ldr, u);
        load_module(ldr, u->path, u->line, u->col);
    }
    ziman_set_error_file(from_disk ? file_path : NULL);
    /* **And the generated declarations need the file they came from**, which the loops above
     * assigned before any of them existed. A `source_file` is what later phases report an error
     * *in*: without it, `derive(Ord)` on an unordered field said "type error at 2:1 (in derive(Ord)
     * for 'Bad')" and named no file. Two fixtures caught that and nothing else did, because the
     * field is only visible when a derive's output fails to check. */
    if (from_disk) {
        for (int i = 0; i < mod->functions.count; i++) mod->functions.items[i]->source_file = file_path;
        for (int i = 0; i < mod->structs.count; i++) mod->structs.items[i]->source_file = file_path;
        for (int i = 0; i < mod->enums.count; i++) mod->enums.items[i]->source_file = file_path;
        for (int i = 0; i < mod->vals.count; i++) mod->vals.items[i]->source_file = file_path;
    }

    int n_imports = 0;
    NamedImport *imports = resolve_named_imports(ldr, mod, file_path, &n_imports);
    self_qualify_module(mod, use_path, imports, n_imports);
    resolve_cross_refs(ldr, mod);

    pop_loading(ldr);
    register_loaded(ldr, use_path, mod);
    return mod;
}


Module *load_module_graph(const char *entry_path, const char *project_root_override) {
    Loader ldr = {0};
    ldr.project_root = project_root_override != NULL ? ziman_xstrdup(project_root_override) : dirname_of(entry_path);
    ldr.marker_dir = find_project_marker(ldr.project_root);
    ldr.marker_module_path = read_project_key(ldr.marker_dir, "module_path");

    /* **`resource_path` goes into the environment rather than being read where resources are**, and
     * **after** what is already there rather than before it. `ZIMAN_RESOURCE_PATH` is consumed in
     * Ziman -- `fs.resolve`, and through it `properties.load` and `migrate.apply` -- not in C, and
     * the project root is not reachable from Ziman at all, so the loader puts the file's paths in
     * the variable every existing consumer already reads.
     *
     * **The order is the opposite of `module_path`'s, which took a real failure to establish.** For
     * modules the file wins, because nothing overrides a project's source layout at run time. For
     * resources, overriding is a *designed* use: `health-record-backend-ziman`'s `auth_test.zm`
     * writes a modified `application.properties` into a temp directory and points the server it
     * forks at `<tempdir>:src/main/resources` so the modified copy is found first. Prepending broke
     * exactly that -- the forked server is itself a ziman process, finds the same `ziman.toml`, and
     * put `src/main/resources` back in front, so the unmodified file won, startup succeeded and the
     * case hung to its 20-second timeout. The test's own comment had predicted the failure mode
     * ("the child gets both otherwise and the earlier one wins") for a different cause.
     *
     * So the file is the baseline and an explicit path takes precedence: a caller naming an exact
     * resource directory means it. */
    char *file_resources = read_project_key(ldr.marker_dir, "resource_path");
    if (file_resources != NULL) {
        const char *env_resources = getenv("ZIMAN_RESOURCE_PATH");
        if (env_resources != NULL && env_resources[0] != '\0') {
            size_t len = strlen(file_resources) + 1 + strlen(env_resources) + 1;
            char *joined = ziman_xmalloc(len);
            snprintf(joined, len, "%s:%s", env_resources, file_resources);
            setenv("ZIMAN_RESOURCE_PATH", joined, 1);
            free(joined);
        } else {
            setenv("ZIMAN_RESOURCE_PATH", file_resources, 1);
        }
        free(file_resources);
    }

    /* Parsed and resolved before anything else, and stashed on `ldr`
     * itself (not just merged in later, see the merge site below) --
     * every other module's own resolve_cross_refs call (inside
     * load_module, and the entry module's own a few lines down) needs
     * to see the prelude's declarations too, since a bare type reference
     * to a prelude enum (`Option<T>`) can appear in *any* module, not
     * just the entry one. See resolve_type_refs's own comment for the
     * reclassification fallback this enables. */
    /* The prelude is several files (lib/prelude/<part>.zm), merged into one module before anything
     * resolves against it. It has to be one module and not a chain of them: a name may be declared
     * in more than one part -- `sort` is two declarations in array.zm, and an overload set that
     * spans worlds lives whole in collections.zm -- and the resolver has to see the entire
     * vocabulary at once to choose between them or to report an overlap. Each part is lexed on its
     * own so its line numbers are its own, and registered under its real path so that a diagnostic
     * inside the prelude prints the right excerpt; the merge below is the same push-every-list
     * shape load_module_graph uses for the program itself. */
    Module *prelude_mod = ziman_xcalloc(1, sizeof(Module));
    prelude_mod->is_corelib = 1;
    for (int p = 0; p < prelude_part_count(); p++) {
        const char *part_name = prelude_part_name(p);
        ziman_register_source(part_name, prelude_part_source(p));
        ziman_set_error_file(part_name);
        Module *part = parse_file_contents(prelude_part_source(p));
        /* A `use` here would be silently dropped by the merge, and the prelude is the one place
         * that cannot have one anyway (it is merged bare into every program, so there is nothing
         * for it to import from that is not already beside it). */
        if (part->uses.count > 0) {
            ziman_error("module", part->uses.items[0].line, part->uses.items[0].col,
                        "a prelude part cannot `use` another module -- every file in lib/prelude/ "
                        "is merged bare into every program, so they already see each other");
        }
        for (int i = 0; i < part->functions.count; i++) {
            /* Not `source_file`: that one means "the user wrote this" to the lint gate and to
             * coverage. This one is for the diagnostic alone. */
            part->functions.items[i]->origin_file = part_name;
            function_list_push(&prelude_mod->functions, part->functions.items[i]);
        }
        for (int i = 0; i < part->structs.count; i++) struct_list_push(&prelude_mod->structs, part->structs.items[i]);
        for (int i = 0; i < part->enums.count; i++) enum_list_push(&prelude_mod->enums, part->enums.items[i]);
        for (int i = 0; i < part->vals.count; i++) global_val_list_push(&prelude_mod->vals, part->vals.items[i]);
    }
    ziman_set_error_file(NULL);
    resolve_cross_refs(&ldr, prelude_mod);
    ldr.prelude_mod = prelude_mod;
    g_prelude_for_hints = prelude_mod;

    char *entry_source = read_all(entry_path);
    if (entry_source == NULL) {
        ziman_error("module", 0, 0, "cannot open '%s'", entry_path);
    }
    ziman_set_error_file(entry_path);
    ziman_register_source(entry_path, entry_source);
    receipt_source(entry_path, entry_source);
    Module *entry_mod = parse_file_contents(entry_source);
    /* An entry file is ordinarily a project's own program, never part of the bundled standard
     * library (same_package's whole point is distinguishing the two) -- but the language server
     * analyzes whatever file is open as its own "entry" (see lsp.c's run_analysis), which for
     * someone editing the stdlib's own source is one of the bundled modules itself. Left
     * unmarked, such a file would be the only corelib module ever loaded as a non-corelib
     * package, breaking every `internal` reference between it and its sibling corelib modules
     * (e.g. lib/http/client.zm's own call into net.zm's `internal fn idle_take`) -- not just a
     * diagnostics false positive, but the load_module_graph error that causes (caught via
     * ziman_recovery_push in lsp.c) leaves g_module on its previous, unrelated value, so every
     * go-to-definition/hover/symbol request against the open file silently finds nothing. Safe
     * for ordinary (non-LSP) execution too: a corelib module's own name is a name nobody else's
     * real program entry would coincidentally share and then expect `ziman` to run as a program
     * missing `main` in the first place. */
    char *entry_module_name = module_name_of(entry_path);
    if (corelib_source_for(entry_module_name) != NULL) entry_mod->is_corelib = 1;
    free(entry_module_name);
    /* **The module's own `source_file`, not only its declarations'** (2026-10-31). `load_module`
     * sets both for an imported module; the entry set only the declarations, so anything asking
     * the *module* where it came from got NULL -- which gave a module generator on the entry file
     * an empty name, and `pub val _routes` for what should have been `main_routes`. */
    entry_mod->source_file = entry_path;
    for (int i = 0; i < entry_mod->functions.count; i++) entry_mod->functions.items[i]->source_file = entry_path;
    for (int i = 0; i < entry_mod->structs.count; i++) entry_mod->structs.items[i]->source_file = entry_path;
    for (int i = 0; i < entry_mod->enums.count; i++) entry_mod->enums.items[i]->source_file = entry_path;
    for (int i = 0; i < entry_mod->vals.count; i++) entry_mod->vals.items[i]->source_file = entry_path;
    for (int i = 0; i < entry_mod->uses.count; i++) {
        UseDecl *u = &entry_mod->uses.items[i];
        ziman_set_error_file(entry_path);
        canonicalize_use_path(&ldr, u);
        load_module(&ldr, u->path, u->line, u->col);
    }
    ziman_set_error_file(entry_path);
    /* The entry module's own generation, for `load_module`'s reason: its dependencies are loaded
     * and its imports are not yet resolved -- and, as there, whatever generation imports has to be
     * loaded after it. */
    check_generator(entry_mod);
    int entry_uses_before_derive = entry_mod->uses.count;
    link_uses(&ldr, entry_mod);
    generate_derived_functions(entry_mod);
    resolve_repository(&ldr, entry_mod);
    generate_project_module(entry_mod);   /* the entry module may carry one too */
    ziman_finish_errors();
    for (int i = entry_uses_before_derive; i < entry_mod->uses.count; i++) {
        UseDecl *u = &entry_mod->uses.items[i];
        ziman_set_error_file(entry_path);
        canonicalize_use_path(&ldr, u);
        load_module(&ldr, u->path, u->line, u->col);
    }
    ziman_set_error_file(entry_path);
    /* The generated declarations' own file, for the reason `load_module` gives above. */
    for (int i = 0; i < entry_mod->functions.count; i++) entry_mod->functions.items[i]->source_file = entry_path;
    for (int i = 0; i < entry_mod->structs.count; i++) entry_mod->structs.items[i]->source_file = entry_path;
    for (int i = 0; i < entry_mod->enums.count; i++) entry_mod->enums.items[i]->source_file = entry_path;
    for (int i = 0; i < entry_mod->vals.count; i++) entry_mod->vals.items[i]->source_file = entry_path;
    /* The entry module is never a `use` target, so it keeps its own bare
     * names (no self-qualify *rename* pass) -- a program with no `use`
     * statements behaves exactly as it always has. Its named imports
     * still need rewriting to their qualified form, same as any other
     * module's (empty own-name arrays below: only the import fallback in
     * self_qualify_type/expr/stmt can ever fire, never the own-name
     * branch, since the entry module has no "own qualified name" to
     * rewrite to in the first place). It still needs its own dotted
     * cross-module references resolved too. */
    int n_entry_imports = 0;
    NamedImport *entry_imports = resolve_named_imports(&ldr, entry_mod, entry_path, &n_entry_imports);
    char **entry_val_names = entry_mod->vals.count > 0 ? ziman_xmalloc((size_t)entry_mod->vals.count * sizeof(char *)) : NULL;
    for (int i = 0; i < entry_mod->vals.count; i++) entry_val_names[i] = entry_mod->vals.items[i]->name;
    check_no_val_shadowing(entry_mod, entry_val_names, entry_mod->vals.count, entry_imports, n_entry_imports);
    free(entry_val_names);
    SelfQualifyCtx entry_ctx = {"", NULL, 0, NULL, 0, NULL, 0, NULL, 0, entry_imports, n_entry_imports, 0};
    self_qualify_walk_module(entry_mod, &entry_ctx);
    resolve_cross_refs(&ldr, entry_mod);

    Module *merged = ziman_xcalloc(1, sizeof(Module));
    /* The prelude (see prelude.h) -- parsed and resolved up front, above
     * -- is merged into every program the same way the entry module's
     * own declarations are: bare names, no self-qualify pass, no `use`
     * required. Structs/enums/vals, not just functions, since
     * lib/prelude/<part>.zm carry ordinary Ziman declarations
     * (`Option<T>`) alongside native fn signatures now, not native-only
     * the way it used to be. Merged first, ahead of the entry module and
     * every dependency, so a global val there (none yet, but the
     * mechanism is general) is available to every other global val's
     * initializer -- see the `vals` merge-order comment below for why
     * order matters there specifically. */
    for (int i = 0; i < prelude_mod->functions.count; i++) function_list_push(&merged->functions, prelude_mod->functions.items[i]);
    for (int i = 0; i < prelude_mod->structs.count; i++) struct_list_push(&merged->structs, prelude_mod->structs.items[i]);
    for (int i = 0; i < prelude_mod->enums.count; i++) enum_list_push(&merged->enums, prelude_mod->enums.items[i]);
    for (int i = 0; i < entry_mod->functions.count; i++) function_list_push(&merged->functions, entry_mod->functions.items[i]);
    for (int i = 0; i < entry_mod->structs.count; i++) struct_list_push(&merged->structs, entry_mod->structs.items[i]);
    for (int i = 0; i < entry_mod->enums.count; i++) enum_list_push(&merged->enums, entry_mod->enums.items[i]);
    /* `vals` merge in dependency order, unlike functions/structs/enums
     * above (which don't need to, since they're looked up by exact name
     * regardless of list order): a global val's initializer is evaluated
     * eagerly, once, before `main` runs (see interpreter.c's
     * init_module_globals), and this list is the order its sweep *starts*
     * in. Since 2026-10-30 that is a preference rather than a correctness
     * requirement -- a node reached out of order is initialised on demand --
     * but it is still what makes the common case run in the order a reader
     * sees, so a dependency's own globals still come before the entry module's,
     * matching `ldr.loaded`'s own guarantee (a module is only ever
     * registered as loaded after everything it `use`s already is -- see
     * load_module) that it's already a valid dependency order. The
     * prelude's own vals (none yet) come first of all, for the same
     * reason. */
    for (int i = 0; i < prelude_mod->vals.count; i++) global_val_list_push(&merged->vals, prelude_mod->vals.items[i]);
    for (int m = 0; m < ldr.loaded_count; m++) {
        Module *dep = ldr.loaded[m].module;
        for (int i = 0; i < dep->vals.count; i++) global_val_list_push(&merged->vals, dep->vals.items[i]);
    }
    for (int i = 0; i < entry_mod->vals.count; i++) global_val_list_push(&merged->vals, entry_mod->vals.items[i]);
    for (int m = 0; m < ldr.loaded_count; m++) {
        Module *dep = ldr.loaded[m].module;
        for (int i = 0; i < dep->functions.count; i++) function_list_push(&merged->functions, dep->functions.items[i]);
        for (int i = 0; i < dep->structs.count; i++) struct_list_push(&merged->structs, dep->structs.items[i]);
        for (int i = 0; i < dep->enums.count; i++) enum_list_push(&merged->enums, dep->enums.items[i]);
    }
    return merged;
}
