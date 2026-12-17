# Ziman code style and colouring architecture — 2026-12-17

Two deliverables in one report: **how Ziman code should be formatted**, verified against the
formatter rather than imagined, and **a strategy for colouring it** across the three layers that
now exist. This is a read-only investigation; the only file written is this one.

Every statement is tagged **[V]** (verified: I ran it, or read the cited `file:line`) or **[O]**
(opinion). Three things stay distinguishable throughout: what the formatter **does**, what I
**recommend** where it is silent, and what I think should **change** — the last lives in *Findings*
and never in Part 1 or Part 2 as though it were the style.

## Provenance

| | |
|---|---|
| Commit | `0d7fd839` on `main`; ziman tree clean apart from this report [V] |
| `make fmt-check` | **exit 0** [V] — both `--fmt --check` and `--fmt --canonical --check` over **409** `.zm` files / 112,003 lines |
| `make test` | **exit 0** [V] — **1,607 passed, 0 failed, 1 skipped** (`ibus_composition`, needs a composing engine) |
| Oracle | `./ziman --fmt` — `src/format.c`, **786 lines** [V] |
| Language server | `src/lsp.c`, **2,128 lines** [V] |
| Second corpus | `health-record-backend-ziman`, **343 files / 59,786 lines**: `--fmt --check` exit 0, `--fmt --canonical --check` exit 0 [V] |

`fmt-check` is clean, so the oracle and the committed tree agree and the rest of this report is
trustworthy.

**The gated file list, read from the makefile rather than from prose** (`make/ziman.mk:70-72`) [V]:
`lib`, `gallery`, `docs/lib/examples`, `docs/reviews/benchmark/reference`,
`tests/integration/{pg,mysql,tls,shutdown,keepalive}` and `tests/bench` — **and both passes run over
all of it**, plain `--fmt --check` on line 71 and `--fmt --canonical --check` on line 72. The
`--canonical` half being gated is the fact that decides §11 below: this repository does not merely
*allow* K&R braces, it requires them. `fmt-check-backend` is a separate target and is **not** in
`check-fast` (`Makefile:108`) [V]; I ran it by hand, with the result in the table above.

**One thing I disturbed and restored.** Importing `tools/check_grammar.py` as a module (§Layer 1)
wrote `tools/__pycache__/check_grammar.cpython-314.pyc`; I deleted it, and `git status` in the
ziman repo is clean again but for this file [V]. The tracked
`tools/__pycache__/check_not_yet.cpython-314.pyc` is untouched [V]. `git status` in
`health-record` shows **15 pre-existing modifications under `health-record-frontend-ziman/`**,
mtime `2026-12-16 17:06`, nine hours before this session began; I did not write in that repository
at all and left them alone [V].

## Executive summary

1. The formatter is clean on both corpora and every rule in Part 1 is a run, not a guess [V].
2. Its governing rule: **it never joins lines.** Plain `--fmt` only *adds* breaks; `--canonical`
   removes exactly two kinds; `use`-sorting is the only thing that reorders [V].
3. The rule that surprises everyone: a call, parameter list, struct literal or **map** literal
   broken between items *at all* is completed to one-per-line with the bracket on its own line —
   even at `--width=0` [V]. An **array** or **set** literal instead fills greedily [V].
4. A long `&&` chain, a long type, a long `use` and a long string get **no break at all**; 52 code
   lines under `lib/` and `gallery/` are over 120 columns for exactly those reasons [V].
5. Layer 1 has **35 scopes** (not 38), and the defect the last report found — the two generated
   rules matching nothing — is **fixed** [V]. The gate that missed it is still blind: I
   reintroduced the exact regression and `check_grammar.py` returned 0 [V].
6. Layer 3 exists: five token types, five modifiers including the non-standard `mutable` [V].
7. `documentHighlight` **really resolves bindings**, shadowing included, so a token layer is
   largely a re-export of machinery that already exists [V].
8. The shadowing defect the last report raised is **fixed on both features** [V]; its second half —
   a field label and `p.x` emitted as `variable readonly` — is **not** [V].
9. Still open: `--api` drops the doc comment of 46 declarations that carry an attribute, where the
   manual generator keeps it [V]; a generic call to a *user* function gets no scope at all [V].
10. The 16 MB output cap's stated ratio is stale twice over: the named file is gone and the real
    multiple is **31x**, not 180x [V].

---

# Part 1 — the formatting reference

Read front to back this is enough to format Ziman by hand the way `--fmt` would. Each section
cites the run that established it; the runs are reproduced in the appendix.

## 0. The one rule that governs everything else: the formatter never joins lines

Establish this first, because it decides most of Part 1. `src/format.c` is **a text formatter, not
a tree printer**: it scans the source into items (words, numbers, strings, punctuation, comments)
with the whitespace between them and re-emits them (`src/format.c:31-127`) [V]. The parser drops
comments and layout, so printing an AST back would delete every comment — the reason for the design
is recorded in the R17 journal entry [V].

The consequence a hand-formatter must internalise: **where you broke a line is where it stays.**
Three mechanisms qualify that, and only three.

- **Adding breaks.** `wrap_once` breaks a line over the width after a comma; `normalize_vertical`
  completes a list that is already broken. Both only ever set an item's "newline before" flag
  (`src/format.c:416-536`) [V].
- **Removing breaks.** Only `--canonical`, only before a line-leading `{` and before an `else`
  that follows the `}` closing its `if` (`src/format.c:672-690`) [V].
- **Reordering whole lines.** `sort_use_runs`, and nothing else (`src/format.c:570-640`) [V].

A four-term `+` chain written over five lines stays five lines (E02) [V]; a three-argument call
written over two lines does not become one (E03) [V].

## 1. Indentation

**Four spaces per open bracket.** A bracket opened on the same line as another adds no extra
level, and a line whose first item closes a bracket is indented at its *opener's* level
(`src/format.c:320-330`) [V].

E01, input flush left against output:

```
fn main() {                 fn main() {
val a = 1                       val a = 1
if a > 0 {                      if a > 0 {
val b = 2                           val b = 2
while b > 0 {        →                  while b > 0 {
print(b)                                    print(b)
}                                       }
}                               }
for i in 0..3 {                 for i in 0..3 {
print(i)                            print(i)
}                               }
}                           }
```

**What also increases it: a continuation line.** A line whose last code token is a binary operator,
`->`, or a `\` string-continuation indents the next line **one level, once** — every line of a run
takes the same one level, because the level is recomputed from the bracket stack each time rather
than accumulated (`src/format.c:331-345`) [V]. E02:

```
    val total = 1 +                 val total = 1 +
2 +                                     2 +
3 +                        →            3 +
4 +                                     4 +
5                                       5
```

**What does not increase it:** a `switch` arm's body on the same line as its pattern; an `if`
condition; a `use` line; an attribute (E01, E18, E13) [V].

**Recommendation where the formatter is silent** [O]: the formatter does not insist that a function
body go on its own lines. `fn sum(nums: variadic int) -> int { var t = 0` followed by further
statements and a closing `} ` on the last one is accepted verbatim (E24) [V]. Keep single-line
bodies to a single statement; the moment a body has two, break the brace.

## 2. Line length and wrapping

**The target is 120 columns, `--width=N` changes it, `0` never wraps** (`./ziman --help`) [V].
**Comments are not counted**: a 99-column statement with an 85-column trailing comment is left at
185 columns (E09) [V]. Width is counted in *characters*, not bytes — `char_count` skips UTF-8
continuation bytes (`src/format.c:402-406`) [V].

### Where a long line breaks

The wrapper looks only for **a comma**, and only one whose bracket group is at the **shallowest**
depth available on that line, skipping any comma that is inside a generic list (tracked as an
unmatched `<`, which also covers a comparison), inside a `fn(A, B) -> R` type, or on a line that
starts with `#` (`src/format.c:436-444`) [V]. It then picks, greedily, the last such comma that
leaves the first part within the width.

Verified non-breaks, all left long:

| Construct | Example run | Result |
|---|---|---|
| `&&`/`\|\|` condition, 131 cols | E08 | unchanged [V] |
| A long type `Result<Option<Map<string, [int]>>, string>` | E08 | unchanged [V] |
| `fn(int, int, …) -> int` parameter type, 131 cols at `--width=60` | E28 | unchanged [V] |
| `use a/b/c/…`, 148 cols | E34 | unchanged [V] |
| A long string literal | corpus | unchanged [V] |
| An attribute line | E10 | never a candidate [V] |

Measured over `lib/**` and `gallery/**` (220 files, 101,685 lines — not the whole gated set):
**182 lines exceed 120 columns**, of which 124 are comment lines, 6 are code plus a trailing
comment, and **52 are code alone** — every one I sampled a long string literal or a long boolean
chain [V]. The longest line in that corpus is 229 columns [V].

### The two shapes, and which bracket decides

This is the part a hand-formatter gets wrong. When the chosen comma's bracket is **"vertical"**,
the entire list is laid out one item per line with the brackets on lines of their own; otherwise
the line is **filled** greedily.

A bracket is vertical when it is a `(` immediately after a plain name (a call or a declaration's
parameter list), a `(` immediately after `>` with no space (a generic call), or a `{` that
`is_literal_brace` judges a struct/map literal — meaning its first entry is not a keyword and there
is a `:` at the group's own level before any `,` (`src/format.c:252-279`, `336-342`) [V].

