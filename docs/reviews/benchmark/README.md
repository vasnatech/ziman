# Generation benchmark: 50 tasks

Fifty small programming tasks, each with a prompt, the output a correct answer must produce, and a
reference solution kept well away from the prompt. The question they exist to answer is the one
this language is built around: **what does a model that has never seen Ziman actually produce, and
what does the compiler tell it when that is wrong?**

| | |
|---|---|
| Authored | 2026-10-12, by Claude (Opus 5), in-session |
| Tasks | 50, numbered `01`..`50` |
| Verified | every `expected.txt` is the real stdout of the matching `reference/*.zm`, captured by running it |
| Self-check | `run.sh reference` scores 50 compiled, 50 correct |

## Read this before using it as a measurement

**This is a new instrument. It does not continue the earlier numbers.** The 2026-09-28 and
2026-10-09 benchmark reports in the directory above were run against a different, earlier task set
which is **not in this repository and was not recoverable** -- it lived in a cleared working
directory, which is the whole reason this one exists and is committed. So the famous "0 of 50 cold"
figure belongs to that set. **Nothing here may be compared with it.** Treat results from these
tasks as a new baseline starting at zero.

**The author is not neutral, and that is a real limitation.** These were written by a model that had
spent a long session inside Ziman's internals -- fixing the formatter, the type checker, the editor
grammar and the language server. Someone who knows where the sharp edges are cannot help but choose
tasks that sit near or away from them, so a headline number from this set partly measures the task
selection. Two deliberate counterweights: every task is phrased as a **realistic requirement** ("count
word frequencies", "validate a registration", "page a list") rather than as a probe of a known
failure mode, and coverage was driven by **library surface** -- strings, arrays, maps and sets,
sorting, structs, enums, `Option`, `Result`, JSON, CSV, TOML, YAML, regex, crypto, dates, files,
SQLite, processes, concurrency, iterators, bigint, decimal, bits -- rather than by difficulty. It is
still an author-biased set and a genuinely independent one would be worth more.

**Authoring found friction, which is itself a result.** Writing the fifty reference solutions took
several wrong turns that a reader should know about, because a cold model will hit the same ones:
sorting is `collections.sort_with` and not a `sort_by` (three attempts to find); `map_keys` returns a
`Set` that needs `set_items` before it can be sorted, which was discoverable only by grepping
`lib/core/metrics.zm`; a `switch` used as a value needs an annotation when an arm yields an empty
array literal; `switch` is exhaustive with **no** default arm, so `_` is not a wildcard; and
`number.format_number` takes a pattern through `parse_pattern` rather than a struct literal. None of
these is a defect. All of them are what `ziman --api` exists for.

## How a round 1 is generated -- and why not by an agent

**Rebuilt 2026-12-19.** Round 1 measures what a model writes with no knowledge of Ziman. It was run
by spawning agents from a working session until the 2026-12-15 wave proved that does not measure
that: `let` fell from 45/50 to 0/50 while `val` and `var` arrived at 39 and 38 -- four
training-distribution habits going to zero at once, in a model that never compiles anything. A probe
agent given no tools reported the cause: the user's auto-memory index arrives in a system-reminder at
the top of every agent's conversation, carrying roughly forty Ziman entries. The oldest file in that
memory directory is 2026-10-16; the last clean run is 2026-10-12.

A round is only cold if the generating model's **entire context is the task text**, and an agent
cannot promise that however the prompt is worded -- the prompt governs what an agent *reads*, and
this arrived without a read. So generation left the harness:

```
./generate.py attempts/                 # one API call per task; writes NN-slug.zm
./generate.py attempts/ --dry-run       # writes the request bodies and manifest, calls nothing
./verify.py attempts/                   # checks the INPUT carried no Ziman knowledge
./run.sh attempts/                      # scores them, as before
```

`generate.py` sends exactly a fixed `system-prompt.txt` and the task's own `prompt.txt` -- no tools,
no files, no memory, no skills, no environment block, no conversation. It needs `pip install
anthropic` and a credential (`ANTHROPIC_API_KEY`, or `ant auth login`). It records the model and the
effort rather than assuming them, because a wave is comparable only with another on the same pair.

**`verify.py` is the other half, and it exists because `screen.sh` cannot do this.** The screen greps
the attempts for Ziman-only spellings: it checks what the model *wrote*, and this contamination was
in what the model was *told* -- so it reported one problem that was not real and stayed silent on the
one that was. `verify.py` re-reads every request body and asserts the context is only a system prompt
and one user message, that the message is the task's `prompt.txt` byte for byte, that the system
prompt matches by hash, and that no Ziman-only spelling appears in either. A hit in a *task* prompt is
reported for judgement (a task may legitimately say "parse this CSV"); a hit in the *system* prompt
fails outright, since no task can justify one.

Tested by planting contamination: a Ziman hint appended to a task, a `tools` array, a second
conversation turn, and a swapped system prompt. All four are caught, and `verify.py` exits 1.

**No server-side refusal fallback is set, deliberately.** The standing advice for this model is to
enable one; a benchmark must not. A fallback would answer with a *different* model and the run would
report that number under this model's name -- the exact class of error this rewrite removes. A
refusal is recorded as a refusal.

**`--dry-run` is what makes the claim auditable.** It writes `requests/NN-slug.json` and
`manifest.json` and calls nothing, so "this context held no Ziman knowledge" can be checked by anyone
with no key and no spend. Every run writes those files too, before each call rather than after, so a
crashed run still leaves its input auditable -- the property the old flow never had.

## Layout

```
tasks/NN-slug/prompt.txt     the task, exactly as a model should receive it
tasks/NN-slug/expected.txt   stdout a correct answer prints, byte for byte
reference/NN-slug.zm         a working answer -- NOT to be shown to anyone being measured
system-prompt.txt            the only instruction a round-1 model receives besides the task
generate.py                  one direct API call per task; --dry-run writes the bodies only
verify.py                    checks a run's INPUT for contamination; exits 1 on any
run.sh                       scores a directory of attempts
screen.sh                    greps the attempts' OUTPUT for Ziman-only spellings
```

A run leaves `attempts/manifest.json` (model, effort, API/SDK versions, prompt hashes, per-task stop
reasons and token counts), `attempts/requests/` (the exact bodies sent) and `attempts/raw/` (each
reply before the code fence was stripped, so an extraction can be re-judged without re-spending).

**`reference/` is separate from `tasks/` on purpose.** An agent must be handed the *contents of
`prompt.txt`* and nothing else. Pointing one at a task directory, or at this directory, hands it the
answer and the run is worthless. The split makes that an explicit mistake rather than an easy
accident.

**Hand the prompt over by path or by file, never by retyping it.** On 2026-10-10 a ten-task wave was
discarded because four prompts had been hand-transcribed and diverged from their source
(docs/reviews/tasks/ F49) -- and discarding only the four would have left a tainted comparison, so
all ten were re-run. The prompts are files for this reason.

## Running it

```
docs/reviews/benchmark/run.sh <attempts-dir> [ziman-binary]
```

`<attempts-dir>` holds one file per task named after the task directory -- `04-fizzbuzz.zm`. A task
with no attempt counts as **missing** rather than being skipped quietly, so a half-finished run
cannot score like a complete one.

**The grader is byte-exact, and the tasks' prose is not**, so whoever is being measured has to be
told that: the run prompt carries one line, "print exactly what the task asks for and nothing else".
Without it a program that prints `Total: 25.50` for a task asking it to "print the total" scores as
wrong, which is the instrument's fault and not the model's -- seven tasks across F85 and F90 were
scored that way before the line existed.

Two numbers come out and they answer different questions. **compiles** is `ziman --check`: did the
model write Ziman the compiler accepts. **correct** is stdout against `expected.txt`: did it answer
the question. The earlier waves found these diverge sharply, so neither number means much alone.

To confirm the instrument itself still holds:

```
docs/reviews/benchmark/run.sh docs/reviews/benchmark/reference
```

That must report 50 compiled and 50 correct. If it does not, a language or library change has moved
under the task set, and **the tasks are what need revisiting, not the result** -- an `expected.txt`
is a record of what Ziman did on 2026-10-12, not a specification of what it should do.

## What a run does and does not establish

It establishes what a model produces cold, and whether the diagnostics move it toward an answer when
it iterates. It does **not** establish that Ziman is easy to learn for people, that these fifty tasks
represent backend work in proportion, or that a score here transfers to a program of real size -- the
reference backend is 13,000 lines and nothing in this set is longer than forty.

Three tasks touch the world outside the process (`21` writes a file, `35` an SQLite database, `37`
runs `echo`), all under `/tmp` with fixed paths, and `31` starts threads. Nothing uses the network,
the clock or a random source, so every expected output is deterministic.
