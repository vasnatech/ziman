# Writing Ziman

For an agent with a task in this language. Everything here is a command you can
run; nothing in this file is a fact you have to take on trust, which is
deliberate — a document that restates the standard library goes stale, and the
compiler does not.

The one habit that matters: **Ziman is a language you can ask.** It will tell
you what exists, whether what you wrote is right, and what it costs, before
anything runs.

## Before you write a helper, ask whether it exists

```sh
ziman --api                 # every bundled module, by name
ziman --api fs              # one module: its pub types and signatures
ziman --api builtins        # callable from any program, with no `use`
ziman --api path/to/mine.zm # your own module, same notation
```

Start with `--api builtins`. `len`, `contains`, `push` and `snapshot` are
polymorphic and work on arrays, maps, sets, strings and the Mutable kinds, so
grepping the tree for a function that does what you want will not find them —
there is nothing to find, and you will write a fourth copy of something the
language already has.

`--api` is the authority on what is bundled. Do not count the modules from any
list in the repository: `Makefile`'s own `CORELIB_MODULES` has 91 names while
`--api` prints 97, because the two are not the same question.

## Check before you run

```sh
ziman --check file.zm            # load and type-check only
ziman --check --json file.zm     # {"ok":true}, or one JSON object per error
```

`--json` gives you `severity`, `phase`, `file`, `line`, `col`, `context` and
`message` per diagnostic, one object per line on stderr. Parse that rather than
the human text, which is written to be read and is allowed to change.

A check is cheap: 7 ms for a small program on this machine, and about 100 ms
for one where `#[derive]` has to run its generators. Run it after every edit;
there is no reason to find a type error by running a program.

## Ask what it may touch

```sh
ziman --check --deny net,process,fs-write file.zm   # refused here if it can reach any of them
ziman --deny all --allow-write out file.zm          # runs computing, printing, writing under out/
ziman --capabilities                                # the classes, and which natives are in each
```

Whoever runs your program may run it like this, and the check happens before it starts: a
`capability` error (its own `phase` under `--json`) at every call that can reach a denied class,
naming the function, the path to the native and the flag that would allow it. If you are told a
run denies something, check against that flag rather than finding out at run time. Importing a
module is not a refusal -- `use fs` to read is fine under `--deny fs-write` -- only reaching
the native is. `docs/syntax/system.md` has the rules for `--allow-write` and `--allow-read`.

They may also ask for a receipt: `ziman --receipt r.json file.zm` writes, when the run ends, every
file, host, child, variable name and clock read it made -- each once, with a count -- and every
attempt the policy refused. It is the evidence of what your program did, so give it nothing to
explain: touch only what the task needs, and expect a refused attempt to be read as the most
important line in it. Values of environment variables never appear in it; their names do.

## Then ask what it costs

```sh
ziman --lint --check file.zm     # exit 1 if there are findings
```

`--check` type-checks, `--lint` is the other half: shapes that are correct and
expensive, which a type checker has nothing to say about. The rule that exists
because an agent wrote it:

```
warning: 'snapshot(seen)' copies the whole MutableArray, and 'contains' reads
one directly -- drop the snapshot
```

Both calls are correctly typed. Both return the same answer. One of them copies
a growing buffer once per item: measured at 103 seconds against 0.8 for 20,000
items, and 1.3 against 0.08 for 5,000, because the cost is quadratic. A test
suite will not catch it either, since fixtures are small and at five items a
copy costs nothing.

It also keeps the spelling short, because the next agent copies what you write.
Where an `Option` type is already stated -- a `return`, an annotated `val`, a
field, an argument -- write the value bare and it is wrapped for you:

```
warning: 'Option<Rect>.Some(whole)' -- the return type already says
Option<Rect>; write 'whole'
```

`Option<Rect>.Some(whole)` is for where nothing says the type, such as an
unannotated `val`.

Do not put an `Option` inside a map or a set: `Map<string, Option<int>>` has
two ways to say "nothing" (no key, and a key holding `None`). Leave the key
out, or name the states with an enum value.

## Three refusals you will meet

**`push(arr, x)` as a statement.** Arrays, maps and sets are *values*. `push`
does not modify its argument, it answers a new collection, so discarding that
answer is a call that does nothing:

```
type error: the [string] returned by 'push' is discarded, and 'push' does not
modify its argument -- arrays, maps and sets are values, so assign the result
back ('arr = push(arr, ...)'), or build one up with MutableArray/MutableMap
('val _ = ...' discards on purpose)
```

Write `arr = push(arr, x)`, or use `MutableArray` when you are building
something up in a loop.

**`var` where nothing is reassigned.** `warning: 'var n' is never reassigned;
declare it with 'val'`. Default to `val`.

**No implicit coercion, anywhere.** An `int` is not a `float` is not a
`string`. The message names the conversion you want.

## See what the compiler wrote for you

```sh
ziman --emit-derived --check file.zm
```

`#[derive(Json)]`, `#[derive(Row)]` and the rest generate Ziman, not C, and
this prints it. If a derived function is not behaving as you expect, read what
it actually says rather than guessing at the generator.

A derived JSON decoder ignores keys it does not know, so a misspelled key on an
`Option` field reads as `None` without a word. Write
`#[derive(Json(closed: true))]` on a type whose input you control, and a stray
key is refused by name: `unexpected key 'strtDate' -- did you mean 'startDate'?`.

`#[derive(Json(schema: true))]` adds `<type>_json_schema()`, the JSON Schema of
exactly what the decoder accepts. Hand it to a model as a tool's `input_schema`
rather than writing one by hand that drifts from the decoder; for strict tool
use, derive `closed: true` too and pass it through `json.every_property_required`.

## Formatting is settled, not a matter of taste

```sh
ziman --fmt --write file.zm      # rewrite in place
ziman --fmt --check file.zm      # list what would change, exit 1
```

Do not hand-align anything. `--fmt` decides, and this repository's gate holds
every bundled file to it.

## Where to read, in order of how much time you have

| | |
|---|---|
| `docs/CHEATSHEET.md` | the whole syntax on one page |
| `docs/TUTORIAL.md` | start here if you have not seen the language |
| `docs/syntax/` | the specification, by topic |
| `docs/CORELIB.md` | the bundled library, generated from its sources |
| <https://ziman.dev/playground> | run a snippet in a browser, no install |

## If you are changing this repository

```sh
make                # build ./ziman
make check-fast     # the gate: fixtures on two builds, unit tests, the docs guards
```

`make check-fast` is what the pre-push hook runs and what CI runs. A change
that does not pass it is not finished. Generated files — `docs/CORELIB.md`, the
library map, the highlighted blocks on the website — are regenerated by their
own targets and **committed**, so the gate compares the worktree to `HEAD`: if
a guard fails on a file you have just regenerated, stage it and look again.

The language fixtures live in `tests/lang/`. A fixture is `name.zm` plus
`name.out` (exact stdout), `name.err` (a substring of stderr) or `name.diag`
(the `--json` diagnostics, asserting *where* an error lands). Adding one is
usually the cheapest way to pin behaviour you care about.
