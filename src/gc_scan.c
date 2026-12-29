#include "gc_scan.h"

#include <stdint.h>
#include <string.h>

#include "gc_lookup.h"
#include "stack.h"

static uintptr_t round_up(uintptr_t v, uintptr_t unit) {
    return (v + unit - 1) / unit * unit;
}

/* A conservative scanner reads every pointer-aligned word between the current stack pointer and the
 * top of the thread's stack, which is exactly what AddressSanitizer exists to forbid: the words
 * between live frames are its redzones, and the ones in dead frames belong to calls that have
 * returned. ASan therefore calls the loop below a stack-buffer-overflow on the first collection of
 * *any* program, which made `make asan` useless until this attribute existed -- not a bug and not
 * suppressible at run time, since stack-buffer-overflow has no runtime suppression (see the
 * Makefile's `asan` target, and docs/reviews/tasks/ F14). Excluding this one function from
 * instrumentation leaves the rest of the binary checked, which is the point.
 *
 * Valgrind objects to the same reads for its own reason -- the words are uninitialised, reported
 * through gc_lookup -- and that one needs tools/valgrind.supp rather than an attribute, since
 * valgrind instruments nothing at compile time. */
/* The reads themselves, and nothing else. The exemption sits here rather than on the whole function
 * so that only the loop is uninstrumented: `gc_scan_stack_roots`'s own frame keeps its redzones, so
 * an out-of-bounds write *into* it from instrumented code is still reported -- with the attribute
 * one level up it was not reported at all (docs/reviews/tasks/ F21). `noinline` because inlining
 * this back into an instrumented caller would instrument the loop again; GCC already declines to
 * inline across the mismatch, but the attribute says so rather than relying on that.
 *
 * It must be the loop that is exempt, not the arithmetic around it: ASan instruments memory
 * accesses rather than index computations, so a wrong `limit` or an off-by-one is invisible either
 * way -- moving the arithmetic out buys the frame's redzones, which is a different and smaller
 * thing than it sounds like. The vendored collector draws the line in the same place: bdwgc marks
 * `GC_mark_from`, `GC_mark_and_push_stack` and its two eager pushers, pairs the attribute with
 * `GC_ATTR_NOINLINE` in `mach_dep.c`, and leaves `GC_push_all_stacks` -- the driver -- unmarked. */
/* **The two feature tests cannot share one `#if`.** GCC did not implement `__has_feature` until
 * 14, and `&&` in a preprocessor expression does not stop the right-hand side from being *parsed*:
 * where the macro is unknown, `__has_feature` becomes `0` and `0 (address_sanitizer)` is a syntax
 * error rather than a false. Ubuntu 24.04 LTS ships GCC 13, so this one line stopped the whole
 * build there -- found by building in a container, which is the only thing that was ever going to
 * find it, since every machine this is developed on has GCC 14 or later. Nested, the inner test is
 * only reached where the macro exists. */
#if defined(__has_feature)
#  if __has_feature(address_sanitizer)
#    define ZIMAN_SCAN_UNDER_ASAN 1
#  endif
#endif
#if defined(__SANITIZE_ADDRESS__)
#  define ZIMAN_SCAN_UNDER_ASAN 1
#endif
#ifdef ZIMAN_SCAN_UNDER_ASAN
__attribute__((noinline)) __attribute__((no_sanitize_address))
#endif
static void scan_words(const Arena *a, uintptr_t start, uintptr_t limit,
                       void (*visit)(const void *obj, void *ctx), void *ctx) {
    for (uintptr_t p = start; p + sizeof(void *) <= limit; p += sizeof(void *)) {
        void *candidate;
        /* memcpy, not a `void **` cast and dereference, so reading raw stack bytes as a pointer
         * value never risks a strict-aliasing violation -- the bytes at `p` were written as
         * whatever type actually lives there (an int, a double, a real pointer, ...), never as a
         * `void *` through this address. */
        memcpy(&candidate, (const void *)p, sizeof(void *));
        const void *obj = gc_lookup(a, candidate);
        if (obj != NULL) visit(obj, ctx);
    }
}

/* The scan proper, in a frame of its own below gc_scan_stack_roots's -- see that function for why
 * the split matters. `noinline` because the whole point is that this frame's locals sit below the
 * caller's register save area, whatever order a compiler lays one frame out in. */
static __attribute__((noinline)) int scan_from_here(const Arena *a, void (*visit)(const void *obj, void *ctx), void *ctx) {
    char *low, *high;
    if (!ziman_stack_bounds(&low, &high)) return 0;
    (void)low; /* the scan only ever runs upward from here toward `high` -- see this file's own header comment */

    /* Same "the address of a local is (near enough) the stack pointer" idiom src/stack.h's own
     * ZIMAN_STACK_CHECK and ziman_stack_remaining already rely on -- not a new technique introduced
     * for this. Rounded up to a pointer-aligned address before the scan starts, defensively (in
     * practice this is already aligned on every platform this runs on). */
    char probe;
    uintptr_t start = round_up((uintptr_t)&probe, sizeof(void *));
    uintptr_t limit = (uintptr_t)high;

    scan_words(a, start, limit, visit, ctx);
    return 1;
}

/* **Callee-saved registers are spilled before the scan, or a pointer only a register holds is
 * missed.** The scan reads memory. A caller that keeps a heap pointer in a callee-saved register
 * (rbx, rbp, r12-r15 on x86-64; x19-x28 on AArch64) has it on the stack only if some frame between
 * that caller and the scan saved the register, and each frame saves only the ones it uses: with
 * GCC 15 -O2, gc_heap_collect saved r14/rbp/rbx and this function r12-r14/rbp/rbx, so a pointer
 * the interpreter kept in r15 across the call to the collector was invisible to it. It held by
 * luck -- exec_stmt, the usual caller, saves all six on entry and has no heap pointer in one when
 * it collects -- and gc_heap_test.c's register case, which puts a string's only reference in r15,
 * was swept. `__builtin_unwind_init` makes this frame save every callee-saved register, the way
 * Boehm's GC_with_callee_saves_pushed does (bdwgc mach_dep.c, which prefers the same builtin to
 * setjmp: glibc's setjmp mangles rbp, which is one of the registers in question).
 *
 * The scan then starts in a callee, not here, because where the save area sits relative to this
 * frame's own locals is the compiler's choice -- above them on x86-64, below them in AArch64 GCC's
 * layout -- and a local of a function this one calls is below all of it either way. The result is
 * used after the call so it cannot become a tail call, which would pop this frame, saves and all,
 * before the scan ran. Not under Emscripten: wasm has no registers a stack scan could read. */
int gc_scan_stack_roots(const Arena *a, void (*visit)(const void *obj, void *ctx), void *ctx) {
#if defined(__GNUC__) && !defined(__EMSCRIPTEN__)
    __builtin_unwind_init();
    int scanned = scan_from_here(a, visit, ctx);
    __asm__ volatile("" : "+r"(scanned));
    return scanned;
#else
    return scan_from_here(a, visit, ctx);
#endif
}
