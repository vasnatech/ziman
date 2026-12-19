# Ziman: independent language-design review (2026-12-14)

Every finding is tagged **[V]** (verified: I ran it, or read the cited line) or **[O]** (opinion).
Scratch files for every experiment are under `/tmp/ziman_review_lang/`; the numbered experiments are
reproduced in the appendix.

## Starting point

| | |
|---|---|
| Commit | `4a7e2c64` ("docs: the review prompts describe the repository as it is now", 2026-12-14) |
| Working tree | clean |
| `make` | builds clean (ccache; `-O2 -fwrapv -Wall -Wextra -Wpedantic -Wvla -Wshadow`) |
| `make test` | **1576 passed, 0 failed, 1 skipped** (`ibus_composition`, needs an installed composing engine); exit 0 |
| Corpus read | `docs/syntax/` (4,798 lines), `docs/design/full-overloading.md` (967), `docs/design/journal/principles.md`, `docs/roadmap/*`, `docs/CORELIB.md` (9,274), `docs/lib/*.md` (99 pages), `src/*.c` (56,584), `lib/**/*.zm` (91,687), and the three real programs (164,727 lines of Ziman) |
| Earlier reviews | read **after** forming a view on each topic, as instructed; every reproduction in §3 was re-run rather than trusted |

Scale, for the figures used throughout: `src/` is 37,842 lines of C code against 15,217 of comment
(ratio **0.40**); `lib/` is 60,386 lines of Ziman against 25,505 of comment (**0.42**); `docs/` is
109,557 lines of Markdown; `tests/lang/` holds 1,304 fixtures. The three applications are
health-record-backend-ziman (59,303 lines), health-record-frontend-ziman (82,987) and curly/ziman
(22,437).

## Executive summary

**Verdict: the best-executed small language I have reviewed at this size, with one broken core
promise, one runtime ceiling, and one reachable denial of service.** The diagnostics, the
documentation and the gate infrastructure are genuinely world-class and the AI-first thesis is
empirically supported (0/50 cold → 50/50 compiling with `--check` alone). Against that: (1) **value
semantics — the language's central guarantee — do not hold for any struct holding a mutable builder
handle**, and `docs/syntax/functions-and-types.md:137` states the opposite [V]; `lib/graphics` is
built on the violation. (2) **Allocation-heavy threaded work does not scale**: at 16 threads
aggregate throughput is 0.63× of one thread, where the same binary without the collector gets 3.8×
[V] — a hard ceiling for the thread-per-connection server. (3) **`url.percent_decode` is O(n²) on
non-ASCII input and `rest.query_param` runs it on the raw query string**: 432 ms of CPU for a 16 KB
parameter [V]. The language design itself is coherent and the newest rule (§19 overload joining) is
principled; the one-level pattern-nesting limit is not, and the cliffs that remain are all the same
shape — a restriction stated as a general rule that the implementation applies more narrowly.

## What changed since the last review

The last language-design review is `language-design-review-2026-10-05.md`. I re-ran all eight of its
language findings (L1–L8) and all seven safety findings (S1–S7) rather than reading its status.

**Fixed, verified:**

| | was | now |
|---|---|---|
| L2 — function-typed struct field cannot be called | `o.run(21)` was a module error | prints `42` [V] |
| L3 — annotated lambda does not feed inference | `apply2(3, fn(n: int) -> string { str(n) })` errored | prints `3` [V] |
| L4 — bare `Some(x)`/`None` do not reach an argument | type error | `f(Some(4))`, `f(None)` both work [V] |
| L7 — nested `fn` has a bad message | `expected '(', found identifier` | names both fixes: move it out, or `val inner = fn(...)` [V] |
| S1 — NaN breaks `Map`/`Set` | two unreachable keys | `value_key_equals` is reflexive on NaN, `value_equals` stays IEEE (`src/value.c:685-700`); verified `len(m)==1` after two NaN inserts [V] |
| S2 — invalid UTF-8 escapes into JSON | silent | both doors closed: `bytes_to_string` answers `Err`, `fs.read_text` answers `Err` [V] |
| S3 — stack-depth error costs 32.5 s and 97,390 lines | — | 42 lines of trace, sub-second [V] |
| S4 — thread-bound check stops at nesting depth 12 | — | still correct at depth 200; also tracks a builder captured by a lambda and refuses to send the *function value* [V] |
| S5 — a dead spawned thread hangs its peers silently | — | `deadlock: every thread is blocked on a channel …` on each blocked thread, plus a `--lint` warning naming the exact `spawn` [V] |

All 23 items of `docs/roadmap/external-review-follow-ups.md` (the 2026-09-23 PL-expert review) are
ticked, and the three I spot-checked (R1 `Result` auto-wrap when `T == E`, R2 integer overflow, R4
exhaustiveness) hold [V].

**Still holds:**

* **L1 (flat module names) — and it has grown 2.9×.** The backend now has **3,666 `use` lines in
  59,303 lines (6.2%), 902 of them forced aliases, and 198 instances of the invented `_model`
  suffix** — against 1,261 / 351 / 59 at the last review [V]. `use model/patient` beside
  `use service/patient` is still a compile error demanding a hand-written alias. Neither of the two
  cheap directions the last review proposed was taken.
* **L5 — `try` in a lambda returning a non-`Result`** still gets the five-reasons-none-of-which-apply
  message [V].
* **L6a — a lambda's final bare expression is its value, a named function's is not** [V].
  **L6b — expected-type propagation does not reach array-literal elements**: `val xs: [Option<int>]
  = [1, 2]` is still an error [V].
* **L8 — the no-traits invoice has doubled.** `lib/http/rest/handler.zm` now holds **19** handler
  constructors over a 7-type-parameter `endpoint_core`, up from 9, with `unit` as the "slot absent"
  marker [V]. The `Row` bound L8 asked for still does not exist: `fn f<T: Row>` is
  `unknown bound 'Row' (only 'Eq', 'Hash' and 'Ord' are supported)` [V].

**I disagree with one earlier finding.** The 2026-10-05 review listed the immutable-array
accumulation pattern among the performance traps. It is not one: `array_push` (`src/value.c:206-245`)
extends the shared backing buffer in place when the object is the tip of its store, under an atomic
CAS, so `xs = push(xs, i)` is genuinely amortised O(1) and value semantics are preserved exactly
(an older `ArrayObj` keeps the smaller `count` and never sees the new slot). I verified correctness
under aliasing and measured 80,000 pushes as linear [V]. It is a nice piece of engineering and
`docs/syntax/collections.md:41-43` documents the cost model precisely. The caveat is [O] only: the
property that decides O(1) versus O(n) — *is this array the tip of its buffer* — is invisible and
non-local, and pushing repeatedly from one 50,000-element base costs **610× more** than advancing
(experiment 7).

**New since any earlier review**, and therefore unexamined before this report: macOS/wasm32 as gate
jobs with capability probes (§4.7), §19 of full-overloading (§4.2), switch desugaring with one-level
nesting (§4.3), and `lib/ui` + `lib/graphics` (§6.4), which together are 35,510 lines and 38% of the
bundled library.

---

## 1. Language design coherence

### 1.1 What is principled and should be defended [O, behaviour [V]]

Enforced identifier casing is the quiet keystone. Because a type name must start uppercase and a
module qualifier must not, a struct literal is recognisable in any expression position — including
an `if` condition — with no restricted-position rule of the kind Rust needs, and `Type.Variant`,
`mod.fn()`, `mod.Type{}` and `.field` are all distinguishable by one token of lookahead. That one
decision buys more grammar simplicity than anything else in the language.

The rest of the core holds together: value semantics plus `with`; `Option`/`Result` as builtins with
one narrow, named auto-wrap exception and a compile error at `Option<Option<T>>` and at `T == E`;
`try` as a *prefix* with a precisely enumerated set of legal positions; must-use `Result` with
`val _ =` as the deliberate discard; exhaustive `switch` with no default arm; no global `var`; no
methods. Each of these is argued in `docs/design/journal/` from a concrete motivating case rather
than from taste, and the arguments are mostly right.

Three smaller things are better than their equivalents elsewhere. `defer` is **block**-scoped rather
than function-scoped, so a `defer` in a loop body runs per iteration — the correct reading, and
Go's is the wrong one. Lambdas may not capture a `var` at all, which makes "every function value is
safe to send to another thread" a theorem rather than a hope. And `Type::field` as a function value
is a small, exactly-scoped answer to the key-taking family.