E07 at `--width=120`, a 137-column signature:

```
fn compute(
    alpha: int,
    beta: int,
    ...
    iota: int
) -> int { return alpha }
```

E19 at `--width=120`, a 143-column array literal — the *other* shape:

```
    val xs = ["alpha", "bravo", "charlie", "delta", "echo", "foxtrot", "golf", "hotel", "india", "juliett", "kilo",
        "lima", "mike", "november"]
```

**A set literal fills and a map literal goes vertical**, from the same file (E30) [V]:

```
    val s = Set<string> { "alpha", ..., "juliett",
        "kilo", "lima" }
    val m = Map<string, int> {
        "a": 1,
        "b": 2,
        "c": 3
    }
```

The mechanism is the colon, not the homogeneity: `is_literal_brace` finds no `:` in a set [V].

**No trailing comma is ever emitted** — one before a close is a syntax error in Ziman, and the
vertical shape respects that (E03, E07) [V].

### The rule that catches everyone: a half-broken list is completed

`normalize_vertical` runs **before** any width test and **regardless of width**. If a vertical
bracket's list has a line break at any item boundary (or before the closing bracket), every
remaining boundary gets one (`src/format.c:487-517`) [V].

E03, a perfectly short call:

```
    val x = f(1,                    val x = f(
        2, 3)              →            1,
                                        2,
                                        3
                                    )
```

and the same at `--width=0` [V]. Two exceptions, both verified:

- **A break only inside a nested bracket does not count.** `map<int, int>(xs, fn(n: int) -> int {`
  … `})` is untouched (E05) [V]. This is what makes the restricted `*_ui.zm` dialect possible —
  `widget.column_of(gap, [` opens its break inside the `[`, so the call stays as written
  (`gallery/ui/desktop/gallery_ui.zm:46-51`) [V].
- **A list holding a comment is left exactly as written** (E06) [V].

### What `--width=N` does not change

It does not change indentation, spacing, `use` order, comment alignment, blank-line collapsing,
`normalize_vertical`, or any limit [V].

### Recommendations where the formatter is silent

[O] Prefer to pre-break a long argument list yourself rather than let the wrapper find a comma: the
wrapper's shallowest-comma rule produces poor shapes when a long expression's only commas sit in a
nested call. E24 produced

```
    print(helper() + limit + len(greeting) + describe(name: "x") + sum(
        1,
        2
    ) + q.x + len(m) + len(s) + len(e) + len(blk) + len(long))
```

which is formatter-correct and unreadable [V]. Split the expression into `val`s instead.
[O] For a long boolean condition, which has no legal break at all, bind the clauses to named
`val`s — the formatter will never help you here and the corpus shows the maintainers doing exactly
this everywhere except `lib/core/url.zm:127` and `lib/core/otp.zm:144` [V].

## 3. Declarations

All from E24 and E17 [V], shown as output:

```
pub val limit = 0xFFFF_FFFF
pub native fn read_text(path: string) -> Result<string, string>
internal fn helper() -> int { return 1 }
pub fn describe(name: string, nickname: Option<string>, priority: Option<int> = 3) -> string { … }
pub fn sum(nums: variadic int) -> int { … }
fn pair<A, B>(a: A, b: B) -> bool { return true }
fn eq<T: Eq + Hash>(a: T, b: T) -> bool { return a == b }
struct Point {
    x: int
    y: int
}
enum Shape { Circle(float) Square(float) Empty }
```

- `pub` / `internal` / `native` / `builtin` / `variadic` are ordinary words to the formatter and
  take one space (`src/format.c:138-139`) [V].
- `:` takes no space before and one after; `->` one space either side [V].
- A generic parameter list keeps the source's spacing around `<`/`>` (see §10) [V].
- **Struct fields are newline-separated, not comma-separated**, and the formatter neither adds nor
  removes the newlines: `struct Point { x: int  y: int }` on one line becomes
  `struct Point { x: int y: int }` — the double space collapses, the line does not split (E04) [V].
  Same for a one-line `enum` [V].
- **A hex literal's spelling survives**: `0xFFFF_FFFF` is re-printed, never decimalised
  (`src/format.c:84-91`) [V].

**Hazard, verified.** An optional parameter's default must be written `Option<int> = 3` *with
spaces*. `Option<int>=3` lexes `>=` as one token in the real lexer too, so it is already a syntax
error — but `--fmt` happily reformats the broken file to `Option<int >= 3`, which reads as a
comparison (E25) [V]. See Finding 5.

## 4. Statements and expressions

E18, output [V]:

```
fn area(s: Shape) -> float {
    switch s {
        Circle(r) { return 3.14 * r * r }
        Square(w) { return w * w }
        Empty { return 0.0 }
    }
}
fn main() {
    val o: Option<int> = Option<int>.Some(4)
    if Some(x) = o { print(x) } else { print(0) }
    val label = if 1 > 0 { "pos" } else { "neg" }
    defer print("bye")
    spawn worker(1)
    val add = fn(x: int) -> int { return x + 1 }
}
```

- A `switch` arm is one bracket level in from `switch`; a one-line arm body stays one line [V].
- A `switch` arm's `{` is **not** a literal brace, because its first item is a keyword or has no
  top-level `:` (`src/format.c:252-258`) [V] — so arms never go vertical.
- `if Some(x) = o` is sugar the parser rewrites, so `--fmt` keeps what you wrote (E18) [V].
- `defer`, `spawn`, `try` and lambdas take no special layout [V]. A lambda's `fn` is followed
  directly by `(` with no space (`src/format.c:189`) [V].
- There are **no methods in Ziman — free functions only** (`docs/syntax/functions-and-types.md:158`)
  [V], so there is no method-chain layout question and this report invents none.

## 5. Literals and collections

```
val p = Point { x: 1, y: 2 }        val q = with p { x: 9 }
val m = Map<string, int> { "a": 1 } val s = Set<int> { 1, 2 }
val e: [int] = []                   val arr = [Row { dept: "a", age: 1 }]
```

All from E24/E17 [V]. `with` is a **prefix** form and takes one space on both sides [V]. Braces of
a literal or a one-line block are spaced inside (`{ x: 1 }`), `{}` empty collapses, `[]` likewise
(E33) [V]. A **text block** is kept byte for byte including its own indentation (`src/format.c:48-62`)
[V]. A `\`-continued string literal indents its continuation one level (E24) [V].

For long literal lists, see §2: array and set fill, map and struct go vertical [V].

## 6. `use` lines

A **run** of consecutive `use` lines — no blank line, no comment line between — is sorted by the
line's own text, with the tokens joined by single spaces as the key, by a stable insertion sort
(`src/format.c:570-640`) [V]. E11, input → output:

```
use uuid.Uuid            use db
use http                 use fs
use fs                   use http
use http.Request    →    use http.Request
use time as t            use http.Response
use db                   use time as t
use http.Response        use uuid.Uuid
```

Because the key is token-joined, the module path sorts before anything appended to it: `use http`
precedes `use http.Request`, and `use time as t` precedes `use timer` would it exist [V]. Path
imports interleave on the same rule — `use a/b`, `use a/b/c`, `use ab` in that order — and dotted
aliases sort by the path, not the alias: `use entity/patient as entity.patient` before
`use model/patient as model.patient` (E12) [V].

**A blank line or a comment line starts a new run**, and runs are sorted independently (E11) [V].
Ziman's import order has no meaning, so this is safe (journal F11) [V].

[O] **Recommendation:** keep all imports in one run. Splitting them with a comment buys a heading
and costs the guarantee that the whole list is alphabetised. `lib/` does this; the one file at HEAD
that needed a module comment below its imports was the subject of the HEAD commit itself [V].

## 7. Attributes

`#[...]` sits on the line above its declaration and `#![...]` above the first declaration in the
file. The formatter **re-indents both to the enclosing bracket level and does not move either**
(E13) [V]:

```
// What this struct is for.          // What this struct is for.
   #[derive(Json)]                   #[derive(Json)]
  pub struct Thing {           →     pub struct Thing {
    #[json(name: "theId")]               #[json(name: "theId")]
   id: int                               id: int
```

`# [derive(Json)]` is tightened to `#[derive(Json)]` (E32) [V]; `#` and `!` take nothing after them
(`src/format.c:180`) [V]. An attribute line is never a wrap candidate (`src/format.c:444`) [V].

**The hazard the prompt names is real and still live, and it is in the opposite direction from the
obvious guess.** The convention `lib/` follows is *doc comment, then attribute, then declaration* —
46 declarations in 11 files are written that way [V]. `tools/gen_lib_manual.py:283-290` deliberately
carries the pending comment across a `#[` line, so `docs/lib/math.md:131-137` has `min`'s
description [V]. `src/main.c:413-429` does not: it walks up from `decl_line - 1` over *contiguous
comment lines*, and an attribute line is not one, so the walk stops at once. `./ziman --api math`
prints `fn min<T: Ord>(values: variadic T) -> T` with no description at all, while `sqrt` two lines
later — same file, no attribute — gets its comment [V]. A two-function file reproduces it exactly
(E14): the comment **below** the attribute is the one `--api` prints [V]. The formatter is not
involved either way; this is Finding 1.

## 8. Comments

