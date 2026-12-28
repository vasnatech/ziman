# Near-term, likely next

Part of the [roadmap](README.md) -- see its preamble for what an entry's status means and how it goes stale.


- ~~**Recoverable error handling.**~~ Implemented: `Result<T, E>`, a
  second hardcoded parametric type (same trick as `[T]`, not general
  generics — see docs/design/journal/), manipulated only through `ok`/`err`/
  `is_ok`/`unwrap`/`unwrap_err` — no sum types, no `enum`, no `match`.
  `<>` brackets, not `[]` (`[]` stays scoped to sequences; `<>` is the
  cross-language convention for parameterizing a builtin type, and
  specifically matches Rust's own split between `Vec<T>` and `[T; N]`).
  `T`/`E` are fully arbitrary Ziman types, not fixed to `string` — lets
  a native function like `io.read_file` keep a simple `string` error
  while application code layers a richer one on top at the boundary.
  `ok(x)`/`err(e)` reuse the empty-array-literal "expected type from
  context" mechanism, extended to also cover a function's own return
  type (not just a `val`/`var` annotation), since `return ok(...)`/
  `return err(...)` is the dominant shape, not an edge case.
  `io.read_file` is migrated (`-> Result<string, string>`) as the
  flagship proof — a missing file is now something a program can
  recover from instead of crashing on unconditionally, with `unwrap`
  as the explicit, opt-in way back to a fatal error when that's what
  you actually want. Deliberately left out, not overlooked:
  - ~~**No `?`-style propagation operator.**~~ **Done as `try`, and F67 checked it:**
    `val s = try connect(host, port)` yields the `Ok` payload and returns the `Err` from the
    enclosing function, and `try` is used throughout `lib/`, so this bullet has described a gap
    the language does not have for some time. The shorthand was not designed speculatively; it
    was designed once the verbosity was real, which is what the bullet asked for. The original
    note: chaining several fallible calls means repeating `if is_ok(...) { ... } else { return
    err(...) }` at each step — real, Go-style verbosity, accepted for now rather than designing a
    shorthand speculatively.
  - **`io.write_file` isn't migrated** — still fatal on failure. Not a
    design gap, just not done; the exact same treatment `read_file` got
    would apply.
  - ~~**`==`/`!=` on `Result`**~~ Implemented: variant (`Ok`/`Err`) then
    payload — an `Ok` and an `Err` are never equal regardless of
    payload, matching two same-variant values are equal iff their
    payload is (reusing `type_supports_equality`, shared with arrays'
    and structs' own equality checks). Legal only when both `T` and `E`
    are (recursively) comparable, since the variant isn't known
    statically. Caught and fixed a real, previously-latent bug while
    verifying this: `type_name()`'s `Result<T, E>` formatting
    (ast.c) allocated one byte short and silently truncated the closing
    `>` in any error message that printed a Result type name — nothing
    had exercised that path before this feature's own error messages
    did.
  - ~~**`Option<T>`** (for the still-separate optional/nullable-type gap
    above) would very likely use this exact same trick — not designed,
    but the precedent now exists.~~ **Done, and the guess was right (F67 checked it):**
    `Option<T>` exists and uses exactly this mechanism — `peer: None` and
    `cert_file: Some("client.pem")` are written bare, with the type coming from context. The
    "still-separate optional/nullable-type gap above" has closed too.
  - ~~**An empty array literal isn't inferred as an ordinary enum variant
    constructor's argument**~~ **-- done 2026-10-11 (F66).** A variant's payload now goes through
    the same check a call argument gets, so every form that needs an expected type works there:
    the empty `[]`, an unannotated lambda, `ok`/`err`, `channel_new()`, an `if`/`switch` used as
    a value, and a bare value auto-wrapped to Option or Result -- all of which were equally
    refused, not just the array this bullet noticed. No new mechanism: the asymmetry was that one
    call site passed no expected type, and the general mechanism this bullet asked for already
    existed. The original note, which described it exactly:
    even though a struct literal field gets
    exactly this treatment (`Holder { items: [] }` works;
    `Json.JArray([])` doesn't, "cannot infer the element type of an
    empty array literal", even though `JArray`'s one field type is just
    as statically fixed as `items`'s). `ok(x)`/`err(e)` are
    special-cased past this (see above), but no general mechanism
    extends "the constructor's own declared field type" to variant
    construction the way struct literals already get it. Narrow, but a
    real asymmetry: found while simplifying `[Json]`-returning code that
    has to bind an empty array to a separately-annotated `val` first
    (`val no_rows: [Json] = []; return ok(Json.JArray(no_rows))`)
    instead of writing `return ok(Json.JArray([]))` inline.
- ~~**Structured/machine-parseable diagnostics** (`--json` error mode).~~
  Done 2026-09-23 (roadmap R8): `--json` prints each error as one JSON
  object on stderr. Still open: reporting *more than one* error per run
  (the compiler stops at the first), a `file` field (no error carries a file
  name yet), and warnings/notes as a separate severity.
- ~~**String concatenation.**~~ Decided and implemented: a `concat(a, b)`
  builtin (both arguments must already be `string` — no auto-stringify,
  keeps it from becoming implicit coercion by another name), plus a
  companion `str(x)` builtin to explicitly convert `int`/`float`/`bool`
  into their display string (rejects an already-`string` argument, so
  there's exactly one way to get a string from any given type). `+`
  itself stays numeric-only, per principle #2. Also added `format(fmt,
  args...) -> string`, requiring `fmt` to be a string literal so its `{}`
  placeholder count is checked against the argument list at compile time
  (see docs/syntax/) — the one variable-arity builtin in the language,
  by necessity, but still fully statically checked because the literal
  is visible at the call site.
- ~~**Escaping literal `{`/`}` in format strings.**~~ Already implemented, and this entry was
  simply stale: `{{` and `}}` write a literal brace, documented in docs/syntax/'s own `format`
  section and suggested by the error message a stray `{` produces. Found 2026-10-05 while looking
  for something to work on, which is the argument for `make docs-check` existing at all -- three of
  this section's own open items turned out to be done, half-done or wrong.
- ~~**`for` loop.**~~ Implemented, three forms in one grammar production
  (docs/syntax/ "For loops"): `for x in arr` (value), `for i in a..b`
  (index, over an exclusive-end int range), `for i, x in arr` (both,
  index-first — matches Go's `for i, v := range` / Python's
  `enumerate`, the one convention with overwhelming cross-language
  precedent). `a..b` is deliberately *not* a first-class `Range` value —
  it only parses directly after a `for`'s `in`, lowering straight to a
  counted loop with no allocation (rejected an earlier `indices(arr) ->
  [int]` builtin idea for exactly this reason: it would've materialized
  a whole array just to count). Two-binder form is array-only — a range
  has nothing to name besides the count itself, so `for i, j in 0..5` is
  a syntax error. Both binders are `val`-immutable and scoped to the
  loop body only, same as every other binding.
  ~~`break`/`continue`~~ Implemented: both target the nearest enclosing
  `while`/`for` only (no labels — small orthogonal core, revisit only if
  a real program needs multi-level early exit often enough to justify
  it), and using either outside a loop is a compile-time error that
  follows lexical nesting through `if`/blocks but never crosses a
  function boundary (a `break` inside a function called from a loop is
  still rejected on its own, in that function).
- ~~**Arrays / lists.**~~ Decided and implemented: one type, `[T]`, not
  two (see the "one collection type" discussion in this project's
  originating conversation) — no separate fixed-size vs. growable
  distinction, since nothing else in Ziman exposes a stack/heap split for
  that to mean anything yet. Value semantics, like everything else in the
  language (see docs/design/journal/'s new array entry for the full reasoning
  and the ArrayObj-is-immutable implementation trick that keeps that
  cheap). Builtins: `len`, `push`, `insert`, `set`, `remove` (docs/syntax/).
  ~~`remove`/`pop`~~ Implemented as `remove(arr, i)`, symmetric with
  `insert`; no separate `pop` (indexing already covers "peek", so a
  combined peek+remove would just be a second way to do the same thing).
  ~~`==`/`!=` on arrays~~ Implemented for scalar-element `[T]` only
  (`int`/`float`/`bool`/`string`) — length then elementwise
  `value_equals`. Deliberately not generalized to "array of any
  comparable `T`" even now that structs have their own equality (see
  the Classes/structs entry below) — arrays of structs/Results/nested
  arrays stay a type error until something actually needs that,
  keeping today's array-equality feature scoped to what was asked for.
  ~~Iterating without manual indices~~ Implemented — see the `for` loop
  entry above; `for x in arr` (or `for i, x in arr` when the index is
  also needed) replaces the manual `var i = 0; while i < len(arr) { ...
  }` pattern.
- ~~**Classes vs. data+trait vs. plain data.**~~ Decided: plain, nominal,
  value-typed `struct`s only — no classes, no implementation inheritance,
  no methods/`impl` blocks. Considered Java-style classes and rejected
  them (virtual dispatch is the same "hidden control flow" problem
  principle #1 already rules out elsewhere); considered Rust's data+trait
  model but shipped only the "data" half, since Ziman has no generics yet
  and trait bounds without generics aren't very useful — see
  docs/design/journal/'s new struct entry. Construction is named-fields-only,
  never positional (`Point { x: 1, y: 2 }`, not `Point(1, 2)`) to kill the
  "swapped x/y" bug class for structs with same-typed fields. Mutation
  follows arrays' value-semantics story exactly: no field assignment,
  `with p { x: 99 }` builds a new struct instead (a considered-and-rejected
  `..p` spread operator and a considered-and-rejected `new Point { ... }`
  construction keyword are both written up in docs/design/journal/, with why they
  lost to the shipped alternatives).
  ~~`==`/`!=` on structs~~ Implemented: field-by-field, in declaration
  order, short-circuiting on the first mismatch (docs/syntax/
  "Structs") — legal only when every field's own type is itself
  comparable, checked recursively, so a struct nesting only comparable
  structs/scalars/scalar-arrays/comparable-`Result`s is fine but one
  with, say, an array-of-struct field (or a `Result<T, E>` whose `T`/`E`
  isn't itself comparable) is a type error naming the struct. A
  self-referential struct declaration (still uninstantiable,
  see the "no optional/nullable type" entry above) can't send the
  checker into unbounded recursion either — a depth guard in
  `type_supports_equality` (typecheck.c) treats a cycle as
  not-comparable, which can never actually matter for real data since
  no value of that shape exists yet. Still open, not yet decided:
  - **Trait/interface-style polymorphism** — deliberately not attempted
    yet; revisit only once a concrete program needs it and free functions
    plus nominal typing genuinely can't express it.
- ~~**User-declared `enum` (tagged unions).**~~ Implemented
  (docs/syntax/ "Enums"): a variant holds zero or one payload value —
  never an inline tuple or inline struct-shaped payload, same "wrap a
  struct for more than one value" shape `Result<T, E>`'s `Ok`/`Err`
  already use. Construction and consumption are both enum-qualified
  (`Shape.Circle(5.0)`, `Shape.is_Circle(s)`, `Shape.unwrap_Circle(s)`),
  never bare, so two different enums may freely reuse the same variant
  name. `is_<Variant>`/`unwrap_<Variant>` are compiler-generated per
  enum, per variant, mirroring `Result`'s `is_ok`/`unwrap`/`unwrap_err`
  exactly. `==`/`!=` works when every payload-carrying variant's payload
  type is (recursively) comparable, reusing the same
  `type_supports_equality` machinery arrays/structs/Result already use.
  Was concrete (monomorphic) only when this shipped — see the "Generics"
  entry below, now landed through generic enums:
  `enum Option<T> { Some(T) None }` is expressible today.
  ~~**Cross-module (`use`-qualified) enum access.**~~ Implemented
  alongside the "Generics" entry's Stage 4 below (`mod.Shape.Circle(...)`
  works now, generic or not) — turned out not to need its own separate
  effort once cross-module generics needed the same second dot anyway.
  Still open, not yet decided:
  - **`match`/pattern matching — design pass done 2026-10-11 (F67), and the answer is "not
    yet", on a measurement rather than an argument.** Most of what this bullet asked for has
    arrived by other routes: `switch` is exhaustive with no default arm and *is* usable as a
    value in most positions, `if Some(x) = ...` binds, and a payload binder names its value.
    What a real `match` adds beyond that is nested patterns, guards, literal patterns,
    destructuring and or-patterns. **Nested patterns were measured and rejected: across `lib/`
    and the 13,000-line reference backend there are 304 `switch` sites, of which 4 immediately
    re-destructure** — the feature would flatten four places in about 25,000 lines of real
    Ziman. That is the deferral rule answering in the negative with evidence rather than a
    shrug. **Guards, destructuring and or-patterns** show no demand either, and each is a syntax
    a reader must learn. **Literal patterns are the honest open question**, because demand for
    them is structurally invisible to that measurement: an if-else chain on a string is not a
    failed `switch`, so nothing in the tree looks like a missing feature. Revisit on a writer's
    judgement, not on a grep. See docs/design/journal/'s "Pattern matching, measured rather than
    argued" entry. The original note: the predicate-plus-unwrap style above is the only way to
    consume a variant in v0 — same choice `Result` already made.
- ~~**A real test harness beyond tests/run_tests.sh's stdout/substring
  matching** — fine for now, will need line/col assertions once
  diagnostics get richer.~~ **Done 2026-10-11 (F57).** The line/col assertions this asked for, as a
  third fixture kind: `name.diag` holds `<phase> <line>:<col>` and an optional message substring,
  one line per diagnostic in order, compared against `ziman --json` by `tools/check_diag.py`. No new
  compiler work was needed -- `--json` already emitted `phase`/`line`/`col`/`message` per
  diagnostic (principle 5), and the harness simply ignored it.

  **The gap was demonstrated, not argued.** A `.err` fixture asserts that a message appears
  somewhere in stderr and nothing about where it was reported, so a diagnostic naming the right
  problem in the wrong place passes it -- which is what F50 and F53 both turned out to be. Shifting
  one reported column by one in `src/parser.c`: the `.err` fixture **passed**, the `.diag` fixture
  failed with `col is 29, wanted 28`.

  Leaving the substring off asserts position alone, so a fixture about *where* an error lands no
  longer breaks when someone rewords the message -- the churn that made `diag_map_as_function` fail
  on a reworded but correct hint earlier the same day. A trailing `...` allows further diagnostics,
  which cascades need: one stray `let` produces five.
- ~~**"Did you mean...?" suggestions on an undefined name.**~~ Done 2026-09-28: edit-distance
  search (same algorithm and "strictly less than 3" cutoff as `properties.check_unknown`'s own
  suggestion) over the module's own functions/structs/enums and the callable builtins, on both
  "use of undefined variable" and "call to undefined function". Deliberately does not search other
  modules' exports, including ones not `use`d -- suggesting a name that still needs its own `use`
  line first would trade one error for a more confusing one; a qualified `module 'X' has no
  function 'Y'` is left for later. Two named special cases the benchmark's data pointed at
  directly, not left to the fuzzy search: a foreign declaration keyword (`let`/`const`/`mut`/
  `auto`) parsed as a bare identifier now says "Ziman has no 'let' -- declare with 'val' ... or
  'var' ..."; a hardcoded generic type called like a function (`map()`) now says "'Map' is a
  built-in generic type, not a function: construct one with 'Map<...> { ... }'". The general
  mechanism, with no special-casing needed, also caught `Ok(...)`/`Err(...)` one edit from the
  real lowercase `ok(...)`/`err(...)` construction. Re-run against the benchmark that motivated
  it (`docs/reviews/llm-benchmark-2026-09-28.md`'s own follow-up sections): 2 of the 3 targeted
  tasks move from "did not converge in 5 attempts" to converging (struct_distance in 4,
  safe_divide_result in 5). Re-validating the third (word_count_map) found the fuzzy search
  suggesting `hash` for `has` -- a real builtin, one edit away, and completely unrelated, a close
  name that is actively the wrong answer -- fixed with a third named special case (`has`/
  `has_key`/`contains_key`/...) pointing at the real `contains(m, key)`/`map_get(m, key)`. A final
  re-test still didn't converge, but for a budget/ordering reason, not a remaining diagnostic gap:
  the task needs two independent discoveries (map construction and membership), each fix worked
  correctly when the model reached it, and a model resolving one `--check` error at a time can
  exhaust 5 attempts on a two-discovery task depending which error its own strategy looks at
  first. `enum_shape_area`, `filter_double` and `json_roundtrip` remain outside this fix's reach on
  purpose (a wrapper-struct convention, a cross-module qualified name, and an unrelated vocabulary
  guess -- none an edit-distance-close name). Fixtures: `tests/lang/diag_let_keyword`,
  `diag_map_as_function`, `diag_undefined_function_suggestion`, `diag_map_membership`.
- ~~**`#[deprecated]` and `#[experimental]` as interpreted attributes, not just
  prose.**~~ **DONE** -- every open bullet in this entry is struck through and dated, the last on
  2026-10-11 (F68, F69), and `#![experimental]` is read by `tools/check_experimental.py` and the
  documentation generators. *Update 2026-10-30: only the headline was still unmarked, found by
  asking this file what was next.* ~~`#[deprecated]` on a *function*~~ Done 2026-10-05, in the shape this entry's own
  "at minimum" asked for: `#[deprecated]` / `#[deprecated("use X instead")]` on a function, with a
  cross-module call or value reference reported by `ziman --lint` (quoting the message when given),
  and same-module use deliberately silent. `lib/http/server.zm`'s `open_session_with_timeout` --
  the candidate named below -- now carries it. Two things the entry got wrong, both found by trying
  it: `#[deprecated("...")]` did **not** already parse (the attribute grammar accepted only
  identifier arguments, so a quoted message was a syntax error -- only the bare form parsed), and
  an attribute between a doc comment and its declaration made `tools/gen_lib_manual.py` drop that
  declaration's whole description from the manual, which had already silently cost
  `#[thread_key] ThreadLocal<T>` and prelude's five `#[thread_bound]` structs their documentation
  before this feature existed. ~~`#[experimental]` and its generated "Experimental" callout~~ Also done
  2026-10-05, together with the **module-level attribute** this entry called new grammar surface:
  `#![...]`, with the `!`, attaches to the whole file instead of the next declaration (the
  inner/outer split Rust draws) and must precede the first declaration. `#![experimental]` carries
  no compile-time or runtime behaviour by design -- it exists to be the single place the claim
  lives. `docs/CORELIB.md` and `docs/lib/*.md` now generate the callout from it, and the regenerated
  `CORELIB.md` came out byte-identical to the hand-written version, which is the proof the dedup is
  faithful; `make experimental-check` holds `README.md`'s own table to it, that one being
  hand-written and the fourth copy. `pg`, `mysql`, `toml` and `yaml` carry the attribute, and their
  header comments keep the module-specific *reason* while no longer repeating the label.
  ~~`#![deprecated]` is refused with a message saying why, since what it should warn about is still
  undecided.~~ **Done 2026-10-11 (F70): it warns at each `use` of the module.** That is the answer
  to the question the refusal named -- "every `use`, or every call into it" -- and the `use` line
  wins because it is the one place the dependency is written, and so the one line that dropping it
  means editing; warning at every call would bury the answer under repetition. Both import forms
  count, since each is a line that has to go. It lives in `loader.c`'s `resolve_named_imports`
  rather than in the type checker, for the reason the redundant-`as` lint already records there: a
  module's `use` list belongs to the loader and is **already gone** from the merged Module the type
  checker is handed. On the entry file it warns nowhere, since nothing imports an entry file --
  pinned as a fixture so it is not later mistaken for a gap. ~~Still open: `#[deprecated]` on a `struct`/`enum`/`val`~~ **Done for `struct` and `enum`
  2026-10-11 (F58):** naming either from another module -- a struct literal, an enum access -- is a
  `--lint` warning carrying the attribute's message, and same-module use stays silent, exactly as
  the function case already worked. **Deliberately not warned on a type annotation:** a function
  migrating away from a deprecated type still has to name it to accept one, so warning there would
  be loudest in the code doing the migration. ~~**`val` is still refused**~~ **-- done 2026-10-11 (F69), and
  without carrying anything on the binding.** F58's message said supporting it meant putting the
  deprecation on the `Binding`, which would have widened the interpreter's hottest allocation
  (one per binding per call) for a rare attribute. A side table keyed by name avoids that, and is
  sound on two guarantees rather than hopes: the loader merges every module into one and
  self-qualifies global-val names, so a name is unique program-wide, and a local can never shadow
  a global val, so an identifier matching one is that val. The read is caught at `EXPR_IDENT`,
  which its own comment already called "the one place a name is read". **All four declaration
  kinds now carry the attribute and none rejects it.** One limit recorded rather than discovered
  later: a read inside *another* module's global val initializer does not warn, because the
  user-code gate is set per function and global vals are checked before any function body.
  ~~**Still open and blocked on something that does not exist:** whether a deprecation should ever
  be a warning by default (needs "warnings/notes as a separate severity") or a hard error under a
  "deny" policy.~~ **Decided and done 2026-10-11 (F68): a deprecation warns on every compile.**
  That bullet was wrong about the blocker -- `ziman_warning` already existed and already emitted
  `{"severity":"warning","phase":"lint",...}`, so the severity was there; what was missing was that
  the deprecation checks shared a gate with the *style* lints and so only ran under `--lint`.
  Splitting the gate is the whole change. **Menderes chose "every compile"** over keeping it
  lint-only, on the argument that carries this item: the 2026-10-09 benchmark found diagnostics are
  what let a model self-correct, and a warning behind an opt-in command is invisible to anything
  that just runs the program. **A warning never changes the exit code**, so this cannot break a
  passing build; `--lint` still reports the same warnings and still exits 1, and the style findings
  stay behind the flag. **A deny policy was deliberately not added** -- a flag with no consumer,
  and nothing in the tree or the backend is asking to enforce a migration yet. One consequence
  worth recording: `.diag` fixtures required a *non-zero* exit, because when F57 added them every
  diagnostic was an error; a warning on a successful compile falsified that, so a `.diag` fixture
  now honours `name.exit` exactly as a `.out` fixture does. The original entry follows.

  F4 (2026-09-28) just labeled `pg`/`mysql`/`toml`/`yaml`
  "experimental" the only way available today: a sentence in each module's
  header comment, the README's module table and docs/design/journal/, all hand-written,
  none of it checked by the compiler or visible to an editor. The grammar
  already has room for this — `#[...]` above a `pub fn`/`struct`/`enum`/`val`
  is a general, reusable mechanism (`src/parser.c`'s `parse_attributes`); any
  name not already interpreted (`derive`, `thread_bound`, `thread_key`,
  `test`) "is parsed ... but silently has no effect yet" by design, so
  `#[deprecated]`/`#[deprecated("use X instead")]` and `#[experimental]`
  already parse today with zero grammar work. What's missing is giving them
  meaning: at minimum, `ziman --lint` (or the type checker itself) flags a
  cross-module use of a `#[deprecated]` item, with the attribute's message if
  it gave one — same-module use is left alone, since the author obviously
  already knows. `open_session_with_timeout` (superseded by
  `open_session_with_timeouts`, kept only for its existing callers, see
  docs/design/journal/'s E7 entry) is a real, already-in-the-library candidate.
  `#[experimental]` is the softer case F4 actually needed: probably no
  warning by default, but a natural place for `tools/gen_lib_manual.py` and
  `tools/gen_corelib_reference.sh` to generate the "Experimental" callout
  automatically instead of it being hand-copied into each module's
  `describe()` entry and header comment separately, which is exactly the
  kind of drift-prone duplication `derive`'s own "can't silently drift from
  the code" argument was made for elsewhere in this project's own tooling.
  Not designed in detail: a **module-level** attribute (F4 flagged whole
  modules, not individual functions) is new grammar surface, since `#[...]`
  today always precedes one specific declaration, never stands alone at the
  top of a file — needs its own decision on syntax and on what a module-level
  `#[deprecated]` even warns about (every `use` of the module? every call
  into it?); whether a deprecation warning is a `--lint`-only opt-in or a
  compiler warning by default (needs "warnings/notes as a separate severity"
  from the `--json` entry above, itself still open); and whether
  `#[deprecated]` should ever become a hard error (a "deny" policy) once a
  removal is actually scheduled, or stay a warning forever.

- ~~**Cache derived output, so `--lsp` stops re-running every generator on every keystroke.**~~
  **DONE 2026-10-30**, the same day it was filed. `src/generators.c` memoises the text
  `ziman_generate_in_ziman` returns -- text, not AST, because a re-parsed module's declarations are
  fresh pointers and cached nodes would reference stale ones.

  **The key is the whole of what a generator can see**: the module's source hash (which covers the
  declaration, its attributes, and the `use` list the per-module attribute specs come from), the
  declaration's name (so a hash collision alone cannot serve one declaration's code for another's),
  the target, and for a project's own generator that generator's own source hash, so editing a
  derive invalidates everything it produced. A bundled generator contributes 0, its source being in
  the binary.

  | | before | after |
  | --- | --- | --- |
  | `--lsp` reparse, the `serve.zm` graph (294 modules) | 1,847 ms | **807 ms** |
  | `--lsp` reparse, the `main.zm` graph (141 modules) | 395 ms | **198 ms** |

  Steady over a 30-edit session, which is the second thing this needed: the first version only ever
  appended, and since every keystroke gives the edited module a new hash, the table grew for the
  life of the server and its scan slowed with it. An entry is now *replaced* when the same
  declaration of the same file is generated again, capping the table at one entry per (file,
  declaration, target) -- the size of the project rather than the length of the session.

  **The risk a cache carries here is a silent wrong compile, so it is tested as such**: the LSP
  suite edits a `#[derive(Json)]`d struct's field and asserts the diagnostic follows, then reverts
  and asserts it regenerates. `--emit-derived serve.zm` is byte-identical at 34,801 lines, which is
  the property the cache spends and which this repository already checks on every compiler change.

  **It does newly depend on generators being pure**, which nothing enforces --
  docs/design/user-generators.md §8 now records that as the strongest argument for its option (3),
  restricting what a generator may reach.

- **Make `Map`/`Set` operations faster -- constant factors, not complexity.** Measured 2026-10-05
  against CPython 3.14's `dict`, 1,000,000 operations on a 100,000-entry container, in-program
  clocks, pinned (loop overhead ~41ns/iteration in Ziman and ~43ns in Python, so the figures are
  directly comparable):

  | operation | Python `dict` | Ziman `Map` | Ziman `MapBuilder` |
  | --- | --- | --- | --- |
  | get | 87ns | 2989ns (34x) | 1856ns (21x) |
  | set | 84ns | 1971ns (23x) | 850ns (10x) |
  | remove | 41ns | 5249ns (128x) | 170ns (4x) |
  | contains | 64ns | 254ns (4x) | 214ns (3x) |
  | len | 73ns | 89ns (1.2x) | 108ns (1.5x) |
  | snapshot of 100k | 1.2ms (`dict(d)`) | -- | 2.3ms (`mapb_to_map`) |

  **The complexities are already right** and this entry is not about changing them: `Map`/`Set` are a
  32-way HAMT capped at `MAX_DEPTH 12`, so a lookup is at most twelve hops for any map up to 32^12
  entries -- a constant, and with a better worst case than `dict`'s O(n) under adversarial collisions
  (O(k) among keys sharing 60 hash bits). Every gap above is a constant factor. `Set` needs no
  separate work: `SetBuilder` is `mapobj_set_mut` with a dummy value and `Set<T>` is a `MapObj`, so
  the same trie and the same fixes serve both.

  Ranked by what the measurements actually point at, each with its mechanism already identified:

  **Re-measured 2026-10-11 (F56): the "41x" above is really a quadratic, and the entry attributes it
  to the wrong map size.** The 6,829ms figure it reports "with a 100,000-entry map alive" reproduces
  at **200,000** entries, not 100,000; at 100,000 the same loop costs ~1,800ms. Measured across
  sizes on one machine in one sitting: 215ms with nothing alive, 1,787ms at 100k, 6,303ms at 200k,
  23,852ms at 400k -- four times the cost for twice the heap. So the shape to remember is not "a 41x
  toll on allocation" but "collection is quadratic in live heap size", which is objects x blocks and
  is exactly what (2)'s index removes.

  **Re-measured 2026-10-10 (F31), and (1) below is mis-ranked: the wrapper allocation is not the
  cost, and (2) is not merely "what makes that allocation expensive" -- it is the whole of it.** An
  `Option.Some` allocation on its own costs ~94-123ns. The same allocation with a 100,000-entry map
  alive costs **~6,800ns, a 41x slowdown of an allocation that has nothing to do with the map**, and
  `map_get` (6,424ns net) versus `map_get_or` (106ns net) is that same 60x, not nine tenths of a
  wrapper. So removing the `Option` would not win 9x; anything else allocating in that loop pays the
  same toll. `map_get_or` is already the non-allocating path, at 106ns against CPython's 87ns for
  `dict.get`. **And the one fix this entry suggested for (2) was tried and does nothing:** a
  one-entry last-block-found cache in `gc_lookup`, reverted after paired interleaved rounds showed
  set 231->216ms, get 565->570ms and the 41x case 6,782->6,821ms, all inside the run-to-run spread --
  marking's locality is not block-local, so the cached block misses. That makes four cheap fixes for
  (2) measured and reverted; what is left is the per-arena sorted block index, which is the only
  suggestion never tried, and it is not cheap.

  1. **`get` allocates an `Option` and `contains` does not, which costs ~9x.** Same trie descent,
     1856ns against 214ns (and 2989 against 254 for the immutable `Map`), where Python's own two are
     87 and 64. So roughly nine tenths of `get` is the wrapper allocation and the collection work it
     causes, not the lookup. `contains` at 3x Python is the honest measure of the trie itself. This is
     the largest and clearest win available.
  2. **`gc_lookup` finds a block by walking the block list linearly**, which is what makes that
     allocation so expensive: marking a 200k-entry map walks every leaf calling `gc_lookup`, and a
     heap grown that far has a hundred-odd blocks -- twenty million block visits per collection,
     `arena_block_content` 48% of the profile against `mapobj_get`'s 2.6%. Fix is a per-arena block
     index sorted by address and binary-searched, or a one-entry last-block-found cache since marking
     has real locality. Contained to `arena.c`/`gc_lookup.c`, and it speeds up everything that marks,
     not only maps. Four cheaper attempts at this are already ruled out by measurement -- see
     **tasks.md F31** before trying another. (*Corrected 2026-10-11: that pointer used to name a
     docs/design/journal/ entry, "MapBuilder vs CPython dict", which does not exist and never did; the record
     is F31's own entry.*)

     ***Done 2026-10-11 (F56): the per-arena sorted block index, and it is the whole of (2).***
     Measured paired and interleaved, baseline against indexed: the 1,000,000-allocation loop with a
     live map went **1,831-1,967ms -> 531-551ms at 100k entries, 6,472-6,527ms -> 1,189-1,263ms at
     200k, and 23,950-24,636ms -> 2,614-2,801ms at 400k**; `map_get` 184-234ms -> 66-78ms and
     `map_set` 108-117ms -> 63-66ms. An allocation with *nothing* alive is unchanged (221-251ms ->
     241-250ms), which is the control: a one-block arena's binary search is one comparison.
     **And the cost is no longer quadratic in live heap size** -- four times the time for twice the
     heap became roughly two, which is what taking the block count out of the per-object question
     means. The numbers this entry reported for (2) are corrected below.
  3. ~~**`MapNode` has no capacity field**, so every insert `realloc`s the node to exact fit and
     `memmove`s to open a slot: a node filling to 32 slots does ~32 reallocs where `dict` amortises
     by doubling. Growing capacity geometrically (4/8/16/32) is contained to `mapobj.c` and is the
     insert-side fix for the 10x.~~

     ***Built and measured 2026-10-15; it changes nothing, and the reason retires this item.***
     A `cap` field plus a doubling `node_reserve_mut` (from 1, not 4 -- these nodes are meant to be
     sparse, and a floor of 4 hands every single-entry node three dead slots) gave
     **281-287 ns/insert against the baseline's 284-288** on 2,000,000 inserts. The realloc *count*
     was real; its *cost* was not, because glibc grows a small chunk in place rather than copying,
     and the per-insert `memmove` that opens the slot is unchanged by capacity either way.

     **What the insert actually costs is collection pressure, measured by varying the live set:
     135 ns/insert building to 1,000 entries, 149 to 10,000, 291 to 100,000.** Same code path,
     more than twice the cost, purely because more is alive -- one `Leaf` is allocated per entry,
     and a tracing collector prices a short-lived allocation by the size of the live set. That is
     the identical mechanism already measured for `get` (191/236/378 ns at the same three sizes),
     so `MutableMap`'s insert gap and its lookup gap are one problem, not two.

     **And that strengthens the case for a flat table behind `MutableMap` specifically** -- the
     thing this entry's closing paragraph warns against starting with. `dict` stores its entries
     inline in a dense array, so an insert allocates nothing amortised; the trie allocates a `Leaf`
     per entry. Removing that allocation is the lever the measurement points at, and a flat table
     removes it by construction. Not a licence to skip measuring: the warning below still stands,
     and three "structurally obvious" changes measured worse than nothing on 2026-10-15 alone.
  **A regression this benchmark caught, 2026-11-14 -- which is what it is checked in for.**
  `MutableSet add (present)` read **379 ns/op against the 12-25 recorded above**, and
  `MutableSet remove+add` 845 against 104-126, with nothing about the table changed. `add` *became*
  the variadic member itself on 2026-10-22, three weeks after those figures, so every
  single-element `add(s, x)` was building a one-element array through `collapse_variadic_args` --
  two `ziman_xmalloc`s and a GC object -- and an allocation with 100,000 entries alive costs about
  290ns, this entry's own measurement. Fixed with the shortcut `push` already had, dispatched on
  the resolved native pointer before the collapse runs:

  | row | 2026-10-15 | regressed | now |
  | --- | --- | --- | --- |
  | `MutableSet add (present)` | 12-25 | 379 | **21-35** |
  | `MutableSet remove+add` | 104-126 | 845 | **124** |
  | `MutableMap remove+set` | 336-350 | 400-418 | **130** |

  **The third row was never part of the regression**: `remove` has been variadic all along, so it
  was paying for that array even at the 336-350 recorded as its best. 2.6x on a row this entry
  had already signed off.

  **And the alternative is closed by the language rather than by taste.** A non-variadic
  `add(s: MutableSet<T>, item: T)` beside the variadic one is refused -- "two declarations may
  share a name only when every call can tell them apart" -- and `overload-sets-check` enforces it,
  so the fast path has to live in `call_function` beside `push`'s and `len`'s. Worth knowing before
  anyone reaches for an overload to fix a variadic's one-argument cost.

  4. **Every `mapb_*`/`setb_*` call validates its handle through `handleset_has`**, a hash probe paid
     per operation. Small, but it is on literally every builder call, and for `len` -- 108ns against
     the immutable `Map`'s 89ns for the same field read -- it is the entire cost.

  **Re-measured 2026-10-15, with a checked-in benchmark this time (`tests/bench/map_ops.zm` and
  `map_ops.py`).** The table at the top of this entry had no source and so could not be retaken,
  while three changes that bear on exactly this workload landed after it: (2)'s block index (F56),
  the scaled `ZIMAN_GC_TRIGGER_BYTES`, and `Value.type` as a pointer. Two runs, 100,000 entries,
  1,000,000 operations, loop overhead measured and subtracted:

  All figures are **nanoseconds per operation**, loop overhead subtracted, two runs shown as a
  range -- the same unit as the 2026-10-05 table above, which carries it on each cell instead.

  | operation | CPython 3.14 `dict` | Ziman `Map` | Ziman `MutableMap` |
  | --- | --- | --- | --- |
  | get (`Option`) | 12ns (`d[k]`) | 493-502ns | 533-562ns |
  | get_or | 30ns (`.get`) | 79-94ns | **70-81ns** (was 580-612) |
  | contains | 27ns | 178-253ns | 164-172ns |
  | len | 15ns | 8-31ns | 24-39ns |
  | set | 12ns | 1316-1335ns (persistent) | 349-395ns |
  | remove | 61ns (`del`+set) | 1467-1476ns (persistent) | 998-1014ns (incl. a set) |

  The cheap rows (`len`, `contains`) carry a wider error bar than the spread suggests: the clock is
  `clock.monotonic_millis`, so a row's cost is a millisecond count over exactly 1,000,000
  operations, and the subtracted loop overhead itself measured 63-81ns across runs. Read single
  digits there as "at parity", not as a figure.

  **Ziman's absolute costs are 2-6x better than the 2026-10-05 figures** -- `Map` get 2989 -> ~497,
  `Map` remove 5249 -> ~1471, `MutableMap` get 1856 -> ~553, `MutableMap` set 850 -> ~372 -- which
  is (2) and the trigger fix arriving. **The *multiples* in the old table cannot be carried
  forward**, because its CPython column was measured on an older Python and with a subtraction this
  benchmark had to fix: a first version of `map_ops.zm`/`.py` did not make each measured loop the
  baseline loop *plus* the operation, which reported `dict len` at **-5 ns/op** and `dict [k] = v`
  at 1 ns/op. Compare absolute Ziman columns across dates; treat any ratio as belonging to its own
  sitting.

  **One row was backwards, and fixing it is done.** `mutable_map_get_or` measured *slower* than the
  `Option`-allocating `mutable_map_get` it wrapped, because it was Ziman sugar that switched on that
  `Option` -- so the one call whose purpose is to avoid a wrapper allocated one anyway, while the
  immutable `Map`'s `map_get_or` (a builtin in `interpreter.c`) was 5-6x faster than its `map_get`.
  Now a native of the same shape: **580-612 -> 70-81 ns/op, about 7.5x**, and the two `get_or`s
  agree as they always should have. This is the word-count idiom in prelude.zm's own comment, run
  once per input word.

  **The builders are a flat hash table now (2026-10-15).** `src/maptable.c`, behind
  `MutableMap`/`MutableSet`; `Map`/`Set` keep the trie, which is right for a *value* whose `set`
  must leave the old map intact. Per the measurement above, the lever was the trie's per-entry
  `Leaf` allocation, and a dense entries array removes it. Against CPython 3.14 `dict`, 100,000
  entries: **set 335-346 -> 47-49 ns/op** (dict 14-15, so 18x -> 3.2x), **contains 71-78 -> 34-39**,
  **get_or 76-86 -> 45**, **remove+set 1107 -> 336-350**, and filling one map 741-762 -> **112-117
  ns/insert**, 6.5x. `shared` disappeared with the leaf sharing that needed it, `set_add` is one
  lookup instead of two, and insertion order comes from the dense array rather than a per-entry
  sequence number and a sort.

  **`Set`/`MutableSet` need no separate work, now measured rather than assumed (2026-10-15).**
  `MutableSet` already shares its storage with `MutableMap` -- the same `MutableMapBuf` over the
  same `MapTable`, the same content marker, every native through `mutable_map_get_buf` -- so the
  flat table applied to it unchanged, and `Set` keeps the trie for the same reason `Map` does.
  `map_ops` had no set rows at all, which meant a session's worth of optimisation went unverified
  on half the types; it has them now, with a matching `set` section on the CPython side:

  | operation | CPython `set` | Ziman | note |
  | --- | --- | --- | --- |
  | contains / `in` | 7ns | `Set` 59ns, `MutableSet` 24-36ns | tracks `Map`/`MutableMap` exactly |
  | len | 14ns | `Set` 19-20ns, `MutableSet` 41-52ns | as for maps |
  | add, already present | 15ns | `MutableSet` 12-25ns | short-circuits on the first lookup |
  | remove + add | 36ns | `MutableSet` 104-126ns | 2.9-3.5x |
  | insert, persistent | -- | `Set` 1595-1650ns | path copying, as `Map`'s own `set` |

  **And there is no `discard` for sets because there is nothing to fix:** `mutable_set_remove`
  already answers with a `bool`, which is exactly the shape `mutable_map_discard` had to be added to
  provide. The set side of the API had the cheaper design all along -- and `MutableSet remove+add`
  at 104-126ns against `MutableMap discard+set` at 111ns is the measurement that says so.

  **`mutable_map_discard`, added 2026-10-15 because the measurement asked for it.** `remove+set`
  was the one row still far out -- 8.9x `dict` where everything else had come down to 2-3x -- and
  the cause was not the removal. Isolated by comparing against `mutable_set_remove`, which answers
  the same question with a `bool` where `mutable_map_remove` answers it with an `Option<V>`: on a
  100,000-entry map, removing and re-inserting every key costs **356-357 ns/op through `remove`
  against 111-112 through the bool-returning path**, on the same table, the same probe and the same
  tombstone. About 240ns of that row was one `Option` allocation, and the removal itself is ~65ns,
  i.e. **2.9x `dict`'s 35-38ns for `del`+set -- in line with every other operation.**
  `mutable_map_discard(mb, k) -> bool` is that path, measured at **111 ns/op**. `remove` stays for
  when the old value is actually wanted, and says in its own doc comment what it costs.

  **The one regression, partly closed and honestly reported.** Creating and discarding *many*
  builders churns more allocator bytes than the trie did, because a table is two arrays and `free`
  is a no-op in a `make gc` build. Making the index array atomic (it is `int32_t`; it cannot hold a
  pointer), allocated fresh rather than `realloc`'d-then-overwritten, and sized by the load factor
  alone rather than a third larger took it from 122/259/320 to **125/230/263 ns/insert** at
  1,000/10,000/100,000 entries against the trie's 135/146/281 -- so the 1,000 and 100,000 cases are
  now at or better than the trie, and the 10,000 case is ~1.6x worse. Two further attempts are
  recorded in `maptable.c` as measured failures: fixed 1024-entry chunks (fixed it, and cost
  csv_extended 0.16s -> 6.8s by allocating 57 KB per small builder) and
  `GC_malloc_ignore_off_page` (removed the large-block warning, and gave up `GC_REALLOC`'s in-place
  growth, 262 -> 322-356).

  **Then cut the gap further, 2026-10-15, and found most of it is not the map.** Decomposed `get` on
  the same binary: the lookup is ~92ns (that is `get_or`), the `Option` allocation ~310ns, the
  `if Some(v) =` destructure ~35ns. Two fixes landed. The `Option` *type* was being rebuilt per
  call -- `type_enum("Option")` strdups the name and `type_ref` mallocs 64 bytes -- so every
  Option-returning native did three heap allocations where only the `EnumObj` carries per-call
  information; it is now one shared constant in `.rodata` (`type_option_ref`, src/ast.c), taking
  `get`'s allocation-only cost from 402 to 274-294 ns/op and `MutableMap get` from 533-562 to
  480-486. And `mutable_map_get_or` became a native, 580-612 -> 70-81 ns/op.

  **What remains of `get` is collection pressure, and it is measured, not assumed.** The same
  1,000,000 Option-allocating lookups cost **191 ns/op against a 100-entry live map, 236 at 10,000
  and 378 at 100,000** -- identical allocation and identical lookup, twice the cost purely because
  more is alive. That is the structural difference from `dict`: a tracing collector makes a
  short-lived allocation cost a function of the live set, while CPython's refcounting frees that
  `Option` immediately at constant cost. A per-operation allocation in a hot loop over a large
  container is the worst case for one and the best case for the other. So the lever is "do not
  allocate per operation" -- which is `get_or`, now at 64-119ns against `dict.get`'s 30ns -- and
  not "make the allocation cheaper", whose cost is somewhere else entirely. Removing the
  allocation from `get` itself means unboxing single-payload variants, which docs/MEMORY.md
  analysed and recommended against on its own measurements.

  **And one finding that is not about maps at all, filed as F140.** `contains` measured 182-220ns
  while the allocation-free `get_or` measured 87-119, for the same trie descent and no wrapper.
  The cause is that `exec_call` dispatches every builtin through a chain of **60 sequential
  `strcmp`s** on the callee name, and `contains` sits 44th where `map_get_or` sits 22nd. Hoisting
  it to 5th, changing nothing else, took it to 78-124 ns/op. Every builtin call in every program
  pays its own share of that, so it is worth more than anything left in this entry -- see F140,
  including why reordering the chain is *not* the fix.

  **Re-measured 2026-11-15 on the day's binary, because a table a month old cannot be trusted
  after a month of interpreter changes.** Same benchmark, same machine, 5,000,000 ops, loop
  overhead subtracted:

  | operation | 2026-10-15/16 | 2026-11-15 | CPython `dict` |
  | --- | --- | --- | --- |
  | `Map` get | 344-389 | 389 | 16 |
  | `Map` get_or | 67-77 | 81 | 21 |
  | `Map` contains | 87-88 | **67** | 9 |
  | `Map` len | 18-20 | 20 | 11 |
  | `Map` set (persistent) | 1316-1335 | **1057** | 15 |
  | `Map` remove (persistent) | 914-923 | 1114 | 37 |
  | `MutableMap` get | 480-486 | **355** | 16 |
  | `MutableMap` get_or | 45-81 | 50 | 21 |
  | `MutableMap` contains | 101-103 | **42** | 9 |
  | `MutableMap` set | 47-49 | 53 | 15 |
  | `MutableMap` remove+set | 130 (2026-11-14) | 120 | 37 |

  **Most rows moved the right way and none of it was aimed at them**: `contains` on both types, the
  `MutableMap` get and the persistent `set` are 1.2-2.4x better than October, which is a month of
  unrelated interpreter work landing on the call path. The `remove` row reads 20% worse and **is
  not reported here as a regression**, because the same binary measures it at 1,114 unpinned and
  1,171-1,191 pinned to one core: the figure moves further with the machine than the month moved
  it, and this entry's own rule is that a ratio belongs to its own sitting.

  **And one thing was tried and reverted -- and the revert was wrong, which is the useful half
  (corrected 2026-11-15, same day).** The persistent `remove` and `add` are variadic, so each builds
  the one-element array that `push`/`append`/`add` got a shortcut for on 2026-11-14. Skipping it read
  as making `Map remove` **2.6x slower** -- 1,926-1,940 ns/op against 4,952-4,955, paired, repeated,
  semantics identical -- so it went back rather than shipping on a story, with the reason recorded as
  unexplained.

  **Two things about that measurement were load-bearing and neither was visible in it: it was one
  map size, and one process shape.** Swept instead (isolated, paired, 1M removals): **-40% at 256
  entries, -8% at 4,096, -13% at 65,536**, a loss only above that (+24% at 100,000, +196% at
  262,144). And at that *same* 100,000, inside this benchmark -- which reaches the row after twenty
  others have grown the heap -- it is a **24% win over five pairs, every run below every un-split
  one**. Same operation, same size, opposite sign.

  `GC_PRINT_STATS` then explains what was called unexplained: the same 35-36 collections and the
  same ~56 MB per cycle on both sides, with the heap grown to **232 MB without the allocation
  against 96 MB with it** and each collection costing **24.7 ms against 9.1**. `--gc-heap-floor-mb`
  inverts the sign by itself (at 1024: 56 us/op without, 62 with), which an inherent cost cannot do.
  The array was pacing the collector, not doing work.

  **So it shipped, in a stronger form than the shortcut.** `remove` stopped being variadic at all
  (`remove_all` took the plural) -- which drops the array *and* the interpreter frame, since
  `is_frameless_native` refuses a variadic native at resolution -- and `discard` went with it. See
  lib/prelude/map.zm's `remove` for both tables and the count that justified the signature change.
  **`add`'s half is still out and is item 3 of the entry below.**

  **Checked whether the int keys were flattering CPython, 2026-10-15: they are, and it does not
  matter.** `hash(i) == i` for a small int and the slot is `hash & mask`, so keys 0..n-1 land one
  per slot in a `dict` with no collisions and no hashing cost, while `map_hash` (mapobj.c) runs a
  murmur3 finalizer over the identity hash precisely so consecutive keys do not pile into one
  subtrie of a 32-way trie -- Ziman pays ~5 arithmetic ops the other side skips. String keys also
  cut the other way in one respect: a CPython `str` caches its hash on the object, where a Ziman
  string is a `{ptr,len,term}` view with nowhere to keep one, so FNV-1a runs per lookup. So
  `map_ops` now measures both, with the keys pre-built either way so no key construction is timed:

  | operation | int keys | string keys |
  | --- | --- | --- |
  | `Map` get_or vs `dict.get` | 70-72 / 27ns = **2.6-2.7x** | 88-90 / 36ns = **2.4-2.5x** |
  | `MutableMap` get_or | 76-86 / 27ns = **2.8-3.2x** | 93-94 / 36ns = **2.6x** |
  | `Map` contains vs `in` | 60 / 32ns = **1.9x** | 83-85 / 17ns = **4.9-5.0x** |
  | `MutableMap` contains | 71-78 / 32ns = **2.2-2.4x** | -- |
  | `MutableMap` set | 335-346 / 19ns = **18x** | 320-324 / 19ns = **17x** |

  The read ratios sit around 2-3x whichever key type is used. **So the remaining gap is a property
  of the structures and the interpreter, not of a flattering key distribution** -- worth knowing
  before anyone spends effort on hashing.

  **The `contains` figures above are corrected, and the correction is the lesson.** Every earlier
  `contains` number on this page and in F140 was measured inside
  `if contains(...) { acc = acc + 1 }` while the `get_or` rows were measured as plain expressions
  -- and that `if` wrapper costs **32-33 ns/op on its own**, measured directly. So `contains` was
  reported as ~20ns *slower* than `get_or` all day when it is in fact faster, which is what the
  code says it should be: one `mapobj_get` and a bool, against one `mapobj_get` plus a third
  argument expression. `map_ops` now keeps two baselines, one per loop shape, and each row
  subtracts the one matching it.

  Chasing that phantom produced a type-checker specialisation of `contains`/`len` by static
  argument kind (the `BINARY_SUBSCR_DICT` idea), which measured **no change at all** and was
  reverted -- it was built to fix something that was never there. The before/after figures in F140
  are unaffected, since those compared `contains` against itself in a fixed loop shape; only the
  cross-row comparison was invalid.

  ~~**What is left of this entry, then:** (3) `MapNode`'s missing capacity field, which is the named
  mechanism behind `MutableMap` set at ~372 against `dict`'s 12 and is still untouched; and (4)'s
  `handleset_has` toll, now visible as the `len` gap (8-31 for `Map` against 24-39 for
  `MutableMap`, the same field read) and still a few nanoseconds on every builder call.~~ (1) is
  closed by F31's correction and by the `get_or` fix above; (2) is done.

  *Update 2026-10-16: that sentence is struck because **all four are now closed**, and it had gone
  stale twice over -- once when (3) was retired and again when (4) was, each time by a note added
  underneath it rather than a correction to it. (3) was measured and retired in `7c8cb93`: node
  growth is not the insert cost (281-287 against 284-288 ns/insert, since glibc grows small chunks
  in place), and `MutableMap`/`MutableSet` then left the trie for a flat table anyway (`b3fc91c`),
  so the field it asks for is on a structure they no longer use. (4) is the attempt-and-decline
  recorded below. **What is actually left of this entry is one thing, and it is not in this list:**
  `Option` boxing on `get`/`remove`-shaped natives, which keeps those rows far out -- `get` at
  344-348ns against `dict`'s 12 is allocation-bound, not lookup-bound. The general fix is unboxing
  single-payload variants, analysed and declined in docs/MEMORY.md ("Design: unboxing single-payload
  enum variants, and the case against building it"); the pattern that works instead is an additive
  native per case, as `mutable_map_discard` was (356-357 → 111 ns/op, because ~240ns of
  `remove`+`set` was one `Option` allocation).*

  **Half of that residue is now closed (2026-10-16): `Option.None` is one shared `.rodata` constant,
  and every failed lookup is 3.0x faster** -- the miss path of `MutableMap get` goes from 251-277 to
  **85-94 ns/op**, which is within the `if Some(v) = ...` shape's own 32-33 ns of the allocation-free
  `get_or` at 56-64. Interleaved A/B, with `tests/bench/option_none.zm` checked in so it can be
  retaken. So on a miss the allocation is gone rather than reduced. A `Some` carries the
  value found and still allocates; a `None` carries nothing, so every one of them was a fresh
  104-byte `EnumObj` holding identical bytes. This is not the declined unboxing -- it needs no new
  representation, because the object it removes holds no information. See docs/MEMORY.md, "Measured:
  `Option.None` as one shared constant", for why sharing it is sound and for the generalisation left
  open (every payload-less variant, interned on its AST node, which the one profile taken so far
  says would buy 0.031%).*

  **(4) attempted and declined, 2026-10-16.** The replacement was built and measured --
  `src/handleslot.c`, an index+generation table whose validation is a bounds check, a load and a
  generation compare: **6.7-7.5ns for `handleset_has` against 1.0-1.1ns**. It is in the tree, inert,
  and should stay that way until someone agrees the cost below, which is recorded in full in
  `src/handleslot.h`. The blocker is rooting, not speed. Today the handle *is* the address, and an
  integer indistinguishable from a pointer is what keeps the object alive under a conservative
  collector; an index roots nothing, and a slot holding the pointer strongly would keep every handle
  ever made alive. A **weak** slot (`GC_general_register_disappearing_link`) does not work either,
  for two reasons found while rewiring the first caller: the collector would see every builder as
  unreachable the moment it was made, so the first collection takes all of them; and the lock-free
  lookup is unsound regardless, because `GC_stopped_mark` restarts the world before
  `GC_finish_collection` clears the links, so a lookup can hand back an already-condemned object.
  The sound shape is `{ addr, handle }` -- the address stays in a scanned field purely to root, the
  index validates -- which costs a Ziman-visible second field on `net.Listener`, `MutableString` and
  every other wrapper. A few nanoseconds does not buy that, in this of all files.

  **What that attempt did find was worth more than the nanoseconds.** Five of the ten `HandleSet`s
  never removed anything, so each entry outlived its object as a dangling pointer, and the four
  builder sets were unbounded: 16,000,000 short-lived `mutable_string_new()` calls left a **268 MB**
  table at ~16.8 bytes each. Peak RSS at 4,000,000 builders went **98.9 MB to 12.1 MB**, flat in
  builder count instead of linear, at no measurable time cost. See `tools/check_handle_sets.py`,
  which now requires every set to have a removal path and found a fifth leaking set on its first run.

  Needs nothing: `len` is already at parity, and the immutable `Map`'s `remove` at 128x is the worst
  row but is inherent to being persistent (path copy plus node collapse plus a fresh `MapObj` per
  removal) -- `MapBuilder.remove` at 4x is the one to use in a loop, which is what the builders are
  for. Do not start with (3) or a flat open-addressing table for the builder: twice in one day the
  structurally obvious change measured worse than doing nothing (the `Type` union, and three separate
  attempts at (2)), so measure each step.

- **Close what is left of the `Map`/`Set` gap -- four levers, each already measured to a mechanism
  -- not started.** The entry above is the history; this is what remains of it. Re-measured
  2026-11-15 after the `remove`/`remove_all` split, median of three alternating runs, 100,000
  entries, 5,000,000 ops, loop overhead subtracted:

  | operation | ziman, int keys | ziman, string keys | CPython | |
  | --- | --- | --- | --- | --- |
  | `MutableMap` contains | 37 | -- | 6 (`in`) | |
  | `MutableMap` get_or | 45 | 68 | 21 / 32 | 2.1x |
  | `MutableMap` set | 46 | 68 | 16 / 24 | 2.8x |
  | `MutableMap` remove+set | 110 | -- | 39 | 2.8x |
  | `MutableMap` len | 37 | -- | 14 | |
  | `MutableSet` add (present) | 29 | -- | 15 | 1.9x |
  | `MutableSet` len | 56 | -- | 16 | |
  | `MutableSet` remove+add | 155 | -- | 41 | 3.8x |
  | `Map` contains | 79 | 101 | 6 / 21 | |
  | `Map` get_or | 80 | 108 | 21 / 32 | 3.4x |
  | `Map` len | 17 | -- | 14 | |
  | `Map` remove (persistent) | 953 | -- | -- | |
  | `Map` set (persistent) | 1,195 | -- | -- | |
  | `Set` insert (persistent) | 2,646 | -- | -- | |
  | **`MutableMap` get** | **400** | -- | 17 | **24x** |
  | **`Map` get** | **437** | -- | -- | |

  **Everything but `get` is now within 2-4x CPython, and the composite read-modify-write is 172
  ns/op.** For scale, this benchmark's own loop turn is ~80 ns: `contains` at 37 and `set` at 46
  cost less than one turn of the loop calling them, so those natives are no longer what a program
  waits for. The four levers, ranked by what the table points at:

  1. **`get`'s `Option` is the only row left above 5x -- 400-437 ns against `get_or`'s 45-80.** The
     mechanism is settled and is not the lookup: the allocation is priced by the live set (191 ns at
     100 entries alive, 236 at 10,000, 378 at 100,000, same code path), and the `Option` *type* was
     already made a shared constant. Two routes. **(a)** Unbox single-payload variants -- read
     docs/MEMORY.md first, which analysed it and recommended against on its own measurements.
     **(b) Fuse the dominant idiom**, which is the one nobody has tried: `if Some(v) = get(m, k)`
     destructures immediately and the `Option` never escapes, so the match could be answered without
     materialising an `EnumObj` at all. Contained to the `if Some(..) =` path plus the
     Option-returning natives, and it needs no type-system change.

     **Counted 2026-11-15, before writing any of it -- 42 of the 58 `get(m, key)` call sites in
     lib/ and the sample backend (72%) consume the `Option` where it is made** and could never
     observe it:

     | how the `Option` is consumed | sites |
     | --- | --- |
     | `if Some(x) = get(..)` | 17 |
     | `get_or(get(..), d)` | 10 |
     | `switch get(..)` | 7 |
     | `unwrap[_Some](get(..))` | 6 |
     | `is_Some`/`is_None(get(..))` | 2 |
     | bound to a `val`/`var`, returned, or other | 16 |

     So (b) is worth about three quarters of the call sites, and the shape to fuse is wider than
     one `if` -- `switch`, `unwrap` and `get_or` are the same "made and consumed in one expression"
     pattern.

     ***The ten free sites are done (2026-11-15).*** `get_or(get(m, k), d)` was `get_or(m, k, d)`
     with an `Option` allocated for nothing -- 437 ns against 80. Four in lib/ and six in the sample
     backend, all fixed.

     ***And the interpreter half should NOT be built. Measured 2026-11-15, before writing any of
     it.*** The premise of this lever was that `get` is the worst row on the table, and it is -- in
     `map_ops.zm`, which measures exactly that operation. **It does not surface anywhere else.**
     Profiled across seven benchmarks (`toml_scan`, `yaml_scan`, `xml_scan`, `sql_parse`,
     `time_scan`, `ui_frame`, `string_scan`) plus `memdb_ops`:

     * **`memdb_ops` has no `get` row at all** -- an in-memory SQL engine, the heaviest map workload
       in the tree, and the densest cluster of map-`get` call sites in lib/ (6 of 37). Its profile is
       `memdb::resolve_column` 17.5%, garbage collection 13.8%, `sql::fold_name` 12.0%,
       `mutable_set_new` 7.1%, `memdb::eval_expr` 6.9%.
     * **The two benchmarks that DO show a `get` row show the wrong `get`.** `xml_scan` 3.5% and
       `sql_parse` 2.5% -- and those are the `Mutable<T>` cell getter, which answers `T` directly
       and allocates nothing. Counted: **sql.zm has 0 map gets and 43 cell gets; xml.zm has 2 and
       30.** So neither row is an `Option` at all.

     **That is a trap worth keeping even if this lever is never taken: a profile row named `get` is
     probably not the map's.** One declared name, three members, and the two that matter here have
     opposite cost profiles -- the cell's is free and the map's allocates.

     So the fusion would be a 350 ns win on a row no application reaches. docs/MEMORY.md's standing
     argument against unboxing single-payload variants applies with more force than it did there:
     it declined a **2.7% of wall-clock** win as too small to surface, and this one does not reach
     a real workload's profile at all. The fusion is cheaper than unboxing -- local, no weakened
     type invariant, no contagious rule -- but cheaper than a change that should not be made is not
     a reason to make it.
  2. **The builder's per-call handle validation, which is item 4 above and still never done -- and
     it is worth four times what that item guessed.** It called the cost "small, but on literally
     every builder call". **Sized 2026-11-15 by stubbing the check out and measuring the ceiling**,
     three paired passes, 5,000,000 ops, with immutable `Map len` as the control:

     | row | validated | check stubbed | |
     | --- | --- | --- | --- |
     | `Map len` (control, no handle) | 37 ns | 37-38 | unmoved |
     | `MutableMap len` | 69-70 | 40-42 | **-40%** |
     | `MutableSet len` | 73-75 | 48-51 | **-34%** |
     | `MutableMap contains` | 73-74 | 50-51 | **-31%** |
     | `MutableMap set` | 86-89 | 63-67 | **-25%** |
     | `MutableSet add` | 53-54 | 27-28 | **-49%** |

     **About 22-28 ns on every builder call, uniformly** -- which is a quarter to a half of these
     rows. (Absolute figures from that probe's own harness; compare only within the pair, per this
     entry's own rule.) The control is what makes it a measurement rather than a guess: the
     immutable `Map`, which holds no handle, does not move.

     Two things cost that: `handleset_has`, a sharded hash probe under a mutex measured at 13.9 ns
     single-threaded (src/handles.h has the shard-count table), and `builder_owner_check`.
     **And src/handles.h already names the fix**: "a fully lock-free design -- a generation counter
     inside the handle value, so validation is an atomic load -- is the real answer and a much
     larger change". It is larger because it changes what a handle *value* is, and 11 HandleSet
     declarations share the mechanism (`tools/check_handle_sets.py` counts them), not only the two
     builder worlds.

     **Do not just delete the check.** It is load-bearing: `5468e8e3` fixed a GC segfault that was
     a missing handle validation, and the frameless natives rely on this being the only error they
     can raise. The win is making it cheap, not making it absent.

     Note what changed around it: the frameless work (2026-11-14/15) took the interpreter *frame*
     out of these calls, so this probe is now the whole of the remainder rather than half of it.

     **But the same question asked of lever 1 should be asked here, and it was: 2026-11-15, stubbed
     against `memdb_ops` paired, this does not surface either.** scan 242-265 ms validated against
     226-290 stubbed, order 234-242 against 232-234, group 93 against 88-104 -- no direction. The
     honest reading is *inconclusive rather than disproved*: that benchmark's own scan row moves
     242-290 ms between runs of the same binary, so it cannot resolve the ~2% this should be worth
     at its builder-call count. **Whoever takes this lever should find a real workload that can
     resolve 2% before building anything**, because the microbenchmark number is not in doubt and
     the thing in doubt is whether it reaches an application.
  3. ~~**The persistent `Set add` shortcut, still out only because it was reverted in a pair.**~~
     ***Done 2026-11-15, and it wins.*** Re-measured across the size axis and in both process
     shapes rather than assumed to follow `remove`, because the two are not the same shape -- one
     shrinks a trie and the other grows one, and `remove`'s loss lived entirely above 65,536 entries
     where the collector's heap sizing took over.

     | entries | with the array | without | |
     | --- | --- | --- | --- |
     | 16 | 265-291 ns/op | 194-200 | **-27%** |
     | 256 | 503-509 | 504-523 | +2% (at the floor) |
     | 4,096 | 809-848 | 615-631 | **-25%** |
     | 65,536 | 1,282 | 1,085 | **-15%** |
     | 100,000 | 1,455-1,505 | 1,186-1,202 | **-19%** |
     | 262,144 | 2,011-2,028 | 2,005-2,072 | +2% (at the floor) |

     And on `map_ops.zm`'s own row -- the process shape that reversed `remove`'s verdict, reached
     with a heap twenty other rows have grown -- `Set insert (persistent)` is **2,362-2,679 against
     1,647-1,856, -28%, every run below every un-shortcut run**. `MutableSet add (present)` is the
     control and does not move: its own shortcut was already in place. **No size loses**; the two
     +2% rows are inside this machine's run-to-run band and are reported rather than smoothed over,
     with no mechanism offered for them.
  4. **This benchmark cannot compare its own two persistent columns, and nothing in it says so.**
     `Map set (persistent)` overwrites a key that is already there -- path copy, no new leaf, no
     node growth -- while `Set insert (persistent)` adds a key that is not -- path copy *plus* a
     leaf *plus* node growth. So 1,195 against 2,646 is not a 2.2x gap between two identical tries,
     and reading one off that pair is a trap the file currently sets. Add the missing rows
     (persistent insert-of-a-new-key for `Map`, persistent overwrite for `Set`) so the four
     persistent figures are two comparable pairs.

  **What is deliberately not on this list.** The persistent `Map`/`Set` rows are not a defect to be
  closed: a value whose `set` must leave the old map intact copies a trie path, and CPython has no
  immutable `dict` to be 2x slower than. The remaining read gap is also not a hashing artifact --
  measured both ways in the entry above, the read ratios sit at 2-3x on int *and* string keys.

- **Colour Ziman as Ziman, outside the editor.** The TextMate grammar
  (`editors/vscode/syntaxes/ziman.tmLanguage.json`, 15 patterns over 14 scope groups) serves VS
  Code and nothing else. Everywhere else the language renders as plain text: GitHub highlights by
  a name Linguist knows, so both the 78 ` ```ziman ` fences in the docs and every `.zm` file in
  the file view are colourless, and so is Ziman code shown in a terminal.

  **Borrowing another language's grammar was measured and declined (2026-10-28).** Over the 46,000
  lines of `lib/` and the examples, Rust would colour 70.9% of keyword tokens, Kotlin 70.7%, Swift
  58.5% -- Rust's blind spots being `val` (3,184 uses), `var` (1,013) and `try` (1,001). Rejected
  not on the numbers but on the label: tagging a fence ` ```rust `, or mapping `*.zm` to Rust in
  `.gitattributes`, says Ziman is a language it is not. The `.gitattributes` form would at least
  change no source -- it only picks the grammar GitHub renders with -- and is parked with this
  entry rather than ruled out forever.

  ~~**What to build is a tokenizer of our own**~~ -- **built 2026-11-15, `tools/gen_highlight.py`.**
  It reads the keyword table out of `src/lexer.c` rather than keeping a copy, splits it the way the
  editor's grammar splits it (`int` and `Map` are `support.type` there, so they are plain here
  rather than bold), and marks keywords, literals, comments and attributes with the three span
  classes the page already had plus one for comments. No JavaScript, no CDN, no build step: it
  rewrites `<pre data-ziman="path">` blocks in place and `make highlight-check` says whether a page
  still shows the program it names.
  **What that caught on the first run is the argument for it**: the site's hand-coloured example had
  already drifted from `tests/lang/readme_example.zm` -- a line wrapped to fit the column was not
  the line in the file -- while the caption under it said the program "is run by the test suite on
  every change, so it stays true". Both the page and the README's fence are generated from the
  fixture now, and the claim is enforced rather than repeated. Types and identifiers are left plain
  on purpose: telling one from the other needs the compiler, and a tokenizer that guessed would be
  wrong in a way a reader cannot see.

  **Linguist itself is the real fix and is out of reach**: it wants the grammar (we have one) plus
  the language in use across hundreds of repositories (we have one). Revisit if that changes.

- ~~**Declaration attributes are an open set that nothing can read.**~~ **Half done 2026-10-30
  (F259): the set is closed.** Option (1) below, which cost no migration -- nothing in this
  repository or the sample backend carried an uninterpreted one, checked rather than assumed.
  **Two things were silent, not one**: a bare `#[foo_bar]` fell off the end of the `if`/`else if`
  chain, and `#[drive(Json)]` reached the branch that reads a derive target list, was parsed, and
  was discarded -- the misspelling of the most-used attribute in the language, compiling to a
  struct that derived nothing. The branch is gated on `is_derive` now and both reach one refusal.

  **Option (2) is open and should probably stay that way** -- the reason it was wanted no longer
  holds. It said `meta.Decl` carries no attribute list, so nothing can *read* a declaration
  attribute, and that this is what a project needs "to put its own attribute on a declaration
  rather than on a field". **F253 covers that**: a derive target takes named, typed arguments, so a
  project writes

  ```ziman
  #[derive(Csv(table: "customers", header: true))]
  struct Customer { id: int  name: string }
  ```

  and reads them with `meta.decl_arg(d, "table")`. Tested 2026-10-30, with a generator that is not
  the compiler's: it works.

  What a *separate* declaration attribute would still buy is narrow, and worth writing down rather
  than building on faith:

  * **Data read by a generator other than the one named.** `#[derive(Json, Csv)]` with a shared
    `#[table(name: "x")]` says it once where target arguments say it twice. One repeated argument
    is a weak case for a new mechanism, a new position in `AttrSpec`, a second deferred check and
    a `Decl.attrs` to reify.
  * **Reading the compiler's own nine** -- a generator propagating `#[deprecated]` into what it
    writes. Plausible, speculative, and nothing asks for it.

  So the shape of a decision here is "wait for a use", not "build the plumbing". Option (3) --
  reopening the set *through* the generator -- is what either case would need, and it is the same
  per-module keying §5a wants, so it costs nothing to leave until one of them is real.
 (Raised by the user 2026-10-29, right after F246 closed the field-attribute half: "can I
  just add a random annotation in ziman like `#[foo_bar] struct User`?" The answer is yes, and that
  is the entry.)

  The three attribute positions have three different rules today, and only one of them was
  designed:

  * **A field attribute is a closed table.** `src/parser.c`'s `FIELD_ATTRS` holds the ten names a
    field may carry, and anything else is a syntax error naming the whole list. Each is reified into
    `meta.Field.attrs`, so a generator reads it.
  * **A module attribute is closed too**: `experimental`, `deprecated`, `repository`, `generator`,
    and an unknown one is refused with those four named.
  * **A declaration attribute is open.** Nine names are interpreted — `derive` and `thread_bound` on
    a type, `test`, `deprecated`, `when_unmatched`, `at_least_one`, `effectful` and
    `compiler_resolved` on a function — and **every other name parses, means nothing, and says
    nothing**. `#[foo_bar]` and `#[foo_bar(Baz)]` both compile silently. `--lint` does not mention
    them either.

  **And nothing can read one even on purpose.** `meta.Decl` carries `arg`, `name`, `snake_name`,
  `type_params` and `body`, and no attribute list, so a generator cannot see `#[foo_bar]` at all;
  `#[derive(Reflect)]` on a struct carrying one prints its *field* attributes and no trace of the
  declaration's. So the open set is not a user-extension point that happens to be undocumented —
  it is a hole that cannot be reached from either side.

  **This is the `#[deprecated]` shape exactly**, which is the argument already written into
  `FIELD_ATTRS`' own comment: it parsed and did nothing for years, and an attribute the compiler
  accepts while nothing reads it is indistinguishable from one that works — the silence is the same
  either way. F245 and F246 both chose the table for that reason. The declaration position is the
  last one that did not get the choice.

  Three answers, and they are not exclusive:

  1. **Close the set**, as the other two positions are closed: refuse an unknown declaration
     attribute, listing the nine. Cheapest, and it is the only one that makes a typo
     (`#[drive(Json)]`) an error rather than a struct that quietly derives nothing. The cost is that
     a program carrying a tolerated `#[foo_bar]` today stops compiling, and `#[derive]`'s own
     comment would need to say where a new name is added.
  2. **Reify them**, giving `meta.Decl` an `attrs: [meta.Attr]` filled exactly as `meta.Field`'s is.
     That makes a declaration attribute as useful as a field attribute — `#[table(schema: "audit")]`
     would stop having to be `#[derive(Entity("..."))]`'s positional argument — and it is the piece
     `docs/design/user-generators.md` needs if a project's own generator is ever to read an
     attribute the compiler has no opinion about.
  3. **Both, in that order**: close the set, then open it again *through* the generator, so a name
     is known either because the compiler interprets it or because a loaded generator declares it.
     That is the shape F243's "by name, not by derive" settled on for a different question, and it
     is the only answer that lets a project add an annotation without a compiler change.

  What to settle before building: whether (1) alone is worth a breaking change on its own, and
  whether (2) should wait for user-written generators, which is what would actually consume it.
  Nothing in the North Star carries an uninterpreted declaration attribute, so the migration cost
  of (1) is currently zero — which argues for doing it before that stops being true.

- ~~**`--lint` cannot read a library module, so `lib/`'s own findings are invisible.**~~ **DONE
  2026-10-30, and this entry was wrong the day it was written.** `tools/lint_lib.py` already did
  it and `make lint` already ran it: it generates a throwaway entry importing every module and
  points `ZIMAN_MODULE_PATH` at the sources, so they load from disk with real `source_file` paths.
  The "shape 2" it proposed -- linting every non-corelib module of whatever program is given --
  was already the behaviour too, because the lint gate is per function on `source_file`, not per
  entry. The promised `lib/db/eql.zm` `val d` had been fixed as well. The original text is gone
  rather than kept: unlike the other corrections made this day, its argument was not the reason
  for any work, because the thing it asked for already existed.

  The real work was the gap between findings existing and findings being *gated*, which is now
  closed: **43 findings -> 0**, and `lint-lib-check` runs in `check-fast`.

  * **Two populations had never been linted at all.** `lib/graphics` was missing from the tool's
    module list (12 modules), and the prelude cannot be imported, so no generated entry reaches
    it -- `--lint-bundled` is new for that, reporting against each part's `origin_file`. It found
    three discards that should have been the bare `_`.
  * **One of the 43 was the lint's own bug.** A binding used only as the receiver of a *called*
    field was reported as never read, because that call path synthesises its own base reference
    and never hands it to `check_expr`, where a read is marked. `--lint` was telling people to
    delete bindings their program calls through -- four in `lib/db/datasource.zm`, whose
    neighbouring `c.dialect` was correctly silent, which is what made it look like a rule about
    enum binders. Pinned by `tests/lang/lint_called_field_is_a_read`.
  * **29 were real and mechanical**: unused enum payloads now `_`, two `var`s that never change,
    a `snapshot` before a `to_array` that reads the set directly, one dead `val`.
  * **Two were real quadratics, fixed.** `expr.zm`'s string lexer built its literal with `concat`
    in a loop over the caller's input; `memdb.zm`'s foreign-key update copied the whole child
    table once per affected row, and now collects the rewritten rows by index and applies them in
    one pass -- `tests/lang/memdb_foreign_keys` cross-checks that path against real SQLite and its
    output is byte-identical.
  * **7 are marked `// lint-ok: <reason>`**, the shape `/* xalloc-ok: */` already uses in the C,
    with the reason required and a bare marker refused. Each is bounded by something that is not
    input: a datetime format pattern, a foreign key's column count, the SET clauses of one
    UPDATE, the `@template`s in one sheet, a configured header limit.

- **~~`lib/ui` cannot centre anything, and a stretched button shows it~~ -- fixed 2026-11-12 as
  F287 (60bd2c7b), and this entry sat here claiming otherwise for two days.** Found 2026-11-12
  while checking whether F286's widened box was enough for a second look and feel. It was a plain
  defect rather than a theming limitation, and it had been there since F271.

  **Measured again 2026-11-14, because an entry is not evidence.** `Stack` carries
  `align: Alignment` (`Across` of `Stretch`/`Start`/`Centre`/`End`, `Along` of
  `Start`/`Centre`/`End`) and `controls.button_widget` passes `widget.centred()`. A "Send" button
  in a 200-point box now lays its 28.8-wide label at **x=85.6**, which is `(200 - 28.8) / 2`; the
  figure this entry was written about was x=8. The check box's mark box, which f286 measured at
  **9x22** and called the real cause of the radius trouble, is now **14.4 x 14.4** with its glyph
  centred inside it at x=11.6.

  **So the design pass f286 asked for is done, and the radius question it deferred to is a
  smaller one than it looked**: a square 14.4-point mark box with a theme radius of 6 is still
  nearly a circle, which is what `controls.face_within`'s quarter-side cap is for and is the
  answer already taken. Nothing here is open.

  The original note follows, as written.

  **The evidence, measured rather than looked at.** A `Send` button laid out in a 200-point-wide
  box has a face 200 wide and its label at **x=8** -- the left padding, and nothing else. Every
  platform centres a button's label. Shrink-wrapped, the same button is 44 points and looks right,
  which is why nobody has seen it: `curly gui` puts `widget.expand` on the field beside its
  buttons, so they take exactly the width of their text and the bug never appears.

  A second consequence is what led here. **A check box's face is 9x22 points** -- taller than it is
  wide -- because the box is a `Stack` whose only child is the mark glyph, so its width is one
  glyph's advance and its height is a line height. A square mark box needs the glyph centred in it,
  and there is no way to say that. A rounded theme renders it as a capsule, which is how it was
  found.

  **The gap was deliberate and then forgotten.** `Fixed`'s own comment says a stack hands every
  child the parent's full extent across its direction, and that "choosing otherwise means an
  alignment rule (top, centre, end), which belongs with the widget set rather than here". The
  widget set never built one, and nothing in `widget.zm` mentions alignment anywhere else.

  **The shape of the fix is known and standard**: a cross-axis alignment (where a child sits across
  the stack's direction) and a main-axis one (how spare room is distributed along it) -- flexbox's
  two, which is also what every other box model converged on. Defaulting both to `Start` makes the
  change additive, the way F286's inert `Style` fields were: nothing moves until something asks.

  Two things to settle in the design pass. Whether alignment belongs on `Stack`, on `Fixed`, or on
  a wrapper widget -- `Stack` is where the spare room is known, which argues for it. And what it
  costs: F285 declined a layout rewrite on measurement and F284 found build-and-lay-out already
  dominating the frame at 6.3 ms over 200 rows, so an alignment pass that walks children twice
  needs the same interleaved measurement before it lands.

  **DONE 2026-11-12 as F287** -- see docs/reviews/tasks/f287.md. `Across` (Stretch, Start, Centre,
  End) and `Along` (the three without Stretch) in one `Alignment` on `Stack`, defaulting to what
  the layer already did, so all 227 existing tests passed untouched and the lang fixture is
  byte-identical. The button centres: in a 200-point box its label moved from x=8 to x=86.

  **It costs nothing measurable** -- 47-50 ms stretched against 49-51 centred over ten layouts of
  200 rows, inside the noise -- because `measure` already ran for every fixed child and `Sized`
  short-circuits it, so the extra call an aligned stack makes hits the same bound. That is F285's
  declined rewrite paying for itself.

  The check box is still 9x22: squaring it is now possible but wants a decision about what a check
  box's side should be, which f287.md records as the next user of this feature.

- **~~A box laid outside its parent is painted and cannot be clicked~~ -- fixed 2026-11-14
  (7d713c7c), the first of the three ways out below.** Found 2026-11-13 while building curly's
  click-to-source lookup, which reported a tab that no press could reach.

  **Paint clips to the laid box, and only when something escapes it.** The guard is what made it
  affordable: clipping every `Sized` unconditionally cost `curly gui`'s full repaint 26 ms -> 80
  ms, because a clip is a group the painter walks into and fifty of them are not cheap. `escapes`
  is recursive, because the overflowing control is usually a *grandchild* -- a row of three tabs
  fits, its third tab does not. Affordable at all only because of the clip work below: an upright
  rectangular clip narrows the window the pass may write instead of building a full-canvas mask,
  and a laid box is always upright.

  **The other two were not taken, and the reasons stand.** Laying children into the parent's
  extent is a layout policy decision rather than a clip, and wants F287's measurements to answer
  to; a `--lint`-style check is still worth having, and curly's click gate is now exactly that --
  it reports a control laid outside its box as a note, which is true again now that such a control
  is clipped rather than drawn where no press can reach.

  `widget.fixed_of(w, h, child)` sizes; it does not clip. A `Stack` inside one lays its children
  at their natural extent, so a row of three 100-point tabs inside a 200-point `Fixed` puts the
  third at x=200..300 -- outside its parent's bounds. `paint` walks the tree and paints it; `at`
  walks the same tree and refuses to descend into a box the point is outside of, so it never
  reaches the third tab. The result is a control that is visible, looks enabled, and is dead.

  **`Scroll` has the same arrangement on purpose and it is the reason hit testing is right
  there**: a viewport's content really is laid out larger and shifted, and `at` rejecting the
  viewport first is exactly what makes a scrolled-out row unclickable (`widget_test.zm`,
  `a_row_scrolled_out_of_sight_cannot_be_clicked`). So the behaviour is not a bug in `at`. The
  question is whether `Fixed` meant to be in the same business.

  The curly side reports it as a note rather than a failure, because with invented preview data an
  overflow is as likely to be the placeholder's fault as the design's -- three tabs drawn into a
  strip the file sized `tab_width * pane_tabs` for two.

- **~~Four hand-rolled UTF-8 encoders in the library~~ -- there were five, and they are gone.
  Done 2026-11-14 as `lib/core/charset.zm`.** Found 2026-11-13 while fixing `window.Event.Char`,
  which needed a sixth.

  `toml.zm` and `yaml.zm` have `append_utf8(out, cp)`, `truetype.zm` has `codepoint_text(cp)`, and
  `lib/ui/desktop/window.zm` now has `text_of_codepoint(cp)`. All private, all the same arithmetic.

  **Corrected 2026-11-13.** This entry first said `truetype.zm`'s copy had no four-byte branch and
  that every emoji therefore came out as three wrong bytes. The missing branch was real and the
  consequence was not: its only two callers are name-table decoders, and `utf16be_text` refuses a
  surrogate before calling while `latin_text` passes a byte, so neither can produce a code point
  above U+FFFF. It was a trap with a general name on it rather than a live defect, and the branch
  has been written (`4a6f...`, same commit as the one below) so that the next caller is not the one
  who finds out.

  **The live defect was next to it, in `pdf.zm`**, and is fixed: a `/ToUnicode` destination is
  UTF-16BE, and it was written with `font.hex4`, which is four digits and truncates. U+1F600 went
  into the CMap as `<F600>`, a private-use character -- text that draws perfectly and *extracts* as
  something else, which is the one failure `/ToUnicode` exists to prevent. `font.utf16be_hex` now
  writes the surrogate pair, and `font.code_point_hex` gives the number for an error message. Three
  spellings, because a glyph id, a code point and a UTF-16BE destination are three questions.

  **There is no obvious home, which is why there are four.** The prelude has no code points in it
  on purpose: its unit is a one-character string (`chars`, `char_at`), and `bytes_to_string` is the
  only door between text and bytes. `font.codepoint_of` is the decode direction and lives in
  `lib/graphics`, which `lib/core` cannot depend on and which `lib/ui/desktop/window.zm` refuses to
  depend on by design -- its header says so, and the narrow seam is the point.

  So the question is whether the prelude should gain a code-point pair (`codepoint_of` and its
  inverse) and admit the `int` unit alongside the one-character-string one, or whether a
  `lib/core/` module should own text-encoding conversions the way `encoding.zm` owns base-N ones.
  The first is a language-surface decision; the second is a module nobody has needed twice until
  now. Either way `truetype.zm`'s copy should go.

  **Answered 2026-11-14: the second, as `lib/core/charset.zm`.** The prelude keeps its one unit --
  a one-character string -- and the `int` one lives in a module, beside `encoding.zm` and named
  apart from it on purpose (`encoding` is base-N over bytes that are not text; `charset` is text
  and the bytes that stand for it in a named set).

  **It was written as a charset library and not as what its callers needed**, which was the
  decision worth making deliberately: six modules had a piece of this between them and each was
  right for the one case in front of it. A library shaped by those callers would have inherited
  every one of their edges, so the module got the whole of what it claims -- both directions of
  UTF-8, UTF-16 and UTF-32 in both byte orders, ASCII, Latin-1 and WinAnsi, surrogate pairs, the
  byte order mark and a sniffer for it, the sets as an `Encoding` value with names and aliases,
  and a strict decoder beside a lossy one. Deliberately *not* there: the legacy multi-byte East
  Asian sets, which are megabyte mapping tables wanting generation rather than writing. Mac
  Roman is the one near-miss: `truetype` reads platform-1 name records as Latin-1, which they
  are not above 0x7F, and the honest fix is a generated table rather than 128 entries from
  memory -- noted in the code where it is read.

  **What the migration found, which is the argument for having done it:** five encoders, not
  four (`xml.zm` had a fifth spelling, `append_code_point`), three copies of the same two
  surrogate constants, two Latin-1 loops, `pdf.win_ansi`'s 32-entry CP1252 table, a lead-byte
  width table in both `terminal` and `io`, and a UTF-8 byte order mark in `csv`. **The count went
  up twice.** This entry said four encoders; the first pass found five; and `io` and `csv` were
  found only because the user asked whether they used the module -- a grep for `utf8`,
  `code_point`, `append_utf8` and `surrogate` matches none of `sequence_length`,
  `is_continuation`, `complete_prefix` or `byte_order_mark`. **The lesson is that a duplicate is
  found by what it does and not by what it is called**, and the next search of this kind should
  start from the arithmetic (`0xC0`, `192b`, `/ 64`, `% 64`) rather than from the vocabulary.

  `io` gave back more than it took: its `complete_prefix` -- how much of a chunk is whole
  characters, so a 4 KiB read ending inside a `ö` waits for the rest instead of failing -- is now
  `charset.utf8_complete_prefix`, which is the one function here that no single caller would have
  thought to ask a charset library for. `io.text` keeps the carry and now reports *why* a stream
  is not UTF-8 (the byte and the reason) by decoding the one failing chunk again through
  `charset`, which costs nothing on a stream that is fine.

  The ten callers are now `font`, `pdf`, `truetype`, `terminal`, `window`, `io`, `csv`, `toml`,
  `yaml` and `xml`; each kept the *policy* that was its own -- `truetype` reads a name table lossily
  because a broken name is not a broken font, `terminal` turns a 0-width lead byte into 1 so a
  reader makes progress, `pdf` adds "embed a face" to a refusal `charset` states generically.
  That split -- the set here, the advice at the call site -- is what lets a message stay true
  when the advice changes.

- **~~A scroll viewport makes every frame cost full price~~ -- found and fixed 2026-11-13**, while
  chasing why the design builder was slow. It was the largest single cost in the drawing stack and
  it was paid by every window that scrolls anything -- `curly gui` has two.

  `widget.paint` wraps a `Scroll`'s children in `scene.clipped` (`widget.zm`, the `Scroll(_)` arm
  of `collect`). The controlled pair, a hundred identical fills with and without a clip around
  them:

  | | whole surface | a fiftieth of it |
  |---|---|---|
  | plain | 23 ms | **1 ms** |
  | inside one `scene.clipped` | 270 ms | **249 ms** |

  **Twelve times the cost, and it stops `raster.draw_into_region` culling at all** -- a fiftieth
  of the surface costs 92% of the whole where unclipped it costs 4%. And on the builder's real
  scene, which holds 74 ops of which 5 are clipped groups:

  | | whole window | a 95x12 region |
  |---|---|---|
  | as it is | 2461 ms | 2602 ms |
  | the same ops, clips removed | **59 ms** | **2 ms** |

  Five clipped groups turn a 59 ms window into a 2.5-second one, and make damage tracking buy
  nothing. (Absolute numbers drifted between runs with machine load; every comparison above is
  from one run.)

  **FIXED, mostly.** The guess above was right and the code said so all along: `clip_mask` walked
  every row and every column of the canvas, whatever the clip covered and whatever region was
  being redrawn. It now runs over the intersection of the draw window and the path's own bounds
  -- outside the path the coverage is zero, and outside the window nothing is ever read, because
  the only two functions that touch pixels are bounded by the same four ints.

  Same binary, same session, before and after:

  | | before | after |
  |---|---|---|
  | a clip drawn into a fiftieth of the surface | 501 ms | **48 ms** |
  | a viewport-sized clip (300x400 of 1400x900) | 493 ms | **78 ms** |
  | a clip over the whole canvas | 538 ms | 505 ms |
  | no clip at all | 35 ms | 37 ms |
  | the design builder's whole frame | 2461 ms | **417 ms** |
  | the same, a 95x12 region | 2602 ms | **255 ms** |

  A clip that covers everything clips nothing and is unchanged, which is the right shape for the
  trade.

  **And then the rest of it, the same day:** an upright rectangle on whole pixels needs no mask at
  all, because `Target` already carries the four ints saying which pixels a pass may write and
  every clip `lib/ui` emits is `shape.rect_path(bounds)`. With that, a clipped scene costs what an
  unclipped one costs -- 25 ms against 26 -- and the numbers above become 1 ms for a fiftieth,
  14 ms for a viewport-sized clip, and 98 ms for the builder's whole frame against 2461.

  On the application this was all for, measured against the same floor before and after:

  | a full repaint at 1400x900 | before | after |
  |---|---|---|
  | an empty surface | 21 ms | 22 ms |
  | **`curly gui`'s window** | **572 ms** | **26 ms** |
  | the builder's window | 900 ms | 31 ms |
  | the builder with a design in it | 1180 ms | 45 ms |

  `curly gui` costs four milliseconds more than an empty surface now. It cost five hundred and
  fifty-one more this morning.

  **What is left.** The builder's frame is 417 ms and the same ops with the clips removed are
  60 ms, so a mask still costs several times what the drawing under it costs. Each one is an
  allocation of `width * height` floats -- the whole canvas, five times a frame here, even though
  only the viewport's own rows are filled -- plus a read per covered pixel. A bounded mask
  (origin, size, and a buffer of just that) would remove the allocation and shorten the reads;
  there are only two places that sample one. Whether the allocation or the sampling is the
  remaining cost is **not measured**, and that is the thing to settle first.

- **A scene costs the sum of its ops' areas, not the surface's, and a full repaint of a window-sized
  one is near a second.** Measured 2026-11-13 while building curly's design builder, whose clicks
  took seconds to show.

  At 1400x900 points, one pass of `raster.render_into` with `samples: 1`:

  | | |
  |---|---|
  | an empty scene | 21 ms |
  | one label | 19 ms |
  | curly's own `gui` window (77 ops) | 572 ms |
  | the builder's window (77 ops) | 900 ms |
  | the builder with a design drawn in it (128 ops) | 1180 ms |
  | the same, at `px_per_pt: 2.0` | 4444 ms |

  **The floor is nothing and the ops are everything**: clearing the surface is 21 ms, and the next
  77 ops cost 11 ms each. These are not small ops -- they are panel-sized fills, a list's rows, a
  text area -- so the reading is that cost follows *painted area summed over ops*, and overlapping
  full-width panels each pay a full pass over their own box.

  **`desktop.repaint`'s damage tracking is what makes any of these windows usable**, which was not
  obvious until these numbers: it clips the pass to what changed, so a caret blink is cheap and a
  frame that changes everything is not. That is also why the builder feels slow and `curly gui`
  does not -- selecting a node moves an outline, rewrites the inspector and restyles a list, which
  is close to the whole window.

  **Measured 2026-11-13, and it is neither the bounding box nor the ink: it is rows.** Each case
  below holds two of the three fixed and moves the third, at 1400x900 with `samples: 1`, over the
  11 ms floor:

  | | over the floor | ink | scanline rows spanned |
  |---|---|---|---|
  | 20 hairlines, 1 row tall | +7 ms | ~28k px | 20 |
  | 20 hairlines, 900 rows tall | +43 ms | ~18k px | 18,000 |
  | 20 diagonals, 900 rows tall | +52 ms | ~32k px | 18,000 |
  | 20 fills, a twentieth of the surface each | +12 ms | 1.26M px | 900 |
  | 1 fill over the whole surface | +5 ms | 1.26M px | 900 |
  | 20 fills over the whole surface | +116 ms | 25M px | 18,000 |

  The decisive pair is the first two: same op count, same length, same ink, **six times the cost**,
  and the only thing that differs is how many rows each op's outline spans. The rest fit one model
  -- roughly **2.4 us per (op x row), 3 ns per pixel of ink, and a small per-op constant** -- and
  the row term dominates everything a user interface draws, because a panel-sized fill spans
  hundreds of rows and a window has dozens of them.

  **So the lever is fewer (op x row) pairs, not fewer pixels.** Which raises the obvious question,
  and the obvious answer is already built and already used:

  | the same 20 full-surface fills | |
  |---|---|
  | drawn whole | 132 ms |
  | `scene.clipped` to a twentieth | **310 ms** |
  | `raster.draw_into_region`, a twentieth | **4 ms** |
  | `raster.draw_into_region`, a half | 47 ms |

  A regional draw scales with the region -- a twentieth of the rows for about a thirtieth of the
  time -- which is the row model confirmed a second way. **`scene.clipped` is a mask, not a
  scissor**: it does the whole job and then throws most of it away, so clipping to a twentieth
  costs more than twice not clipping at all. That is worth writing down because it is exactly what
  someone reaches for first.

  **And this corrects the paragraph that used to be here.** It said `desktop.repaint` clips only
  the final blit and that a window changing a caret pays for every tall op behind it. That is
  false: `repaint` already asks `raster.damage_between` what moved and redraws it with
  `draw_into_region`. The mechanism was assumed and not read.

  So the ~900 ms figures at the top are the cost of a *full* repaint, which is the first frame and
  any frame whose damage covers the window. **Measured for the design builder, which raised the
  question:**

  | what changes | damage | share of the window |
  |---|---|---|
  | the status line alone | 95x12 | 0% |
  | a selection (outline, and the inspector line derived from it) | 904x884 | 63% |
  | a whole selection step (those, and the status) | 1136x884 | 79% |

  **Damage tracking works and small changes really are cheap** -- a status line costs a box of
  twelve rows. What costs is that `damage_between` answers **one rectangle**, so a change in the
  canvas and a change in the inspector, at opposite ends of a window, are charged the box between
  them. The builder does exactly that on every click: it outlines a node on the left and writes
  what it is on the right.

  That is a general shape rather than a builder problem -- a detail view beside a list, a status
  bar under a canvas, any master-detail window updates two distant places at once. The way out is
  for the damage to be a small set of rectangles rather than their union, which means
  `damage_between` answering several and `draw_into_region` taking several. Whether the bookkeeping
  pays for itself at these sizes is the thing to measure before building it: two rectangles of
  12,000 pixels against one of a million is a large enough ratio to be worth a careful look.

  **Measured 2026-11-14, and the careful look was the point: the bookkeeping was never the
  question.** The cost of a region is not its pixels, it is the walk over the scene's ops, and a
  **1x1** damage region on a 901-op frame cost **10.8 ms**. Eight small rectangles cost 96 ms
  against 83 ms for redrawing the whole window -- so N separate `draw_into_region` calls were a
  *worse* answer than the union above about seven regions, and nobody would have found that out
  by reasoning about rectangles.

  So the floor came first (`d69f36c5`): a path carries its own bounds, `transform_rect` stops
  unioning rects to find the box of four points, and `fill_shape` stops inverting a matrix for an
  op it is about to skip. That took the per-op walk down by 3x and moved the crossover to about
  fourteen regions, which is where the split becomes worth having:

  | 901-op frame, 1400x900 | before | after |
  |---|---|---|
  | 1x1 region (the floor) | 10.8 ms | **3.4 ms** |
  | two small rectangles | 29.4 ms | **8.2 ms** |
  | eight small | 96.4 ms | **31.4 ms** |
  | their 1004-kpx union | 80.6 ms | **57.2 ms** |
  | the whole window | 82.8 ms | 79.8 ms |

  **Then built.** `raster.damage_regions(previous, current, o, most)` answers at most `most`
  rectangles and `raster.draw_into_regions` redraws them; `desktop.repaint` asks for four and
  returns `regions: [Painted]` where it used to return one `Option<Painted>`. Two details worth
  keeping:
    * **Overlapping regions are wasteful, not wrong.** Each pass clears its own region and then
      draws everything that touches it, so a pixel in two regions is painted twice with the same
      result. That makes the reducer an optimisation rather than a correctness requirement, which
      is the opposite of what it looks like from outside.
    * **The piece count is capped at 16 before the reducer runs, and the budget is 4 after.**
      Merging is quadratic per merge and runs inside a frame: sixteen pieces cost a few thousand
      rectangle comparisons, sixty-four would cost a quarter of a million. A frame with more
      separate changes than that has changed in a way where the union is the honest answer.

  `tests/lang/graphics_damage.zm` holds it to the same promise one region has: on two changes at
  opposite corners the split is **2 regions of 400 px against a union of 8064**, and inside them
  the surface is per-pixel identical to a full redraw while outside them it is per-pixel identical
  to the frame before.

  Also still unmeasured: whether the 4x at `px_per_pt: 2.0` is rows alone, since the row count
  doubles while the ink quadruples.

- **~~Every file format read UTF-8 and nothing else, and they disagreed about a byte order
  mark~~ -- surveyed and fixed 2026-11-14.** Asked which charset each format used, which turned
  out to have a worse answer underneath it than the question expected.

  **What the survey found, by measuring rather than reading.** Every parser took a `string`, so
  its charset was whoever produced that string -- `fs.read_text` or `io.text`, both UTF-8 -- and
  the two with byte doors (`json.parse`, `xml.events`) were UTF-8 too. A document with a mark at
  the front was answered **three different ways**:

  | | with a leading mark |
  |---|---|
  | `json`, `ndjson`, `toml` | refused: "unexpected character at position 0" |
  | `yaml` | **parsed as `{"﻿a":1}`** -- the mark became part of the key, silently |
  | `properties` | **parsed, and the key was then missing** -- `get_string(p, "a")` reported it absent |
  | `csv`, `xml` | correct, each dropping it by hand with its own spelling of the bytes |

  The two silent ones are the point: a refusal is a bad day and a wrong parse is a bug report
  from someone else, months later.

  **And `fs.read_text` answered `Ok` with a string whose bytes were not UTF-8** (570a2607),
  which `chars` *raises* on -- so a Latin-1 log, a Java `.properties` file (ISO-8859-1 **by
  specification**) or an Excel CSV came back as a value that failed somewhere else entirely. It
  validates now, in `src/utf8.h` beside the strict decoder, and `fs.read_text_in(path, set)` and
  `fs.lines_in` came with it, because refusing with no alternative removes a capability.

  **The shape, one convention across eight modules**: `parse` overloaded on `[byte]` and
  `([byte], Charset)`, a `default_charset()` per module, and `charset.without_mark` applied where
  a parser is handed a whole document -- written once instead of inline in two formats.

  | module | default | why |
  |---|---|---|
  | `json`, `ndjson` | UTF-8 | RFC 8259: "MUST be encoded using UTF-8" |
  | `toml` | UTF-8 | the spec says *must*; the door exists so a file that is not one can still be read |
  | `yaml` | UTF-8, **or what a mark says** | YAML 1.2 makes mark detection the format's own rule |
  | `csv` | UTF-8, **or what a mark says** | the format where it matters most: a spreadsheet writes marked UTF-16 |
  | `properties` | **UTF-8, not Latin-1** | see below |
  | `xml` | UTF-8, and the **declaration is checked** against the set in use |
  | `codec.text_decoder` | the media type's own `charset=`, else UTF-8 | and an unknown one is refused |

  **`properties` is a deliberate break from its specification and the reason is worth keeping.**
  `java.util.Properties.load(InputStream)` reads ISO-8859-1, so the faithful default is Latin-1.
  It is not Latin-1, because every `.properties` file in these repositories is UTF-8 and Latin-1
  would decode their bytes into *plausible mojibake* rather than failing. Of the two ways to be
  wrong, the one that says nothing is worse. A Java-written file reads through
  `parse(data, source, charset.Charset.Latin1)`.

  **`codec.text_decoder` is the one that was quietly costing something**: it is what an HTTP
  server decodes a request body with, and it ignored `charset=` entirely, so a client that said
  `text/csv; charset=iso-8859-2` had its bytes read as UTF-8 -- refused, or worse, read as
  different characters where they happened to be valid. A charset this build does not ship is now
  refused rather than read as UTF-8: guessing is how a body becomes mojibake in a database, and
  the client said what it meant.

  **`xml` checks rather than guesses.** It refused any declaration but UTF-8 before, with an
  honest reason ("guessing would misread the text"). Now a caller that knows the set says so --
  `xml.events(source, limits, charset.Charset.Latin1)` -- and a document whose declaration
  disagrees with the set it is being read in is an error, because one of the two is wrong and the
  reader cannot tell which.

  Held by `tests/lang/formats_charset.zm`: every format against a marked document, every bytes
  door against an ISO-8859-2 one, `csv` sniffing a marked UTF-16 file the way a spreadsheet writes
  it, and the declaration check both ways round.

- **`lib/ui` has no icons, and no concept of an image at all** -- ~~the design is decided and the
  first kind is built; four sources and the control field are not~~ **BUILT 2026-11-14, except the
  two that need something else: `Button.icon`, the drawn source, the glyph source, the desktop's
  theme (`icons` + `svg`), and `widget.Picture` -- an image is a `Widget` and has its own size, its
  own colours, its own `Fit` and its own accessibility role. What is left is a *decoded* icon
  (blocked on a JPEG decoder) and a layered one.**
  Asked 2026-11-13, after the design dialect and the builder were both built without anyone
  noticing the gap.

  **Where it stands as of 2026-11-14.** `widget.Drawing` is a path in a unit box, scaled into its
  laid bounds: it measures nothing, contributes no accessibility text, and carries one colour.
  That is the **path icon** below, the one that needed no new native and no new file format, and
  adding the variant broke eight exhaustive switches in `lib/ui` plus two in curly -- which is the
  cost of each further source, paid once.

  **What is left, and the first two are blocked on something else:**
    * ~~**A glyph from an icon font**~~ -- **built 2026-11-14, with the multi-font support it was
      blocked on.** `widget.Metrics` holds *faces* rather than two functions, so `metrics_of` is
      still the one-face door every existing caller uses and `metrics_of_faces` is the new one;
      `widget.Label.font` is an index into them, matching `scene.text_of` and
      `raster.Options.fonts`; and `controls.Style` names the faces by purpose (`text_font`,
      `icon_font`) so no control writes a literal index. A face the window was not given **falls
      back to face 0 for measurement** rather than refusing, because a window's shape must not
      depend on which fonts loaded -- the renderer reports the mismatch, as it already does for an
      image index.

      Measured: one button drawing its glyph in font 1 and its label in font 0, a label measuring
      30 wide in a face that says 10 per character and 90 in one that says 30, and the glyph still
      occupying an em square rather than its own advance, so an icon font with non-square glyphs
      cannot change a button's height.

      **It also broke the icon decision's accessibility rule, which a test caught the same hour.**
      A glyph icon *is* text, so `a11y` gathered it and the button announced itself as "A Done" --
      the private-use character read out in front of the word. A drawn icon had been silent only
      because `Drawing` has no text to gather. The button now *declares* its name (its words, or
      the icon's name when it has none) instead of letting one be gathered, which is what the rule
      said and what the drawn source had been getting by luck.
    * ~~**A picture icon** is blocked on decoders~~ -- **unblocked 2026-11-14**: `image.decode_jpeg`
      is a baseline decoder (`decode_png` was already there), so both formats a theme ships now
      arrive as pixels. The *source* is still unbuilt -- an `IconSource` holding a handle needs the
      images table to reach the control layer -- but nothing is waiting on a format any more. (An
      SVG is not in this row: `svg.icon` reads one as a *path*, which tints and scales, where a
      decoded picture does neither.)
    * ~~**`Button.icon`**~~ -- **built 2026-11-14.** `widget.Icon` is a source, a name and a side;
      `IconSource` is an enum of one (`Drawn(shape.Path)`) so that adding a blocked source later
      breaks every switch that must handle it. `controls.Button.icon` is an `Option<widget.Icon>`,
      `Style.icon_gap` is the space beside the label, and the icon is an **em square at
      `text_size`** -- so one unit-box drawing serves a 12-point button and a 24-point one, which
      is the whole reason an icon has no size of its own.

      **The accessibility rule fell out of two that already existed** rather than needing a third:
      `a11y` prefers a declared label over the text it can gather, and a `Drawing` has no text to
      gather. So `button_widget` declares the icon's name only when the button has no words, and a
      labelled button's icon is silent without anything being told to be.

      Measured, 200-point box, `text_size` 12: leading icon at x=76.6 and label at 94.6, a gap of
      exactly `icon_gap`; the pair centred together rather than each alone; icon-only at 94.0 with
      one child and no gap. Five tests in `controls_test.zm`, one mutation-checked (making the
      naming rule return nothing fails exactly one of them).

      **One thing it broke, which is the lesson**: `as_button(c: CheckBox)` was a field-by-field
      `Button { .. }` literal and stopped compiling. It is `with button_of(..) { .. }` now -- a
      literal names every field and breaks on every addition, while `with` over the constructor
      says only what differs.
    * **Themed and layered sources**, which both want the ones above first.

  `widget.Widget` has nine variants and the only one that draws is `Text`. `controls.Button` is
  `{name, label, disabled, held}` and the label is a `string`. The words "icon" and "image" appear
  **nowhere** in `lib/ui`.

  **Everything that currently looks like an icon is a character.** The tree's disclosure marks are
  `Style.collapsed_mark` and `expanded_mark`, which curly sets to `">"` and `"v"`; the check box's
  tick is `widget.label_of(mark(c.checked), ...)`. F283 is the scar from exactly this: the default
  marks were triangles, the vendored Caladea has no U+25B8, and the first frame *died* on the
  missing glyph until `font.glyphs_of` learned to substitute `.notdef`. A toolkit whose only
  drawing primitive is the font is one bad glyph away from a blank control.

  **The capability is a layer down**, which is the same shape F286 found for rounded corners.
  `scene.image(handle, into)`, the `image` module and `raster` can all draw a picture; `widget`
  has no way to place one.

  **DECIDED 2026-11-14. An image is content; an icon is part of a control.** Not a naming
  preference -- four things fall out differently, and they are why an icon cannot simply be an
  image placed beside a label:

  | | image | icon |
  |---|---|---|
  | what it is | a `Widget` you place | a *field* on a control: `Button.icon`, and on a label |
  | size | intrinsic, from the file | **none of its own**, derived from the control's text metrics |
  | colour | its own | monochrome, tinted by the control's state |
  | accessibility | content, needs a description | decoration: silent when the control has a label, and *becomes* the control's name when it has none |

  The field framing also settles the question this entry used to end on. An icon-and-label button
  needed either an icon field on `Button` or a way to put an arbitrary widget in a control's label
  slot; it is the first, so a design file can write one without the dialect reaching inside a
  control.

  `Icon` is a source plus what a control needs to use it -- a **name**, a **side** (a search glass
  leads, a clear `x` trails), and **size variants**, because detail that reads at 32pt turns to
  mud at 16. That last one is F286's finding again in another guise.

  The sources, with what each costs:

  | | |
  |---|---|
  | **a drawn path** | no new native code: `shape` has the builder and `transform_path`, `scene.fill` draws it. Tints and scales free. **First instalment.** |
  | **a glyph** | from the *text* font this already works -- the tree's marks are exactly this. From an **icon font** it is blocked: `widget.zm` passes font index `0` to `scene.text_of`, so a `Label` cannot name a second face. Multi-font support is its own change. |
  | **the desktop's theme** | ~~`"document-save"` from the freedesktop icon theme~~ -- **BUILT 2026-11-14**, both halves. `svg.parse`/`svg.icon` read the file (the `viewBox`, the basic shapes, groups and transforms, inherited presentation, strokes turned into areas) and `lib/ui/icons.zm` does the lookup (the search path, `index.theme` via the new `ini` module, the size-matching rule, the inheritance chain, `hicolor`, and the unthemed fallback). `icons.icon_path(theme, "document-save-symbolic", 16)` is a `shape.Path` in a unit box. Measured on Adwaita's 585 symbolic icons: all 585 found by name, 495 read exactly, 578 dropping the faint layer. |
  | **a decoded image** | `image.decode_png` and, since 2026-11-14, `image.decode_jpeg` (since 2026-12 progressive and CMYK too; arithmetic and 12-bit are refused by name). An SVG belongs in the row above rather than here, because it arrives as a path. Does not tint, so its state variants need separate artwork -- the type must allow that without making it the shape everything else pays for. |
  | **layered** | a base with a badge. Cheap once the others exist, and much easier designed in than retrofitted. |

  The two routes below were the question before that decision, and the measurements stand:

    * **A raster icon** -- a `Picture` widget carrying a handle. `scene.image` takes an `int` into
      a registry, so `raster.Options` would need an `images:` array beside its `fonts:` one. Every
      icon then needs loading, needs a copy per display scale or it blurs, and **cannot tint**: a
      disabled control and a pressed one would need their own files.
    * **A path icon** -- a widget carrying a `shape.Path` and a colour. This needs **no new native
      code and no registry at all**: `shape` already has `path_builder`, `move_to`/`line_to`/
      `quad_to`/`cubic_to`, and `transform_path` to scale a unit-box outline into whatever box the
      layout gives it, and `scene.fill` already draws one. It scales with the display for free and
      tints with `style.ink` for free, which is what makes a disabled icon and two looks-and-feels
      cost nothing.

  The path route is the one to argue against rather than for. Its real cost is that an icon has to
  *be* a path: no `.png` dropped in a folder, and importing an SVG means a parser (`shape` has the
  segment vocabulary, so it is a reader for one `d` attribute rather than a graphics stack).

  **That parser was written on 2026-11-14 and the cost turned out to be the estimate**, and the
  document around it followed the same day (`svg.parse`, `svg.Drawing`, `svg.filled_path`,
  `svg.icon`), together with the colour vocabulary it needed in `paint` (`paint.parse`,
  `paint.named` and the 148 names CSS and SVG share):
  `lib/graphics/svg.zm`, every path command absolute and relative, implicit repetition, the number
  grammar as files actually write it (`10-5` is two numbers, `20.5.5` is two more, `1e-1` is one),
  arc flags with no separator, and **arcs lowered to cubics** because neither `shape` nor PDF has
  an arc primitive -- `ellipse_path` makes the same choice with the same constant. Plus
  `svg.icon_path(d, view)`, which scales a 24-unit drawing into the unit box `Drawn` wants, keeping
  aspect and centring the short axis, because an icon squashed to fill its square is a wrong icon
  rather than a differently-sized one.

  The three arc cases the specification says to *fix* rather than refuse are all in, because real
  files contain all three: a radius too small to span the endpoints is **scaled up** (F.6.6), a
  zero radius is a straight line, and coincident endpoints draw nothing. Measured on Material's
  own `check` icon, written without a single separator between its commands.

  **A second question follows either way, and the dialect cannot dodge it.** `button_of(name,
  label)` takes a string, so an icon-and-label button needs either an optional icon on `Button` or
  a way to put an arbitrary widget in the label slot. The second is the general answer and the one
  a design file would also want, since a design file can already name any widget but cannot reach
  inside a control.

  Until this is settled, `*_ui.zm` files can describe any layout and no imagery, and a builder's
  palette has nothing pictorial in it.

- **The widget set has nine controls, and a desktop application needs about thirty** -- *research
  done 2026-11-16; **SplitPane and Table built the same day** (F288, F289), then **the three
  empty roles filled** -- radio group, slider, link (F290). 60 unit tests and 20 mutations across
  the five, 5 new roles, and a UI gallery that shows all of them. Everything else below is not
  started.*
  Asked for "more controls, split pane, table, etc.", and the two reference points chosen were
  **Swing's standard component set** and **[JIDE Software](https://www.jidesoft.com/products/)**,
  whose fifteen products exist precisely because Swing's floor was not enough for the applications
  people actually ship. Reading what a commercial suite sells on top of a mature toolkit is a
  cheaper way to find the gaps than waiting for `curly gui` to hit each one.

  **What exists** (`lib/ui/controls.zm`, 3,079 lines): Button and icon button, CheckBox, Entry with
  its text-area and password forms, List, Tabs, Tree, ScrollBar, Menu and ComboBox -- nine, plus
  the `widget` primitives they are built from (Label, Icon, Border, Surface, Stack, Fixed,
  Expanded, Viewport, Layer) and the `dialog_layer`/`dialog_keys` pair that is a tenth in all but
  name.

  **Three roles were declared with no control behind them**, which was the sharpest single
  finding and a gap nothing would have reported -- ~~and all three are still open after
  F288/F289~~ **all three built 2026-11-16 (F290)**: `widget.Role` had `RadioButton`, `Slider` and
  `Link`,
  `a11y.role_word` spells all three for a reader and `atspi.zm` maps all three to a platform
  number. The vocabulary is complete and the controls were never written, so every layer below the
  widget set is already waiting for them. That is a half-day each, not a design pass.

  | missing | Swing | JIDE | where the cost is |
  | --- | --- | --- | --- |
  | ~~SplitPane~~ **DONE** | `JSplitPane` | `TableSplitPane`, DocumentPane's split view | a divider that drags, and the first control that *owns* a layout rather than filling one. See [F288](../reviews/tasks/f288-f289.md) |
  | ~~Table~~ **DONE** | `JTable` | the whole *Grids* product | header, columns, column widths. Sorting, filtering, cell selection and editing deferred, as JIDE layers them. See [F289](../reviews/tasks/f288-f289.md) |
  | ~~RadioButton + group~~ **DONE** | `JRadioButton`, `ButtonGroup` | -- | the *group* is the control: a lone radio is one a user cannot undo. Column only; a row of options needs every option the same width |
  | ~~Slider~~ **DONE** | `JSlider` | `RangeSlider` | range, step and snap belong to the control. A press takes the value under it where a scroll bar pages. `RangeSlider` (two thumbs) not done |
  | ~~Link~~ **DONE** | -- | -- | underline is the signal, not colour -- a hue-only link is one a colour-blind reader cannot find. No `Style.link` field yet |
  | ProgressBar | `JProgressBar` | inside `StatusBar` | new role; determinate and indeterminate are different controls wearing one name |
  | Spinner | `JSpinner` | -- | new role; it is an `Entry` with two buttons and a value model |
  | ToggleButton | `JToggleButton` | -- | `Button` plus `State.checked` |
  | Separator, ToolBar, StatusBar | `JSeparator`, `JToolBar` | `StatusBar` | mostly layout over `Role.Group` |
  | CollapsiblePane | -- | `CollapsiblePane(s)`, the Task Pane | `State.expanded` exists; the animation does not and need not |
  | DatePicker | -- | `DateComboBox`, `DateChooserPanel` | a calendar is a `Table` of a particular shape -- do it after Table, not before |
  | ColorPicker | `JColorChooser` | `ColorComboBox`, `ColorChooserPanel` | `paint` already has the colour vocabulary |
  | BreadcrumbBar | -- | `BreadcrumbBar` | |
  | PropertyGrid | -- | `PropertyGrid` | a two-column Table with an editor per row |
  | TreeTable / HierarchicalTable | -- | `TreeTable`, `HierarchicalTable` | `Tree` and `Table` already share the row model; this is the join |
  | Sorting, filtering, quick-filter fields | `RowSorter` | `SortableTable`, `FilterableTableModel`, `QuickTableFilterField` | JIDE layers these *over* the table; so should we |
  | Docking, DocumentPane | `JDesktopPane` | Docking Framework, `DocumentPane` | the largest item here and the one most clearly its own design pass |
  | Wizard, option dialog | `JOptionPane` | JIDE Dialogs | `Role.Dialog` and `dialog_layer` exist; this is content, not machinery |

  **Charts are the part with no floor at all.** JIDE sells four products in this area -- Charts,
  Gantt Chart, Pivot Grid and Dashboard -- and Swing ships none of them, which is the clearest
  statement in the whole catalogue that charting is where a widget set stops and an application
  starts. `grep -rn chart lib/` finds one hit and it is the colour `chartreuse`. **But the drawing
  half is already built**: `lib/graphics` has the 2D model, `shape` has the segment vocabulary,
  `scene` composes, `paint` has colour and `font`/`truetype` measure text, so a chart is not a
  rendering problem here. It is three things we do not have -- a **scale** (data range to pixels,
  linear first, then log and category), an **axis** (ticks at round numbers, which is its own small
  algorithm, plus labels that do not collide), and a **plot** per kind (line, bar, scatter, pie).
  Those belong in `lib/graphics` beside `layout.zm`, *not* in `lib/ui`: a chart must render to PDF
  as readily as to a window, and the moment it is a control it cannot. `lib/ui` then gets a thin
  `Chart` control that is a `Drawn` over whatever `lib/graphics` produced, which is the same
  division `Icon` already uses. The Gantt chart and the pivot grid are Table problems wearing a
  chart's clothes and should wait for Table rather than for the scales.

  **What a control costs here, measured from the last nine.** The shape is fixed -- `x_of(...)` to
  build, `x_widget(x, style)` to lay out and declare to the accessibility tree, and
  `x_input(x, input, bounds) -> XStep` returning a new state and what happened, because
  [a control cannot act, only answer](../design/journal/part-01.md). A new role is **four** edits --
  `widget.Role`, `a11y.role_word`, `atspi.code_of` and `src/native_a11y.c`'s number-to-`ATK_ROLE_*`
  table, the last two being a pair that has to move together -- and nothing else. (This said three
  until F288 counted them.) Then unit tests,
  mutations, `make corelib-reference` **committed** before `make check`, and -- the part that is
  not optional -- **a `curly gui` screen that actually uses it**: the two defects fixed on
  2026-11-16 were both invisible to every test and visible in the first minute of using the app.
