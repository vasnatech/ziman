/* **The static half of `--deny`: refuse, before it runs, a program that can reach a refused native.**
 *
 * Runs at the end of `typecheck`, only when a capability policy is in force (src/capability.h), so
 * a run without one is untouched. By then every call has resolved to its declaration (`call_fn`),
 * every function used as a value to its own (`fn_ref`), and every `spawn` to the one it starts
 * (`spawn_fn`) -- which are the only ways one function reaches another.
 *
 * **Two passes.** The first gives every function in the program -- the user's, every bundled module
 * it imports, the prelude -- the set of classes it can reach: a native's own, and the union of
 * everything its body calls, takes as a value or spawns, lambdas included, to a fixed point (so
 * recursion is fine). The second reports, at the user's own call sites, every one that crosses into
 * library code or a native whose set holds a refused class.
 *
 * **What is a root -- what can run without being called from code this pass sees:**
 *
 * - every function in the user's own files, called or not. As conservative as the wasm refusal
 *   (typecheck.c, `native_resolve_decl`), which refuses a call wherever it is written;
 * - every module-level `val`, the library's included, since all of them are evaluated at start;
 * - every `<type>_compare` and `<type>_message`, which the interpreter calls by name for `Ord` and
 *   `error_message` rather than from a call site.
 *
 * A library function that no root reaches is not a refusal: `use fs` to read a file, under
 * `--deny fs-write`, is the case that has to work, and `fs.zm` has `write_text` in it. The
 * interpreter's own call-time check (interpreter.c, call_function) is the backstop for anything
 * reached another way -- a bundled generator running at load time is the one known case.
 *
 * **A native this build does not have is the same question with a different answer**, and it runs
 * whether or not a policy is in force. wasm32 leaves out the natives of `net`, `compress` and
 * others; `use time` imports `net` through a chain of modules, and checking every call in every
 * imported function -- what typecheck.c did with a library body until 2026-12-29 -- refused every
 * program that imported `time`, 115 of the suite's fixtures, while the commit that added the check
 * said in as many words that a program using only a module's pure parts must keep working. So
 * typecheck.c refuses a call to an absent native only where the program itself writes it, and this
 * pass refuses a crossing into library code that can reach one: `CAP_ABSENT`, below, reported as a
 * type error and not as a capability. */
#include "capcheck.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "capability.h"
#include "derive.h"
#include "error.h"
#include "native.h"
#include "xalloc.h"

/* **Not a capability: a native this build does not have.** It rides the same reachability as the
 * classes, because "which of the program's calls can end in this native" is the same question
 * whether the native is denied or missing -- but it is never a policy, so it lives here and not in
 * capability.h, and it is reported as the type error it was before this pass existed. */
#define CAP_ABSENT (1 << 29)

/* The class bits as small indices, for the "which callee gave this class" table: the nine classes,
 * then CAP_UNCLASSIFIED, then CAP_ABSENT. */
#define N_SLOTS 11
static int slot_of(int bit) {
    if (bit == CAP_UNCLASSIFIED) return N_SLOTS - 2;
    if (bit == CAP_ABSENT) return N_SLOTS - 1;
    for (int i = 0; i < N_SLOTS - 2; i++) {
        if (bit == (1 << i)) return i;
    }
    return N_SLOTS - 2;
}

typedef struct {
    FunctionDecl *fn;
    int caps;
    /* For each class: the function (an index) this one reached it through, or -1 when this one is
     * the native that has it. Only meaningful for a bit in `caps`. */
    int via[N_SLOTS];
    int *edges;
    int n_edges, cap_edges;
    const char *native_symbol;
} Node;

typedef struct {
    Node *nodes;
    int count, capacity;
    /* FunctionDecl* -> index, open addressing. */
    FunctionDecl **keys;
    int *vals;
    int table_size;
} Graph;

static unsigned hash_ptr(const void *p) {
    uintptr_t x = (uintptr_t)p;
    x ^= x >> 16;
    x *= 0x45d9f3bu;
    x ^= x >> 16;
    return (unsigned)x;
}

static void table_grow(Graph *g);

