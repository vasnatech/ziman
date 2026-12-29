#define _POSIX_C_SOURCE 200809L
#include "native.h"
#include "capability.h"
#include "xalloc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *qualified_name;
    NativeFn fn;
    /* Its class bits from src/capability.c's table, looked up on first use and kept: -1 until then.
     * Lazily, because a run with no policy never asks, and 440 table scans at startup would be a
     * cost every program paid for a question almost none of them asks. */
    int caps;
} NativeEntry;

static NativeEntry *entries = NULL;
static int count = 0;
static int capacity = 0;

void native_register(const char *qualified_name, NativeFn fn) {
    if (count == capacity) {
        capacity = capacity == 0 ? 8 : capacity * 2;
        entries = ziman_xrealloc(entries, (size_t)capacity * sizeof(NativeEntry));
    }
    entries[count].qualified_name = ziman_xstrdup(qualified_name);
    entries[count].fn = fn;
    entries[count].caps = -1;
    count++;
}

static int lookup_index(const char *qualified_name) {
    for (int i = 0; i < count; i++) {
        if (strcmp(entries[i].qualified_name, qualified_name) == 0) return i;
    }
    return -1;
}

NativeFn native_lookup(const char *qualified_name) {
    int i = lookup_index(qualified_name);
    return i < 0 ? NULL : entries[i].fn;
}

static int entry_caps(int i) {
    int caps = __atomic_load_n(&entries[i].caps, __ATOMIC_RELAXED);
    if (caps < 0) {
        caps = capability_of_native(entries[i].qualified_name);
        __atomic_store_n(&entries[i].caps, caps, __ATOMIC_RELAXED);
    }
    return caps;
}

int native_count(void) { return count; }
const char *native_name_at(int i) { return entries[i].qualified_name; }
int native_caps_at(int i) { return entry_caps(i); }

/* **The C symbol a `native fn` declaration resolves to, and the one place that mapping lives.**
 *
 * Lifted out of `interpreter.c` on 2026-12-14 so the type checker can ask the same question before
 * the program runs (P1-10 of docs/reviews/language-design-review-2026-12-14.md). It was a pure
 * function of the declaration already -- its name and its first parameter's type, nothing about the
 * call -- so sharing it costs nothing and copying it would have been the real risk: the prefix
 * worlds below have been added to five times and a second copy is where the sixth gets forgotten.
 *
 * NULL means this build registered no implementation. The interpreter turns that into a runtime
 * error at the call; the checker now refuses the program before it starts.
 */
/* **`ZIMAN_TEST_ABSENT_NATIVES=net,compress`: a build that has not got these modules' natives.**
 *
 * For testing, and nothing else. wasm32 is the one build that leaves natives out
 * (tools/wasm/absent_natives.c), and it is also the one build nobody runs while working -- so the
 * checks that answer "this build has no implementation of that" had no fixture anywhere it could
 * fail, and the bug in them shipped and turned 115 wasm fixtures red for two weeks. Withholding a
 * module here makes every resolution answer as the partial build would: the type checker, the
 * reachability pass in capcheck.c, and the interpreter's call-time lookup alike, because all three
 * come through `resolve_decl_index`. Parsed once; a module is named as its natives' prefix, so
 * `net` withholds `net::*` and nothing else. */
static int withheld_for_testing(const char *qualified_name) {
    static int parsed = 0;
    static const char *list = NULL;
    if (!parsed) {
        list = getenv("ZIMAN_TEST_ABSENT_NATIVES");
        parsed = 1;
    }
    if (list == NULL || *list == '\0') return 0;
    const char *sep = strstr(qualified_name, "::");
    if (sep == NULL) return 0;
    size_t module_len = (size_t)(sep - qualified_name);
    for (const char *p = list; *p != '\0';) {
        const char *end = strchr(p, ',');
        size_t n = end != NULL ? (size_t)(end - p) : strlen(p);
        if (n == module_len && strncmp(p, qualified_name, n) == 0) return 1;
        if (end == NULL) break;
        p = end + 1;
    }
    return 0;
}