### 1.2 The newest rule, §19 of full-overloading: principled core, invisible edges [V]

> A program declaration joins the prelude's overload set when every call can tell them apart, and
> shadows it when it cannot.

The **admission rule is principled**, and the document's own argument for why is correct: two
declarations join only when `ovl_indistinguishable_at` says no argument list matches both, so at
most one member of a joined set can accept any call, so joining can only turn an error into an
answer. Reading every declaration on both sides rather than only the registered shadow is also
right, and the order-dependence bug it found on the way (§19's "Reading the whole of both sides")
is exactly the kind of thing this rule class produces. The diagnostics are excellent — a failed call
names the shadow, its line, and `prelude.<name>(..)` as the escape (experiment 3).

**The edges are not principled, and are invisible from the program text.** Whether a name joins or
shadows depends on a property of the *interpreter*, not of the program:

```
struct Thing { n: int }
fn len(t: Thing) -> int { return t.n }      // joins:  len("abcd") still works  → 4
fn format(t: Thing) -> string { ... }        // shadows: format("{} and {}", 1, 2) is an error
```
[V] `len` joins because the prelude has nine `builtin fn len` declarations; `format` shadows because
it is in `BUILTIN_NO_SIGNATURE` (§19's exclusion table). Nothing in the source, the error, or
`--api` tells an author which bucket a name is in before they take it. §18 argues the population of
four polymorphic builtins is closed, which bounds the damage, but the user-visible rule is still
"taking a prelude name does one of two very different things, determined by a list you cannot see."
**[O] The fix is cheap and is a diagnostic, not a semantic change**: when a program declares a name
the prelude also declares, say at the *declaration* whether it joined or shadowed, and why. One
warning line retires the whole class of surprise.

### 1.3 The one-level pattern-nesting limit is arbitrary, and the two pattern forms disagree [V]

`switch` nests a payload pattern exactly one level, with a good refusal beyond:

```
Ok(Some(Some(v))) { ... }
→ a payload pattern is one level deep, so 'Some' cannot be matched inside 'Ok(Some(..))'
  -- bind it and switch again in the arm
```

The depth limit itself is defensible as a stopping point [O] — one level covers
`Result<Option<T>, E>`, which is most of what a repository layer returns, and the message names the
rewrite. What is **not** defensible is that `if Variant(x) = e`, the other pattern form, nests
**zero** levels and fails with a bare parse error:

```
if Ok(Some(v)) = get() { print(v) }
→ syntax error: expected '{', found '='
```
[V] Two forms of the same feature, one syntactic level apart, with two different limits and only one
of them explained. Since `if`-binding is documented as sugar rewritten into `is_V`/`unwrap_V` — the
same machinery `switch` is desugared into — there is no mechanism reason for the difference. Either
`if Ok(Some(v)) = e` should work, or it should give `switch`'s message. **P1, S.**

### 1.4 A positional call cannot omit an `Option` parameter at all, and the docs say otherwise [V]

`docs/syntax/functions-and-types.md:261-269` says: *"A positional call that passes at least one
argument must supply every fixed parameter."* A reader concludes that supplying the fixed ones is
enough. It is not:

```
fn f(a: int, b: Option<int>, c: Option<int>) -> int { return a }
f(1)      → type error: function 'f' expects 3 argument(s), found 1
f(a: 1)   → 1
```
[V] The real rule is "a positional call supplies **every** parameter; only a named call or a
zero-argument call may omit." That is a defensible rule, but it is not the documented one, and the
diagnostic makes it worse by never mentioning that two parameters are optional or that a named call
would work.

This is not academic. It is why `lib/core/log.zm:74-83` — `logger(level, file, timestamps, prefix,
console, max_bytes, keep_files, json)`, one fixed parameter and seven `Option`s — can only be called
as `log.logger(level: log.Level.Info)`, and why `log.logger(log.Level.Info)` answers
*"expects 8 argument(s), found 1"* [V]. The "one required thing plus some options" shape is the
single most common constructor shape in any library, and in Ziman every call to one must be named.
**Doc fix: P0, S. Diagnostic: P1, S** ("`b` and `c` are `Option` and may be omitted in a named call:
`f(a: 1)`").

### 1.5 Three grammar cliffs around calling a function held in a field [V]

L2 is fixed for one level. It is not fixed for two, and the message reverts to the misleading form
the last review complained about:

```
struct Band { draw: fn(int) -> int }
struct Page { band: Band }
p.band.draw(4)
→ syntax error: Ziman has no methods, so '.draw(...)' cannot be called on the result of an
  expression … but there is no function named 'draw'
```
[V] There *is* a `draw` here — it is the field being named — and the compiler knows `p.band`'s type.
`(b.draw)(4)` is also a syntax error (`expected ')', found '('`). `lib/graphics/layout.zm:200`
carries a comment asserting the parenthesised form is the limit, which is only half right; the real
limit is the chain. Six bind-before-call workarounds remain in `lib/ui` and `lib/graphics`.
**P1, S for the message; P2, M for the chain.**

### 1.6 `mod.NAME` reaches everything except a global `val` [V]

`mod.fn()`, `mod.Type { }`, `mod.Enum.Variant` and `mod.identity<int>(x)` all work. `mod.the_val`
does not:

```
a.a_val → 'a_val' in module 'a' is a global val, not a function
          -- write `use a.a_val` and then `a_val`
```
[V] `docs/syntax/modules.md:323` states the restriction and gives no reason. Since a module
qualifier is lowercase, declared by a `use`, and the checker already resolves `a.b(..)` against
locals before modules (`check_call`'s `unresolved_qualifier` path), the ambiguity this would create
is one the compiler already resolves for struct fields. It reads as accidental [O], and it is a
direct contributor to the import-line count in §1.7: every shared constant costs a `use` line.
**P2, S.**

### 1.7 Flat module names: the decision's own counter-evidence has tripled [V]

Covered under "Still holds" above. The number worth repeating is that one file,
`service/testdata.zm`, opens with **131 `use` lines** before 2,120 lines of code, and `routes.zm`
with 90, of which 23 are forced aliases. `docs/syntax/modules.md:241-250` defends one-name-per-import
by citing "1,275 `use` lines" as the cost; that cost is now 3,666 and 6.2% of the program.
I agree with refusing grouped imports [O] — the three arguments given (the formatter sorts runs, one
mistake costs one line, one fact per line stays greppable) are good. The collision is the separate
problem and the one worth fixing: **let a `use` bind a multi-segment reference** (`model.patient.X`),
which collides with nothing and removes the alias convention entirely. **P1, M.**

### 1.8 Where the shape of the type system is paid for

Three restrictions each have a measured invoice, and in each case the restriction is well argued and
the invoice is real.

* **No user-definable bounds / no traits.** 19 handler constructors (§3 above); five byte-identical
  `value_or_blank` functions in `lib/ui/controls.zm:9655-9687` differing only in payload type, with
  a comment recording the hole the workaround forced (*"There is deliberately none for
  `Option<int>`"*) [V, via survey]; `crud.zm`'s `Crud<E, Req, Res>` still a trait hand-rolled as a
  struct of six function values.
* **One payload per enum variant.** 46 multi-field structs across `lib/ui` + `lib/graphics` exist
  only to be enum payloads, and the library says so: `controls.zm:9563` — *"A struct and not two
  payloads on the variant … every multi-field variant in this library is a struct for the same
  reason"* [V, via survey].
* **No default arm in `switch`.** 328 switch arms across the two newest libraries are a bare constant
  (119 in `widget.zm` alone); `a11y.role_for` is 18 lines in which 13 arms say `Role.Label` [V, via
  survey]. The no-default decision is *right* for the case it was made for (a new variant must break
  every consumer) and wrong for the case it also catches (a projection where one variant differs).
  **[O] A `_`-arm that the exhaustiveness check still warns about on a new variant would keep the
  guarantee and retire ~300 lines.** This is the one place I would reopen a closed decision.

---

## 2. Semantics and safety

### 2.1 Value semantics do not hold for a struct holding a builder handle — the headline finding [V]

`docs/syntax/functions-and-types.md:137`: *"Value-typed like arrays — a function taking a `Point` can
never mutate the caller's copy."* `docs/syntax/types-and-numbers.md:28`: *"assigning/passing always
yields an independent value, never a shared reference."* Both are false for any struct with a
`Mutable*` field, and nothing in the type says which structs those are:

```
struct Buf { tag: int  data: MutableArray<int> }

val a = Buf { tag: 1, data: mutable_array_filled<int>(3, 0) }
val b = with a { tag: 2 }
push(b.data, 99)        → len(a.data) == 4,  a.data[3] == 99

fn mutate(b: Buf) { push(b.data, 42) }
mutate(a)               → len(a.data) grows; the caller's "copy" changed

val c = a
push(c.data, 7)         → len(a.data) grows again
```
[V, experiment 1] `with` copies the scalar fields and **aliases the handle**; plain assignment
aliases it; passing by value aliases it.

This is not a type-system soundness hole — there is no type confusion, and the thread-affinity
checks still hold (a `Buf` is correctly refused on a channel and as a `spawn` argument, transitively
and through lambda captures, to nesting depth 200 at least [V]). It is a **broken invariant stated
as a guarantee**, and the whole of `lib/graphics` is built on it: `raster.Target` (`raster.zm:138`),
`raster.Surface` (`:212`) and `image.Canvas` (`image.zm:101`) are all value structs wrapping a
`MutableArray`, `raster.zm:1308` uses `with t { win_x0: … }` deliberately to make a second mutable
*view* of the same pixels, and `image.set(c: Canvas, x, y, colour)` mutates an argument passed by
value [V, via survey]. The only thing distinguishing a value struct from a handle struct is a
comment.

This needs a decision, not a patch. The options, in increasing cost: **(a)** document it — one
paragraph in `docs/syntax/`, amend the two sentences above, and say that a struct transitively
holding a handle is a handle; **(b)** make it visible — the checker already computes
`type_holds_thread_bound` for exactly this set of types, so it can mark such a struct in `--api`,
in hover, and in a lint when one is passed to a function or copied with `with`; **(c)** forbid it —
not viable, `lib/graphics` has no other way to own a pixel buffer. **(a) is P0, S. (b) is P1, M.**

Related and cheaper: **`with` silently drops a field added later.** A struct literal names every
field so adding one breaks the build; `with` does not, so every `with`-based transformer is a
silent-omission hazard, and one shipped — `lib/ui/theme.zm:487` records *"Density moves this too …
Left out, a `Spacious` look would have had every gap grow and its lists stay exactly as tight"* [V,
via survey]. A lint for "a `with` chain in a function whose job is to transform every field" is hard;
a lint for "this `with` is the only construction site of type T and omits field F" is not. **P2, M.**

### 2.2 Allocation-heavy threaded work does not scale — the runtime ceiling [V]

On a 16-core machine, best of three runs, each thread doing identical allocation-heavy work
(experiment 8):

| threads | time | aggregate throughput |
|---|---|---|
| 1 | 0.09 s | 11.1 Munits/s |
| 2 | 0.13 s | 15.4 |
| 4 | 0.24 s | 16.7 |
| 8 | 0.77 s | 10.4 |
| 16 | 2.29 s | **7.0** |

Aggregate throughput **peaks at 4 threads with a 1.5× speedup and falls below the single-thread rate
at 8**. Two controls isolate the cause:

* **Pure compute scales fine**: the same harness with no allocation does 16× the work in 2.6× the
  time — a **6.2× speedup** on 16 cores [V]. The interpreter is not the bottleneck.
* **`./ziman-nogc` scales fine**: identical source, collector compiled out, 16 threads do 16× the
  work in 4.2× the time — **3.8× speedup**, i.e. **6× the aggregate throughput** of the collected
  build at 16 threads [V].

`--gc-heap-floor-mb` does not move it (2.40 / 2.42 / 2.68 s at 4 / 32 / 128 MB) [V], which argues the
cost is contention in allocation or in stop-the-world marking rather than collection *frequency* —
consistent with Ziman's own per-thread heap (`src/gc_thread_heap.c`) sitting on top of Boehm, whose
`GC_MALLOC` still serves every `ArrayObj`, `StructObj` and string header through one global lock.

**This is the single biggest risk to the "small typed language for writing backends" positioning**,
because `server.serve` is one thread per connection and every request allocates — parsing, headers,
JSON, strings. Sixteen concurrent requests doing real work get less aggregate allocation throughput
than one. I did not profile the collector; the next step is `perf` on the 16-thread case to split
mark time from allocation-lock time, and that should be the first thing done. **P0, L.**

### 2.3 Float division traps while float overflow does not [V]

```
1.0 / 0.0        → runtime error: division by zero
0.0 / 0.0        → runtime error: division by zero
math.sqrt(-1.0)  → nan
math.pow(10.0, 400.0) → inf
1e308 * 10.0     → inf
```
[V] So NaN and infinity are both perfectly reachable, hashable and storable (`hash(nan)` is
9221120237041090560; `sort([nan, 3.0, 1.0, 2.0])` answers `[1.0, 2.0, 3.0, nan]`), and the only
IEEE-defined route that is *refused* is the one every numeric program expects to work. Integer
division by zero trapping is right — there is no integer infinity. Float division by zero trapping
buys nothing, because the value it prevents arrives by five other doors, and it costs the ability to
write the standard numeric idioms. **[O] Either trap on every route to a non-finite float (which
means auditing `math` and is probably wrong), or let `x / 0.0` be `±inf` like the rest of IEEE.
P2, S.**

### 2.4 An unregistered `native fn` passes `--check` and fails at the call [V]

```
native fn nope(x: int) -> int
fn main() { print(nope(1)) }

ziman --check nope.zm  → exit 0
ziman nope.zm          → runtime error: native function 'nope' has no registered implementation
```
[V] (`src/interpreter.c:678`.) For a whole-program language with a static checker and a *fixed*
native registry, this is a check that is simply not being done. It is also the language's real answer
to the portability question the prompt poses, and the answer is weaker than the test harness
suggests: `tests/needs/needs_sockets.zm`'s own comment records that `net` is one of four modules the
wasm build leaves out and that `listen` there *"raises 'no registered implementation' rather than
answering an Err"*. So a Ziman backend compiled to wasm32 type-checks clean, starts, serves nothing,
and dies at the first socket call.

**The `.needs`/probe mechanism itself is excellent for what it is** [V] — probes rather than
per-platform skip lists, one process per probe because an absent native raises rather than answering
false, and `tools/check_needs.py` refusing a `.needs` that names a token with no probe. It is the
right design. But it governs **fixtures**, not programs. The language has no `#[cfg]`, no capability
declaration, and nothing between `os.name()` at runtime and nothing at all.

**The cheap half is a P1, S:** at load time the interpreter knows every `native fn` the program
graph declares and the whole registration table, so `--check` can refuse a program that calls a
native this build does not have, naming it. That turns the wasm failure from a runtime surprise into
a build error. The expensive half — letting a program *state* which capabilities it needs and
degrade — is a design question and should wait.

### 2.5 What held up under attack [V]

* **Deep recursion** is a clean error with a 42-line capped trace, and the parser, checker, equality,
  hashing and printing are all depth-checked: 300,000-deep recursive-enum trees compare and hash
  without a crash (experiment 5). The stack-depth error's location is reported as `0:0`, which is
  the one rough edge.
* **Thread affinity** is enforced further than documented: through struct fields, enum payloads,
  `Option`, arrays, type arguments, module-level `val`s, and **lambda captures** — sending a
  `fn() -> int` that closed over a `MutableArray` is refused while a non-capturing one of the same
  type passes [V, experiment 4]. That is flow-sensitive capture analysis and it is right.
* **An error in a spawned thread** ends that thread, prints, runs its defers, and the
  every-thread-blocked deadlock detector then reports on each blocked peer with the dead thread's
  own error printed above it [V].
* **Numeric edges**: `MIN / -1` traps, `MAX / -1` is exact, `float as int` saturates, `bigint as int`
  saturates, `300b` is a parse error, `0.1d + 0.2d == 0.3d` is true [V].
* **Forward references between module-level `val`s** are a compile error, so there is no
  initialization-order hazard within a module [V].

### 2.6 One garbled diagnostic, with nothing watching it [V]

`src/typecheck.c:221`:

> `… (send the finished value instead -- snapshot, snapshot, snapshot, the items as an array)`

Three identical words where the sentence clearly meant to name the three builder-to-value
conversions. This fires on **every** thread-boundary mistake — the most common class of error this
language produces — and `grep -rln "snapshot, snapshot, snapshot" tests/ docs/` finds **nothing**,
so 1,576 fixtures pass while the message is broken [V]. I scanned every string literal in `src/*.c`
for adjacent duplicated words and this is the only one, which is a credit to the rest. **P1, S** —
and worth a fixture, since the gap here is that no fixture pinned it.

---

## 3. Standard library design

The library is 91,687 lines across seven directories, 98 bundled modules, 2,332 `pub` signatures and
345 prelude declarations. Layering is clean in principle and the generated `docs/lib/dependencies.md`
is **accurate** — I diffed the graph against the real `use` lines for core/db/http/time and found no
mismatch [V].

### 3.1 `url.percent_decode` is quadratic on non-ASCII and runs on the raw query string [V] — P0

```
n (characters)   ASCII    non-ASCII
 4,000             1 ms      40 ms
 8,000             1 ms     127 ms
16,000             2 ms     432 ms
```
[V, experiment 9] Clean O(n²): 3.2× and 3.4× per doubling, 216× the ASCII cost at 16 KB.

The cause is documented by the library itself. `lib/prelude/string.zm:105-115`: `len(string)` counts
code points, is a field read only when the known-ASCII bit is set, and *"Text with real multi-byte
characters still scans"* — with the hazard named outright: *"which made every scanner in the library
quadratic, since `while i < len(s)` rescans per iteration."* `lib/core/url.zm:37-60` is exactly that
loop.

The reachability is what makes it a P0. `lib/http/rest/route.zm:127-140`:

```
pub fn query_param(req: Request, name: string) -> Option<string> {
    for pair in split(req.query, "&") {
        ...
        if Ok(key) = percent_decode(parts[0], true) {     // every key, before comparing
            if key == name {
                if Ok(value) = percent_decode(parts[1], true) { ... }
```
[V] Every key in an attacker-supplied query string is decoded before it is compared, once per
`query_param` call, on raw bytes off the wire. `url.zm:67`'s own comment says *"`rest.query_param`
decodes a query string straight off the wire"* — the authors have the fact and drew the UTF-8
conclusion from it, not the complexity one. **Fix: index by byte inside the scanner (the loop already
appends into a `MutableString` and already knows byte offsets) — the character-level API is not
needed to find a `%`. P0, S-to-M.**

The same `while i < len(text)` shape appears in `ini.zm:341,465,510`, `toml.zm:1093`, `yaml.zm:1105`,
`markdown.zm:225,262,366`, `mime.zm:225` [V, via survey]. Those parse configuration, not requests, so
they are P2 — but the class wants a byte-cursor idiom the library steers parsers toward, and a lint.

### 3.2 `use server` costs 60 ms of startup, 50 ms of it for an unused import [V]

Averaged over 10 runs of `fn main() { print("x") }`: nothing **<1 ms**, `use http` **12 ms**,
`use codec` **50 ms**, `use server` **60 ms** [V, experiment 10]. `lib/http/server/server.zm:63` is
`use codec`, and `grep -c 'codec\.' lib/http/server/*.zm` matches **zero** files [V] — `codec` pulls
`csv`, `toml`, `xml`, `yaml`, `ndjson`, `charset`, `mime` and `json` (`codec.zm:21-29`), about 5,900
lines of bundled source, for nothing. `rest` genuinely needs codec; plain `server` does not.
Deleting one line roughly halves HTTP-server startup. **P1, S.**

### 3.3 The error-type zoo, and the composition that was never built [V]

Seven public error enums (`ClientError`, `DbError`, `FsError`, `HttpError`, `IoError`, `JwtError`,
`NetError`) with **five different names for the catch-all**: `Other`, `Io`, `Failed`, `Sql`, and —
for `ClientError` — none at all [V]. The same variant carries a payload in one and not the next:
`NetError.Timeout(string)` against `IoError.Timeout`, `ClientError.Timeout`, `HttpError.Timeout`, so
every lift between them throws the system's message away.

**`HttpError` is the one error type that cannot be logged generically.** Six of the seven provide a
`<snake_type>_message` and the builtin `error_message` dispatches to it; `HttpError` does not:

```
error_message(server.HttpError.Timeout)
→ 'error_message' expects an enum with a '<type>_message(e: Type) -> string' function
  (NetError/DbError/JwtError and the like already have one), found server.HttpError
```
[V] The server's primary public error. **P1, S.**

**`#[from]` exists, works, and is used zero times in `lib/`** (the two grep hits at `db.zm:551-552`
are a comment explaining why not) and twice in the 59,303-line backend [V, experiment 11]. So every
cross-layer hop in the standard library is a hand-written total `switch` that flattens to a
`string`, and a 500 on a request carries no trace of the socket error under it. There is no cause
chain, no error code, no `source`. **[O] For a language whose stated target is backends, this is the
largest structural gap in the library's design** — larger than any individual API wart — and it is
not a missing feature but an unused one. **P1, M** (give the seven enums a common shape:
`<type>_message` on all of them, `#[from]` where a layer wraps another, and one documented
convention for the catch-all's name).

Also inconsistent [V]: `jwt.sign -> Result<string, string>` beside `jwt.verify -> Result<Json,
JwtError>` in a module that defines `JwtError`; `client.parse_url -> Result<Url, string>` beside a
`ClientError.BadUrl(string)`; `fs.write_text` returning `Result<int, FsError>` (a byte count nobody
reads) beside `fs.remove` returning `Result<unit, FsError>`. `metrics.counter -> bool` where false
means "registry full, your metric is dropped" (`metrics.zm:64`). `cookie.zm:47
parse_http_date -> int` returning `-1` for failure in a language with a builtin `Option`.

### 3.4 Two API shapes that invite a silent wrong answer [V]

**`datasource.release(conn: Connection, taken: Connection)`** (`lib/db/datasource.zm:493`) takes two
arguments of the same type and the body is `if Pool(pool) = conn { park(pool.idle, taken) }`. Swap
them and the match fails, the function returns `unit`, nothing is parked, and the connection is
leaked for ever — no compile error, no runtime error, no log line. Reproduced against a pool of 1:
the next `acquire` times out [V, via survey, mechanism verified by reading]. `discard(conn, taken)`
(`:501`) has the identical shape. **Fix: a distinct `Borrowed` wrapper, free at runtime in a
value-semantics language. P1, S.**

**`log.with_request_id` is a no-op in the default output format** [V, experiment 12]:

```
log.info(with_request_id(base, "REQ-12345"), "hello")
→ 2026-12-15T03:12:16.239Z INFO  hello                     // text: id gone
→ {"time":"…","level":"info","request_id":"REQ-12345",…}   // json: id present
```
`log.zm:254-256` writes it on the JSON path and `log.zm:273-281` never mentions it on the text path.
Request correlation that silently does nothing unless you also set `json: true`. **P1, S.**

### 3.5 Duplication, and what it says about the prelude [V]

* `lib/time/time.zm:157 pad_left(n, width)` and `lib/db/mysql.zm:706 pad(n, width)` are
  **byte-identical**, including the quadratic `s = concat("0", s)` accumulation that `--lint` flags
  elsewhere [V, both read].
* `lib/core/otp.zm:139-151 uri_encode` re-implements `lib/core/url.zm:83-96 percent_encode`
  character class for character class, in a module that does not `use url` — while `url.zm:10-15` is
  a comment about having de-duplicated exactly this loop out of `http` and `db` [V].
* The hex alphabet is written out in `number.zm:91`, `xml.zm:59`, `yaml.zm:26`, `otp.zm:141`,
  `http.zm:338` and twice in graphics, with `number.to_hex` and `encoding.base16_encode` both
  existing [V].
* Two month-name tables with incompatible conventions: `cookie.zm:44` is 0-based lower case,
  `schedule.zm:100` is 1-based upper case with a leading blank [V].

Most of these trace to the same root: **the prelude has no `repeat`, no `pad_start`/`pad_end`, no
`trim_start`/`trim_end`** [V, `--api builtins`]. Four private copies of `repeat`/`pad` and every
hand-rolled indentation scanner in `markdown`/`yaml`/`toml` exist because the three obvious string
primitives are absent. **P1, S** — adding them is a day, and it retires the copies.

And one gap with no workaround: **there is no public HTTP-date codec.** `clock.now_http_date()` is a
native that formats only *now*; `cookie.parse_http_date` is private and returns `-1`; `time.zm` has a
full `DateTimeFormat` engine that does neither. A program cannot write a `Last-Modified` or `Expires`
header for any time other than the present, nor parse one [V]. **P1, S.**

### 3.6 Security-relevant API design [V]

**JWT algorithm confusion is genuinely closed, and better than most mainstream libraries.** The `Key`
enum (`jwt.zm:92-95`) makes the key's *type* select the family — a secret is `[byte]`, an EC key is a
PEM `string` — and `signature_holds` (`:101-115`) is a single pairing table in which a `Secret`
reaches only HMAC and a `PublicPem` only ES256; every other pairing answers `None`, which becomes
`UnsupportedAlgorithm`. There is no one key parameter both families read, so the classic attack has
nowhere to land, and `alg: none` falls out of the same table. `exp` is required by default
(`:439-443`) and a non-numeric `exp` is `Malformed` rather than "no expiry". Signature comparison is
`crypto.bytes_equal`, documented constant-time. This is a good design and should be written up as
one.

Residual: **algorithm pinning is opt-in** — `verify`/`verify_at` pass `expect_algorithm: None`
(`:261, 277, 294`), so a deployment signing HS512 still accepts a valid HS256 token on the same
secret; only `verify_claims(algorithm:)` pins [V]. **[O] Pinning should be the default.**
`seconds_claim` (`:241-246`) narrows `Float`/`Bigint`/`Decimal` with `as int`, so `"exp": 1e300`
truncates rather than being rejected. `with_claim` silently returns its input unchanged when it is
not an object (`:146-152`).

**One outright bug: `otp.provisioning_uri` hardcodes `digits=6` while `totp` accepts 6–9**
(`otp.zm:153-162`, read; `totp(key, seconds, digits)` at `:94`) [V]. A deployment that chose 8 digits
provisions every authenticator app with 6 and then rejects every code it is shown. **P1, S.**
`otp.hotp` also reports a bad `digits` by `unwrap`-ing a locally built `err` (`:61-68`) — a
deliberate crash dressed as a `Result`, reachable with a caller-supplied digit count.

`crypto`'s password story (Argon2id at OWASP minimums, PHC format, dual-scheme column,
`password_needs_rehash`) is the right shape [V]. Two notes: `aes_gcm_encrypt` has no AAD parameter
and no key id in the blob (`crypto.zm:211`), so there is no context binding and no rotation story;
and `argon2id_hash`/`argon2id_verify` still call crypto's own `#[deprecated]` base64 delegates
(`:133, 134, 164, 165`).

### 3.7 Over-engineered [O]

`lib/prelude/array.zm:673-868` ships **ten `sort_by` overloads** — one to five sort keys, each
doubled for the immutable and builder worlds — inside roughly thirty sorting declarations in one
1,646-line file. `encoding.zm` provides base2 and base8 of a byte stream, conceding in its own header
(`:10-12`) that *"there is no RFC for base 8 of a byte stream"*. `jwt.verify_claims` is eight
parameters wide, twice over. `json` has eight `require_*` accessors plus `get`, `get_path`, `to_map`,
`to_string_map` and `snake_keys`, in a module whose own doc promises not to become "a general Json
query language". None of this is harmful; all of it is surface a model has to learn (§5.1).

Smaller: `index_of(s, needle, from)` has no two-argument form, so the commonest string operation in
any language must always pass `0` [V].

---

## 4. Implementation quality, tooling and documentation

### 4.1 Diagnostics are the best thing in the project, and they are not close [V]

Deliberately wrong programs, verbatim:

```
xs.len()         → 'xs.len(...)': 'xs' is not an imported module, and Ziman has no methods -- if 'xs'
                   is a value, call a function on it instead, e.g. len(xs) (if 'xs' should be a
                   module, add 'use xs')
"hello, {name}"  → warning: '{name}' in this string is not interpolation -- Ziman has none, so it
                   prints as those characters; 'name' is in scope here, so you probably meant
                   format("...{}...", name)
k + v            → '+' doesn't join strings (found string and int) -- use concat(a, b), or
                   format("{}{}", a, b) for several pieces; convert a number with str(n)
m["a"]           → a map is not indexed with '[...]' -- read one with 'get(m, key)', which answers
                   'Option<V>' … and write one with 'm = set(m, key, value)'
switch c { … }   → this 'switch' over C is not exhaustive: missing Blue (add an arm for each variant;
                   there is no default arm on purpose, so a new variant is a compile error here)
push(v, 3)       → the [int] returned by 'push' is discarded, and 'push' does not modify its argument
                   -- arrays, maps and sets are values, so assign the result back …
total = total+n  → a lambda cannot capture 'total' because it is a 'var' -- copy it into a 'val' first
                   and use that (captures are by value, so the lambda and the enclosing function
                   never share mutable state)
```
[V, all run] The `{name}` warning in particular — noticing that a brace-wrapped identifier *is in
scope* and therefore probably meant interpolation — is a level of care I have not seen in a
production compiler. Every one of these names the Ziman spelling, not just the violation. The
project's claim that "the error message is the interface an agent iterates against" is being honoured
in full.

The exceptions are the three already named: the garbled `snapshot, snapshot, snapshot` (§2.6), the
arity message that hides the named-call escape (§1.4), and the two-level field-call message that
invents a missing function (§1.5).

### 4.2 The formatter is exemplary [V]

`--fmt` is **idempotent and canonical over the entire bundled library**: all 126 `lib/**/*.zm` files
round-trip byte-identically on the first pass and the second, and none differs from what is committed
[V, experiment 13]. Combined with "`--fmt` sorts runs of consecutive `use` lines" and "a file it
refuses is printed back unchanged, with the reason on stderr and exit 2, so filtering a buffer
through `--fmt -` never empties it", this is a formatter designed by someone who has used one in
anger.

### 4.3 The language server dies on its own trigger character [V]

`--lsp` advertises `completionProvider.triggerCharacters: ["."]`, and on a valid document everything
works: hover gives the signature, `textDocument/definition` resolves, `documentSymbol` lists, and
`fs.` completion returns the module's real members with signatures [V]. But a `.` typed in an editor
*creates* a parse error, and in that state:

* **`val x = fs.`** → completion answers `{"isIncomplete":false,"items":[]}` — no members, exactly
  where the trigger character fires [V].
* **`print(fs.)`** → the server answers **nothing** to the completion request, nothing to the
  subsequent `shutdown`, and **exits with status 1 and no message** [V, experiment 14].
* Hover and definition return `null` for *any* position in a document that has a parse error
  anywhere, including positions on untouched valid lines [V].

The mechanism is visible: `src/lsp.c:636-644` installs a `setjmp` recovery point around
`run_analysis` and nowhere else, so `ziman_abort_quietly()` (`src/error.c:149-152`) during
`handle_completion` (`lsp.c:1514`) finds `g_recovery_depth == 0` and calls `exit(1)`. **Fix: wrap
every request handler in the same recovery point and answer an error instead of dying. P1, S.** The
degraded-mode behaviour (no results at all without a clean parse) is the bigger design issue and
wants a resilient parse or a last-good-tree cache — **P2, M**.

`make test-lsp` exists and passes, so this is another "no fixture pins it" gap.

### 4.4 Architecture [V, [O] on the judgement]

The interpreter is a straightforward tree-walker with a conservative collector, and the structure is
clean except for size. The outliers:

| function | lines | file |
|---|---|---|
| `check_call` | **1042** | `typecheck.c:4125` |
| `check_stmt` | 553 | `typecheck.c:6929` |
| `eval_expr` | 483 | `interpreter.c:1507` |
| `typecheck` | 473 | `typecheck.c:7703` |
| `parse_primary` | 530 | `parser.c:616` |

A 1,042-line function with 41 `strcmp`s against builtin names in it is a maintenance liability
whatever its comment density, and `check_call` is the function every language change touches [O]. In
its defence, the comments inside it are not filler: the first 25 lines explain precisely why a
`$`-rewritten callee must not be re-entered, name the commit where the bug was introduced and the
conversion that found it, and state the two conditions the guard must test. That is the house style
throughout — 0.40 comment-to-code in `src/`, 0.42 in `lib/` — and it is the single biggest reason an
agent can work in this codebase at all.

Performance: `fib(30)` runs in 0.169 s against CPython 3.14's 0.063 s, so roughly 2.7× slower than a
modern specialising bytecode interpreter — respectable for a tree-walker [V]. Startup with no imports
is under 1 ms despite ~23 MB of bundled library, so modules are clearly parsed on demand [V]. The
cost that is not amortised is checking: the 82,987-line front end type-checks in **1.70 s** and the
backend in **0.76 s**, *on every run*, because there is no compiled artifact or cache [V]. Fine for a
long-running server, and a real tax on a CLI invoked in a loop. **P2, L** (a cached checked-module
artifact keyed on content hash).

### 4.5 Gate infrastructure [V]

Twenty-six `*-check` make targets, including eleven that are `git diff --exit-code` against a
generated file. `tools/check_needs.py` refuses a `.needs` naming a token with no probe. The wasm32
job builds *and* runs, and the workflow comment records the three bugs that only a 32-bit clang build
could find (a `size_t` shifted by 57, an FNV-1a whose constants lost their top halves, five double
reads of a `volatile`). `tools/overload_sets.sh` holds a prediction as a gate. `--gc-stress=N` exists
specifically so a whole-suite sweep finishes. This is the gate suite of a much larger project.

### 4.6 Documentation: outstanding, with a specific and recurring failure mode [V]

109,557 lines of Markdown, a generated per-module manual, a generated dependency graph that matches
reality, and a design journal that records *superseded* reasoning rather than deleting it. The
`docs/design/full-overloading.md` sections 10–19 are, as a record of a multi-month design effort
including its own three wrong turns, better than most published language-design writing.

The failure mode is **prose claiming a gap that has closed**, and the project knows it:
`tools/check_not_yet.py` exists precisely for this and documents its own blind spot — *"It only
catches this one shape of drift — a 'Not yet' list naming a specific `pub` identifier"*. Three live
mismatches sit in that blind spot [all V]:

| | says | reality |
|---|---|---|
| `docs/syntax/functions-and-types.md:562` | "Not yet supported: nested patterns, guards, several variants per arm, **or as a value**" | one-level nesting works; `switch` as a value is documented two files away in `modules.md:439-473` |
| `docs/syntax/networking.md:175` | "**Not yet:** HTTP/2, multipart, compression, trailers" | `lib/http/server/multipart.zm` exists with six `pub` functions; `respond.zm:252 compressed()` exists; `server.zm:18-19` documents both plus trailers "read and ignored" |
| `docs/syntax/modules.md:275` | an arm's value "may be `foo()?`" | there is no postfix `?`: *"there is no postfix '?': write 'try <expression>' in front"* |

Plus §1.4's rule mismatch, which is the one that costs a reader a wrong program rather than a wrong
belief. **[O] The generalisation of `check_not_yet.py` is to extract every "not yet / no X / cannot"
claim in `docs/syntax/` into a list with a fixture each — a `.err` fixture asserting the refusal is
exactly the artifact that keeps such a claim true. P1, M.**

---

## 5. Comparison and positioning

### 5.1 Against the "AI first, human readability second" constraint

Taken on its own terms, the thesis is **validated for syntax and refuted for vocabulary.**

The committed benchmark (`docs/reviews/llm-benchmark-2026-10-12.md`) is the evidence and it is good
evidence: **0 of 50 compiled cold; 50 of 50 compiled and 39 of 50 correct with `ziman --check` and
nothing else** — no repository, no docs, no `--api`. That is the diagnostics-as-interface strategy
working, measured, with the attempts committed. The habit table (`let` 45/50, semicolons 32/50,
`mut` 23/50, capitalised primitives 19/50, `x.f()` 17/50) is the honest statement of the
out-of-distribution tax, and every one of those habits now has a message that names the Ziman
spelling. I hit four of them myself while writing experiments and recovered from each in one edit.

Two things cut against it.

**The vocabulary is the real cost, and it is not measured.** 98 bundled modules, 2,332 `pub`
signatures, 345 prelude declarations — none of it in any model's pretraining, and all of it
mandatory. Round 3 of the benchmark measured this precisely without naming it: tasks needed **264,
167, 131, 109 compiler invocations** of name-fishing without `--api`, and **8, 6, 3, 12** with it.
That is a 10–40× cost difference attributable to *not knowing the library*, against a syntax cost
that one message retires. Go's standard library is larger and costs nothing because it is in the
distribution. Ziman's is unique, growing (the prompt's own context notes `lib/ui` and `lib/graphics`
as the newest 35,510 lines), and every addition widens the gap. **[O] This is the strategic risk, and
the lever is `--api`**: it should be impossible for a model not to find. `--help` lists it; nothing
else does. Put the sentence in the first diagnostic a program gets, in `ziman --version`, in the
README's first paragraph, and in every "no declaration of X accepts" message — the last already does
it and it is the best message in the set.

**The benchmark is 63 days stale.** The last run is 2026-10-12. Since then: full overloading stages
7–19, switch desugaring with nested patterns, `charset`, byte streams, the terminal module,
`lib/ui`, `lib/graphics`, and §19's name-resolution change. The one instrument that measures the
project's stated primary goal has not been pointed at any of it. **Re-running it is P0, S** — the
harness is committed and the protocol is written down.

Against general taste rather than the AI goal: Ziman is *more* readable than its priority ordering
would predict. "No semantic whitespace", one loop form, no operator overloading and no implicit
conversions are good for humans too. The genuinely human-hostile decisions are few: no string
interpolation, all-positional-or-all-named calls, and one import per line.

### 5.2 Against the languages it resembles

* **Go** is the closest target. Ziman wins on: exhaustive `switch`, `Option`/`Result` instead of
  `nil` and `(T, error)`, no zero values, trapping integer overflow, block-scoped `defer`, immutable
  values by default, and *far* better diagnostics. Go wins on: a compiler, goroutines that scale,
  a package ecosystem, and a standard library every model already knows. The allocation-scaling
  ceiling (§2.2) is the place Ziman's model loses to Go's most concretely, because Go's
  thread-per-request shape is exactly what `server.serve` imitates.
* **Rust** is the design ancestor for `Result`, `?`/`try`, `with`-as-struct-update and `#[derive]`.
  Ziman takes the ergonomics and drops the borrow checker, traits and monomorphisation. Dropping
  traits is the decision with the largest ongoing invoice (§1.8) and is still, on balance, correct
  for a language of this size [O] — but the invoice is now 19 handler constructors and 328 constant
  switch arms, and the narrow fix (user-definable bounds, or even just `Row`) has been on the table
  since the last review and not taken.
* **Kotlin/Swift** would answer §1.8 with interfaces or protocols and §1.4 with default arguments.
  Kotlin's `data class` + `copy()` is `with` with the field-omission hazard fixed by the compiler.
* **Elixir/Erlang** is the right comparison for the concurrency model — single-writer actors over
  channels, no shared mutable state, a failing process that does not take the system down, deadlock
  reporting. Ziman reproduces the *shape* faithfully. What it lacks is the BEAM's scheduler and
  per-process heaps, which is why §2.2 reads the way it does.

### 5.3 Best ideas worth keeping

1. **Diagnostics as the primary interface**, with the measurement to prove it works.
2. **Casing as grammar** — the most leverage per rule in the language.
3. **`--gc-stress`, `--emit-derived`, `--api`, `--coverage-lcov`, `--locals`, `--json`** as a
   coherent agent-facing toolchain. `--emit-derived` printing generated code *in the same language*
   is exactly right.
4. **The per-fixture capability probe** (`tests/needs/`) — probes, not platform lists.
5. **The design journal that keeps superseded reasoning**, including its own corrections.
6. **The array tip-extension scheme** — amortised O(1) append with real value semantics.
7. **Block-scoped `defer`** and **no `var` capture in a lambda**.

### 5.4 Biggest risks

1. The allocation ceiling under threads (§2.2) — it bounds the thing the language is for.
2. The value-semantics exception (§2.1) — the central promise has a hole the docs deny.
3. Library surface growth outrunning any model's ability to learn it (§5.1).
4. Prose drift: 109,557 lines of hand-written docs with a checker that covers one shape of staleness.

### 5.5 What I would change first if I owned it

Measure the collector under threads, then re-run the generation benchmark, then fix
`percent_decode`. In that order: the first bounds what the language can be used for, the second tells
you whether the last two months moved the goal the project is optimising, and the third is a
reachable denial of service in the one subsystem the language is positioned around.

---

## 6. Prioritised recommendations

Effort: **S** = a day or less, **M** = a few days, **L** = a week or more.

### P0

| # | Recommendation | Rationale | Effort |
|---|---|---|---|
| **P0-1** | **Fix `url.percent_decode` to scan by byte.** | O(n²) on non-ASCII, reachable from `rest.query_param` on the raw query string; 432 ms of CPU for a 16 KB parameter (§3.1). A remote CPU-exhaustion vector in the subsystem the language is positioned around. | S–M |
| **P0-2** | **Profile the collector under 8–16 threads and fix or document the ceiling.** | Aggregate allocation throughput at 16 threads is 0.63× of one thread, against 3.8× for the same binary without the collector and 6.2× for pure compute (§2.2). Start with `perf` to split mark time from allocation-lock time. Until it is fixed, `docs/` should state the concurrency the runtime actually delivers. | L |
| **P0-3** | **Correct the value-semantics documentation.** | `functions-and-types.md:137` and `types-and-numbers.md:28` state a guarantee the language does not keep for any struct holding a handle, and `lib/graphics` depends on the violation (§2.1). Amend both and add a paragraph: a struct transitively holding a `Mutable*` is a handle, not a value. | S |
| **P0-4** | **Correct the positional-call rule in the docs.** | The stated rule ("must supply every fixed parameter") is not the implemented rule ("must supply every parameter"), and the gap produces a wrong program, not just a wrong belief (§1.4). | S |
| **P0-5** | **Re-run the generation benchmark.** | 63 days and a dozen language features stale; it is the only instrument pointed at the project's stated primary goal, and the harness is committed (§5.1). | S |

### P1

| # | Recommendation | Rationale | Effort |
|---|---|---|---|
| **P1-1** | **Make the arity diagnostic name the named-call escape.** | `f(1)` on one required plus two `Option` parameters says only "expects 3 argument(s), found 1". Say which parameters are `Option` and show `f(a: 1)` (§1.4). Highest ergonomic return per line of C in this report. | S |
| **P1-2** | **Fix `snapshot, snapshot, snapshot` and pin it with a fixture.** | `typecheck.c:221`, the message for every thread-boundary mistake, and no fixture asserts it (§2.6). | S |
| **P1-3** | **Install a recovery point around every LSP request handler.** | `--lsp` exits 1 and answers nothing when completion is requested in an unparseable document — the state its own `.` trigger creates (§4.3). | S |
| **P1-4** | **Delete `use codec` from `lib/http/server/server.zm`.** | 50 ms of the 60 ms `use server` startup, for an import with zero uses (§3.2). | S |
| **P1-5** | **Give `HttpError` an `http_error_message`.** | It is the only one of seven error enums that `error_message` cannot dispatch on, and it is the server's primary public error (§3.3). | S |
| **P1-6** | **Fix `otp.provisioning_uri` to emit the configured digit count.** | Hardcodes `digits=6` while `totp` accepts 6–9; an 8-digit deployment provisions wrongly and rejects every code (§3.6). | S |
| **P1-7** | **Fix `log.with_request_id` on the text path.** | Silently a no-op unless `json: true` (§3.4). | S |
| **P1-8** | **Give `datasource.release`/`discard` a `Borrowed` wrapper type.** | Two same-typed parameters whose swap silently leaks a connection with no error anywhere (§3.4). Free at runtime. | S |
| **P1-9** | **Add `repeat`, `pad_start`, `pad_end`, `trim_start`, `trim_end` to the prelude; add a public HTTP-date codec.** | Four private copies of `repeat`/`pad` exist because the primitives do not; `Last-Modified` cannot be written at all (§3.5). | S |
| **P1-10** | **Make `native fn` absence a load-time error.** | A program calling a native this build lacks passes `--check` and dies at the call — which is exactly the wasm32 story (§2.4). The registry is known at startup. | S |
| **P1-11** | **Say at the declaration whether a program's name joined or shadowed the prelude's.** | The join/shadow choice turns on `BUILTIN_NO_SIGNATURE`, which is invisible from source (§1.2). One warning retires the class. | S |
| **P1-12** | **Make `if Ok(Some(v)) = e` work, or give it `switch`'s message.** | Two forms of one feature with two nesting limits, one of them unexplained (§1.3). | S–M |
| **P1-13** | **Fix the two-level field-call message; let `a.b.f(x)` call a function-typed field.** | The message invents a function that does not exist, which is the defect L2 fixed one level up (§1.5). | S / M |
| **P1-14** | **Give the seven error enums one shape: `<type>_message` on all, `#[from]` where a layer wraps another, one name for the catch-all.** | `#[from]` is built and used zero times in `lib/`; every cross-layer hop flattens to a string and loses the cause (§3.3). The largest structural gap in the library. | M |
| **P1-15** | **Let a `use` bind a multi-segment reference.** | 3,666 `use` lines, 902 forced aliases, 198 `_model` suffixes — up 2.9× since the last review raised it (§1.7). | M |
| **P1-16** | **Extract every "not yet / cannot / no X" claim in `docs/syntax/` into a checked list with a fixture each.** | Three live mismatches sit in `check_not_yet.py`'s documented blind spot (§4.6). | M |
| **P1-17** | **Make `--api` unmissable.** | A 10–40× difference in compiler invocations turns on whether a model finds one flag (§5.1). Name it in diagnostics, `--version` and the README's first paragraph. | S |

### P2

| # | Recommendation | Rationale | Effort |
|---|---|---|---|
| **P2-1** | **Reopen the no-default-arm decision: allow `_` but keep warning when a new variant would reach it.** | 328 constant switch arms in `lib/ui` + `lib/graphics`; `a11y.role_for` is 13 identical arms (§1.8). Keeps the guarantee, retires ~300 lines. | M |
| **P2-2** | **Mark handle-bearing structs in `--api`, hover and a lint.** | The checker already computes `type_holds_thread_bound` over exactly this set (§2.1). Makes the documented exception visible instead of conventional. | M |
| **P2-3** | **Add the `Row` bound (or user-definable bounds).** ~~Asked for by the last review; `crud.zm`'s hand-rolled trait and the 19 handler constructors are both still there (§1.8).~~ **Already decided and withdrawn before this review — see the note below the table.** | M–L |
| **P2-4** | **Let `mod.NAME` reach a global `val`.** | The only `pub` thing `mod.` cannot reach, with no stated reason (§1.6). | S |
| **P2-5** | **Let `x / 0.0` be `±inf`.** | NaN and inf arrive by five other routes; trapping the one IEEE-defined route buys nothing and costs the numeric idioms (§2.3). | S |
| **P2-6** | **Split `check_call`.** | 1,042 lines with 41 builtin-name `strcmp`s, touched by every language change (§4.4). | M |
| **P2-7** | **Cache checked modules keyed on content hash.** | 1.70 s to re-check the 83k-line front end on every run (§4.4). | L |
| **P2-8** | **A byte-cursor idiom for parsers, and a lint that steers to it.** | Eight more `while i < len(text)` scanners in `ini`/`toml`/`yaml`/`markdown`/`mime` (§3.1). | M |
| **P2-9** | **De-duplicate `pad_left`/`pad`, `otp.uri_encode`/`url.percent_encode`, the seven hex alphabets, the two month tables.** | §3.5. Mostly resolved by P1-9. | S |
| **P2-10** | **Pin JWT algorithms by default; range-check `exp`; make `with_claim` a `Result`.** | §3.6. | S |
| **P2-11** | **Fix the lambda `try` message (L5) and reach array-literal elements with the expected type (L6b).** | Both carried over from 2026-10-05 (§"Still holds"). | S each |
| **P2-12** | **LSP: keep a last-good tree so hover and definition survive a parse error.** | Currently null for every position in a file with any syntax error (§4.3). | M |
| **P2-13** | **Add a two-argument `index_of`.** | The commonest string operation must always pass `0` (§3.7). | S |

**P2-3 was answered before this review asked it, and asking again is the finding.** `Row` was
withdrawn in `49c19f28` ("C18: the Row bound does not work, and F1's decision to add it is
withdrawn"), with the design pass at
[docs/design/journal/part-06.md:377-400](../design/journal/part-06.md) and the reversal conditions
beside it. The reason is mechanical, not a matter of taste: `Ord` works because dispatch reads a
*value's* own type, and generics are erased -- `call_function` takes no type arguments. So
`to_params: fn(E) -> [SqlValue]` fits a bound exactly, because `E` is an argument, and
`from_row: fn(Row) -> Result<E, DbError>` cannot, because `E` appears only in the return. Making it
work needs a per-parameter witness (dictionary passing) or monomorphisation, which is the general
trait machinery the original entry's own first paragraph refuses; and covering `to_params` alone
would be worse than covering neither, since "a bound named after a derive pair that supplies one of
its two functions is a feature whose name lies".

The two supporting costs cited above do not survive checking either, and both were checked rather
than argued. **`crud.zm` no longer exists** -- the file is deleted. **The handler constructors are
18, not 19**, and they are combinatorial over slots rather than over a missing bound. The third
cost, five "byte-identical" `value_or_blank` functions, is also wrong: they differ in *what they
produce* (`Text`, `Number`, `Exact`, `Date`, `Flag`), and the mapping from payload type to variant
is the whole body. There are five rather than ten because the library deliberately refuses to guess
where the type cannot answer -- `Option<int>` has no overload precisely because an `int` does not
say whether it is a `Whole` (grouped) or a `Code` (not), which this review quotes as evidence of a
workaround while reading past the reason.

**What would reverse the withdrawal**, cheapest first, is recorded with the pass: monomorphisation
arriving for the bytecode interpreter's sake, struct-field defaults arriving independently, or the
original entry's own deferral expiring. None is "add a bound", which is why re-filing it under that
name will keep producing this answer.

*(Annotated 2026-12-19, after the question was raised a fourth time. The withdrawal was recorded in
three places and this review still asked for it, so the pointer now sits where the request is.)*

---

## Appendix: experiments

All run at `4a7e2c64` against `./ziman`. Sources are in `/tmp/ziman_review_lang/`.

**1 — Value semantics break for a struct holding a handle.** *(§2.1)*
```ziman
struct Buf { tag: int  data: MutableArray<int> }
fn mutate(b: Buf) { push(b.data, 42) }
fn main() {
    val a = Buf { tag: 1, data: mutable_array_filled<int>(3, 0) }
    val b = with a { tag: 2 }
    push(b.data, 99)
    print(len(a.data))   // 4
    print(a.data[3])     // 99
    mutate(a)            // mutates the caller's "copy"
    val c = a
    push(c.data, 7)
    print(len(a.data))   // 5
}
```
Output: `4 / 99 / 2 / 1 / 5`. **Why it matters:** `docs/syntax/functions-and-types.md:137` promises
the opposite, and `lib/graphics` is built on this behaviour.

**2 — `switch` nests one level, `if`-binding nests zero.** *(§1.3)* `Ok(Some(v))` in a `switch` arm
works (prints `5 / none / neg`); `Ok(Some(Some(v)))` is refused with a message naming the rewrite;
`if Ok(Some(v)) = get()` is `syntax error: expected '{', found '='`.

**3 — Overload joining and shadowing.** *(§1.2)* `fn first(a: int, b: int)` + `fn first(a: string, b:
string)` beside the prelude's `first<T>([T])`: all three calls resolve (`1 / y / Some(9)`). Adding
`fn first(items: [int])` blocks the join; `first(["a","b"])` then errors, naming the shadow's line
and `prelude.first(..)`. `fn len(t: Thing)` joins (`len("abcd")` → 4); `fn format(t: Thing)` shadows
(`format("{} and {}", 1, 2)` → error). **Why:** the join/shadow choice is invisible from source.

**4 — Thread-affinity enforcement.** *(§2.5)* A `MutableArray` is refused as a `spawn` argument;
`struct Box { b: MutableArray<int> }` is refused as a `Channel` element; a 200-deep nest of structs
ending in a `MutableArray` is still refused; **a lambda that captured a builder is refused on a
channel while a non-capturing lambda of the same type passes**.

**5 — Depth robustness.** *(§2.5)* `depth(1000000)` → graceful "stack depth exceeded … 512 MB", 42
lines of trace. Two independently built 300,000-deep recursive-enum trees compare `==` and `hash`
without crashing.

**6 — Spawned-thread failure and deadlock detection.** *(§2.5)* A worker that `unwrap`s an `Err`
prints its error, the runtime reports the thread ended, then `deadlock: every thread is blocked on a
channel …` on the blocked main thread; process exit 1.

**7 — The `push` tip-extension cliff.** *(§"I disagree")*
```
20,000 pushes off one 50,000-element base : 610 ms
20,000 advancing pushes (xs = push(xs, i)) :   1 ms
```
80,000 advancing pushes scale linearly (0.00 / 0.01 / 0.01 s at 20k / 40k / 80k). **Why:** the cost
model is correct and documented, but the property that selects it is invisible.

**8 — Thread scaling.** *(§2.2)* Identical per-thread allocation workload, best of three:

| threads | collected | no-GC build | pure compute |
|---|---|---|---|
| 1 | 0.09 s | 0.09 s | 0.13 s |
| 4 | 0.24 s | 0.11 s | 0.16 s |
| 16 | 2.29 s | 0.38 s | 0.34 s |

`--gc-heap-floor-mb=4/32/128` at 16 threads: 2.40 / 2.42 / 2.68 s.

**9 — `url.percent_decode` is quadratic on non-ASCII.** *(§3.1)* Same length in characters, ASCII
versus `é`: 1/40 ms at 4,000, 1/127 ms at 8,000, 2/432 ms at 16,000. Reachable from
`rest.query_param` (`lib/http/rest/route.zm:131`), which decodes every key of an attacker-supplied
query string before comparing it.

**10 — Module load cost.** *(§3.2)* `fn main() { print("x") }`, mean of 10 runs: nothing <1 ms,
`use http` 12 ms, `use codec` 50 ms, `use server` 60 ms. `grep -c 'codec\.' lib/http/server/*.zm` →
no file matches.

**11 — `#[from]` works and is unused.** *(§3.3)* An `enum ServiceError { #[from] Storage(DbError) … }`
converts correctly through `try`. `grep -rn '#\[from\]' lib/` → 2 hits, both inside a comment at
`db.zm:551` explaining why it was declined; the 59,303-line backend has 2 real uses.

**12 — `log.with_request_id` on the text path.** *(§3.4)* Same logger, `json: false` → `… INFO
hello` (no id); `json: true` → `{"…","request_id":"REQ-12345","message":"hello"}`.

**13 — Formatter idempotency.** *(§4.2)* All 126 `lib/**/*.zm` files: `--fmt` output equals the
committed file, and `--fmt` of the output equals the output. 0 failures, 0 non-idempotent, 0
divergent from committed.

**14 — The LSP dies on its own trigger.** *(§4.3)* `print(fs.)` + `textDocument/completion` →
no response to the request, no response to `shutdown`, process exits 1 with empty stderr. `val x =
fs.` → `{"items":[]}`. `val x = fs.read_text("a")` (valid) → the module's real members with
signatures. Hover/definition return `null` for every position in any file with a parse error.

**15 — Diagnostic quality sample.** *(§4.1)* Eleven deliberately wrong programs; every message is
quoted in §4.1. The `{name}` interpolation warning and the discarded-`push` message are the two worth
copying into other languages.

**16 — Doc/behaviour mismatches.** *(§4.6, §1.4)* Four verified:
`functions-and-types.md:562` (nested patterns / switch-as-value), `networking.md:175` (multipart,
compression, trailers), `modules.md:275` (postfix `?`), `functions-and-types.md:261-269` (positional
call and `Option` omission).

**17 — Unregistered native.** *(§2.4)* `native fn nope(x: int) -> int` with no registration:
`--check` exits 0; running it errors at the call.

**18 — Float non-finite reachability.** *(§2.3)* `1.0/0.0` and `0.0/0.0` trap; `math.sqrt(-1.0)` is
`nan`; `math.pow(10.0, 400.0)` and `1e308 * 10.0` are `inf`; `nan == nan` is false while a `Map`
treats two NaNs as one key and `contains` finds it.