Line comments only; there are no block comments in v0 [V]. **The formatter never reflows a
comment**: a 150-column own-line comment is left at 150 columns (E15) [V].

**Trailing comments on consecutive code lines are aligned to one column**, two spaces past the
longest code line of the run (`src/format.c:519-566`) [V]. E15:

```
    val a = 1 // one                  val a = 1             // one
    val bbbbbbbbbbbb = 2        // two  →  val bbbbbbbbbbbb = 2  // two
    val c = 3   // three              val c = 3             // three
```

A run is broken by a blank line **and by an own-line comment** (E16) [V]:

```
    val a = 1  // t1
    // own line
    val bbbbbbbbbb = 2  // t2
```

— two runs of one, each at the two-space minimum [V]. A comment above a declaration is left where
it is and keeps its own indentation level [V].

[O] **Recommendation:** do not hand-align trailing comments. The formatter owns that column, and
`AGENTS.md`'s "do not hand-align anything" is the house rule [V]. Where you want a wider gap than
two spaces for a *single* line, you cannot have one — the gap is derived from the run.

## 9. Blank lines

From E16, output [V]:

- **At most one blank line in a row**; three collapse to one.
- **None just inside a block**: a blank after `{` or before `}` is removed.
- A blank line before a closing bracket is suppressed (`src/format.c:313-316`) [V].
- Otherwise blank lines are **preserved**, and none is ever inserted [V]. The formatter will not
  put a blank line between two adjacent `fn` declarations.

[O] **Recommendation:** one blank line between top-level declarations, none inside a short function.
`lib/` reads that way uniformly and the formatter will not fight you either direction.

## 10. Operators and spacing

E17, input → output [V]:

```
val a=1+2*3-4/5%6              val a = 1 + 2 * 3 - 4 / 5 % 6
val b= -a                      val b = -a
val c = !(a==b)                val c = !(a == b)
val d=a<b                      val d = a<b
val f:Map<string,int> = …      val f: Map<string, int> = Map<string, int> { "k": 1 }
val k = Row :: age             val k = Row::age
for i in 0 .. 3 { … }          for i in 0..3 { … }
print(concat("x" , "y"))       print(concat("x", "y"))
```

- One space around every binary operator; a unary `-`/`!` binds tight; `,` takes nothing before and
  one space after; `:` the same; `->` one space either side (`src/format.c:165-217`) [V].
- `..` is tight on both sides; `::` is tight on both sides (`src/format.c:174-177`) [V].
- Nothing inside `(`/`[`, nothing before a call's `(`, nothing before an index's `[` [V].

### The `<`/`>` exception, which a style guide has to own

A text formatter cannot tell a comparison from a generic bracket, so **`<` and `>` keep the
spacing the source had, collapsed to at most one space** (`src/format.c:205-206`) [V]. This is
stated as a deliberate limit in the R17 journal entry: resolving it needs a real parse [V].

The consequence is concrete: `a < b` stays `a < b`, `a<b` stays `a<b`, and **both pass
`--fmt --check`** (E17) [V]. This is the one place the formatter leaves a style decision open.

[O] **Recommendation, and it should be written down somewhere the formatter cannot enforce it:**
write a comparison spaced (`a < b`) and a generic tight (`List<int>`, `identity<int>(5)`). `lib/`
does this consistently and it is the only convention under which the two read differently.

## 11. What `--fmt --canonical` changes, and why the split exists

Plain `--fmt` keeps every line break, which is what lets it run on anything lexable — and is why
two files in opposite brace styles both pass `--fmt --check`. `--canonical` settles the one part a
scanner can decide alone (journal F12) [V]. It does exactly two things
(`src/format.c:672-690`) [V]:

1. **A `{` that starts a line joins the line before it**, with one space — *every* line-leading
   brace, not only a construct's, because Ziman has no bare block statement for the rule to break.
2. **An `else` on its own line after the `}` that closed its `if` joins that line.**

E20, plain output → canonical output [V]:

```
struct P                      struct P {
{                                 x: int
    x: int               →    }
}                             fn main() {
fn main()                         val p = P {
{                                     x: 1
    val p = P                     }
    {                             if p.x > 0 {
        x: 1                          print("a")
    }                             } else {
    if p.x > 0                        print("b")
    {                             }
        print("a")                print("c")  // a trailing comment
    }                             {
    else                          }
    { … }                         }
```

**The one brace left alone is one that follows a trailing comment**, which would be commented out
if it moved — visible at the bottom of that run [V].

E23 isolates the point: a clean Allman file passes `--fmt --check` at exit 0 and fails
`--fmt --canonical --check` at exit 1 [V]. Since `make/ziman.mk:72` gates the canonical pass,
**this repository requires K&R** [V].

## 12. The limits

Both are real, both print the input back unchanged, both exit 2 with the reason on stderr.

**Nesting: 200 brackets** (`src/format.c:692-740`) [V]. The arithmetic: four spaces of indentation
per open bracket makes the output O(lines × depth), which for input that is *only* nesting is
quadratic in its own size — 32 KB of nested blocks formatted to 256 MB at 9.7 GB peak RSS (journal
R17/A18) [V]. `<`/`>` are not counted, so generics are free [V]. E21, 206 levels:

```
e21_deep.zm: line 207: nesting is too deep to format (207 open: 1 '(', 0 '[', 206 '{'; the limit
is 200, and the indentation alone would be 828 spaces a line)
```

exit 2, and `--fmt` of the same file is byte-identical to the input [V]. 151 levels formats fine [V].

**Output: 16 MB**, checked in `put` as the formatter appends rather than afterwards
(`src/format.c:219-245`) [V]. This is the axis the depth limit cannot see: a document of ordinary
depth and very many lines passes the nesting check and still grows without bound. E22 — 542 KB at
depth 190 with 60,000 statements:

```
formatting this would produce more than 16 MB of output -- the indentation is four spaces per open
bracket, so a deeply nested document of many lines grows much faster than its own size
```

exit 2 [V].

**The stated ratio is stale.** Both `src/format.c:229-230` and the journal justify 16 MB as "about
180x the largest file here (`lib/http/server.zm`, 89 KB, which formats to exactly its own size)".
That path no longer exists; `lib/http/server/server.zm` is 14,479 bytes, and the largest `.zm` is
`lib/ui/controls.zm` at **539,216 bytes, which formats to exactly 539,216 bytes** [V] — making the
cap **31.1x** [V]. The limit is still the right order of magnitude and I am not asking for it to
change. See Finding 4.

---

# Part 2 — the colouring strategy

The deliverable is not a palette. It is what the colours *mean* and which distinctions are worth
making. Three layers, kept separate because they have different capabilities.

## Layer 1 — what the TextMate grammar already does

`editors/vscode/syntaxes/ziman.tmLanguage.json`, 212 lines, **35 distinct scope names** — I counted
them from the file rather than taking the prompt's "roughly 38" [V]. Alongside it:
`language-configuration.json` (line comment, three bracket pairs, `"""` auto-closing, `<`/`>` in
*surrounding* pairs only, indent rules keyed on a trailing open bracket) and 24 snippets [V].

**Two of the fifteen rules are generated** from the compiler by `tools/gen_vscode_grammar.py`:
`builtin-types` and `builtin-functions`, read out of `ziman --api builtins` [V]. The generator
exists because the hand-kept lists had gone stale — it still highlighted `ArrayBuilder` and
`sb_append`, deleted names, while knowing none of 28 new ones (its own docstring) [V].

### The 35 scopes, grouped into seven categories a theme author can reason about

| Category | Scopes | What it matches | Why grouped here |
|---|---|---|---|
| **Prose** | `comment.line.double-slash` | `//` to end of line [V] | Not program text. Should recede furthest. |
| **Data** | `string.quoted.double`, `string.quoted.triple`, `constant.character.escape`, `constant.numeric.{hex,suffixed,float,integer}`, `constant.language.boolean` | literals, with hex first so `0xFF` is not `0` + a name [V] | Values the program contains rather than names it uses. One hue, with escapes a shade apart. |
| **Declaration skeleton** | `storage.type.{function,struct,enum,ziman}`, `keyword.control`, `keyword.control.import`, `keyword.other` | `fn`/`struct`/`enum`; `if else while for in break continue spawn return switch defer try`; `use`/`as`; `with` [V] | The shape of the program. Loudest after nothing. |
| **Explicitness markers** | `storage.modifier` (`pub internal native builtin variadic`), `storage.modifier.immutable` (`val`), `storage.modifier.mutable` (`var`) [V] | three visibility levels plus mutability, split so a theme can tell `val` from `var` | Ziman writes these in the source on purpose. See the strategy below. |
| **Names declared here** | `entity.name.function`, `entity.name.type.struct`, `entity.name.type.enum` | the name at a `fn`/`struct`/`enum` declaration, captured distinctly from a reference [V] | A declaration site is a landmark. |
| **Names referenced** | `entity.name.type`, `entity.name.function` (reused for calls), `variable.other.property` | PascalCase anything; a lowercase name before `(`; the field after `::` [V] | PascalCase is *enforced* by the compiler, so this is a reliable signal, not a guess (`docs/syntax/lexical-and-grammar.md:7-10`) [V]. |
| **Library surface** | `support.type.primitive` (`int float bool string bigint decimal byte unit`), `support.type.builtin` (16 generic types), `support.function.builtin` (~170 prelude names), `meta.attribute` | what the language gives you [V] | Distinguishes "the language provides this" from "this program declares it". |
| **Operators** | `keyword.operator.{arrow,range,comparison,logical,assignment,arithmetic,accessor}` | `->`, `..`, comparisons, `&&`/`\|\|`/`!`, `=`, arithmetic, `::` [V] | Punctuation; should recede. |