static int resolve_decl_index(const FunctionDecl *fn) {
    int found = lookup_index(fn->name);
    /* The declaration's name is the *vocabulary*; the C symbol is a different thing, and
     * since F180 they are allowed to differ. Two natives can share one declared name --
     * `filter` is implemented once for `[T]` and once for `MutableArray<T>` -- and
     * `native_register` is keyed by a single string, so the symbol keeps the world prefix
     * the vocabulary gave up. This is the whole of the declaration-to-symbol link, and it
     * is deliberately the last place in the compiler where that prefix means anything:
     * nothing a reader writes, completes or sees in `--api builtins` carries it. */
    if (found < 0 && fn->params.count > 0) {
        Type p0 = fn->params.items[0].type;
        const char *prefix = NULL;
        /* **An array of bytes is its own world.** `number`'s `to_hex` has a `[byte]`
         * member beside its `byte`, `int` and `bigint` ones (2026-10-24), and the symbol
         * it wants is `bytes_to_hex` -- which is what this library calls that world
         * everywhere else: `to_bytes`, `bytes_to_string`, `bytes_from_hex`,
         * `bytes_equal`. Deriving `array_to_hex` would have been a symbol nobody
         * registers, which is exactly what happened before this branch existed. The
         * generic array natives are unaffected: their element is a type parameter, not
         * `byte`, so they still derive `array_`. */
        if (p0.kind == TY_ARRAY && p0.elem != NULL && p0.elem->kind == TY_BYTE) prefix = "bytes_";
        else if (p0.kind == TY_ARRAY) prefix = "array_";
        /* The scalar worlds, added for `bits` (2026-10-24), which is the first module to
         * give one declared name three native implementations: `and` is a `byte`, an `int`
         * and a `bigint` operation. A scalar had no prefix until now because nothing
         * needed one -- prelude.c's own comment says so -- and these three are enough,
         * since `float`/`bool`/`string`/`decimal` have no overloaded native. */
        else if (p0.kind == TY_BYTE) prefix = "byte_";
        else if (p0.kind == TY_INT) prefix = "int_";
        else if (p0.kind == TY_BIGINT) prefix = "bigint_";
        /* `math` completed the scalar set (2026-10-24): `floor` is a `float` operation
         * answering an `int` and a `decimal` operation answering a `bigint`, which is two
         * implementations under one name. **Parameter one is all this reads**, so two
         * members of the same first type -- `floor(d)` and `floor(d, scale)` -- land on
         * the same symbol and that one C function dispatches on `argc`, the way
         * `to_upper`'s two arities already do. */
        else if (p0.kind == TY_FLOAT) prefix = "float_";
        else if (p0.kind == TY_DECIMAL) prefix = "decimal_";
        /* F213: `index_of` is the first set whose members are a `string` and an `[T]`, so
         * the string world needed a prefix of its own. Every other string native is still
         * registered under its bare name and so never reaches this fallback at all. */
        else if (p0.kind == TY_STRING) prefix = "string_";
        else if (p0.kind == TY_MAP) prefix = "map_";
        else if (p0.kind == TY_SET) prefix = "set_";
        else if (p0.kind == TY_STRUCT && p0.struct_name != NULL) {
            /* The builder worlds, added as the Map/Set pairing pass reached them (F195).
             * One table rather than a chain of strcmps because the next pass will add to
             * it, and a chain is where the fifth entry gets forgotten. */
            static const struct { const char *type_name; const char *prefix; } WORLDS[] = {
                {"MutableArray", "mutable_array_"}, {"MutableMap", "mutable_map_"},
                {"MutableSet", "mutable_set_"},     {"MutableString", "mutable_string_"},
                /* The cell, added when `mutable_get`/`mutable_set` became `get`/`set`
                 * (2026-10-22). Its prefix has no second underscore, so `get` on a
                 * `Mutable<T>` lands on the `mutable_get` that was already registered and
                 * the rename costs no C at all. Exact matching is what keeps this from
                 * colliding with `MutableSet`: `mutable_` + `set` is `mutable_set`, the
                 * cell's setter, where the set's own family is `mutable_set_add` and
                 * friends -- two names a letter apart, and the table never guesses.
                 *
                 * That pair stopped being hypothetical the same day. `mutable_set_add` was
                 * a declared Ziman name reached by its own spelling; it is now *only* a C
                 * symbol, derived here from `add` on a `MutableSet`. Both halves of the
                 * near-collision are live and both are reached through this table. */
                {"Mutable", "mutable_"},
            };
            for (size_t w = 0; w < sizeof WORLDS / sizeof WORLDS[0]; w++) {
                if (strcmp(p0.struct_name, WORLDS[w].type_name) == 0) {
                    prefix = WORLDS[w].prefix;
                    break;
                }
            }
        }
        if (prefix != NULL) {
            char symbol[128];
            /* **The prefix goes on the bare name, inside the module's own namespace.** A
             * prelude declaration's `fn->name` is bare, so `array_` + `len` is the symbol
             * and this split is a no-op. A bundled module's is `<path>::<name>`
             * (`self_qualify_module`), and its registrations carry that same path --
             * `native_register("bits::byte_and", ...)` -- so the symbol wanted is
             * `bits::byte_and`, not `byte_bits::and`. `bits` is the first module to reach
             * this fallback at all: until one declared name had two native
             * implementations, every module native was found by its own spelling. */
            const char *sep = strstr(fn->name, "::");
            if (sep != NULL) {
                snprintf(symbol, sizeof symbol, "%.*s%s%s",
                         (int)(sep + 2 - fn->name), fn->name, prefix, sep + 2);
            } else {
                snprintf(symbol, sizeof symbol, "%s%s", prefix, fn->name);
            }
            found = lookup_index(symbol);
        }
    }
    if (found >= 0 && withheld_for_testing(entries[found].qualified_name)) return -1;
    return found;
}

NativeFn native_resolve_decl(const FunctionDecl *fn) {
    int i = resolve_decl_index(fn);
    return i < 0 ? NULL : entries[i].fn;
}

/* The same resolution, answering what the capability check needs: the registered symbol and its
 * class bits. -1 when this build registers nothing for the declaration. */
int native_resolve_decl_caps(const FunctionDecl *fn, const char **symbol) {
    int i = resolve_decl_index(fn);
    if (i < 0) return -1;
    if (symbol != NULL) *symbol = entries[i].qualified_name;
    return entry_caps(i);
}