static int intern(Graph *g, FunctionDecl *fn) {
    if (g->count * 2 >= g->table_size) table_grow(g);
    unsigned mask = (unsigned)g->table_size - 1;
    unsigned h = hash_ptr(fn) & mask;
    while (g->keys[h] != NULL) {
        if (g->keys[h] == fn) return g->vals[h];
        h = (h + 1) & mask;
    }
    if (g->count == g->capacity) {
        g->capacity = g->capacity == 0 ? 256 : g->capacity * 2;
        g->nodes = ziman_xrealloc(g->nodes, (size_t)g->capacity * sizeof(Node));
    }
    Node *n = &g->nodes[g->count];
    memset(n, 0, sizeof *n);
    n->fn = fn;
    for (int i = 0; i < N_SLOTS; i++) n->via[i] = -1;
    if (fn->is_native) {
        int caps = native_resolve_decl_caps(fn, &n->native_symbol);
        n->caps = caps < 0 ? CAP_ABSENT : caps;
    }
    g->keys[h] = fn;
    g->vals[h] = g->count;
    return g->count++;
}

static void table_grow(Graph *g) {
    int old_size = g->table_size;
    FunctionDecl **old_keys = g->keys;
    int *old_vals = g->vals;
    g->table_size = old_size == 0 ? 1024 : old_size * 2;
    g->keys = ziman_xcalloc((size_t)g->table_size, sizeof(FunctionDecl *));
    g->vals = ziman_xcalloc((size_t)g->table_size, sizeof(int));
    unsigned mask = (unsigned)g->table_size - 1;
    for (int i = 0; i < old_size; i++) {
        if (old_keys[i] == NULL) continue;
        unsigned h = hash_ptr(old_keys[i]) & mask;
        while (g->keys[h] != NULL) h = (h + 1) & mask;
        g->keys[h] = old_keys[i];
        g->vals[h] = old_vals[i];
    }
    free(old_keys);
    free(old_vals);
}

/* ---------------------------------------------------------------------------------------------
 * One walk over a body, used twice: to collect a function's edges, and to report its sites. */

typedef enum { SITE_CALL, SITE_REF, SITE_SPAWN } SiteKind;

typedef struct Walk {
    Graph *g;
    int from;          /* collecting: the node whose edges these are */
    int reporting;     /* reporting: raise an error at each site that crosses into a refused class */
    int user_root;     /* reporting from the user's own code: only sites leaving it are reported */
    int refused;
} Walk;

static void walk_stmt(Walk *w, Stmt *s);
static void walk_expr(Walk *w, Expr *e);

static void add_edge(Graph *g, int from, int to) {
    Node *n = &g->nodes[from];
    if (n->n_edges == n->cap_edges) {
        n->cap_edges = n->cap_edges == 0 ? 8 : n->cap_edges * 2;
        n->edges = ziman_xrealloc(n->edges, (size_t)n->cap_edges * sizeof(int));
    }
    n->edges[n->n_edges++] = to;
}

/* "fs::write_text" as it is written in a program, "fs.write_text". */
static void dotted(const char *name, char *out, size_t size) {
    size_t j = 0;
    for (size_t i = 0; name[i] != '\0' && j + 1 < size; i++) {
        if (name[i] == ':' && name[i + 1] == ':') {
            out[j++] = '.';
            i++;
        } else {
            out[j++] = name[i];
        }
    }
    out[j] = '\0';
}

static void append(char *buf, size_t size, const char *fmt, const char *a) {
    size_t used = strlen(buf);
    if (used + 1 < size) snprintf(buf + used, size - used, fmt, a);
}

/* "fs.write_text -> fs.write_text_raw": the way `bit` is reached from `start`. */
static void chain_text(Graph *g, int start, int bit, char *buf, size_t size) {
    int slot = slot_of(bit);
    int at = start;
    buf[0] = '\0';
    for (int hops = 0; hops < 12; hops++) {
        char name[256];
        dotted(g->nodes[at].fn->name, name, sizeof name);
        append(buf, size, hops == 0 ? "%s" : " -> %s", name);
        int next = g->nodes[at].via[slot];
        if (next < 0) return;
        at = next;
    }
    append(buf, size, "%s", " -> ...");
}

/* "calling 'net.connect' ", "taking 'f' as a value ", "spawning 'serve' ". */
static void site_text(SiteKind kind, const char *name, char *msg, size_t size) {
    if (kind == SITE_REF) snprintf(msg, size, "taking '%s' as a value ", name);
    else snprintf(msg, size, "%s '%s' ", kind == SITE_CALL ? "calling" : "spawning", name);
}

static void raise_recoverable(const char *phase, int line, int col, const char *msg) {
    jmp_buf jb;
    ziman_recovery_push(&jb);
    if (setjmp(jb) == 0) {
        ziman_error(phase, line, col, "%s", msg);
    }
}

/* **A crossing that can end in a native this build does not have.** A type error, as the direct
 * call to one is in typecheck.c: nothing about the run's policy would change it. */