I measured the grammar against `editors/vscode/showcase.zm` with the repository's own engine
(`check_grammar.scopes_of`): **33 of the 35 scopes fire**, the two absentees being
`constant.numeric.hex` and the bare `storage.type` fallback [V].

### Gap A — constructs in `docs/syntax/` with no scope at all

Finding these is the work. Measured, not guessed: I dumped every span the grammar produces over a
purpose-written probe and listed every non-space run it left uncovered (E35, E36) [V].

1. **A module qualifier has no scope.** `fs`, `uuid`, `os`, `models`, `user` — in `use fs`, in
   `fs.read_text(...)`, and in `uuid.uuid_new()` — all plain [V]. The *name after* the dot gets
   `entity.name.function`; the module itself gets nothing. Modules are the whole of Ziman's
   namespacing (`docs/syntax/modules.md`) and are invisible.
2. **`prelude.` has no scope** — the one qualifier with no module behind it [V].
3. **A generic call to a *user* function has no scope.** `function-calls` requires `(?=\s*\()`;
   `render<int>(...)` and `identity<int>(5)` fall through, while the generated `builtin-functions`
   rule uses `(?=\s*[(<])` and so *does* catch `mutable_array_new<int>()` [V]. Two rules, one
   lookahead apart, for the same construct.
4. **An enum variant is coloured as a type.** `Circle`, `Point`, `Warm`, `Cool` all get
   `entity.name.type.ziman` from the PascalCase rule [V]. A variant is not a type; it is this
   language's closest thing to a constant.
5. **A type parameter is coloured as a type.** `T` and `U` get `entity.name.type.ziman` [V] — the
   generator deliberately excludes single letters from `builtin-types` for exactly this reason
   (`gen_vscode_grammar.py:30`), and `type-names` catches them anyway.
6. **`on_error` has no scope.** `spawn worker(1) on_error sink` — a contextual keyword the parser
   reads by spelling (`src/parser.c:2338-2341`) and the grammar does not know [V].
7. **A named-argument label has no scope.** `f(a: 1)`, `describe(name: "x")` — the label is the
   mechanism that makes an optional parameter omittable, and it looks like a local [V].
8. **A struct-literal field label has no scope** (`Point { x: 1 }`), while `Row::dept` *does* get
   `variable.other.property` [V]. The same concept, two answers.
9. **A field access after `.` has no scope** (`p.x`) [V].
10. **A `\` string continuation has no scope** [V]. It is the only way to write a long literal and
    it reads as stray punctuation.
11. **`_`, the deliberate discard, has no scope** [V].
12. **An attribute's interior is flat.** `#[derive(Json, Row)]` is one `meta.attribute` span; `Json`
    and `Row` are not types inside it [V]. (Deliberate, and I agree [O] — a `begin`/`end` pair that
    consumes its own strings is what fixed the 191-mis-scoped-line defect its comment records.)
13. **`unit` as a value is coloured as a primitive type** [V] — a soft-keyword trade the grammar's
    own comment already owns for `internal`.

### Layer 1′ — the two non-editor colourers, and whether they agree

There are **three** highlighters in this repository, which no prompt mentions and which a strategy
has to account for:

| Surface | Implementation | Partition |
|---|---|---|
| VS Code | `ziman.tmLanguage.json`, 35 scopes [V] | full, types and identifiers included |
| ziman.dev | `tools/gen_highlight.py`, keywords read from `src/lexer.c` [V] | keywords, literals, comments, attributes; **types and identifiers plain on purpose** [V] |
| The gallery's Code tab | `gallery/ui/desktop/highlight.zm`, in Ziman [V] | the same partition as the site [V] |

The keyword lists are gated three ways and agree [V]. The **partition edges** are not gated, and
one disagreement survives: `#![experimental]` is an attribute in VS Code and in the gallery and
**plain on ziman.dev**, because `gen_highlight.py:109` tests `source.startswith("#[", i)` [V] — the
same F75 defect the TextMate grammar fixed by relaxing to `#!?\[`. I reproduced it:

```
<pre>#![experimental]
<span class="dim">#[derive(Json)]</span>
```

The `0..3` disagreement the last report found is **fixed**: `highlight.zm:211-214` now stops the
number scan at the second dot, and a gallery test asserts it [V].

[O] The decision to leave types and identifiers plain on the two read-only surfaces is right. A
signature whose every type is bold is a signature nobody reads, and `highlight.zm`'s header says so
in the file itself [V]. The editor is a different medium: you are navigating, not reading.

## Layer 2 — what a regex grammar structurally cannot do

Each claim checked against the grammar file, with my judgement on whether it is worth colouring.

| Distinction | Why a regex cannot | Worth colouring? |
|---|---|---|
| **A type parameter from a struct name** | both are `[A-Z][A-Za-z0-9_]*`; scope depends on the enclosing declaration's `<…>` [V] | **Yes** [O]. `T` is not a type the reader can look up; marking it differently stops a generic signature reading as a wall of types. |
| **A `var` from a `val` at its use site** | the keyword is at the declaration, which may be fifty lines away and in an enclosing block [V] | **Yes, and most of all** [O]. `val`/`var` differ by one character and that character flips mutability; the journal names colour as the answer and the grammar's own comment concedes it needs semantic tokens. |
| **A deprecated symbol from a live one** | `#[deprecated]` is on the *declaration*, in another file [V] | **Yes** [O]. The compiler already warns on every build; the editor is where the warning can be acted on. |
| **An imported name from a locally declared one** | `use mod.Name` binds a bare name indistinguishable from a local declaration [V] | **Marginal** [O]. Ziman has no wildcard import, so a file's `use` lines already account for every bare name. Low value for the cost. |
| **A shadowed binding from what it shadows** | requires scope resolution [V] | **Yes** [O] — but as *resolution*, not as a hue. Two shades of the same colour for the same spelling is noise; what matters is that the modifier on each is right. |
| **A module qualifier from a local** | both lowercase; only a loaded `use` list says which [V] | **Yes** [O]. This is Gap A.1 and the cheapest real win. |
| **An enum variant from a type** | both PascalCase; the enum must be known [V] | **Yes** [O]. Gap A.4. |
| **A builtin from a user function of the same name** | Ziman permits taking a builtin's name (`docs/syntax/functions-and-types.md:233-250`) [V] | **Yes** [O], and the grammar's generated list actively gets this wrong once a program declares its own `format`. |

## Layer 3 — the semantic-token layer

**Established by experiment, not from the prompt or the source comment.** I drove `ziman --lsp`
over stdio with a 30-line Python harness (E37) [V]. The initialize response advertises:

```
"documentFormattingProvider":true, "hoverProvider":true, "definitionProvider":true,
"documentSymbolProvider":true, "workspaceSymbolProvider":true, "documentHighlightProvider":true,
"semanticTokensProvider":{"legend":{"tokenTypes":["variable","parameter","function","struct","enum"],
  "tokenModifiers":["declaration","readonly","mutable","deprecated","defaultLibrary"]},"full":true},
"completionProvider":{"triggerCharacters":["."]}
```

[V]. So: **five token types, five modifiers, `full` only — no `range`, no delta.** `mutable` is not
in the LSP's standard modifier set; Ziman names it, which the protocol allows and which is the
point — nothing standard says "this name refers to something you may reassign"
(`src/lsp.c:1894-1896`) [V].

Decoded against a compiling 32-line sample (E38), it really does emit all five [V]:

```
 3:7   Holder     struct
 5:5   Flag       enum
 8:7   a          function   deprecated
 8:9   n          parameter  declaration,readonly
10:3   b          function
11:8   total      variable   declaration,mutable
14:8   total      variable   mutable
14:31  i          parameter  readonly
17:12  step       variable   declaration,readonly      ← the shadowing declaration
23:49  read_text  function   defaultLibrary
```

Three verified limits:

- **`function`/`struct`/`enum` need a loaded module graph.** On the same file with a syntax error in
  it, only the locals come back — the resolved kinds vanish entirely, because they come from
  `collect_symbols` over `g_graphs` (`src/lsp.c:957-997`) [V]. The two halves of the layer degrade
  differently and an editor sees colour drop out mid-typing.
- **A declaration of a function, struct or enum carries no `declaration` modifier.** `Holder` at its
  `struct Holder` and `Holder` at a use site are byte-identical tokens [V].
- **`namespace`, `property`, `enumMember`, `typeParameter` are deliberately deferred**, and the
  source says so (`src/lsp.c:1884-1890`) [V]. A module qualifier, a field, a variant and a type
  parameter get no token.

### Does `documentHighlight` resolve a binding, or merely match the word?

**It resolves.** This is the question the prompt flags, and the answer decides whether a token layer
is new work or a re-export. E39, on a file with a `val step` shadowed inside an `if`:

| Cursor | Highlights returned |
|---|---|
| the outer `val step` (12:8) | 12:8, 14:24, 20:24, 23:27 — **the shadow's two occurrences excluded** [V] |
| the inner `val step` (17:12) | 17:12, 18:24 — **only those two** [V] |
| `Holder`, a type (3:7) | 3:7, 20:12 — by spelling [V] |

