# C implementation review — 2026-12-15

An independent review of the C in `src/`, judged as C: undefined behaviour, memory and thread
safety, robustness at the trust boundary, portability, and whether a new maintainer could work in
it safely. Not a review of the language or of the Ziman standard library.

Every finding is tagged `[V]` (I ran it, or I am citing a line I read at that line) or `[O]`
(opinion/judgement). Where a `[V]` rests on something someone else measured, it says so.

## 0. Starting point

| | |
|---|---|
| Commit | `9d7c205f` (`git rev-parse --short HEAD`), working tree clean before and after |
| `make check` | **EXIT=0**, including the North Star application suite. 5,168 `PASS` lines, 0 `FAIL`. |
| Size | 57,310 lines across 72 `.c` and 73 `.h` in `src/` (`wc -l src/*.c src/*.h`). Largest: `typecheck.c` 8,479, `prelude.c` 4,266, `parser.c` 3,705, `interpreter.c` 2,992, `loader.c` 2,481, `lsp.c` 2,090, `native_window.c` 1,976. |
| Compilers | `cc (GCC) 15.3.1 20260722 (Red Hat 15.3.1-1)`; `clang version 21.0.0` |
| Platform | Fedora, Linux 7.3.6, x86-64 |

### Invocations used

The repo's own flags are `-std=c11 -O2 -fwrapv -Wall -Wextra -Wpedantic -Wvla -Wshadow -g -pthread
-Ibuild`, with the collector build adding `-DZIMAN_GC -DGC_THREADS -include src/zgc.h
-Ivendor/bdwgc/include -D_GNU_SOURCE`. Everything below was built **out of tree**, into
`/tmp/ziman_review_c/`; nothing in the repository was modified except this file.

```sh
# A: no -fwrapv, -O2, strict-aliasing warnings on, collector configuration
cc -std=c11 -O2 -Wall -Wextra -Wpedantic -Wvla -Wshadow -Wstrict-aliasing=2 -g -pthread -Ibuild \
   -DZIMAN_GC -DGC_THREADS -include src/zgc.h -Ivendor/bdwgc/include -D_GNU_SOURCE \
   -o /tmp/ziman_review_c/builds/ziman-nowrapv $(ls src/*.c) vendor/bdwgc/libgc.a \
   -lm -lsqlite3 -lssl -lcrypto -lcrypt -lz -pthread

# B: -O3
cc -std=c11 -O3 -fwrapv -g -pthread -Ibuild <GC flags> -o .../ziman-O3 $(ls src/*.c) ...

# C: ASan, plain (nogc) configuration
cc -std=c11 -O1 -g -fno-omit-frame-pointer -pthread -Ibuild -fsanitize=address \
   -o /tmp/ziman_review_c/builds/ziman-asan-plain $(ls src/*.c) -lm -lsqlite3 -lssl -lcrypto -lcrypt -lz -pthread
# run with ASAN_OPTIONS=detect_leaks=0:detect_stack_use_after_return=0:halt_on_error=1

# D: UBSan, the project's own check set, plain configuration
cc -std=c11 -O1 -g -fno-omit-frame-pointer -pthread -Ibuild \
   -fsanitize=undefined,signed-integer-overflow,float-divide-by-zero,float-cast-overflow,bounds-strict,pointer-overflow,unreachable \
   -o /tmp/ziman_review_c/builds/ziman-ubsan-plain $(ls src/*.c) ...
```

Plus: `clang`/`gcc` at `-Weverything` and a wide gcc set in both configurations and in the GUI
configuration; `gcc -fanalyzer`; `clang --analyze`; the ATK reference-counting probe in Appendix G;
repeated `nogc` fixture sweeps; and a `--gc-stress=64` sweep.

**The sanitizer targets are built correctly**, including the two details most projects get wrong.
Each builds **both** configurations (`$(call san_link,...)` twice, `make/c.mk:269-304`) — necessary,
because 218 non-blank lines sit inside `#ifdef ZIMAN_GC` and `zgc.h` redirects the allocator
program-wide, so the two are different programs even where the source is identical. And `make tsan`
builds a **second, instrumented copy of Boehm** (`$(GC_LIB_TSAN)`), because `THREAD_SANITIZER`
derives from `__SANITIZE_THREAD__`, which the compiler defines per translation unit; without it
Boehm's signal-based stop-the-world meets TSan's signal interception unprepared. `ASAN_OPTS` sets
`detect_stack_use_after_return=0` for a measured reason (45 roots found with the option on against
92 with it off), and I confirmed the symptom: with it left on, the depth guard trips during prelude
loading and nothing runs at all (Appendix B).

I added out-of-tree builds only where the targets do not reach: `-O3`, `-fno-wrapv`, and
`-Wstrict-aliasing=2`.

## 1. Executive summary

1. The two-collector arrangement — the riskiest thing here — is **sound**: roots enumerated
   deliberately, `GC_MALLOC_ATOMIC`/`_UNCOLLECTABLE` right, nothing collectable allocated in a mark
   phase. `make check` is green and means something.
2. **Two memory-safety bugs (P0).** `fn main(){1}` — twelve bytes, well-formed — segfaults
   `ziman --check`: a union type confusion reads a literal's payload as a `char *`, at an address the
   program chooses (§2.1). And four lines of ordinary Ziman make `array_get` read off the end of a
   heap buffer (§2.2). Both ASan-confirmed, in a language whose premise is memory safety.
3. Beside them: unguarded `double`→integer conversions, reachable from the graphics path and a
   `/metrics` scrape (§2.3), and a `size_t`→`int` narrowing that corrupts any byte array over 2 GiB (§3.2).
4. **No X error handler exists anywhere in the tree**, so an unchecked `width`/`height` turns a wrong
   pixel into `exit(1)`, past every `Result` the window module returns (§5.1).
5. Super-linear blowups reachable from small files: **cubic** in the loader (16 KB of source → 60 s
   under `--check`) and quadratic in the formatter — both in modes the LSP runs on every keystroke —
   plus an unvalidated `Content-Length` that ends the language server (§5.8).
6. The pattern: where a check exists it is overflow-proof and well-placed; the defects are *absences*
   of one the same author wrote correctly nearby. Three of the eleven P0/P1s are in the 3,665 lines of
   UI/raster/a11y/ibus no review has covered before.
7. **Verdict: safe to build on, after the two P0s and the nine P1s.** Nothing is architecturally
   unsound; every finding is local and small.

## 2. Undefined and unspecified behaviour

### 2.1 `stmt_has_no_effect` reads a literal's payload as a `char *` — **P0** `[V]`

A twelve-byte, well-formed program segfaults the shipped compiler:

```
$ printf 'fn main(){1}' > f1.zm
$ ./ziman --check f1.zm
Segmentation fault (core dumped)      rc=139
```

Also under `--lint`, `--emit-derived --check` and a plain run; `--fmt` is unaffected. `typecheck.c:6342-6348`:

```c
switch (e->kind) {
    case EXPR_INT: case EXPR_FLOAT: case EXPR_STRING: case EXPR_BOOL:
    case EXPR_BIGINT: case EXPR_DECIMAL: case EXPR_BYTE:
    case EXPR_IDENT:
        return e->as.ident_name == NULL || strcmp(e->as.ident_name, "unit") != 0;
```

Seven literal kinds fall through into the `EXPR_IDENT` arm, which reads `e->as.ident_name`
unconditionally. `as` is a union (`ast.h:309-317`: `int64_t int_val; double float_val; int bool_val;
... char *ident_name;`), so for a literal the **payload bits are reinterpreted as a pointer** and
handed to `strcmp`. Classic union type confusion.

```
==1804083==ERROR: AddressSanitizer: SEGV on unknown address 0x000000000001 ... READ memory access
    #0 strcmp.part.0
    #1 stmt_has_no_effect src/typecheck.c:6348
    #2 check_stmt src/typecheck.c:7646
    #3 check_stmt_recovering src/typecheck.c:6497
    #4 check_function src/typecheck.c:7928
    #5 typecheck src/typecheck.c:8400
```

The behaviour is exactly what that diagnosis predicts, which is how I satisfied myself it is not
something else:

| statement | result |
|---|---|
| `fn main(){1}`, `{1.5}`, `{0x10}` | SEGV — the payload becomes the pointer |
| `fn main(){true}` | SEGV (`bool_val == 1` → `0x1`) |
| `fn main(){false}` | **clean diagnostic** — `bool_val == 0` makes the `== NULL` guard fire |
| `fn main(){"s"}` | clean diagnostic — `string_val` really is a `char *`, so `strcmp` works by luck |

`false` surviving *because its payload happens to be zero* is the clearest confirmation that the NULL
check is guarding a literal, not an identifier.

**The dereferenced address is chosen by the program.** `printf 'fn main(){140737488355328}'` →
`strcmp((char *)0x800000000000, "unit")` → SIGSEGV; a `float` literal supplies any bit pattern a
double can hold (`1e999` gives `0x7ff0000000000000`). It is a read, and the only thing the result
influences is whether a diagnostic is emitted, so it is a crash and a controlled wild read rather
than a usable write primitive.

**Why P0 above everything else here:** no hostile input is required — a bare literal statement is a
thing a beginner writes by accident, and the mode that crashes is `--check`, which is what an editor
runs on every keystroke through `--lsp`. Fix (S): give the seven literal kinds their own arm
returning 1 and leave `EXPR_IDENT` alone. A `tests/lang` fixture for `fn main(){1}` would have caught
it and would keep it caught.

Found by the fuzzing run (Appendix O), which rediscovered it 7 times from 5 independent seeds. I
reproduced it, read both cited lines, and ran the table above myself; full transcript in Appendix C.

### 2.2 `number.*_from_bytes` reads out of bounds — **P0** `[V]`

`src/native_number.c:21`, `:33`, `:177`, `:186`. The guard is:

```c
int64_t off = args[1].as.i;
if (off < 0 || off + 8 > arr->count) ziman_error(...);          /* native_number.c:21 */
for (int i = 7; i >= 0; i--) bits = (bits << 8) | array_get(arr, (int)(off + i)).as.by;
```

`off` is an unconstrained Ziman `int`. For `off` in `[INT64_MAX-7, INT64_MAX]`, `off + 8` wraps to a
large negative value, the guard passes, and `(int)(off + i)` truncates to an index near `-1`.
**`array_get` (`src/value.c:187-193`) performs no bounds check at all** — by design, because every
other caller has already checked.

Four lines of Ziman:

```
use number
fn main() {
    val b: [byte] = [1b, 2b, 3b, 4b]
    print(str(number.u32_from_bytes(b, 9223372036854775807)))
}
```

```
==1419206==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x7ba8122102ef
READ of size 1 at 0x7ba8122102ef thread T1
    #0 array_get src/value.c:188
    #1 be_from_bytes src/native_number.c:179
    #2 native_u32_from_bytes src/native_number.c:199
0x7ba8122102ef is located 1 bytes before 4-byte region [0x7ba8122102f0,0x7ba8122102f4)
```

All six `*_from_bytes` natives are affected (`f64`, `f32`, `u16`, `u32`, `i32`, `i64`); I confirmed
each separately (Appendix D). The read window is bounded to roughly 8 bytes before the buffer —
there is no write primitive here — but it leaks adjacent heap bytes into a Ziman `int` or `float`
the program can print, and the leaked value differs run to run, which is itself the proof that it is
reading live heap (Appendix D, three builds, three different `f64` answers).

**This is `-fwrapv`-independent**: I ran the same program against a build without `-fwrapv` at `-O2`
and against `-O3`, and all three give the same out-of-bounds read. `-fwrapv` is what makes the
overflow *defined-but-wrong* instead of undefined; it is not what enables the bug.

**Why P0 and not P1,** stated so the reader can disagree: it is read-only and bounded, and a program
that can pass the offset can already read its own memory by other means. What makes it P0 is the
threat model this module exists for — its own header says it carries "the little-endian IEEE-754
floats MySQL's binary protocol carries", i.e. parsing attacker-supplied bytes at an
attacker-influenced offset — and the fact that it is a *memory-safety violation in a language that
promises memory safety*, which is a property, not a severity.

Fix (S): `if (off < 0 || off > arr->count - width)` — `count` is non-negative and `width` is at most
8, so that subtraction cannot overflow — or `__builtin_add_overflow`. The same shape should be
checked for in any future native that takes a Ziman `int` offset.

**What this says about the gates.** `make asan` would have caught it the moment a fixture passed a
large offset. There is no such fixture. The tooling is right and the corpus has a hole; a
`number_from_bytes_offset_out_of_range` fixture closes it permanently.

### 2.3 Unguarded `double` → integer conversions — **P1** `[V]`

Converting a `double` outside the target's range, or a NaN, to an integer type is undefined (C11
6.3.1.4). Three families:

**`src/native_math.c:200`, `:205`, `:210`** — `value_int((int64_t)floor(args[0].as.f))` and the same
for `ceil`/`round`.

```
math.floor(1e300) = -9223372036854775808
math.floor(inf)   = -9223372036854775808
math.floor(nan)   = -9223372036854775808
cast 1e300 as int = 9223372036854775807      <- the interpreter's own policy
```

UBSan: `src/native_math.c:200:31: runtime error: 1e+300 is outside the range of representable values
of type 'long int'`.

What makes this a bug rather than a nitpick is that **the interpreter already has the right helper
and a stated policy, and these three natives bypass both.** `interpreter.c:48-54` is
`float_to_int_saturating`, documented as "truncates toward zero and saturates to INT64_MIN /
INT64_MAX (the same 'clamp, don't wrap' rule as `bigint as int`); NaN is 0", and `EXPR_CAST` uses it
at `interpreter.c:1782`. Measured side by side:

| | `as int` (saturating helper) | `math.floor` (raw cast) |
|---|---|---|
| `1e300` | `9223372036854775807` | `-9223372036854775808` |
| `nan` | `0` | `-9223372036854775808` |

(I checked this rather than taking it on report: the cast does **not** raise an error on NaN, as I
was told it did — it returns 0, exactly as the helper's own comment says.) Same language, same
conversion, two answers, and the one that is undefined is the one with no helper behind it.

And it is not only reachable by calling `math.floor` directly: the graphics library calls it on
user-supplied coordinates. Drawing a rect at `(-1e300, -1e300)` through `scene.fill` +
`raster.draw_into` reaches it (Appendix E) — the only UB site on that whole path, but it is there.

**`src/native_metrics.c:404`** — the Prometheus renderer:

```c
if (isinf(v)) { ... return; }
if (isnan(v)) { ... return; }
if (v == (double)(long long)v && v < 1e15 && v > -1e15) {
```

The range test is *after* the conversion in the `&&` chain, so a finite-but-huge gauge converts
first. `metrics.gauge("g", ...); metrics.set("g", 1e300); metrics.render()` gives
`src/native_metrics.c:404:5: runtime error: 1e+300 is outside the range of representable values of
type 'long long int'`. On x86-64 the answer still comes out right (the cast yields `INT64_MIN`, the
comparison fails, control falls through to the `%.*g` loop), but this is in a server's `/metrics`
scrape path. Fix: move the range test first. One line.

**`src/native_raster.c:351`, `:352`, `:577`, `:578`, `:731`, `:732`** — `(int64_t)floor(...)` on
values derived from a Ziman `[float]` spec. `[V]` on the lines; **I could not make these fire** — my
huge-coordinate probe tripped `native_math.c:200` first and nothing in `native_raster.c` after the
library clamped. Treat as latent.

### 2.4 Strict aliasing and type punning — clean, with one avoidable trap `[V]`

The project passes neither `-fno-strict-aliasing` nor `-Wstrict-aliasing`, so TBAA is live at `-O2`.
Building with `-Wstrict-aliasing=2` gives exactly **five** hits: `src/error.c:371`,
`src/interpreter.c:1988`, `:1990`, `:1992`, `:2031`. I read all five. They are the
`ZimanFramesRootAddrs` / `ZimanInterpRootAddrs` carriers, which store `(void **)&t_defer_envs` and
read it back as `*(Env ***)addr`. The *access* is always through the object's declared type
(`Env **` at `&t_defer_envs`, `Value *` at `&t_active_iters`, `Value` at
`&t_pending_handler`), so all five are conformant — a pointer-to-object round trip under C11
6.3.2.3p7 followed by a correctly-typed access. **No real aliasing violation in the tree.** `[O]`:
the `void **` carrier type buys nothing and costs a warning that the next person has to re-triage;
typed fields would retire all five.

The `__atomic` compare-exchange on a double's bits in `native_metrics.c:102-123` is **correct and
exemplary**: the three helpers take `unsigned long long *`, never `double *`, and convert with
`memcpy`. The file's own comment records that it was a `double` written through an `unsigned long
long *` cast and why that was undefined (A19). `native_http.c` has no such construct at all. The
function-pointer round trip in `interpreter.c:548-594` (storing a `NativeFn` in a `void (*)(void)`
so it can be loaded with `__atomic_load_n`, cast back to exactly the original type before calling)
is conformant under 6.3.2.3p8 and each field is single-typed by purpose.

### 2.5 `zgc.h`'s macro redefinitions — the dangerous shape is closed `[V]`

`src/zgc.h` redefines `malloc`/`calloc`/`realloc`/`strdup` and makes `free` a no-op, textually, in
every translation unit. The hazard the header's own comment records — a macro expanding the size
expression twice around a `realloc`, so `node->n` was read after the realloc had moved `node` — is
closed, and I verified it is closed *by construction*: `vendor/bdwgc/include/gc/gc.h:1462`,
`:1464`, `:1478`, `:1479`, `:1508` define `GC_MALLOC`/`GC_REALLOC`/`GC_MALLOC_ATOMIC`/`GC_STRDUP`/
`GC_FREE` as single-expansion wrappers around functions, in both the debug and the non-debug branch.
`calloc` goes through the real function `ziman_gc_calloc_at`, which both evaluates each argument
once and restores libc's overflow check. There is no remaining site where an argument to one of
these reads memory the call could move.

### 2.6 `-fwrapv` reliance `[V]`

I found no place that *intends* to wrap. The one place that depends on wrapping for its (wrong)
behaviour is §2.2, and §2.2 reproduces identically without `-fwrapv`. The `-fwrapv`/UBSan split in
the Makefile is right: `UBSAN_CHECKS` deliberately omits `-fwrapv` so the integer checks have
something to say, and `make/c.mk`'s comment says so.

### 2.7 Things only wrong at `-O2`/`-O3` `[V]`

I built at `-O3` and re-ran the §2.2/§2.3 reproductions: identical results, no new divergence. The
sanitizer builds are at `-O1`, so this is the one axis the standing targets do not cover; on this
tree it appears to cost nothing.

### 2.8 Dead code left by a correct fix — **P2** `[V]`

`src/stack.c:131-132`:

```c
t_reporting_overflow = 1;
ziman_error("runtime", 0, 0, "stack depth exceeded: ...");
t_reporting_overflow = 0;
ziman_stack_limit = saved; /* only reached when the error was recovered from */
```

`ziman_error` is `_Noreturn` (`src/error.h:16`) and recovery is a `longjmp`
(`jump_to_recovery`, `src/error.c:143`), so **both lines are unreachable and the comment is wrong.**
Clang says so directly (`src/stack.c:131:28: code will never be executed`) and `clang --analyze`
corroborates (`Value stored to 'saved' during its initialization is never read`).

`ziman_stack_limit` self-heals — the next `ziman_stack_slow` calls `measure_this_thread`, which
re-derives it (`src/stack.c:45-79`). `t_reporting_overflow` does not: the only other write in the
tree is the `= 1`. Its consumer is `src/error.c:438` (`locals_ok = ... && !ziman_stack_reporting_overflow()`),
so after one recovered stack overflow, `--locals` is silently suppressed for every subsequent error
on that thread. Low consequence; worth fixing because the comment will mislead the next reader.

This is an *artefact of a previous review's fix*: the 2026-10-14 review's §2.7 asked for
`ziman_error` to be `_Noreturn`, that was done, and these two lines became dead without anyone
noticing. Worth recording as a class.

## 3. Memory

### 3.1 What I checked, and what held `[V]`

- **`GC_MALLOC` vs `GC_MALLOC_ATOMIC`.** Correct everywhere I looked. `handles.c:64` allocates its
  slot table with `zalloc_atomic` *so that it is not scanned* — a membership table that kept its
  members alive would be a leak with a lookup on top — and `handles.c:22-58` states what actually
  roots a handle, admits an earlier version of that claim was false, and names the one residual
  hazard it could not demonstrate.
- **Allocation inside a mark phase.** None. `gc_mark.c:63-67` is the only allocation reachable from
  marking, and under `ZIMAN_GC` it is `GC_MALLOC_UNCOLLECTABLE`. `error.c:243-247` does the same for
  the frame stack. Both free the old block *after* publishing the new one, because `--profile`'s
  SIGPROF handler reads `t_frames` on that thread.
- **`mmap`/`munmap` in `arena.c`.** `scanned_unlink` happens strictly before any `munmap`, and the
  scanned-arena registry publishes with `__ATOMIC_RELEASE` / reads with `__ATOMIC_ACQUIRE`
  (`arena.c:215`, `:232`, `:234`, `:243`, `:244`), both link and unlink written so a thread
  suspended part-way through leaves a whole list behind. This is the file §3.4 should be compared to.
- **Intermittency.** Eight `nogc` sweeps and a full `--gc-stress=64` sweep, all green: Appendix F.

### 3.2 `value_byte_array` narrows `size_t` to `int` unchecked — **P1** `[V]`

`src/value.c:340-344`:

```c
Value value_byte_array(const uint8_t *buf, size_t n) {
    uint8_t *bytes = zalloc_atomic(n > 0 ? n : 1);
    if (n > 0) memcpy(bytes, buf, n);
    return value_array(type_scalar_array_ref(TY_BYTE), array_obj_new_bytes(bytes, (int)n));
}
```

`ArrayObj.count` is `int` (`src/value.h:56`). `value_int_array` (`:337`) has the same cast. The
string side of the same question **is** checked — `src/value.c:63`:
`if (len > 0xffffffffu) ziman_error("runtime", 0, 0, "string too long (limit is 4 GiB)")` — which is
what makes this an omission rather than a design choice.

Reproduced with a 2.5 GiB gzip bomb through the documented API:

```
compressed bytes = 11709349
decompressed len() = -1610612736
```

`compress.gunzip(data, 4000000000)` is a legal call with a legal `max_size`, and its documented
contract is "an Err if it decompresses to more than `max_size` bytes". It does not Err; it returns
`Ok` with a corrupt array. Downstream, the negative count is caught by the bounds checks
(`slice` refuses with "out of bounds for an array of length -1610612736") or turns into
`zalloc_atomic((size_t)a->count + 1)` at `src/value.c:347` — an 18-exabyte request that
`ziman_xcheck` reports and exits on. **So the consequence is a wrong answer and a loud abort, not
memory corruption** — which is `xalloc.h`'s policy working exactly as intended. It is still wrong,
and the fix is the one already written four hundred lines above it.

Note the asymmetry in which counts are dangerous: a length just over 2 GiB narrows to a *negative*
count (rejected by every bounds check), and a length just over 4 GiB narrows to a small *positive*
count (a silently truncated view, with no error at all). The second is the worse one.

### 3.3 Unbalanced interpreter state across a `longjmp` — **P2** `[V]`

`src/interpreter.c:2819-2840`:

```c
ziman_thread_boundary_enter(&boundary);
if (setjmp(boundary.jb) != 0) {
    *out_error = boundary.raw != NULL ? boundary.raw : boundary.message;
    return 0;                       /* <-- g_program/g_global_env not restored */
}
Module *saved = g_program;
Env *saved_env = g_global_env;
g_program = module;
if (module->globals != NULL) g_global_env = module->globals;
...
g_program = saved;
g_global_env = saved_env;
ziman_thread_boundary_leave();
```

When a generator fails at run time, the failure path returns without restoring either global — and
cannot restore them, because `saved`/`saved_env` are non-`volatile` locals assigned *after* the
`setjmp`, so their values on a `longjmp` return are indeterminate. The function's own comment
(`:2827-2829`) and `src/ast.h:1288-1298` both say in detail why this swap matters: F247 was exactly
the bug of one program resolving its parameter defaults in another's `Env`.

`[O]` on consequence: I could not construct a program where it produces a wrong answer. `g_program`
is read only by `value_compare` (`:2757`) and the two closure helpers (`:2769`, `:2776`), which are
reached only from interpretation, and the next `ziman_call_in_module` or `interpret` re-sets both.
The window is "between a failed generator and the next time either global is set", and nothing
appears to read them there today. It is a correctness bug waiting for a reader of `g_program` to be
added.

### 3.4 Two collector-visible lists are published without release/acquire — **P2** `[V]`

`src/gc_boehm_roots.c:71-82`:

```c
pthread_mutex_lock(&g_lock);
t->next = g_roots;
g_roots = t;
pthread_mutex_unlock(&g_lock);
```

`push_other_roots` (`:38-60`) walks `g_roots` from the collecting thread with **plain loads and no
lock**, and its comment justifies that on the grounds that every other thread is stopped so
"`g_roots` cannot change underneath this walk". That answers the *mutation* question and not the
*visibility* one: the writer's release is the mutex unlock, the reader has no acquire, so formally
these are racing accesses (C11 5.1.2.4), and on a weakly-ordered target the reader could see
`g_roots == t` with `t->next` and `t->frames` stale.

`src/native_thread.c:39-47` has the identical shape for `g_threads`.

What makes this worth writing down rather than dismissing:

1. **`arena.c` does the same job with explicit `__ATOMIC_RELEASE`/`__ATOMIC_ACQUIRE`** and a comment
   saying why (`arena.c:215`, `:243`). Two files, one pattern, one hardened and one not — and the
   one with the reasoning written down is the other one.
2. **`aarch64` is a release target**, not a hypothetical: `.github/workflows/release.yml` has it as
   a matrix entry built statically against musl. x86-64's TSO hides this entirely.
3. **`tools/tsan.supp` hides it**, by design and with the cost stated honestly in the file: the
   suppression is keyed on `race:push_other_roots`, and its own comment says "a genuine race inside
   anything `push_other_roots` calls would also be hidden".

In practice bdwgc's signal-based suspension almost certainly supplies the barrier. But "almost
certainly, via the internals of a vendored library" is a weaker guarantee than the two
`__atomic_store_n` calls it would take to not need it, on a path that runs once per thread.

### 3.5 Six untouched siblings of a fix `error.c` made twice — **P2** `[V]`

`error.c` was changed twice to free a root array **after** publishing its replacement, not before:
`frames_grow` (A23) and `ziman_call_stack_release` (F128). `error.c:347-356` states the reason in
full — "freeing first leaves a window in which `t_frames` is a dangling pointer and `t_frame_count`
still says how many frames are in it", with two named readers, one of them the collector's root
scan. **`interpreter.c`'s three equivalents do it the old way, in both directions.**

```c
static void defer_envs_grow(int capacity) {                 /* interpreter.c:235-247 */
    Env **fresh = ziman_xcheck(GC_MALLOC_UNCOLLECTABLE(...));
    if (t_defer_envs != NULL) {
        memcpy(fresh, t_defer_envs, ...);
        GC_FREE(t_defer_envs);        /* freed ... */
    }
    t_defer_envs = fresh;             /* ... then published */
```

Identically at `active_iters_grow:304-314` and `env_pool_grow:362-375`, and the mirror image at
`defer_envs_release:251`, `active_iters_release:319` and `env_pool_release_all:385`, each of which
`GC_FREE`s and *then* sets the pointer NULL and the count 0.

The reader is the same one `error.c` names: `push_other_roots` →
`ziman_interp_root_ranges` reads `*(Env ***)&t_defer_envs` together with `t_defer_env_count` from
whichever thread is collecting. A collection that suspends this thread between those two statements
walks `t_defer_env_count` entries of a block Boehm has just put on its free list. The three `*_grow`
functions are on the **ordinary execution path** — called from `interpreter.c:261`, `:330`, `:429`
every time one of these per-thread arrays doubles — so this window is live during normal running, not
only at teardown (the three releases are teardown-only, `:759-761`).

`[O]` on consequence: the freed block is still mapped, and `GC_free` on an uncollectable block writes
a free-list link into it, so the scan reads a link pointer as a conservative candidate — a false
positive that retains something for one extra cycle, not a crash. The reason to fix it anyway is that
this project has twice decided that this window is not acceptable and written down why, and
`make/c.mk` itself warns about exactly this failure mode ("the untouched sibling of a fix", A43/F130/
F131). Six lines moved.

### 3.6 `error.c`'s recovery stack is global, not per-thread `[O]`

`g_recovery[]`, `g_recovery_depth`, `g_recovery_mark[]`, `g_collected[]`, `g_error_count` and
`g_error_file` (`src/error.c:13-37`) are plain statics, while everything else that must be
per-thread in that file (`t_boundary`, `t_frames`, `t_frame_count`) is `__thread`. Two threads
holding recovery points at once would `longjmp` into each other's frames, and
`g_recovery_mark[]`/`gc_pending_restore` would restore one thread's C-stack chain head onto another.

This is safe today: every `ziman_recovery_push` caller is compile-time and single-threaded
(`lsp.c:659`, `:1995`; `derive.c:1168`, `:1190`, `:1334`; `parser.c:1586`; `typecheck.c`), and the
run-time path uses the per-thread `ThreadBoundary` instead. But that invariant is nowhere stated —
`error.h:40-58` describes the recovery machinery without saying "one thread only". One sentence in
the header; it is the kind of thing that gets violated by someone parallelising module loading.

## 4. Threads

18 of 72 `.c` files touch `pthread`; 10 use `__thread` (38 declarations). There are 108 `__atomic`
occurrences. I read the `__atomic` lines in the files below and every shared mutable table they
guard; I did not read all 108 individually, and say so rather than claim an exhaustive audit.

**What is right, and non-obviously so** `[V]`:

- **`native_metrics.c`.** Per-metric locks, not one registry lock, with the measurement that justified
  it (3.1M increments/s on one thread against 2.1M on eight, with a mutex). A new series is published
  with a release store *after* its `labels` is set (`:155`), so a reader that sees the higher count
  sees a complete entry; the `__ATOMIC_RELAXED` on the counter bump is right, because nothing is
  ordered against it.
- **`handles.c`.** 64 shards, with the table that chose the number. `shard_add` releases the lock
  across its allocation *because an allocation can start a collection and the collector runs
  finalizers on the allocating thread, which take this same lock*. The re-validation after
  re-acquiring (`s->capacity == seen && s->used == seen_used`) cannot ABA: `used` only grows except
  on a rehash, and a rehash changes it. `handleslot.c` is likewise correct on the block table and on
  the slot's `ptr`/`gen` pair.
- **Signals.** `native_terminal.c:93-131` is correct async-signal-safe code: `restore_now` uses only
  `write`/`tcsetattr`, the handler saves and restores `errno`, re-arms `SIG_DFL` and re-raises, and
  `claim_fatal_signals` refuses to steal a handler that is not `SIG_DFL`. `error.c:288`'s
  `__atomic_signal_fence` is on the *read* side only, with the measurement (9.5% on call-heavy code)
  for why the write side has none; safety there rests on `frames_grow` zeroing every slot it has not
  handed out, which it does.
- **Thread registration.** Only two `pthread_create` sites, both in `stack.c`, and every spawned
  thread goes `ziman_thread_begin` → `ziman_gc_register_thread_roots` → ... →
  `ziman_gc_unregister_thread_roots` → `ziman_thread_end` (`interpreter.c:724`, `:764-765`). No
  thread can leave a dangling TLS address in the root registry. (Closes the 2026-10-14 review's §3.4.)

**What is not:**

- §3.4 above: two registries published without release/acquire.
- §3.5 above: six root arrays freed before the replacement is published — the window is opened by
  *another* thread starting a collection, so it belongs on this list as much as on the memory one.
- §3.6 above: the recovery stack is global.
- **`XInitThreads` is never called and Xlib is reachable from any Ziman thread** `[V]`.
  `grep -rn "XSetErrorHandler\|XSetIOErrorHandler\|XInitThreads" src/` returns exactly two lines,
  both `XSetErrorHandler` around the SHM probe (`native_window.c:388`, `:391`). `g_display`,
  `g_slots[]`, `g_clip_text`, `g_cursors[]` are plain statics with no mutex, and nothing stops a
  program from `spawn`ing a thread that calls `window.present` while the main thread calls
  `window.poll`. libX11 does not support that without `XInitThreads`. Latent — every `lib/ui`
  program drives one window from one thread — but it belongs in that file's list of deliberate
  decisions, where it is not.
- **`tsan.supp`'s breadth** `[O]`. One entry, keyed on the frame whose contract explains why the
  access is safe, with the cost stated. I agree with the choice and with the file's own warning to
  keep it narrow — but it currently hides §3.4, which is a real (if benign-on-x86) finding inside
  exactly that frame. That is the argument for fixing §3.4 rather than widening the suppression.

I could not run `make tsan` to completion within this review's budget and say so rather than imply
coverage I do not have; the 2026-10-14 review did run it and reported both configurations green.

## 5. Robustness at the edges

### 5.1 The window backend has no X error handler — **P1** `[V]`

Xlib's default error handler prints to stderr and calls `exit(1)`. With no handler installed
(§4, two temporary ones around the SHM probe aside), **any X protocol error terminates the process,
walking past every `Result<_, string>` that `native_window.c` returns, past `with_window`'s
cleanup, and past every `defer`.**

That would be theoretical if the sizes were checked. They are not. `native_window.c:1101-1117`:

```c
int64_t width = args[2].as.i;
int64_t height = args[3].as.i;
if (width < 1 || height < 1) return window_err(ok, "...must be positive");
int n = 0;
uint8_t *rgba = array_copy_bytes(args[1].as.arr, &n);
size_t needed = (size_t)width * (size_t)height * 4u;
if ((size_t)n != needed) { ... }
```

No upper bound — compare `open_raw:1022`, which clamps both to 16384. With `width = 2^62` and
`height = 4`, `needed` wraps to 0, an **empty** byte array satisfies the test, and
`ensure_image(s, (int)width, ...)` gets `(int)2^62 == 0`. Reproduced against the committed
`./ziman-gui` on `DISPLAY=:0` with ~12 lines using only `window.with_window` and
`window.present_bytes`:

```
about to present
X Error of failed request:  BadValue (integer parameter out of range for operation)
  Major opcode of failed request:  53 (X_CreatePixmap)
exit=1
```

The same wrap is at `:1107`, `:1450` (`set_icon_raw`), `:1835` and `:1908` (the premul doors, where
the test is the weaker `n < needed`, so the wrapped 0 is satisfied by *any* buffer).

A second, independent route runs through `pack_region`'s clip. `native_window.c:1779-1780`:

```c
if (rx + rw > width) rw = width - rx;
if (ry + rh > height) rh = height - ry;
```

`[V]` by reading: with `rx = 1, rw = INT64_MAX`, `rx + rw` wraps to `INT64_MIN`, the test is false,
the clip is skipped, and `rw` stays `INT64_MAX`. The packing loop then runs zero times (`cx < rx + rw`
is immediately false) but the function still returns 1, and
`native_window_present_premul_raw:1857` calls `put_image(s, (int)rx, (int)ry, (int)rw, (int)rh)`
with `(int)INT64_MAX == -1`, which Xlib truncates into the protocol's CARD16. This was reported to
me as reproducing with a `Region { width: 9223372036854775807 }` through the public
`window.present_region`, giving `BadValue` on `X_ShmPutImage` with `Value in failed request: 0xffff`.
I verified the arithmetic by reading; I did not re-run that program myself.

The most realistic *ordinary* exposure is not the overflow at all: it is
`answer_selection_request:729`, where an application that asked for the clipboard and then quit
leaves a `BadWindow` on `XSendEvent`/`XChangeProperty` — and terminates the ziman process. Fix the
error handler first (one `XSetErrorHandler` at `ensure_display` that records instead of exiting);
that alone downgrades this whole family from "crash" to "bug".

### 5.2 `atspi.publish` leaks the accessibility tree on every call — **P1** `[V]`

`src/native_a11y.c:320-326` tears the previous tree down with

```c
/* ... each node holds a reference to its children, so dropping the root's list is what releases them. */
for (guint i = 0; i < root->kids->len; i++) g_object_unref(g_ptr_array_index(root->kids, i));
```

**The comment's premise is false.** I measured it against the system ATK 2.58.9 (Appendix G):

```
new:        parent=1 child=1
set_parent: parent=2 child=1     <- atk_object_set_parent refs the PARENT
ptr_add:    parent=2 child=1     <- g_ptr_array_add refs nothing
```

`kids` is `g_ptr_array_new()` with no element free func (`:132`). So: grandchildren are never
unref'd at all (nothing walks below the root's list); a node that is itself a parent carries an
extra reference from its own child's `set_parent` and so never reaches zero; and `g_root` gains one
permanent reference per top-level node per publish.

Compounding it, **`ziman_node_class_init` (`:138-143`) installs no `finalize`/`dispose` vfunc** — it
sets only `get_n_children`, `ref_child`, `get_description`, `ref_state_set`. So even a node that
*does* finalize leaks its `GPtrArray` and the two `g_strdup`s at `:334-335`. That part needs no
refcount argument at all: it is unconditional.

Reachability: `gallery/ui/desktop/gallery.zm:405` republishes the tree inside the render loop on
every repaint. These are GLib-allocator allocations, so `zgc.h` covers them in neither build.

### 5.3 `composite_row_flat` is the one of four that does not bound the clip mask — **P1** `[V]`

`src/native_raster.c:224-228`:

```c
if (has_mask) {
    int64_t at = mask_base + x;
    if (at < 0) continue;
    through = mask[at];
}
```

`mask_arr->count` is never read. The coverage array *is* bounded (`:220`) and the canvas *is*
bounded (`:232`). The three siblings all compute a `mask_len` and check it —
`composite_span_flat:276`/`:290`, `composite_row_gradient:415`/`:435`,
`composite_row_image:538`/`:556`. The invariant "the mask is at least as wide and tall as the drawn
extent" is maintained only in `lib/graphics/raster.zm`, and a native is the trust boundary, not the
Ziman that calls it. Note too that `zalloc_atomic(n > 0 ? ... : 1)` (`src/value.c:335`) means a
zero-length `[float]` has a non-NULL `floats`, so the `mask == NULL` guard at `:216` does not cover
the empty case either.

`[O]` on reachability: `composite_row_flat` is a non-`pub` `native fn` inside the library, so I
could not call it from a test program. Ranked here on the strength of the four-way asymmetry — the
other three are the author's own statement of what this one should do.

### 5.4 The fixed-capacity tables `[V]`

For each `#define`: what happens at the limit, whether it is checked, and whether the behaviour
matches the comment.

| Constant | Where | At the limit | Matches its comment? |
|---|---|---|---|
| `MAX_ERRORS 25` | `error.c:14` | Collected errors past 25 are `free`d and dropped; `ziman_error` prints "too many errors (N); stopping" and exits | yes |
| `MAX_RECOVERY_DEPTH 512` | `error.c:15` | A deeper push increments the depth but stores nothing; `jump_to_recovery` clamps to the table and jumps to the deepest *real* point | yes, and the comment says so |
| `MAX_REGISTERED_SOURCES 512` | `error.c:77` | Silently not registered → that file's errors print without an excerpt | undocumented, but a missing caret is the right failure |
| `RATE_SLOTS 4096` / `RATE_KEY_MAX 96` | `native_http.c:64-65` | Rate table evicts expired-then-oldest; conn table admits-and-does-not-track. Keys truncate at 96 | yes — all three are stated, including that truncation makes two long keys share a counter |
| `METRICS_MAX 64`, `METRICS_SERIES_MAX 128` | `native_metrics.c:48-49` | Series past the cap are dropped and **counted**, and the count is rendered as `ziman_metrics_dropped_series_total` | yes, and this is the best one here |
| `GC_MAX_STRUCT_CONTENT_MARKERS 8` | `gc_mark.c:130` | Hard `exit(1)` naming the constant | yes, deliberately — F126's note that "an argument about today's call sites is not a bound" is correct |
| `MAX_DEPTH 12` | `mapobj.c:13` | Collision list below the trie; `bit_at`'s largest shift is 55 on a `uint64_t` | yes |
| `MAX_DEPTH 512` | `native_json.c:28` | `fail(ps, "nesting is too deep")` | yes |
| `MAX_STACK_MB 768` | `stack.c:147` | `refuse_size` → `exit(2)`, with the measurement (768 works, 900 does not) | yes |
| `MAX_INSTRUCTIONS 20000`, `MAX_MATCH_BYTES 64M`, `MATCH_WORK_FLOOR`/`PER_BYTE` | `regex.c:18-73` | Refused at *compile* time, where a pattern is still an error rather than a dead process | yes, and the derivation is measured against this repo's own patterns |
| `ROW_MAX_CROSSINGS 1024` | `native_raster.c:637` | **Raised as an error naming the constant**, with a comment on why clamping would be worse | yes — the model the next two should follow |
| `WINDOW_MAX 16` | `native_window.c:53` | `Err("too many windows are open at once")` | yes |
| `WINDOW_MAX_REGIONS 16` | `native_window.c:157` | **Silently drops** regions past 16 | **no** — the comment claims a caller "would see at once"; they would see stale pixels, which reads as a repaint bug |
| `CLIPBOARD_MAX 4 MiB` | `native_window.c:62` | **Silently truncates**, and INCR transfers are not handled at all (§5.6) | **no** |

### 5.5 Allocation failure, `snprintf`, and non-terminated strings `[V]`

**Allocation failure.** `xalloc.h`'s policy — four wrappers that report the calling file and line and
exit, rather than 363 half-checks — is the right call for this program, and `[O]` I would make the
same one. It is policed by `tools/check_xalloc.py` with a *per-site* `/* xalloc-ok: */` marker rather
than a file-level exemption (F127 having shown the latter was too wide), and it demonstrably works:
the exabyte request in §3.2 produced `ziman: out of memory: an allocation failed at src/value.c:347`
and exit 1 — the promised behaviour, on a path nobody anticipated. `src/regex.c` is the one file that
handles NULL itself, because its buffers are the only ones sized by user input.

**`snprintf` truncation.** I checked every call in `error.c`, `native_http.c`, `native_metrics.c`,
`native_window.c`, `interpreter.c` and `native_thread.c`: all write into correctly-sized locals with
`sizeof`, and the only truncation reachable with realistic input is `RATE_KEY_MAX`, which is
documented.

**Non-NUL-terminated strings.** The discipline holds. `value_cstr` (`value.c:105-111`) returns `ptr`
when `ZSTR_TERM` is set and copies otherwise. Grepping for `.as.str.ptr` handed to any of
`strcmp/strlen/strstr/strchr/strcpy/strcat/atoi/atof/strtol/strtod/fopen/getenv/setenv/printf/
sprintf/snprintf/puts/fputs/dlopen/XStoreName/system/exec*` across all of `src/` gives **zero hits**.
`native_net_write_text_raw` (`native_net.c:1130`) passes `.ptr` with `.len`, which is correct (its
neighbouring comment claiming "a Ziman string is NUL-terminated" is stale; the code is right). The
window/a11y/ibus slice is clean too — all nine sites go through `value_cstr` or copy by length.

The other half — an embedded NUL reaching a path API — is **closed at the door**:
`bytes_to_string([47b,...,0b,...])` answers `Err("bytes contain a NUL byte and cannot be a string")`.
I tried to write the file it would otherwise truncate to and could not.

### 5.6 Clipboard: INCR unhandled, `bytes_after` ignored `[V]`

`native_window.c:818-834` reads `kind` and `left` from `XGetWindowProperty` and examines neither.
When the selection owner's data exceeds the server's maximum request size (GTK and Firefox switch
at a few hundred KB) the owner answers `kind == INCR` with a single 32-bit item holding the byte
count, and this returns those four bytes as the pasted *text*. Below the INCR threshold but above
`CLIPBOARD_MAX` it truncates silently. No memory-safety issue (for `format == 32`, Xlib allocates
8 bytes per item and this reads 4), just a wrong answer with no `Err`.

### 5.7 Recursion and the lexer/parser on hostile input `[V]`

The parser, typechecker and interpreter are all behind `ZIMAN_STACK_CHECK` (`stack.h:28`), which
compares a local's address against a per-thread limit derived from `pthread_getattr_np`, with a
margin of `max(size/50, 256 KiB)`. `parse_type` was the 2026-10-08 review's P0 for lacking one. Three
probes against the committed binary:

| Input | Result |
|---|---|
| `Map<string, ` × 20,000 nested in a type annotation | parses, no crash (exit 1, an ordinary type error) |
| `(` × 50,000 around a literal | parses **and runs**, exit 0 |
| `fn f(n: int) -> int { return f(n + 1) }` | `stack depth exceeded: this main thread's 512 MB stack is used up`, exit 1, bounded trace |

All three are handled. The trace bounding (`TRACE_HEAD 32` / `TRACE_TAIL 8`, `error.c:410-411`) is
doing its job — the runaway-recursion case produced a short report, not the 198,578 lines its own
comment records from before the fix.

**One thing the probes exposed:** `print_excerpt` (`error.c:100-120`) prints the offending source
line in full and then writes `col - 1` spaces to place the caret, with no width limit. The
20,000-deep type is one 260 KB line, so a single diagnostic emitted ~520 KB to stderr. Not a safety
problem and not reachable through the LSP (which goes through `g_sink` and never calls this), but on
the CLI it is an unbounded multiplier on a one-line error, and clamping the excerpt to a window
around the column is a few lines. P2.

**Fuzzing** (Appendix O): 130,000 blind-mutation executions under ASan + UBSan against `--check`,
`--check --json`, `--lint`, `--emit-derived --check`, `--api <path>` and three `--fmt` variants, in
five waves (byte-level, token-level and multi-module graphs), plus ~900 hand-written edge-case and
loader probes. Results:

- **One memory-safety defect: §2.1.** Rediscovered 7 times from 5 independent seeds. After it was
  neutralised out-of-tree so it stopped masking everything behind it, **112,000 further executions
  produced zero crashes and zero sanitizer reports.**
- **No lexer crash and no parser stack overflow**, across byte-level corruption (bit flips,
  truncation, splicing, NUL bytes, overlong UTF-8, surrogates, over-U+10FFFF, truncated sequences,
  BOM, bare `\r`) and targeted probes of unterminated strings/comments, bad `\u{...}`, and numeric
  literals up to 5,000 digits and `1e999999`. Nesting at 300 / 5,000 / 100,000 / 200,000 of every
  bracket and prefix operator, balanced and unbalanced, all return orderly diagnostics; at 200,000
  the project's own stack guard fires and reports a syntax error.
- **No loader crash** across 60 import-graph probes (self-import, 200-module cycle, 500-deep chain,
  `../`×8 traversal, a 10 KB import path, a self-symlink, 5,000 duplicate imports) and 12,000
  generated multi-module graphs.
- **Three super-linear blowups and one unvalidated length**, all in §5.8 below.

Caveats I am carrying over rather than dropping: this was **blind** mutation, not coverage-guided
(no AFL/honggfuzz on the machine, no libFuzzer harness), and only ~28% of even the token-level
mutants reached the typechecker — so deep typechecker paths behind several correlated conditions are
under-explored. The **interpreter was not fuzzed at all** (it does not start under ASan: instrumented
frames mis-size the depth guard), so nothing here speaks to the runtime.

Separately, I ran a 144-program extreme-integer sweep (Appendix D) across `number`, `bits`, `math`,
`substring`, `char_at`, `index_of`, `pad_start`, `pad_end`, `repeat` and `slice` with
`INT64_MAX`/`INT64_MIN`/`±2^31`/`2^32`/`-1`/`0`: **exactly six hits, all §2.2, no other crash and no
signal.** The index-handling family is confined to `native_number.c`.

### 5.8 Super-linear blowups reachable from small inputs — **P1** `[V]`

Four items: three complexity blowups and one unvalidated length. The first two I measured myself on
the committed `./ziman` (baseline for `fn main(){}` is 9 ms; timings in Appendix H), and both land in
modes the language server runs, which is what lifts them above "a benchmark curiosity". The 8 KB and
16 KB rows in (a) and the 80 KB row in (b) are the fuzzing run's measurements, reproduced two or
three times each there; the rows I took myself are marked.

**(a) The loader is cubic in a dotted/field-access chain. `--check`, `--lint`, `--lsp`.**

```
fn main() { val x = a.b.b.b … }      # N repeats of ".b"
```

| N | size | `--check` | |
|---|---|---|---|
| 2,000 | 4 KB | 1.11 s | mine |
| 4,000 | 8 KB | 7.55 s | mine |
| 8,000 | 16 KB | 52–69 s | fuzzing run, ×3 |

×6.8 per doubling → ≈ N^2.8. `--fmt` is unaffected, which localises it. `loader.c:892-904`:
`dotted_ident_chain` re-materialises the **whole prefix** at each recursion level, so one call on a
depth-`k` chain copies O(k²) bytes — and its only caller, `resolve_expr_refs`'s `EXPR_FIELD_ACCESS`
arm, recurses into the base at `loader.c:1467` and *then* calls it at `:1476`, so the call happens
once per node: Σ O(k²) = **O(N³)**. The measured exponent matches. A long method/field chain typed in
an editor stalls the language server. Fix: build the chain once, iteratively, or memoise it on the
node.

**(b) The formatter is quadratic in commas on one logical line. `--fmt`, `make fmt-check`, `--lsp`.**

```
fn main() { val x = [1,1,1, … ] }    # N elements
```

| N | size | `--fmt` | |
|---|---|---|---|
| 10,000 | 20 KB | 1.55 s | mine |
| 20,000 | 40 KB | 6.21 s | mine |
| 40,000 | 80 KB | 27.5 s | fuzzing run, ×2 |

Clean ×4 per doubling. `format.c:405-407`: `char_count` is a byte-by-byte UTF-8 count, and
`wrap_once` calls it as `char_count(out->s, ls, ...)` — always from the **line start** — once per
candidate comma in the inner loop (`format.c:425` and `:435`). For a line with M commas that is
Σ O(i) = O(M²). The same root cause is reached by five different syntactic shapes (array literals,
struct fields, enum variants, switch arms, function parameters), so one fix at `wrap_once` closes all
of them: carry the running character count forward instead of rescanning from `ls`. This was also the
only thing the fuzzer's three *hangs* turned out to be.

**(c) `#[derive]` is ~N^1.5–1.7 in the number of attributes.** 1,000 attributes on one struct costs
0.66 s; 16,000 costs 19.5–22.6 s. Lower severity (nobody writes that), and noted mainly because
the stack lands in the interpreter running the Ziman-implemented generator — a reminder that
**`--check` is not a pure front end**. Neither I nor the fuzzing run isolated which term is
super-linear, and neither of us is claiming one.

**(d) `--lsp` does not validate `Content-Length`. P1.** `lsp.c:273-285` takes it from
`atol(line + 15)`, checks only `< 0`, and then does `ziman_xmalloc((size_t)content_length + 1)`:

```
$ printf 'Content-Length: 999999999999\r\n\r\n{}' | ./ziman --lsp
GC Warning: Failed to expand heap by 976562632 KiB
GC Warning: Out of Memory! Heap size: 32 MiB. Returning NULL!
ziman: out of memory: an allocation of 1000000000000 bytes failed at src/lsp.c:282
rc=1
```

One header line from an untrusted client ends the language server. I checked for the obvious
`(size_t)x + 1 == 0` wrap and it is **not** reachable: it would need `content_length == -1`, which
the `< 0` guard rejects, and glibc's `atol` saturates at `LONG_MAX`. So this is a clean DoS, not
memory corruption — and note that the failure is `xalloc.h`'s, naming the exact line, which is that
policy paying off a second time (§5.5). Fix: bound it against `LSP_MAX_DOCUMENT`, which `lsp.c:352`
already defines for the other direction.

## 6. Portability and the build

### 6.1 Would not compile elsewhere vs. would compile and be wrong `[V]` by reading; `[O]` on the judgements

The project is Linux-only and says so, but it is already **not single-platform**:
`.github/workflows/release.yml` ships x86-64 *and* **aarch64**, both static against **musl**, and
`make/wasm.mk` builds for wasm32. Most of what usually bites is handled, and handled for recorded
reasons: `handles.c:11-14` documents a `size_t`-narrowing shift found only by building for wasm32
(clang folded it to `unreachable`); `stack.c` branches for Emscripten and Apple, noting that the two
APIs report the stack from opposite ends, and records that musl reports one more MB than glibc for
the same request; `CRYPT_LIB` is a variable so a musl link drops `-lcrypt` without editing six
places; `#ifdef __GLIBC__` guards `<malloc.h>`/`mallopt` in `native_http.c:9-28`, by *suspending* the
`zgc.h` macros rather than hand-declaring `mallopt`; `/proc/meminfo` and both cgroup generations are
read with a missing file treated as −1, not zero. I found no byte-order assumption outside the
hand-written big-endian conversions in `native_number.c`.

**The gap is memory ordering**: §3.4's two lists are where x86's TSO does work the source does not
state, and aarch64 is shipped.

**C11 conformance** holds, and the build knows why it matters: `make/c.mk`'s `embed_zm` escapes every
`?` as `\?` because **trigraphs are active under `-std=c11` and not under `-std=gnu11`**, so without
it a Ziman source containing `??!` would arrive as `|` inside the embedded standard library.

### 6.2 Other compilers and higher warning levels `[V]`

At the project's own warning level, **gcc 15.3.1 and clang 21 are both clean, in the plain
configuration, the collector configuration, and the full GUI configuration**
(`-DZIMAN_X11 -DZIMAN_ATSPI -DZIMAN_IBUS -DZIMAN_PORTAL` plus the atk/glib/gio cflags). Nothing
failed to compile under either compiler in any configuration available on this machine.

Two results stand out. **`-Wconversion` has exactly zero hits across all 72 files** — at 57k lines
that is not an accident. And `-Wmissing-prototypes`, `-Wstrict-prototypes`, `-Wold-style-definition`,
`-Wnull-dereference`, `-Wstringop-overflow=4`, `-Warray-bounds=2`, `-Wuse-after-free=3`,
`-Wduplicated-cond`, `-Wduplicated-branches`, `-Wundef`, `-Walloca`, `-Wshift-overflow=2` and
`-Wtrampolines` are all zero outside the GUI configuration (where the only two extras are
`G_DEFINE_TYPE_WITH_CODE` expansions).

`clang -Weverything` gives 258/307/316 warnings across the three configurations and gcc's wide set
121/122/124 (these counts and the GUI-configuration compile were produced as part of this review by a
delegated run; I verified the two findings that came out of them, the `-Wstrict-aliasing=2` set, and
the `-Wconversion` zero myself). After triage the bulk are by-design (82–87 `-Wpre-c11-compat`, 51 `-Wunused-macros` from
the force-included header, 22 `-Wswitch-default` — the same argument the project already made for
rejecting 414 `-Wswitch-enum`), and the only ones that survived reading the cited line are §2.3
(`-Wbad-function-cast` on the three `math` casts) and §2.8 (`-Wunreachable-code` on `stack.c:131`).
The 13–16 `-Wcast-align` hits are all `char*` views over allocator- or arena-aligned buffers; all 9
`-Wjump-misses-init` skip declarations dead after the label; the 32 `-Wdiscarded-qualifiers` are an
artifact of `-Wwrite-strings`. `clang --analyze` gives 73 reports of which two are real (§2.8, and a
`qsort(NULL, 0, ...)` at `profile.c:221` when `--profile` sampled nothing — formally UB, tolerated by
every real libc, one `if`).

**32-bit: not tested.** `gcc -m32` fails at `gnu/stubs-32.h` (`glibc-devel.i686` absent), and
`clang --target=wasm32-wasi` has no sysroot and there is no `emcc` on this machine. I have **no
measured 32-bit result**. From reading, the one 32-bit-relevant site I would check first is
`native_raster.c:167`'s `(int)out_len` over `pixels * (size_t)channels`.

### 6.3 `make analyze` has been failing since the `build/` move — **P1** `[V]`

`make/c.mk:321-324`:

```make
analyze:
	$(CC) ... -I$(BUILD) -fanalyzer -fsyntax-only $(GC_FLAGS) $(SRC)
	$(CC) ... -fanalyzer -fsyntax-only $(SRC)          # <-- no -I$(BUILD)
	@echo "analyze: -fanalyzer clean on both configurations"
```

The second invocation has no `-I$(BUILD)`. The generated headers moved from `src/` to `build/` on
2026-10-14; the analyzer was recorded clean on 2026-10-08. Verified:

```
$ cc -std=c11 -O1 -fwrapv -pthread -fanalyzer -fsyntax-only src/corelib.c
src/corelib.c:11:10: fatal error: meta_source.h: No such file or directory
```

So the plain configuration has not been analyzed for two months, and the target exits non-zero. Good
news: with `-Ibuild` added it is in fact still clean on both configurations, so this is a gate that
stopped running rather than a defect it was hiding. One-word fix — and `[O]` the lesson is the one
the repo already learned about `lib-manual-check`: **a target outside `make check` is a target that
rots.** `analyze` takes minutes, so it does not belong in `check-fast`; it belongs in CI on a timer.

### 6.4 The Makefile itself `[O]`

Better than most hand-written build systems of this size, and the comments do real work.
`SRC := $(wildcard src/*.c)` is the right call — `src/` is flat and every `.c` belongs in the binary.
Dependency tracking is `-MMD -MP` for `$(OBJ)`, and the single-step targets that have no depfile
(`ziman-nogc`, `ziman-gui`, `ziman-vg`, `ziman-allocprofile`) list `$(HDR)` bluntly instead, because
omitting it once let `make test-nogc` validate a stale binary after a `struct Value` change.
`make gui` is a separate binary rather than a flag, because a `-D` added to CFLAGS is invisible to
make — which is how the first attempt reported a passing test for a build that could not have passed
it. `.DEFAULT_GOAL := all` is stated rather than left to target order. Each of the vendored
collector's flags is justified against a real failure (`-fPIC` for an Ubuntu PIE link,
`-DNO_EXECUTE_PERMISSION` for Apple Silicon's W+X refusal).

**Do the gates gate?** Mostly yes. `check-fast` is 72 seconds and is wired as a pre-push hook through
version-controlled `tools/hooks`. Four Python guards (`check_libc_free.py`, `check_xalloc.py`,
`check_handle_sets.py`, `check_corelib_sources.py`) sit inside `check`, each encoding an invariant no
compiler can see — `check_libc_free.py` polices **both directions** of the `zgc.h` allocator
boundary, including the `XCreateImage`-takes-ownership direction that aborted the process on every
window close. **That is the single best practice in this repository** and I would copy it. The
exception is `analyze` (§6.3); the sanitizers, Memcheck and the benchmarks are outside `check` for
stated reasons I agree with.

## 7. Maintainability as C

### 7.1 What a new maintainer meets, honestly `[O]`

**Module boundaries are good.** Clear layering — lexer/parser/typecheck/loader over `ast.c`,
`value.c`/`value_copy.c`/`mapobj.c` as the value representation, `arena.c` + nine `gc_*.c` as memory,
26 `native_*.c` at the edge — and the `gc_*` split is what makes seventeen standalone C tests
possible, each linking only what it needs. `-Wmissing-prototypes` has zero hits, so nothing
non-`static` is accidentally exposed.

**The comments are the best thing here and occasionally the worst.** At their best they record a
*measurement* or an *incident* no reader could reconstruct: why 64 handle shards and not 16, why the
frame-stack push has no barrier (9.5% on fib(30), 12 paired rounds, CI given), why `b->used` and not
`b->size` is pushed to the collector (3.4–4.0s against 1.4–1.5s). I have rarely been able to answer
"why is this like this" as often from the source alone. Where they substitute for simpler code:
`handles.c` has 35 lines above a two-line `alloc_slots`, most of it about a rooting claim that was
wrong and has been corrected in place — valuable history, but archaeology in a hot path, and
`docs/MEMORY.md` is where it belongs. That file in turn opens by telling you 1,300 of its 2,130 lines
describe an abandoned design; the honesty is admirable and it is still a trap for a top-down reader.

**Function size is the one place I would push back.** `check_call` is **1,089 lines**
(`typecheck.c:4298`); `check_stmt` 553, `parse_primary` 546, `typecheck` 533, `eval_expr` 483. A
1,089-line function with that much branching is not reviewable as a unit, cannot be unit-tested, and
is where I would expect the next typechecker bug to be.

**Error-handling discipline.** `ziman_error` is `_Noreturn` and unwinds by `longjmp` to either a
compile-time recovery point or a per-thread `ThreadBoundary`. Under the collector nothing leaks
because nothing is freed; under `nogc` everything leaks, which that build's comment says is the
design. What an unwind leaves *half-initialised* is the real question: the `gc_pending` chain is
handled centrally and correctly through one hook (`ziman_recovery_set_unwind`), so no individual
recovery site has to remember — and `g_program`/`g_global_env` is the one place it is not (§3.3).
One hook for one kind of state is elegant; it also means the *second* kind has nowhere to go.

### 7.2 What I would refuse to maintain `[O]`

Nothing, as an architecture. Three things I would want changed as a condition of taking it on:

1. **`check_call`.** Split it before adding anything to it.
2. **The native trust boundary.** It needs a stated convention — "a native validates every Ziman
   `int` it uses as an index or a size, with an overflow-safe comparison" — and a guard in `tools/`
   like the four that already exist. Every finding in §2.2, §3.2, §5.1 and §5.3 is one instance of
   its absence, and four Python guards is proof that this project already knows how to make such a
   rule stick.
3. **`src/lsp.c`'s role.** It is the one long-lived process; it holds recovery points and shares
   `error.c`'s single global recovery stack (§3.6); and it is downstream of every finding in §5.8 and
   of §2.1, because it runs `--check` and `--fmt` on whatever a user types. Five of this review's
   items land in it without being *about* it. It needs its own fuzzing corpus and its own place in
   the gates; today `make test-lsp` is the only thing that exercises it.

## 8. Prioritised recommendations

**P0 — fix now**

| | Finding | Effort | Smallest reproduction |
|---|---|---|---|
| 1 | §2.1 `stmt_has_no_effect` reads a literal's payload as a `char *`. Twelve bytes of well-formed source segfault `--check`, at an address the program chooses, in the mode the LSP runs on every keystroke. Give the seven literal kinds their own arm; add a `tests/lang` fixture. | **S** | `printf 'fn main(){1}' > f.zm && ./ziman --check f.zm` → rc 139 |
| 2 | §2.2 `number.*_from_bytes` reads out of bounds. A memory-safety hole in a memory-safe language, reachable from four lines of ordinary Ziman, leaking adjacent heap bytes into a printable value. Fix the guard in all six (`off > arr->count - width`), and add a fixture so `make asan` owns it from now on. | **S** | `print(str(number.u32_from_bytes([1b,2b,3b,4b], 9223372036854775807)))` |

**P1 — should fix**

| | Finding | Effort | Reproduction |
|---|---|---|---|
| 3 | §5.1 Install an X error handler at `ensure_display` that records instead of exiting, and clamp `width`/`height` in the four present/icon doors to `open_raw`'s 16384. Today any X protocol error is `exit(1)` past every `Result`. Fixing the handler alone downgrades the whole family. | **S** (handler) + **S** (clamps) | 12 lines using `window.with_window` + `window.present_bytes(w, [], 4611686018427387904, 4)` → `BadValue`, exit 1 |
| 4 | §2.3 Route the three `math` roundings through `float_to_int_saturating`, and reorder the `&&` at `native_metrics.c:404`. The interpreter already saturates for `as int` (`nan` → 0, `1e300` → INT64_MAX); these three give INT64_MIN for both, and the metrics one is on a scrape path. | **S** | `math.floor(1e300)` → `-9223372036854775808`; UBSan names the line |
| 5 | §5.2 Give `ZimanNode` a `finalize` vfunc and tear the tree down recursively. Unbounded leak in the only long-running loop in the system, under a comment asserting the invariant it does not implement. | **S** | ATK refcount probe, Appendix G |
| 6 | §3.2 Check `n > INT_MAX` in `value_byte_array`/`value_int_array`, as `value_string_flags` already does for 4 GiB. A 2.5 GiB `gunzip` currently returns `Ok` with `len() == -1610612736`. | **S** | `compress.gunzip(<2.5 GiB bomb>, 4000000000)` |
| 7 | §5.3 Bound the clip mask in `composite_row_flat` the way its three siblings do. | **S** | asymmetry at `native_raster.c:224` vs `:290`/`:435`/`:556` |
| 8 | §5.8a Build the dotted chain once instead of re-materialising the prefix per level (`loader.c:892-904`, called per node at `:1476`). Cubic: 16 KB of source costs 52–69 s under `--check`, and the LSP runs `--check`. | **S** | `'fn main() { val x = a' + '.b'*8000 + ' }'` |
| 9 | §5.8b Carry the running character count forward in `wrap_once` instead of rescanning from the line start (`format.c:425`, `:435`). Quadratic: 80 KB costs 27.5 s under `--fmt`, which `make fmt-check` and the LSP both run. Five syntactic shapes collapse to this one fix. | **S** | `'fn main() { val x = [' + ','.join('1'*40000) + '] }'` |
| 10 | §5.8d Bound `--lsp`'s `Content-Length` against `LSP_MAX_DOCUMENT`, which `lsp.c:352` already defines. One header line from an untrusted client ends the language server. | **S** | `printf 'Content-Length: 999999999999\r\n\r\n{}' \| ./ziman --lsp` |
| 11 | §6.3 Add `-I$(BUILD)` to `make/c.mk:323` and put `analyze` on a CI timer. A gate that has not run for two months. | **S** | `cc -std=c11 -O1 -fwrapv -pthread -fanalyzer -fsyntax-only src/corelib.c` |

**P2 — worth doing**

| | Finding | Effort |
|---|---|---|
| 12 | §3.4 Publish `g_roots` and `g_threads` with `__ATOMIC_RELEASE`/`__ATOMIC_ACQUIRE`, as `arena.c` already does for the same pattern. Costs nothing off the hot path; removes a guarantee currently resting on a vendored library's internals, on a target (aarch64 musl) that is shipped and that `tsan.supp` cannot see. | **S** |
| 13 | §3.5 Move the `GC_FREE` after the publishing store in `defer_envs_grow`, `active_iters_grow` and `env_pool_grow`, and after the clearing stores in the three matching `*_release` functions. Six lines, and the reasoning is already written out in `error.c:347-356` for the two siblings that were fixed. | **S** |
| 14 | §3.3 Make `ziman_call_in_module` restore `g_program`/`g_global_env` on the failure path (they must be `volatile`, or saved before the `setjmp`). | **S** |
| 15 | §2.8 Delete `stack.c:131-132` and clear `t_reporting_overflow` where it can actually be cleared. Also a reminder to re-read the neighbours of any `_Noreturn` that was added later. | **S** |
| 16 | §3.6 State in `error.h` that the recovery stack is single-threaded, or make it `__thread`. | **S** |
| 17 | §5.6 Handle `INCR` in the clipboard reader, or at minimum return an `Err` when `kind == INCR` or `left != 0` instead of four bytes of binary as text. | **M** |
| 18 | §5.4 `WINDOW_MAX_REGIONS` should error like `ROW_MAX_CROSSINGS`, not drop silently. | **S** |
| 19 | §4 Call `XInitThreads`, or document in `native_window.c`'s header that the backend is single-threaded. | **S** |
| 20 | §2.4 Give the root-address carriers typed fields instead of `void **`, retiring all five `-Wstrict-aliasing=2` hits. | **S** |
| 21 | §7.1 Split `check_call` (1,089 lines). | **L** |
| 22 | §7.2 Add a `tools/check_native_bounds.py`-shaped guard for the native trust boundary. | **M** |
| 23 | `profile.c:221` `qsort(NULL, 0, ...)` when nothing was sampled. | **S** |
| 24 | §5.7 Clamp `print_excerpt`'s source line and caret indentation to a window around the column. One 260 KB line currently emits ~520 KB of stderr for a single diagnostic. | **S** |

## 9. What earlier reviews got right and wrong

I formed my own view first, then read `docs/reviews/c-implementation-review-2026-10-08.md` and
`-2026-10-14.md` and re-ran their reproductions rather than trusting the text.

**Fixed, verified by reading the current code `[V]`:** 10-14 §2.1 `poison_declaration` writing
`items[-1]` (`typecheck.c:6473-6481` now scans the scope first); §2.2 `buf_appendf` over-reading a
stack buffer (`native_metrics.c:376-390` now measures with `vsnprintf(NULL, 0, ...)`); §2.6
`ziman_error` not `_Noreturn` (it is, `error.h:16` — **and that fix is what created §2.8**, which
neither review could have seen); §3.4 thread roots never unregistered (`interpreter.c:764`); §3.5
`ziman_call_stack_release` freeing before clearing (`error.c:357-361` now publishes the empty state
first). From 10-08: §2.2 `calloc`'s lost overflow check (now `ziman_gc_calloc_at`); §4.1/§4.2 the
missing parser guard and the unbounded VLA recursion (`-Wvla` is now in `PLAIN_CFLAGS` with zero
hits; Appendix N); §5.1 the `atomic_add_double` race (now a bits-based compare-exchange that never
accesses one object through the other's type).

**Still holds.** 10-08 §3.3's "the unscanned handle tables are safe today, with one load-bearing
assumption worth stating" — the assumption is still load-bearing, and `handles.c:22-58` now states
it, including that the original rooting claim was false. For an `[O]` finding that is the right
outcome: not fixed, written down.

**Where I disagree, mildly `[O]`.** 10-14 §2.5 reports strict aliasing as clean; at
`-Wstrict-aliasing=2` there are five hits, and although I believe all five are conformant (§2.4),
"clean" and "five warnings I had to read the standard to clear" are different claims. Both reviews
describe the fixed tables as "documented, and the behaviour matches the document"; §5.4 finds two
where it does not. But both are in files that did not exist then, which is the real point:
**`native_window.c`, `native_raster.c`, `native_a11y.c` and `native_ibus.c` are 3,665 lines no
previous review has covered, and three of my eleven P0/P1 items are in them.** That is where the next
review should start too.

I agree with the task notes' refusal of `-Wswitch-enum` (414 hits) — a missing arm should be a build
error, not fall to a default — and `-Wswitch-default`'s 22 should be refused for the same reason. I
agree with keeping `analyze` out of `make check`; §6.3 is what that cost, and the fix is a timer, not
a gate.

---

## Appendix — every experiment

Scratch tree: `/tmp/ziman_review_c/`. All programs below are ordinary Ziman using documented APIs.

### A. Baseline

```sh
$ git rev-parse --short HEAD
9d7c205f
$ git status --porcelain          # empty, before and after
$ make check                      # → EXIT=0; 5168 PASS, 0 FAIL (log: /tmp/ziman_review_c/make_check.log)
$ wc -l src/*.c src/*.h | tail -1
  57310 total
$ cc --version | head -1
cc (GCC) 15.3.1 20260722 (Red Hat 15.3.1-1)
$ clang --version | head -1
clang version 21.0.0
```

### B. ASan's `detect_stack_use_after_return` interaction (confirms the Makefile's comment)

With the option left at its default, nothing runs at all:

```
$ ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 .../ziman-asan-plain oob1.zm
ziman: runtime error at 0:0 in lib/prelude/prelude.zm: stack depth exceeded: this main thread's
512 MB stack is used up ...
```

With `detect_stack_use_after_return=0` (what `ASAN_OPTS` sets) the program runs and reports the real
bug. *Why it matters:* a reviewer who builds their own ASan binary and does not know this concludes
"the depth guard is broken", and one who does not halt on error concludes "the suite passes".

### C. §2.1 — the twelve-byte segfault

```
$ printf 'fn main(){1}'                 > f1.zm  && ./ziman --check f1.zm ; echo rc=$?
Segmentation fault (core dumped)   rc=139
$ printf 'fn main(){true}'              > f1b.zm && ./ziman --check f1b.zm; echo rc=$?
Segmentation fault (core dumped)   rc=139
$ printf 'fn main(){false}'             > f1c.zm && ./ziman --check f1c.zm; echo rc=$?
ziman: type error at 1:11 ...: this statement computes a value, discards it, and has no other effect
rc=1
$ printf 'fn main(){"s"}'               > f1d.zm && ./ziman --check f1d.zm; echo rc=$?
ziman: type error at 1:11 ...: this string is a statement on its own and is discarded ...
rc=1
$ printf 'fn main(){140737488355328}'   > f1e.zm && ./ziman --check f1e.zm; echo rc=$?
Segmentation fault (core dumped)   rc=139      # the address is the literal

$ ASAN_OPTIONS=detect_leaks=0:detect_stack_use_after_return=0:halt_on_error=1 \
    .../ziman-asan-plain --check f1.zm
==1804083==ERROR: AddressSanitizer: SEGV on unknown address 0x000000000001 ... READ memory access
    #0 strcmp.part.0
    #1 stmt_has_no_effect src/typecheck.c:6348
```

*Why the four-row table matters:* it discriminates the diagnosis. `false` not crashing (payload 0
satisfies `== NULL`) and `"s"` not crashing (payload really is a `char *`) are only explicable if the
NULL check is reading a literal through the `EXPR_IDENT` arm. Cited lines read: `typecheck.c:6342-6348`
and the union at `ast.h:309-317`.

### D. §2.2 — the out-of-bounds read

```
$ cat oob.zm
use number
fn main() {
    val b: [byte] = [1b, 2b, 3b, 4b]
    print(concat("u32 @ INT64_MAX  = ", str(number.u32_from_bytes(b, 9223372036854775807))))
    print(concat("i64 @ MAX-7      = ", str(number.i64_from_bytes(b, 9223372036854775800))))
    print(concat("f64 @ INT64_MAX  = ", str(number.f64_from_bytes(b, 9223372036854775807))))
}

$ ./ziman oob.zm                              # committed binary, -O2 -fwrapv, collector
u32 @ INT64_MAX  = 66051
i64 @ MAX-7      = 0
f64 @ INT64_MAX  = 2.827587587521824e-306

$ .../ziman-nowrapv oob.zm                    # -O2, NO -fwrapv
f64 @ INT64_MAX  = 2.835931614491226e-306

$ .../ziman-O3 oob.zm                          # -O3 -fwrapv
f64 @ INT64_MAX  = 2.760835371766608e-306
```

*Why it matters:* the `f64` answer differs across builds and runs because it is reading live heap
bytes that happen to precede the array — that variance is the proof, independent of the sanitizer.
And the bug is not an artefact of `-fwrapv` or of `-O2`.

ASan (full trace in §2.2): `heap-buffer-overflow`, `READ of size 1`, `1 bytes before 4-byte region`,
`#0 array_get src/value.c:188`.

**The 144-program extreme-integer sweep.** `/tmp/ziman_review_c/extremes/gen.py` generates one
program per (function, value) pair over 18 int-taking entry points and 8 extreme values
(`INT64_MAX`, `INT64_MIN`, `-1`, `0`, `±2^31`, `2^32`), run under ASan with `halt_on_error=1`:

```
=== ASAN p001  (f64_from_bytes)   === ASAN p009  (u32_from_bytes)
=== ASAN p017  (i32_from_bytes)   === ASAN p025  (i64_from_bytes)
=== ASAN p033  (f32_from_bytes)   === ASAN p041  (u16_from_bytes)
DONE
```

Six hits, all §2.2, no signals, nothing from `substring`/`char_at`/`index_of`/`pad_*`/`repeat`/
`slice`/`bits`/`math`. *Why it matters:* it bounds the family — this is a `native_number.c` problem,
not a systemic index-handling problem.

### E. §2.3 — float → integer

```
$ ./ziman mathub.zm
floor(1e300) = -9223372036854775808
floor(inf)   = -9223372036854775808
floor(nan)   = -9223372036854775808
cast 1e300 as int = 9223372036854775807      # the saturating helper, same conversion

$ ./ziman nancast.zm
nan as int = 0
inf as int = 9223372036854775807

$ UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 .../ziman-ubsan-plain mathub.zm
src/native_math.c:200:31: runtime error: 1e+300 is outside the range of representable values of type 'long int'
    #0 native_math_floor src/native_math.c:200

$ UBSAN_OPTIONS=... .../ziman-ubsan-plain metub.zm     # metrics.gauge + set(1e300) + render()
src/native_metrics.c:404:5: runtime error: 1e+300 is outside the range of representable values of type 'long long int'
    #0 append_value src/native_metrics.c:404
    #1 native_render src/native_metrics.c:459

$ UBSAN_OPTIONS=... .../ziman-ubsan-plain rastub.zm    # scene.fill of a rect at (-1e300,-1e300)
src/native_math.c:200:31: runtime error: -1e+300 is outside the range of representable values of type 'long int'
    #3 eval_binary src/interpreter.c:1110
```

*Why the last one matters:* the graphics library feeds user coordinates to `math.floor`, so this is
reachable without the program ever naming `math`. With `halt_on_error=0` the raster path reports
exactly one UB site — `native_raster.c`'s own casts do **not** fire, because the library clamps
first.

### F. Repeated sweeps (intermittency)

```sh
for i in 1 2 3 4 5 6 7 8; do BIN=./ziman-nogc TIMEOUT=20 ./tests/run_tests.sh; done
```

**Eight consecutive `nogc` rounds, each `1594 passed, 0 failed, 1 skipped`**, plus a ninth round on
the collector build with the same result. No intermittency, which is the signature this class of bug
would show.

**A trap worth recording for whoever re-runs this.** `tests/run_tests.sh` builds its command line
from the fixture's own sibling `.args` file (`run_tests.sh:142-148, 206`) and honours **no** environment
variable for extra flags — so `ZIMAN_ARGS="--gc-stress=64" ./tests/run_tests.sh` silently runs an
ordinary sweep, which is what my first attempt did. `--gc-stress` has no env form either
(`main.c:703`, `:831` parse the flag only). The way that works is a wrapper binary, since global
flags go before the file:

```sh
printf '#!/bin/sh\nexec /path/to/ziman --gc-stress=64 "$@"\n' > /tmp/ziman-stress; chmod +x $_
BIN=/tmp/ziman-stress TIMEOUT=900 ./tests/run_tests.sh
```

Run that way, the full sweep is **clean**:

```
1594 passed, 0 failed, 1 skipped
GCSTRESS_EXIT=0
```

So: **1,594 fixtures under `--gc-stress=64` (a collection at every 64th safe point), plus eight
`nogc` rounds and one ordinary collector round, all green.** That is the strongest negative result in
this review, because it is the configuration that previously found two mark-phase segfaults
(a missing GC root and a missing handle validation), and because §3.4 and §3.5 — the two ordering
defects I did find in the collector's root plumbing — are precisely the kind this sweep *cannot*
see: both are visibility/lifetime windows that x86's memory model and a still-mapped free-list block
hide. A clean sweep is evidence about the mark phase's correctness, not about those two.

Also green: all seventeen `make unit-tests` binaries, `gc_pending`, `gc_mark`, `gc_heap`, `gc_scan`,
`gc_env_roots` and `gc_interp_roots` among them.

### G. §5.2 — ATK reference counting, measured

```c
AtkObject *p = g_object_new(ATK_TYPE_OBJECT, NULL);
AtkObject *c = g_object_new(ATK_TYPE_OBJECT, NULL);
atk_object_set_parent(c, p);
g_ptr_array_add(g_ptr_array_new(), c);
```

```
$ cc -o p p.c $(pkg-config --cflags --libs atk) && ./p ; pkg-config --modversion atk
new:        parent=1 child=1
set_parent: parent=2 child=1
ptr_add:    parent=2 child=1
2.58.9
```

*Why it matters:* `native_a11y.c:320-321`'s comment says "each node holds a reference to its
children". It is the reverse. Combined with the absent `finalize` vfunc at `:138-143`, every publish
leaks.

### H. §5.8 — the two blowups, measured on the committed binary

```sh
python3 -c "open('chain.zm','w').write('fn main() { val x = a' + '.b'*N + ' }')"
python3 -c "open('fmt.zm','w').write('fn main() { val x = [' + ','.join('1' for _ in range(N)) + '] }')"
```

```
chain N=2000  ./ziman --check : 1.11 s
chain N=4000  ./ziman --check : 7.55 s          ×6.8 per doubling → ~N^2.8
fmt   N=10000 ./ziman --fmt   : 1.55 s
fmt   N=20000 ./ziman --fmt   : 6.21 s          ×4.0 per doubling → quadratic
```

Both extend as reported to me at the next size (16 KB of chain → 52–69 s, reproduced three times;
80 KB of array → 27.5 s, twice). Cited lines read: `loader.c:892-904` (the per-level prefix rebuild)
and `:1467`/`:1476` (recurse-then-call, which makes it per node); `format.c:405-407` (`char_count`)
and `:425`/`:435` (called from the line start inside the per-comma loop). *Why it matters:* the two
slow modes are `--check` and `--fmt`, which are what `--lsp` runs on an editor buffer.

### I. §5.1 — the X protocol error

```
$ cat xcrash.zm        # window.with_window + window.present_bytes only
...  val p = window.present_bytes(w, empty, 4611686018427387904, 4)
$ ./ziman-gui xcrash.zm                      # DISPLAY=:0
about to present
X Error of failed request:  BadValue (integer parameter out of range for operation)
  Major opcode of failed request:  53 (X_CreatePixmap)
  Value in failed request:  0x0
exit=1
```

```
$ grep -rn "XSetErrorHandler\|XSetIOErrorHandler\|XInitThreads" src/
src/native_window.c:388:    int (*previous)(...) = XSetErrorHandler(shm_error_handler);
src/native_window.c:391:    XSetErrorHandler(previous);
```

### J. §3.2 — the 2.5 GiB byte array

```
$ head -c 2684354560 /dev/zero | gzip -1 > bomb.gz      # 11,709,349 bytes
$ ./ziman bomb.zm                                        # fs.read_bytes + compress.gunzip(data, 4000000000)
compressed bytes = 11709349
decompressed len() = -1610612736
$ ./ziman bomb3.zm                                       # the same, then encoding.base16_encode
ziman: out of memory: an allocation failed at src/value.c:347
```

*Why the second matters:* `array_copy_bytes` turns the negative count into an 18-exabyte request,
and `ziman_xcheck` reports it and exits — the failure is loud, which is `xalloc.h`'s policy working
on a path nobody anticipated.

### K. §2.4 — strict aliasing

```
$ cc -std=c11 -O2 -Wstrict-aliasing=2 ... <GC flags> -o .../ziman-nowrapv $(ls src/*.c) ...
src/error.c:371:38: warning: dereferencing type-punned pointer might break strict-aliasing rules
src/interpreter.c:1988:42: warning: ... (also :1990, :1992, :2031)
```

Five, all in the root-address carriers, all accessing through the declared type.

### L. §6.3 — `make analyze`

```
$ cc -std=c11 -O1 -fwrapv -pthread -fanalyzer -fsyntax-only src/corelib.c
src/corelib.c:11:10: fatal error: meta_source.h: No such file or directory
```

### M. Negative results worth recording

- `grep -rnE "(strcmp|strlen|...|exec)\s*\([^)]*as\.str\.ptr" src/*.c` → **0 hits.** No Ziman string
  view is handed to a C API expecting NUL termination, anywhere in the tree.
- `bytes_to_string([47b,116b,109b,112b,47b,122b,0b,120b])` → `Err("bytes contain a NUL byte and
  cannot be a string")`. The poisoned-NUL path into `fs`/`exec` is closed at the door.
- `regex.compile("(a+)+$")` + `is_match` against 28 `a`s and a `!` → `false` in 12 ms. The matcher
  is a Thompson/Pike VM with explicit instruction, memory and *work* limits; catastrophic
  backtracking is not reachable.
- `grep -nE "xmalloc|...|malloc\(" src/gc_mark.c src/gc_scan.c src/gc_env_roots.c
  src/gc_interp_roots.c src/gc_lookup.c src/gc_pending.c` → one hit, `gc_mark.c:64`, and under
  `ZIMAN_GC` it is `GC_MALLOC_UNCOLLECTABLE`. **Nothing allocates collectable memory inside a mark
  phase.**
- `grep -rn "pthread_create" src/*.c` → two, both in `stack.c`. Every thread is registered and
  unregistered.
- `vendor/bdwgc/include/gc/gc.h:1462/1464/1478/1479/1508` — `GC_MALLOC`/`GC_REALLOC`/
  `GC_MALLOC_ATOMIC`/`GC_STRDUP`/`GC_FREE` are single-expansion function wrappers in both branches,
  so `zgc.h`'s redefinitions cannot double-evaluate an argument.
- `-Wconversion`: **0 hits across all 72 files** in both configurations.
- gcc and clang at the project's own warning level: **0 warnings** in the plain, collector and full
  GUI configurations. (`make check` is my own evidence for gcc in the collector configuration — the
  build is silent; clang and the GUI configuration come from the delegated warning run.)

### N. §5.7 — recursion probes

```sh
# 20,000-deep type annotation
python3 -c "open('deep.zm','w').write('fn main() {\n    val x: ' + 'Map<string, '*20000 + 'int' + '>'*20000 + ' = x\n}\n')"
$ ./ziman deep.zm      # exit 1 — an ordinary 'undefined variable' type error. No crash.
                       # (and ~520 KB of stderr, from print_excerpt's unbounded line + caret)

# 50,000-deep parenthesised expression
python3 -c "open('deep3.zm','w').write('fn main() { val x = ' + '('*50000 + '1' + ')'*50000 + '\n print(str(x)) }\n')"
$ ./ziman deep3.zm     # exit 0 — parses and runs.

# unbounded recursion
$ ./ziman deep2.zm     # fn f(n: int) -> int { return f(n + 1) }
ziman: runtime error ...: stack depth exceeded: this main thread's 512 MB stack is used up
                       # exit 1, bounded trace
```

*Why it matters:* the 2026-10-08 review's two P0s were a missing parser stack guard and an unbounded
VLA recursion in the matcher. Both are closed, and the trace bounding that was added alongside them
is working.

### O. The fuzzing run

Two binaries, both out of tree, both the **nogc** configuration (no `-include src/zgc.h`, no Boehm —
ASan and a conservative collector do not mix):

```sh
cc -std=c11 -O1 -g -fno-omit-frame-pointer -pthread -Ibuild -Isrc -DZIMAN_VERSION='"fuzz"' \
  -fsanitize=address,undefined,signed-integer-overflow,float-divide-by-zero,float-cast-overflow,bounds-strict,pointer-overflow \
  -fno-sanitize-recover=all -o /tmp/ziman_review_c/fuzz/ziman-fuzz $(ls src/*.c) \
  -lm -lsqlite3 -lssl -lcrypto -lcrypt -lz -pthread
```

The second is identical but compiled from a **copy** of `src/` under `/tmp/ziman_review_c/fuzz/src2/`
with a one-line patch neutralising §2.1, which otherwise aborted nearly every mutant that produced a
bare literal statement and masked everything behind it. **The repository itself was never modified**
(`git diff` empty throughout; `git status --porcelain` showed only this report).

| wave | binary | mutator | iterations |
|---|---|---|---|
| 1 | unpatched | byte-level | 18,000 |
| 2a | patched | byte-level | 24,000 |
| 2b | patched | byte-level | 40,000 |
| 3 | patched | token-level | 36,000 |
| 4 | patched | multi-file module graphs | 12,000 |

**130,000 mutant executions**, aggregate `{ok: 34326, err: 74957, syn: 17927, typ: 2780, crash: 7,
hang: 3}`. All 7 crashes are the single §2.1 signature; all 3 hangs are §5.8b. Modes exercised:
`--check`, `--check --json`, `--lint`, `--emit-derived --check`, `--api <path>`, `--fmt`,
`--fmt --canonical --width=0`, `--fmt --width=1`. Plus 477 hand-written edge-case probes, 60
loader/import-graph probes, 306 timed scaling runs, ~21 `--lsp` protocol probes and ~30 CLI-flag
probes. Corpus seeded from `tests/lang/*.zm` and `lib/**/*.zm` (copied, not touched).

*Why the negative results are worth as much as the crashes:* the lexer and parser have been hardened
by two previous reviews, and 130,000 mutants plus ~900 targeted probes finding nothing in them is the
evidence that the hardening holds. See §5.7 for the list and its caveats — blind mutation, not
coverage-guided, and the interpreter was not fuzzed at all.

### P. Not tested, stated plainly

- **32-bit.** `gcc -m32` has no `gnu/stubs-32.h`; no wasm sysroot; no `emcc`. No measured 32-bit
  result at all.
- **`make tsan` to completion.** Not run within budget. The 2026-10-14 review did run it.
- **`make valgrind`.** Not run (≈100× slower than ASan).
- **An aarch64 or musl build.** §3.4's whole point is that x86-64's TSO hides it, and I have no
  machine that would show it. The finding rests on reading, not on a reproduction, and says so.
- **A 16-bit X visual**, for `try_shm_image`'s `bytes_per_line`-vs-`width*4` assumption
  (`native_window.c:361-370` sizes the segment from the server's stride, `:1125-1132` writes
  `uint32_t` per pixel regardless). `Xvfb` is not installed, so this stays `[O]`.
- **Coverage-guided fuzzing.** No AFL/honggfuzz on the machine and no libFuzzer harness; all 130,000
  executions were blind mutation. An exhaustive single-byte sweep was still in its first phase when
  it was stopped and I claim nothing from it.
- **The interpreter/runtime, under fuzzing.** Not touched — it does not start under ASan, because
  instrumented frames mis-size the depth guard.
- **`clang-tidy`.** Not installed.