static void report_absent(Graph *g, int target, SiteKind kind, int line, int col) {
    char name[256], msg[4096], chain[1024];
    dotted(g->nodes[target].fn->name, name, sizeof name);
    site_text(kind, name, msg, sizeof msg);
    if (g->nodes[target].via[slot_of(CAP_ABSENT)] < 0) {
        append(msg, sizeof msg, "%s", "reaches a native function this build has no implementation of");
    } else {
        chain_text(g, target, CAP_ABSENT, chain, sizeof chain);
        append(msg, sizeof msg, "%s", "reaches a native function this build has no implementation of: ");
        append(msg, sizeof msg, "%s", chain);
    }
    append(msg, sizeof msg, "%s",
           ". A 'native fn' is provided by the interpreter in C and nothing is registered under that "
           "one, so the call would fail the moment it got there. A build that leaves a module's "
           "natives out (wasm32 omits several) refuses every call that can reach one, and accepts "
           "a program that uses only the module's other parts");
    raise_recoverable("type", line, col, msg);
}

static void report_site(Walk *w, int target, SiteKind kind, int line, int col) {
    Graph *g = w->g;
    Node *t = &g->nodes[target];
    if (t->caps & w->refused & CAP_ABSENT) report_absent(g, target, kind, line, col);
    int refused = t->caps & w->refused & ~CAP_ABSENT;
    if (refused == 0) return;
    char name[256];
    dotted(t->fn->name, name, sizeof name);
    char msg[4096], how[1024];
    site_text(kind, name, msg, sizeof msg);
    how[0] = '\0';
    int first = 1;
    for (int i = 0; i <= 30; i++) {
        int bit = 1 << i;
        if (!(refused & bit)) continue;
        char flag[128], chain[1024], part[2048], allow[512];
        if (t->via[slot_of(bit)] < 0) snprintf(chain, sizeof chain, "it is a native");
        else {
            chain_text(g, target, bit, chain, sizeof chain);
            append(chain, sizeof chain, "%s", ", a native");
        }
        snprintf(part, sizeof part, "%s%s (capability '%s'), which this run refuses (%s): %s", first ? "" : "; and ",
                 capability_does(bit), capability_name_of_bit(bit), capability_denied_by(bit, flag, sizeof flag), chain);
        append(msg, sizeof msg, "%s", part);
        capability_how_to_allow(bit, allow, sizeof allow);
        if (how[0] != '\0') append(how, sizeof how, "%s", " ");
        append(how, sizeof how, "%s", allow);
        first = 0;
    }
    append(msg, sizeof msg, "%s", ". ");
    append(msg, sizeof msg, "%s", how);
    raise_recoverable("capability", line, col, msg);
}

static void site(Walk *w, FunctionDecl *callee, SiteKind kind, int line, int col) {
    if (callee == NULL) return;
    Graph *g = w->g;
    int to = intern(g, callee);
    if (!w->reporting) {
        add_edge(g, w->from, to);
        return;
    }
    if (!(g->nodes[to].caps & w->refused)) return;
    /* From the user's own code, report the crossing into the library or a native, not every call
     * between the user's own functions: each of those is a root and reports its own crossings. */
    if (w->user_root && callee->source_file != NULL && !callee->is_native) return;
    report_site(w, to, kind, line, col);
}

static void walk_exprs(Walk *w, ExprList *list) {
    for (int i = 0; i < list->count; i++) walk_expr(w, list->items[i]);
}