And on a second file it excludes, verified individually: a struct field declaration `step: int`, a
struct-literal label `step: 2`, the word `step` inside a string literal, and `p.step` — returning
only the real use [V]. The mechanism is `find_local` plus `looks_like_label` plus a
`char_before == '.'` test (`src/lsp.c:1707-1761`) [V].

**So the token layer is mostly a re-export.** `handle_semantic_tokens` calls the same
`declares_here`, `find_local`, `cursor_at` and `lookup` helpers 100 lines further down
(`src/lsp.c:1947-1979`) [V]. What it adds that `documentHighlight` cannot express is the
propagation of the declaration's `val`/`var` onto every *use*, which is the one fact the layer
exists to publish. What it is missing is the two *filters* its neighbour already has — see
Finding 2.

### What Ziman should emit, and what each buys layer 1 cannot

Current, verified as shipped: `variable`, `parameter`, `function`, `struct`, `enum` ×
`declaration`, `readonly`, `mutable`, `deprecated`, `defaultLibrary` [V].

Recommended additions [O], standard LSP names where one fits:

| Token / modifier | Standard? | Closes | What it buys |
|---|---|---|---|
| `namespace` | yes | Gap A.1, A.2 | A module qualifier stops looking like a local. This is the single largest uncoloured category in real Ziman. |
| `property` | yes | Gap A.8, A.9 | A field at its declaration, at a literal label, and after a `.` — one concept, one colour, and it also *fixes* the mis-emission in Finding 2 rather than only suppressing it. |
| `enumMember` | yes | Gap A.4 | A variant stops being a type. |
| `typeParameter` | yes | Gap A.5 | `T` stops being a type. |
| `parameter` on labels only where a label | — | Gap A.7 | A named argument's label is a parameter reference; marking it so makes the call read as the signature. |
| `declaration` on resolved kinds | yes | §Layer 3 limit 2 | A declaration site becomes a landmark again at layer 3, as it already is at layer 1. |
| `threadBound` (**non-standard**) | no | — | `MutableArray`/`Iter`/`#[thread_bound]` cannot cross a thread. The restriction is a *type* fact the compiler already computes and a reader cannot see. |
| `optional` (**non-standard**) | no | — | An `Option<T>` parameter is the only one that may be omitted. That is the single most consequential thing about a signature in this language. |

