# `#[derive]`'s super-linear cost in field count — measured, isolated, declined (2026-12-15)

Item (c) of §5.8 in `docs/reviews/c-implementation-review-2026-12-15.md`, which raised it and said
plainly that it had **not** isolated which term is super-linear. This is that isolation, and the
argument for leaving it alone.

## What it is

`--check` on one `#[derive(Json)]` struct, by field count, against the same struct with the
attribute removed:

| fields | with `#[derive(Json)]` | plain struct |
|---|---|---|
| 1,000 | 0.47 s | — |
| 2,000 | 1.00 s | — |
| 4,000 | 2.29 s | **0.02 s** |
| 8,000 | 7.70 s | — |

So the whole cost is the derive, and it grows at roughly N^1.3 to N^1.75 — mild, and worsening with
size rather than holding one exponent.

## Where it is not

Two measurements narrow it, and both were missing from the review:

**It is not the volume of generated code.** The emitted source grows cleanly linearly: 674 KB at
1,000 fields, 1,377 KB at 2,000, 2,783 KB at 4,000.

**It is not re-checking what was generated.** `--emit-derived` alone costs what `--check` costs, to
within noise, at every size:

| fields | `--emit-derived` | `--check` | difference |
|---|---|---|---|
| 1,000 | 0.53 s | 0.53 s | 0.00 |
| 2,000 | 0.96 s | 0.93 s | -0.03 |
| 4,000 | 2.37 s | 2.37 s | 0.00 |
| 8,000 | 7.79 s | 7.80 s | 0.01 |

The super-linear term is therefore **inside the generator**, which is a Ziman program
(`lib/core/derive_json.zm`, 1,053 lines) run by the tree-walking interpreter — not in the C, and not
in the compiler's own passes. `ziman --lint` over it reports nothing new: the one `snapshot` it
flags, `template.zm:440`, carries a `lint-ok` annotation with a bounded reason and is the
duplicate-name check over a sheet's templates.

## Why it is declined

**The largest struct in three repositories is 360 fields** (health-record's backend; ziman's own
biggest is 102, the frontend's 175). At that size the derive costs **0.19 s**, measured three times,
against 0.00 s without it. At 200 fields it is 0.04 s over the floor.

So the shape only bites at thousands of fields on one struct, which is not a thing anyone writes and
not a thing a generator writes either. Against that: the fix means profiling a Ziman program through
the interpreter and rewriting part of a 1,053-line generator, where the interpreter's own speed is a
stated v0 limitation that a faster generator would not change.

**This is recorded rather than done** so the next reader does not re-derive the same four
measurements before reaching the same conclusion — and so that if someone ever does meet it, they
start from "it is in the generator, not the checking, and not the output size" rather than from
scratch.

**What would change the decision:** a real struct past about a thousand fields, a generator that
emits one, or a derive that lands on the same shape with a worse constant. None exists today.