static void walk_expr(Walk *w, Expr *e) {
    if (e == NULL) return;
    switch (e->kind) {
        case EXPR_INT: case EXPR_FLOAT: case EXPR_STRING: case EXPR_BOOL: case EXPR_UNIT:
        case EXPR_BIGINT: case EXPR_DECIMAL: case EXPR_BYTE:
            break;
        case EXPR_IDENT:
            if (e->fn_ref != NULL) site(w, (FunctionDecl *)e->fn_ref, SITE_REF, e->line, e->col);
            break;
        case EXPR_UNARY:
            walk_expr(w, e->as.unary.operand);
            break;
        case EXPR_BINARY:
            walk_expr(w, e->as.binary.left);
            walk_expr(w, e->as.binary.right);
            break;
        case EXPR_CALL:
            if (e->call_fn != NULL) site(w, (FunctionDecl *)e->call_fn, SITE_CALL, e->line, e->col);
            walk_expr(w, e->as.call.callee_expr);
            walk_exprs(w, &e->as.call.args);
            break;
        case EXPR_CAST:
            walk_expr(w, e->as.cast.operand);
            break;
        case EXPR_ARRAY_LIT:
            walk_exprs(w, &e->as.array_lit.elements);
            break;
        case EXPR_INDEX:
            walk_expr(w, e->as.index.array);
            walk_expr(w, e->as.index.index);
            break;
        case EXPR_STRUCT_LIT:
            for (int i = 0; i < e->as.struct_lit.fields.count; i++) walk_expr(w, e->as.struct_lit.fields.items[i].value);
            break;
        case EXPR_FIELD_ACCESS:
            if (e->fn_ref != NULL) site(w, (FunctionDecl *)e->fn_ref, SITE_REF, e->line, e->col);
            walk_expr(w, e->as.field_access.base);
            break;
        case EXPR_WITH:
            walk_expr(w, e->as.with_expr.base);
            for (int i = 0; i < e->as.with_expr.overrides.count; i++) walk_expr(w, e->as.with_expr.overrides.items[i].value);
            break;
        case EXPR_ENUM_ACCESS:
            walk_exprs(w, &e->as.enum_access.args);
            break;
        case EXPR_TRY_UNWRAP:
            walk_expr(w, e->as.try_unwrap.inner);
            break;
        case EXPR_LAMBDA: {
            /* A lambda's calls are its enclosing function's: that is where the value is made, and
             * nothing else can reach the body. */
            FunctionDecl *lam = (FunctionDecl *)e->lambda_decl;
            if (lam != NULL) walk_stmt(w, lam->body);
            break;
        }
        case EXPR_VALUE_BLOCK:
            walk_stmt(w, e->as.value_block.inner);
            break;
    }
}

static void walk_stmt(Walk *w, Stmt *s) {
    if (s == NULL) return;
    switch (s->kind) {
        case STMT_VAL: case STMT_VAR:
            walk_expr(w, s->as.decl.init);
            break;
        case STMT_ASSIGN:
            walk_expr(w, s->as.assign.value);
            break;
        case STMT_INDEX_ASSIGN:
            walk_expr(w, s->as.index_assign.target);
            walk_expr(w, s->as.index_assign.value);
            break;
        case STMT_IF:
            walk_expr(w, s->as.if_stmt.cond);
            walk_stmt(w, s->as.if_stmt.then_block);
            walk_stmt(w, s->as.if_stmt.else_block);
            break;
        case STMT_WHILE:
            walk_expr(w, s->as.while_stmt.cond);
            walk_stmt(w, s->as.while_stmt.body);
            break;
        case STMT_FOR:
            walk_expr(w, s->as.for_stmt.range_start);
            walk_expr(w, s->as.for_stmt.range_end);
            walk_expr(w, s->as.for_stmt.iterable);
            walk_stmt(w, s->as.for_stmt.body);
            break;
        case STMT_BREAK: case STMT_CONTINUE:
            break;
        case STMT_SPAWN:
            if (s->as.spawn_stmt.spawn_fn != NULL) {
                site(w, (FunctionDecl *)s->as.spawn_stmt.spawn_fn, SITE_SPAWN, s->line, s->col);
            }
            walk_exprs(w, &s->as.spawn_stmt.args);
            walk_expr(w, s->as.spawn_stmt.on_error);
            break;
        case STMT_DEFER:
            walk_expr(w, s->as.defer_stmt.call);
            /* The replay is the same call rewritten, so reporting from it would say everything
             * twice; it is still collected, in case it ever names something the call did not. */
            if (!w->reporting) walk_expr(w, s->as.defer_stmt.replay);
            break;
        case STMT_SWITCH:
            walk_expr(w, s->as.switch_stmt.scrutinee);
            for (int i = 0; i < s->as.switch_stmt.arm_count; i++) walk_stmt(w, s->as.switch_stmt.arms[i].body);
            break;
        case STMT_RETURN:
            walk_expr(w, s->as.ret.value);
            break;
        case STMT_EXPR:
            walk_expr(w, s->as.expr_stmt.expr);
            break;
        case STMT_BLOCK:
            for (int i = 0; i < s->as.block.stmts.count; i++) walk_stmt(w, s->as.block.stmts.items[i]);
            break;
        case STMT_VALUE_BLOCK:
            walk_stmt(w, s->as.value_block.inner);
            break;
        case STMT_YIELD:
            walk_expr(w, s->as.yield_stmt.value);
            break;
    }
}

/* ---------------------------------------------------------------------------------------------
 * The pass. */