Do **not** add: a modifier for "imported" (layer 2's marginal row), or a distinct type for a builtin
(the generated grammar rule already covers it when nothing shadows it, and the token layer's
`defaultLibrary` covers it when something does).

## The strategy

### Category-to-role mapping

Ziman's design values explicitness: mutability, visibility and thread-affinity are *written* rather
than inferred. The judgement the prompt asks for, and I will make it rather than list options [O]:
**make the written markers prominent, but make them prominent by weight and by a single accent hue,
not by giving each its own colour.**

The reasoning. `val` and `var` differ by one character and that character flips whether a binding
may be reassigned; `pub`/`internal`/private differ by a word that decides who may call. These are
the facts a reader of unfamiliar Ziman most needs and most easily skips. But there are only three
visibility levels and two mutability keywords, and if each takes a hue the keyword line becomes a
rainbow and nothing is loud. One accent, with `var` carrying extra weight against `val`, puts the
emphasis where the asymmetry is: `val` is the default and should look ordinary; `var` is the
exception and should catch the eye.

Loudest to quietest [O]:

1. **`var`, and every use of a `var`** (layer 3 `mutable`). The one fact a use site cannot otherwise
   carry, and the one the journal asked a future tool to make visible.
2. **Declaration skeleton** — `fn`/`struct`/`enum`/`use` and the control keywords, in the accent.
   This is how you find your way down a file.
3. **A declared name** — `entity.name.*` at a declaration site, plus `declaration` at layer 3.
4. **Data** — literals, one hue of their own, distinct from the accent.
5. **Library surface** — primitives, builtin types and builtin functions, in a muted support hue.
   They are furniture: always there, never the thing you are looking for.
6. **Referenced names** — types and calls, at body-text weight. These are the bulk of the text and
   colouring them all is how a file becomes unreadable.
7. **Locals, parameters, fields, module qualifiers** — body text, *except* for the mutability and
   deprecation modifiers. Plain is correct here; the information is in the modifier, not the hue.
8. **Operators and punctuation** — quietest. Dimmer than body text, never the accent.
9. **Comments** — quietest of all, and the only category that should also take a face change
   (italic) where the medium allows one.

Two overrides that cut across the ladder [O]: **`deprecated` is strikethrough or a dedicated warning
hue at every occurrence**, because it is the only token type that means "stop"; and
**`threadBound`/`optional`, if adopted, take an underline rather than a hue**, because they must
compose with whatever colour the name already has.

### Light and dark, and colour-blind safety

The repository has already solved this once and the solution should be the pattern [O].
`gallery/ui/desktop/highlight.zm` takes ziman.dev's three **hues** and *computes* the values: each
is mixed toward `Style.ink` until `paint.contrast_ratio` against the surface it will actually be
drawn on reaches `least_contrast = 4.5` (`highlight.zm:40,86`) [V]. That makes a dark theme correct
by construction rather than by a second table, and three of its thirteen tests assert the ratio on
a light face, on a panel, and on a dark theme — all passing [V].

Constraints a Ziman theme must meet [O]:

- **4.5:1 minimum for every category against the background it is drawn on**, not against the
  editor's default. Code is body text; the 3:1 large-text allowance does not apply, which is the
  reason `highlight.zm` writes down [V].
- **Derive, do not copy.** The last report caught the exact failure mode: the site's light-theme
  hexes were tuned against a dark code block and landed at 2.20–3.37:1 on a light control face [V].
  A hue travels between themes; a value does not.
- **ziman.dev now pins the two code hues** to their dark-theme values with the measurement in the
  CSS comment, because the code block is dark in both themes [V]. I re-measured the current page:
  light theme 7.72:1 keyword / 7.63:1 literal / 6.09:1 comment; dark 8.79 / 8.68 / 5.46 [V]. All
  pass.
- **No distinction may rest on red-versus-green alone.** The two carrying hues here are an ochre
  (`#e0a63c`) and a green (`#6fbf96`) — safe for deuteranopia and protanopia because they differ in
  lightness as well as hue (7.72 vs 7.63 is a coincidence of the background, but the ochre is
  yellow-shifted, not red) [V]. The pairs that must *not* be built: error-red against success-green
  for `deprecated` against live, and `var` against `val` as red against green. `var`'s emphasis
  should be weight plus hue, so that a reader who sees neither hue still sees the weight.
- **Comments must be distinguishable from attributes by something other than colour** where the
  medium allows it. ziman.dev uses italic for the comment and upright for the attribute at the same
  colour (`index.html:172-173`) [V]; the gallery, which has one face per window, gives them
  different hues instead and tests that they differ [V]. Either is correct; collapsing both into one
  dim colour with one face is not.

### A worked sample

`/tmp/ziman_style/sample.zm`, 32 lines, `--fmt --check` clean and `--check` clean [V], exercising
every category. Layer 1 from `check_grammar.scopes_of`; layer 3 from a live `--lsp` session.

| Line | Token | Layer-1 scope | Layer-3 token | Category | Role |
|---|---|---|---|---|---|
| 1 | `// A file that …` | `comment.line.double-slash` | — | prose | quietest, italic |
| 2 | `use` | `keyword.control.import` | — | skeleton | accent |
| 2 | `fs` | **none** | **none** | *gap A.1* | should be `namespace` |
| 4 | `Uuid` | `entity.name.type` | — | referenced name | body weight |
| 6 | `pub` | `storage.modifier` | — | explicitness | accent |
| 6 | `val` | `storage.modifier.immutable` | — | explicitness | accent, ordinary weight |
| 6 | `retries` | **none** | **none** (module val) | local-ish | body text |
| 6 | `3` | `constant.numeric.integer` | — | data | literal hue |
| 8 | `#[deprecated("use render")]` | `meta.attribute` (+ inner `string.quoted.double`) | — | library surface | dim, upright |
| 9 | `show` | `entity.name.function` | `function deprecated` | declared name | **strikethrough** |
| 9 | `string` | `support.type.primitive` | — | library surface | muted support |
| 11 | `struct` | `storage.type.struct` | — | skeleton | accent |
| 11 | `Card` | `entity.name.type.struct` | `struct` (no `declaration`) | declared name | landmark — *see Layer 3 limit 2* |
| 13 | `count` | **none** | **none** | *gap A.8* | should be `property` |
| 16 | `Tone` | `entity.name.type.enum` | `enum` | declared name | landmark |
| 16 | `Warm` | `entity.name.type` | **none** | *gap A.4* | should be `enumMember` |
| 18 | `internal` | `storage.modifier` | — | explicitness | accent |
| 18 | `T` | `entity.name.type` | **none** | *gap A.5* | should be `typeParameter` |
| 19 | `var` | `storage.modifier.mutable` | — | explicitness | **accent + weight** |
| 19 | `total` | **none** | `variable declaration,mutable` | mutable binding | **loudest** |
| 21 | `i` | **none** | `parameter readonly` | loop binder | body text — *mis-typed, Finding 3* |
| 21 | `..` | `keyword.operator.range` | — | operator | quietest |
| 24 | `uuid_new` | `entity.name.function` | `function defaultLibrary` | library surface | muted support |
| 25 | `is_Warm` | `entity.name.function` | **none** (generated) | referenced name | body weight |
| 26 | `concat` | `support.function.builtin` | **none** (builtin) | library surface | muted support |
| 30 | `render` | **none** | `function` | *gap A.3* | layer 3 rescues it |
| 30 | `0x1F` | `constant.numeric.hex` | — | data | literal hue |
| 31 | `read_text` | `entity.name.function` | `function defaultLibrary` | library surface | muted support |

Read down the two "none" columns and the strategy's priorities fall out: the categories layer 1
misses are mostly the ones layer 3 can resolve, and the one category neither reaches — a field —
is the one both should gain.

### How to verify a theme is right

Steps someone can actually run, in order.

1. **Prove the grammar fires before trusting what you see.** Load `tools/check_grammar.py` as a
   module and call `scopes_of(line, rules, repo)` on the line you care about. Compare the scopes
   against the table above. A rule that matches nothing looks exactly like a theme that styles
   nothing — that was the last report's Finding 2 and it survived both gates [V].
2. **Dump the uncovered text.** Run the grammar over a file and list every non-space run that no
   span covered (E35's method, 40 lines of Python). Anything in that list is uncoloured *by the
   grammar*, whatever the theme does.
3. **Dump the semantic tokens separately** with a stdio harness (E37) and decode the five-integer
   groups. Check that the `mutable` modifier lands on every use of a `var`, including after a
   shadowing block, and that it lands on no field label and no `p.x` — the second half is currently
   wrong (Finding 2) [V].
4. **Confirm the editor layers them.** A token refines what the grammar already coloured rather than
   replacing it (`src/lsp.c:1875-1878`) [V]. If disabling semantic highlighting changes a colour
   that should come from the grammar, the mapping is in the wrong layer.
5. **Measure contrast, do not eyeball it.** Compute the WCAG ratio for every category against every
   background the theme uses, in both themes, and assert ≥ 4.5:1 — `paint.contrast_ratio` does it
   inside Ziman and `highlight_test.zm:135,137,158` shows the shape of the assertion [V].
6. **Desaturate and look again.** Render a representative file to grey and check that the ladder
   above still reads: `var` still heaviest, comments still quietest, operators still dimmest. Any
   distinction that disappears was resting on hue alone.
7. **Check the two read-only surfaces agree** with a shared corpus of edge cases —
   `#![experimental]`, `0..3`, `//` inside a string, `"` inside a comment, an unterminated string,
   an attribute whose message contains `]`. The gallery tests all six [V]; `gen_highlight.py` is
   gated only on its keyword list and fails the first [V].

---

# Findings — questions for the maintainer

Each is something I believe is wrong or under-specified, phrased as a question. None is written up
above as though it were the style, and I changed no file but this report.

**1. Should `ziman --api` carry a doc comment across an attribute line, as the manual generator
does? [V]** Still open, unchanged in count. `tools/gen_lib_manual.py:283-290` deliberately carries
the pending comment across a `#[` line; `src/main.c:413-429` walks up over contiguous *comment*
lines and so stops at the attribute. **46 declarations in 11 files** under `lib/` are written
"doc comment, attribute, declaration" and therefore have a description in `docs/lib/*.md` and none
in `--api` [V] — `math.min`/`max`, `ThreadLocal<T>`, `concat`, `push`, `snapshot`, `clear`,
`narrow`, `server.open_session_with_timeout` among them. E14 reduces it to two functions: the one
whose comment sits *below* the attribute is the one `--api` prints [V]. The asymmetry matters more
than the count because `--api` is the surface a model reads, and `print_doc_comment`'s own comment
argues at length that "a signature is not a behaviour" [V]. **Is the inconsistency known, and is
`--api` or the manual the intended behaviour?** And the second half, also unchanged: the convention
itself is documented in one Python comment and nowhere in `docs/syntax/` [V] — **should it be
stated where a Ziman programmer would look?**

**2. Should `handle_semantic_tokens` reuse `documentHighlight`'s two filters? [V]** The shadowing
half of the last report's Finding 4 is fixed and I verified it (see the table below). The other half
is not. On `struct P { step: int }` beside a local `val step`, the token layer emits
`variable readonly` for the struct-literal label `P { step: 2 }` **and** for the field access
`p.step` [V] — both of which `handle_document_highlight` excludes 100 lines above via
`looks_like_label` and `char_before(...) == '.'` (`src/lsp.c:1745-1749`) [V]. So an editor colours
a field as though it were the local that happens to share its name, and the two features disagree
with each other on the same document. **Is the right fix to apply those two guards in the token
path, or to add the deferred `property` token type so the field gets its own answer rather than
being suppressed?** I would argue for `property` [O] — suppression leaves Gap A.8/A.9 open, where
the token buys the distinction layer 1 structurally cannot make.

**3. Is a `for` binder meant to be reported as a `parameter`? [V]** `declaring_keyword` returns 0
for anything not introduced by `val`/`var`, and the token path maps that to `TOK_PARAMETER`
(`src/lsp.c:1964-1965`) [V]. So `for i in 0..n` emits `i` as `parameter readonly`, and so does a
`switch` arm's payload binder and a lambda's parameter [V]. For a lambda parameter that is right;
for a loop binder and a switch binding it is not — they are immutable locals, which is what
`variable readonly` already means. The source itself flags the adjacent case as deferred
(`src/lsp.c:1727-1729`) [V]. **Should a binder with no keyword be distinguished from a parameter,
and is the cheapest test "is the enclosing construct a `for`/`switch`" or "is the declaration
inside a parameter list"?**

**4. Should the output-limit rationale be a ratio to a measured maximum rather than to a named
file? [V]** `src/format.c:229-230` and `docs/design/journal/part-01.md:1448` both justify the 16 MB
cap as "about 180x the largest file here (`lib/http/server.zm`, 89 KB, which formats to exactly its
own size)". That path no longer exists — `lib/http/server/server.zm` is 14,479 bytes — and the
largest `.zm` is now `lib/ui/controls.zm` at **539,216 bytes**, which I confirmed formats to exactly
its own size, making the cap **31.1x** [V]. This was raised at 90.3x in the 2026-11-16 report and
has since halved again, which is the argument for deriving it rather than restating it. The limit
is the right order of magnitude and I am not asking for it to change. **Should the comment quote a
ratio the build can compute, so it cannot go stale a third time?**

**5. Should `--fmt` say something when its own scan disagrees with the parser? [V]** The formatter
is designed to work on anything lexable, which is a good property. But `priority: Option<int>=3`
scans `>=` as one token, so `--fmt` prints `priority: Option<int >= 3` — turning a missing space
into what looks like a comparison, from a file that was already a syntax error and stays one after
formatting (E25) [V]. No program is broken and the self-check is satisfied, because the token
sequence is identical in and out. **Is it worth having `--fmt` note on stderr when it emits a `>=`,
`<=` or `->` that sits between a `>` and an `=` in a type position — or is this correctly the
parser's problem alone?** I lean to leaving the formatter alone and improving the parser's message
[O], which already names the right fix ("expected '>', found '>='").

**6. Should `check_grammar.py` gain one case per generated rule? [V]** The defect itself is fixed
(`fee1bb2e`, "no builtin has ever been highlighted in VS Code") and I verified both rules now fire:
`mutable_array_new<int>()` gets `support.function.builtin.ziman` [V]. **The gate that missed it is
still blind.** `tools/check_grammar.py` contains **zero** cases mentioning `support.type.builtin` or
`support.function.builtin` [V]. I reintroduced the exact regression into a copy of the grammar —
`\\b` back to `\\\\b` in those two rules only — pointed the checker at the copy, and
`check_grammar.main()` returned **0**, reporting "35 rules, 27 scope cases checked" while
`mutable_array_new` silently lost its scope [V]. `vscode-grammar-check` cannot see it either: it
diffs the generator against itself [V]. **Should the table gain one case per generated rule, so that
"the list is current" and "the list fires" are both checked?**

**7. Should the three colourers be held to a shared corpus of edge cases? [V]** The keyword lists
are gated three ways and agree [V]; the partition *edges* are gated only in the gallery. One
disagreement survives from the last report: `#![experimental]` is plain on ziman.dev and an
attribute on the other two surfaces, because `gen_highlight.py:109` tests `startswith("#[", i)`,
the same F75 defect the TextMate grammar fixed by relaxing to `#!?\[` [V]. The `0..3` half is fixed
and tested [V]. **Should the three be held to a shared list of (source, expected spans) — the six
cases §How-to-verify step 7 names — rather than only to a shared keyword list?**

**8. Is a generic call to a user function meant to have no scope? [V]** `function-calls` matches
`[a-z_]\w*(?=\s*\()`, so `render<int>(...)` and `identity<int>(5)` get nothing, while the generated
`builtin-functions` rule uses `(?=\s*[(<])` and does catch `mutable_array_new<int>()` [V]. Two rules
for the same construct, one lookahead apart, and the hand-written one is the narrower. **Should
`function-calls` take `(?=\s*[(<])` too?** The risk is that it would then colour a bare `a` in
`a < b` as a call — which is why I am asking rather than asserting; `check_grammar.py` has the
machinery to settle it in one case.

**9. Is anything meant to notice when `--fmt` and a documentation example disagree? [V]** Re-measured
and unchanged: **33 of the 38** non-`ignore` `ziman` blocks under `docs/syntax/` would be
reformatted by `--fmt` [V]. `tools/check_syntax_examples.py:31-34` records the decision not to run
a blanket check, with the reason (hand-aligned comment columns, not errors). I agree with the
decision [O]. But the comment's own figure still says "40 of the 46 blocks", which is the
pre-docs-split count [V]. **Should that figure be derived by the script itself, so the recorded
measurement cannot be the stale half of a decision?**

---

# Earlier reviews — what is fixed, what still holds

Read after forming the view above, and re-checked by re-running the reproductions rather than
trusting the text.

| Source | Finding | Status |
|---|---|---|
| `code-style-and-colouring-2026-11-16.md` F1 | `--api` drops a doc comment across an attribute | **Still holds, count unchanged.** 46 declarations in 11 files [V]; reproduced in two functions (E14) [V]. Finding 1. |
| same, F2 | `builtin-types`/`builtin-functions` match nothing | **Fixed** (`fee1bb2e`) [V] — both fire; `mutable_array_new<int>()` now scoped [V]. **The gate half still holds**: I reintroduced the defect and `check_grammar.main()` returned 0 [V]. Finding 6. |
| same, F3 | the three colourers' partition edges disagree | **Half fixed.** `0..3` is two numbers on all three and tested in the gallery [V]. `#![experimental]` is still plain on ziman.dev [V]. Finding 7. |
| same, F4 | semantic `mutable` wrong after a shadowing block | **Fixed, verified against a run.** The program prints `2` then `1`; `val v` → `declaration,readonly`, `var v` → `declaration,mutable`, the three inner uses → `mutable`, **the use after the block → `readonly`** [V]. `documentHighlight` agrees: outer cursor returns {2:8, 8:10}, inner returns the four inner positions [V]. The field-label/`p.x` half is **not** fixed [V] — Finding 2. |
| same, F5 | gallery palette copied the site's values | **Fixed, both halves.** `highlight.zm` now computes each colour toward `Style.ink` until ≥ 4.5:1 [V], with three tests asserting it on a light face, a panel and a dark theme [V]. ziman.dev pins `--code-key`/`--code-lit`, with the old measurements recorded in the CSS comment; I re-measured 7.72/7.63/6.09:1 light and 8.79/8.68/5.46:1 dark [V]. |
| same, F6 | gallery collapses attribute and comment into one dim colour | **Fixed.** They are given different hues and `an_attribute_does_not_look_like_a_comment` asserts it [V]. |
| same, F7 | the 16 MB cap's "180x / 89 KB" is stale | **Still holds and has worsened.** The named file is gone; the real multiple is 31.1x against `lib/ui/controls.zm` [V]. Finding 4. |
| same, F8 | `docs/syntax/` examples are not `--fmt` clean | **Decided, not changed; figure still stale.** 33 of 38 [V]; the comment still says 40 of 46 [V]. Finding 9. |
| `code-style-and-colouring-2026-10-11.md` F1 | continuation lines zigzag `+1, +0, +1, +0` | **Fixed.** Re-ran a five-term `+` chain and a two-piece `\` literal: one uniform level each (E02, E24) [V]. |
| same, F2 | should an array literal wrap vertically like a call? | **Decided, not changed** — and I agree [O]. I re-measured both shapes and the set/map split (E19, E30) [V]. Worth repeating: a set fills not because its elements are homogeneous but because `is_literal_brace` finds no `:` in it [V]. |
| same, F4 | `internal` and `#![…]` have no scope | **Fixed** [V]. Both verified with `scopes_of` [V]. |
| same, F5 | `val`/`var` share one scope | **Fixed, both halves** [V] — separate layer-1 scopes and the non-standard `mutable` modifier at layer 3. |
| same, F6 | `documentHighlightProvider` is a word match | **Fixed in substance.** It resolves locals through `find_local`, handles shadowing in both directions, and excludes a field declaration, a literal label, a `p.x` and an occurrence inside a string literal [V]. |
| same, F8 | `--canonical` is a no-op and not in `make check` | **Fixed.** Both passes run over all 409 files (`make/ziman.mk:70-72`) [V]; a clean Allman file passes the plain pass and fails the canonical one (E23) [V]. |
| `c-implementation-review-2026-10-08.md` A18/A27 | `--fmt` buffers a quadratic result | **Fixed; I re-derived both limits from scratch.** 207 brackets refused with a per-kind count at exit 2, input echoed byte-identically; 542 KB at depth 190 refused by the output cap at exit 2 (E21, E22) [V]. |
| `language-design-review.md:213` | "the formatter output is canonical" | **Still wrong as written, still harmless here.** Plain `--fmt` is idempotent, not canonical — two brace styles both pass [V]; this repository's corpus is canonical because the gate runs the second pass [V]. |
| `pl-expert-review-2026-09-23.md:369` | `editors/vscode/` is not published | **Still holds** [V] — `package.json` names a publisher and a version; there is no marketplace entry in the tree. |
| R17's own "not done" list | join lines that would fit; wrap at binary operators or `&&`/`\|\|`; wrap long `use` or `if` conditions; an LSP format-document | **One fixed, four still hold.** `documentFormattingProvider` is advertised [V]. I re-verified that a 131-column `&&` condition, a 148-column `use` line and a long `fn(...)` type are all left long, and that no line is ever joined (E08, E34, E28, E03) [V]. |

---

# What I did not check

Named plainly, because a report that implies coverage it does not have is worse than a short one.

- **I did not render anything in VS Code.** Layer 1 was measured with `check_grammar.scopes_of`,
  which resolves `#include`s and honours a `begin`/`end` rule's nested patterns but consumes a
  `begin`/`end` to its end *on the same line* [V]. It therefore cannot prove how a multi-line
  construct colours. The real engine (`vscode-textmate` + `vscode-oniguruma`) is not installed, and
  `editors/vscode/node_modules/` is gitignored [V].
- **I did not test any theme.** No colour values are proposed here — only roles, ratios and the
  method for checking them.
- **I did not run the gallery's Code tab.** `make gui` builds a separate binary and a window needs a
  display; I ran `highlight_test.zm`'s thirteen assertions instead [V].
- **I did not exercise `hover`, `definition`, `completion` or the symbol providers** beyond reading
  what `initialize` advertises [V]. Only `documentHighlight` and `semanticTokens/full` were driven.
- **I did not measure the formatter's performance.** The quadratic wrap-candidate bug recorded at
  `src/format.c:443-455` is fixed in the code I read; I did not time a 20,000-element line.
- **I did not read all of `docs/syntax/`.** I read `README`, `lexical-and-grammar`, `semantic-rules`,
  `functions-and-types`, `control-flow`, `modules` and `attributes-and-testing` in full, and
  skipped `collections`, `data-formats`, `databases`, `networking`, `system`, `numbers-and-math`,
  `types-and-numbers` and `builtins`. Gap A may therefore be incomplete — it is a floor, not a
  ceiling.
- **I did not run the second corpus's own test suite**, only `--fmt --check` and
  `--fmt --canonical --check` over its 343 files [V].
- **I did not touch `health-record`.** Its 15 modified files predate this session by nine hours
  and are not mine [V].

---

# Appendix — the experiments

All inputs are under `/tmp/ziman_style/`; nothing was written inside either repository except this
report. `Z=/home/mfg/workspace/vasna.tech/repos/ziman/ziman`.

| # | Input | Command | What it established |
|---|---|---|---|
| **E01** | `e01_indent.zm` — nested `if`/`while`/`for`, flush left | `$Z --fmt` | 4 spaces per open bracket; a closing bracket sits at its opener's level. §1 |
| **E02** | `e02_cont.zm` — a five-term `+` chain over five lines | `$Z --fmt` | Every line of a continuation run takes **one** level, no zigzag. §1, 2026-10-11 F1 |
| **E03** | `e03_break.zm` — `f(1,\n 2, 3)`, 3 arguments, short | `$Z --fmt`, then `--width=0` | `normalize_vertical`: a half-broken argument list is completed one-per-line with the parens on their own lines — **even at width 0**. §2 |
| **E04** | `e04_vertical.zm` — a half-broken parameter list, struct literal and array literal | `$Z --fmt` | Parameter list and struct literal go vertical; **the array literal is left exactly as written**. §2, §5 |
| **E05** | `e05_lambda.zm` — a call whose only break is inside a lambda body | `$Z --fmt` | Unchanged: a break inside a nested bracket does not trigger completion. §2 |
| **E06** | `e06_comment_in_args.zm` — an argument list holding a trailing comment | `$Z --fmt` | Unchanged except for comment alignment: a list with a comment is never completed. §2 |
| **E07** | `e07_width.zm` — a 137-column signature and a 117-column call | `$Z --fmt`, `--width=0`, `--width=60` | The signature breaks vertically at 120; the call does not (117 ≤ 120); `--width=0` leaves both; `--width=60` breaks both. §2 |
| **E08** | `e08_long.zm` — a 131-column `&&` condition, a long type, a long map literal | `$Z --fmt` | Condition and type **left long** (no legal break); the map literal goes vertical. §2 |
| **E09** | `e09_nowrap.zm` — 99 columns of code plus an 85-column trailing comment | `$Z --fmt` | 185-column output: comments are not counted toward the width. §2 |
| **E10** | `e10_attr.zm` — a long `#[derive(...)]` | `$Z --fmt` | An attribute line is never a wrap candidate. §7 |
| **E11** | `e11_use.zm` — 10 `use` lines in three runs, one run ended by a comment | `$Z --fmt` | Runs sorted independently by token-joined text; blank line and comment line both break a run. §6 |
| **E12** | `e12_usepath.zm` — path imports and two dotted aliases | `$Z --fmt` | `a/b` < `a/b/c` < `ab`; a dotted alias sorts by its **path**. §6 |
| **E13** | `e13_attr.zm` — mis-indented `#[...]`, `#![...]` and fields under a doc comment | `$Z --fmt` | Attributes re-indented, **never moved** relative to a doc comment. §7 |
| **E14** | `e14_docattr.zm` — a doc comment above vs below an attribute | `$Z --fmt`; `$Z --api` | `--fmt` leaves it identical; **`--api` prints only the comment *below* the attribute**. Finding 1 |
| **E15** | `e15_comments.zm` — five trailing comments, one blank line, one 150-column own-line comment | `$Z --fmt` | Trailing comments aligned to two columns past the longest code line of the run; nothing reflowed. §8 |
| **E16** | `e16_blank.zm` — leading, trailing and triple blank lines; an own-line comment inside a comment run | `$Z --fmt` | At most one blank in a row; none just inside a block; **an own-line comment breaks an alignment run**. §8, §9 |
| **E17** | `e17_ops.zm` — every operator, unspaced | `$Z --fmt` | All spacing normalised **except around `<`/`>`**: `a<b` stays `a<b`. §10 |
| **E18** | `e18_stmts.zm` — `switch`, `enum` one-line and multi-line, `if Some(x) =`, `if`-as-value, `defer`, `spawn`, lambda | `$Z --fmt` | Arm bodies stay on one line; a `switch` arm's `{` is not a literal brace. §4 |
| **E19** | `e19_array.zm` — a 143-column array literal | `$Z --fmt`, `--width=40` | An array literal **fills** greedily rather than going vertical. §2 |
| **E20** | `e20_allman.zm` — Allman braces, Allman `else`, a `{` after a trailing comment | `$Z --fmt` vs `--fmt --canonical` | Plain leaves everything; canonical pulls up every line-leading `{` and the `else`, **except the one after a trailing comment**. §11 |
| **E21** | `e21_deep.zm` (206 levels), `e21_ok.zm` (151) | `$Z --fmt` | 206 refused at exit 2 with a per-kind count and the input echoed byte-identically; 151 formats. §12 |
| **E22** | `e22_wide.zm` — 542 KB, depth 190, 60,000 statements | `$Z --fmt` | Refused by the 16 MB output cap at exit 2. §12 |
| **E23** | `e23_allman_clean.zm` — Allman and nothing else | `--fmt --check` vs `--fmt --canonical --check` | exit 0 / exit 1. The gate running both is what makes K&R mandatory here. §11 |
| **E24** | `e24_decls.zm` — every declaration form, `with`, text block, `\` continuation, `for k, v`, hex literal | `$Z --fmt` | §3, §5; also produced the awkward nested-call wrap quoted in §2 and the `Option<int >= 3` in §3. |
| **E25** | `e25_ge.zm` — `priority: Option<int>=3` | `$Z --check`, `$Z --fmt`, `--check` of the output | The real lexer rejects it too; `--fmt` rewrites it to `Option<int >= 3`, equally invalid. Finding 5 |
| **E27/E28** | `e27_fntype.zm`, `e28_fnlong.zm` — `fn(A, B) -> R` types | `$Z --fmt --width=60` | No break inside a `fn(...)` type; 131 columns left long. §2 |
| **E30** | `e30_set.zm` — a long set literal, a half-broken set, a half-broken map | `$Z --fmt` | **Set fills, map goes vertical** — the colon decides. §2 |
| **E31** | `e31_nest.zm` — a half-broken inner call inside an outer call | `$Z --fmt` | Only the broken list is completed; the outer call is untouched. §2 |
| **E32/E33/E34** | `# [derive]`; empty `{}`/`[]`; a 148-column `use` | `$Z --fmt` | `#` tightened; empties collapsed; the `use` left long. §5, §7, §2 |
| **E35** | `showcase.zm` | `scope_dump.py` via `check_grammar.scopes_of` | 33 of 35 scopes fire; produced the uncovered-text list behind Gap A. Layer 1 |
| **E36** | `g_probe.zm` — `on_error`, `unit`, `T`, variants, a generic user call, `prelude.` | same | Each of Gap A.3–A.6 and A.11–A.13, individually. Layer 1 |
| **E37** | `lsp_drive.py` — a 30-line stdio JSON-RPC harness | `$Z --lsp` | The real `initialize` capabilities, quoted verbatim in Layer 3. |
| **E38** | `lsp_sample.zm` — 32 lines, deprecated fn, struct, enum, shadow, loop binder, bundled call | `semanticTokens/full` | All five token types and all five modifiers; `function`/`struct`/`enum` vanish when the document does not parse; a loop binder is typed `parameter`. Layer 3, Finding 3 |
| **E39** | `shadow.zm`, `lsp_str.zm` | `documentHighlight` ×3, `semanticTokens/full` | Resolution is real and shadow-correct in both features; **but the token layer emits `variable readonly` for a literal label and for `p.x`**. Layer 3, Finding 2 |
| **E40** | a patched copy of the grammar with `\\b` → `\\\\b` in the two generated rules | `check_grammar.main()` against the copy | Returned **0** while `mutable_array_new` lost its scope: the gate is blind to the regression it was written after. Finding 6 |
| **E41** | `site_probe.zm` — `#![experimental]` and `#[derive(Json)]` | `tools/gen_highlight.py` | The module attribute renders plain on ziman.dev; the declaration attribute renders `dim`. Finding 7 |
| **E42** | `websites/ziman.dev/index.html` colour variables | a WCAG ratio script | 7.72 / 7.63 / 6.09:1 light and 8.79 / 8.68 / 5.46:1 dark — all pass. 2026-11-16 F5 |
| **E43** | `lib/ui/controls.zm` | `$Z --fmt \| wc -c` | 539,216 bytes in, 539,216 out: the output cap is 31.1x the largest real file. Finding 4 |
| **E44** | 38 non-`ignore` `ziman` blocks under `docs/syntax/` | `$Z --fmt` per block | 33 would change. Finding 9 |
| **E45** | `health-record-backend-ziman/src`, 343 files | `--fmt --check`, `--fmt --canonical --check` | Both exit 0. Provenance |
| **E46** | `sample.zm`, 32 lines | `--fmt --check`, `--check`, `scope_dump.py`, `semanticTokens/full` | The worked sample table in Part 2. |

---

## Note added when this report was committed

Six of this report's load-bearing claims were re-checked independently before it was committed,
rather than taken on its word. All six hold:

* **35 scopes, not the ~38 the prompt assumed** — `tools/check_grammar.py` prints `35 rules` itself.
* **The semantic-token legend** — `src/lsp.c:1907-1909`: five types, five modifiers including the
  non-standard `mutable`, `"full":true` and no range provider.
* **Finding: the token path does not apply `documentHighlight`'s filters** — `after_dot` appears
  seven times across `src/lsp.c`, including the highlight path at `:1795-1806`, and **zero** times
  inside `handle_semantic_tokens` (`:1911-2000`).
* **Finding: `check_grammar.py` is blind to a broken generated regex** — reintroducing exactly the
  `\b` → `\\b` regression that `fee1bb2e` fixed leaves the checker at **exit 0**.
* **Finding: the 16 MB cap's rationale is stale** — `src/format.c:229` and
  `docs/design/journal/part-01.md:1448` both cite `lib/http/server.zm, 89 KB`, a path that no longer
  exists (the module is eight files under `lib/http/server/`). The largest real file is
  `lib/ui/controls.zm` at 539,216 bytes, so the multiple is 31.1x, as the report says.
* **Repository hygiene** — only this report is untracked, the tracked
  `tools/__pycache__/check_not_yet.cpython-314.pyc` is intact, and the sibling backend's fifteen
  modified files are the maintainer's own.

### One refinement to the `check_grammar.py` finding

The report has the checker's blindness right but understates what protects the file, and the
difference matters for how the finding should be acted on. `make vscode-grammar-check` regenerates
the grammar with `tools/gen_vscode_grammar.py` and then diffs it, and on the reintroduced regression
the generator **silently repaired the file** -- `git diff --exit-code` came back clean because the
regenerated grammar matches HEAD again. So a regression hand-edited into
`ziman.tmLanguage.json` cannot survive a gate run; it is corrected rather than reported.

What that leaves exposed is a bug in the **generator**, which would be written into the grammar, agree
with the diff gate by construction, and be invisible to `check_grammar.py` -- which is exactly how the
original `\\\\b` bug survived until `fee1bb2e`. The question for the maintainer is therefore sharper
than "what if someone reintroduces it": nothing checks that a generated rule matches the text it is
generated from, and `check_grammar.py` is the only tool positioned to.