/* The functions the interpreter calls by name rather than from a call site: `Ord`'s compare and
 * `error_message`'s message function, for every type the program has. */
static int is_convention_root(Module *module, const FunctionDecl *fn) {
    const char *name = fn->name;
    size_t n = strlen(name);
    int compare = n > 8 && strcmp(name + n - 8, "_compare") == 0;
    int message = n > 8 && strcmp(name + n - 8, "_message") == 0;
    if (!compare && !message) return 0;
    for (int i = 0; i < module->structs.count; i++) {
        const char *t = module->structs.items[i]->name;
        char *a = ziman_compare_function_name(t), *b = ziman_compare_function_name_flat(t);
        int hit = strcmp(a, name) == 0 || strcmp(b, name) == 0;
        free(a);
        free(b);
        if (hit) return 1;
    }
    for (int i = 0; i < module->enums.count; i++) {
        const char *t = module->enums.items[i]->name;
        char *a = ziman_compare_function_name(t), *b = ziman_compare_function_name_flat(t);
        char *c = ziman_message_function_name(t);
        int hit = strcmp(a, name) == 0 || strcmp(b, name) == 0 || strcmp(c, name) == 0;
        free(a);
        free(b);
        free(c);
        if (hit) return 1;
    }
    return 0;
}

/* Whether any native the program can see -- its own, the prelude's, every imported module's -- has
 * nothing registered under it. One resolution per native declaration, and on a build that has
 * every native (any but wasm32) the answer is no and the pass costs nothing more. */
static int has_absent_native(Module *module) {
    for (int i = 0; i < module->functions.count; i++) {
        FunctionDecl *fn = module->functions.items[i];
        if (fn->is_native && native_resolve_decl(fn) == NULL) return 1;
    }
    return 0;
}

void capability_check_module(Module *module) {
    int refused = capability_refused();
    /* **For testing the call-time check, and nothing else.** That check is the backstop for a path
     * this pass cannot see, and no such path is known in a user's program -- so without a way to
     * leave this pass out, the backstop could never be shown to work. Leaving it out weakens only
     * "refused before it starts": the native is still refused at the call. */
    if (getenv("ZIMAN_CAPABILITY_CALL_TIME_ONLY") != NULL) refused = 0;
    if (has_absent_native(module)) refused |= CAP_ABSENT;
    if (refused == 0) return;
    Graph g;
    memset(&g, 0, sizeof g);

    for (int i = 0; i < module->functions.count; i++) intern(&g, module->functions.items[i]);
    /* Edges, one function at a time; a walk may intern a declaration the list did not hold, which
     * the loop then reaches in turn. */
    for (int i = 0; i < g.count; i++) {
        FunctionDecl *fn = g.nodes[i].fn;
        if (fn->is_native || fn->body == NULL) continue;
        Walk w = {&g, i, 0, 0, refused};
        walk_stmt(&w, fn->body);
    }
    /* To a fixed point: a function reaches what anything it reaches reaches. */
    for (int changed = 1; changed;) {
        changed = 0;
        for (int i = 0; i < g.count; i++) {
            Node *n = &g.nodes[i];
            for (int e = 0; e < n->n_edges; e++) {
                int to = n->edges[e];
                int more = g.nodes[to].caps & ~n->caps;
                if (more == 0) continue;
                for (int b = 0; b <= 30; b++) {
                    if (more & (1 << b)) n->via[slot_of(1 << b)] = to;
                }
                n->caps |= more;
                changed = 1;
            }
        }
    }

    /* The reports. */
    for (int i = 0; i < module->functions.count; i++) {
        FunctionDecl *fn = module->functions.items[i];
        if (fn->is_native || fn->body == NULL) continue;
        int user = fn->source_file != NULL;
        if (!user && !is_convention_root(module, fn)) continue;
        Walk w = {&g, intern(&g, fn), 1, user, refused};
        ziman_set_error_file(fn->source_file != NULL ? fn->source_file : fn->origin_file);
        ziman_set_error_context(fn->derived_from);
        walk_stmt(&w, fn->body);
        ziman_set_error_context(NULL);
    }
    for (int i = 0; i < module->vals.count; i++) {
        GlobalValDecl *v = module->vals.items[i];
        Walk w = {&g, -1, 1, v->source_file != NULL, refused};
        ziman_set_error_file(v->source_file);
        walk_expr(&w, v->init);
    }
    ziman_set_error_file(NULL);

    for (int i = 0; i < g.count; i++) free(g.nodes[i].edges);
    free(g.nodes);
    free(g.keys);
    free(g.vals);
}
