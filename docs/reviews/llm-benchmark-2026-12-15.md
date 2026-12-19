# Generation benchmark, 2026-12-15: round 1 is VOID, and the instrument has a hole in it

**This run produces no number.** It was invalidated by its own habit table before it was scored, and
the cause is not in the attempts -- it is in the *agents' system prompt*, which is the one part of
the measurement nothing was watching.

P0-5 of `language-design-review-2026-12-14.md` asked for a re-run because the last one was 63 days
stale. The re-run happened. What it measured was not what it set out to measure.

| | |
|---|---|
| Date | 2026-12-15 |
| Tasks | all 50, `docs/reviews/benchmark/tasks/` |
| Agents | one fresh general-purpose agent per task, Claude Opus 5, 2 tool calls each |
| Prompt | `docs/reviews/prompts/generation-benchmark.prompt.md`, verbatim, identical across all 50 |
| Attempts | `docs/reviews/benchmark/runs/2026-12-15-round1-VOID/` -- kept as evidence, not as a result |
| Instrument self-check | `run.sh reference` → **50 compiled, 50 correct**, before the wave |
| Verdict | **VOID. Do not compare with 2026-10-12. Do not quote the score.** |

## The number, and why it is not a number

**5 of 50 compiled. 5 of 50 correct. 0 missing.** Against 0 and 0 on 2026-10-12.

A five-task improvement in cold generation would be a real result, and for about ten minutes it
looked like one. It is not. Round 1 agents never run the compiler -- they get the task text and
nothing else -- so **no diagnostic can have moved this number.** Diagnostics are what round 2
measures. Something else changed, and the habit table says what.

## The habit table is what caught it

Counted as the number of the 50 attempts containing each form, not occurrences.

| guess | 2026-10-12 | 2026-12-15 | |
|---|---|---|---|
| `fn` for a function | 50/50 | 50/50 | unchanged |
| `let` | **45/50** | **0/50** | ← |
| semicolon-terminated statements | **32/50** | **0/50** | ← |
| `mut` | **23/50** | **0/50** | ← |
| `match` | 6/50 | **0/50** | ← |
| capitalised primitives | 19/50 | 9/50 | |
| `val` | not counted | **39/50** | ← |
| `var` | not counted | **38/50** | ← |
| `print(` | 37/50 | 45/50 | |
| a method call, `x.f()` | 17/50 | 24/50 | *up* |
| `import` | 4/50 | 7/50 | *up* |
| `use` | 0/50 | **0/50** | unchanged |

`let` at 45 of 50 is the signature of a model that has never seen Ziman. `let` at **zero** of 50,
with `val` and `var` at 39 and 38, is the signature of a model that has been told. Four
training-distribution habits went to zero simultaneously. Nothing a language can do to itself does
that to a model that never compiles anything.

## Where the knowledge came from

A single probe agent, spawned the same way as the fifty and allowed no tools at all, was asked what
its context held before it was given any task. It reported Ziman material arriving prepackaged from
three places, and every quotation it gave was then checked against the files themselves:

1. **The user's auto-memory index**, delivered in a system-reminder at the top of every agent's
   conversation. It carries roughly forty Ziman entries. Verified present verbatim: `` `val
   hand_written` DELETED ``, ``a module's `pub val` ``, ``a `var` capture ``, ``a switch arm names
   the variant bare``, `` `substring` not `slice` ``, ``no bare `for {}` ``.
2. **The available-skills listing**, which includes a project skill whose one-line description names
   `ziman --fmt` and the VS Code grammar.
3. **The environment block**, naming the working directory that contains the checkout.

Asked what it would have written from training alone, the probe said `let x = 1`, and said plainly
that the only reason it could answer `val` was that the memory index had handed it to it.

**The dates line up exactly.** The oldest Ziman file in that memory directory is **2026-10-16**. The
clean run is **2026-10-12** -- four days earlier, when the index did not exist. The instrument did
not degrade gradually; it was broken by something that arrived after the only run it has.

## The leak is selective, which is the proof

If the model simply "knew Ziman", every convention would have improved together. Instead the
attempts know exactly what the index says and fail exactly where it is silent:

| in the memory index | in the 50 attempts |
|---|---|
| `val` ×3, `var` ×2 | `val` 39/50, `var` 38/50, `let` 0/50 |
| a `use` import line **×0** | `use` **0/50**, and `import` *rose* from 4 to 7 |
| `concat` **×0** | attempts joined strings with `+` |

The index never shows an import line, so imports stayed at the training-distribution guess and got
*worse*. That is not a model that learned a language. That is a model that read a list of facts.

## What this says about the screen

`screen.sh` greps every attempt for library spellings that exist nowhere but Ziman. It flagged
**one** file, `21-file-write-read.zm`, for `fs.read_text` and `fs.write_text` -- and that flag is a
**false positive**: the task prompt never names those functions, the same file writes `import fs`,
`text.split(...)`, `number.to_text()` and `+` for concatenation, and the agent made exactly two tool
calls, one read and one write, so it opened nothing but its prompt. `fs.read_text` is a guessable
compound name, not a Ziman-only spelling.

So the screen reported one problem that was not real and stayed silent on the one that was.

**The screen checks the output. The contamination was in the input.** It greps what the agent wrote;
it cannot see what the agent was told before it wrote anything. For fourteen months that gap did not
matter, because nothing was telling the agents anything. The gap was always there.

## What a valid wave now requires

The harness's "fresh agent" is not fresh. An agent spawned from a session carrying this project's
memory is the *worst* available subject for this measurement, because the memory is a distilled list
of exactly the facts the benchmark exists to discover the model does not have.

A round 1 is only cold if the generating model's entire context is the task text. That rules out any
agent spawned from a session working on Ziman, regardless of what the prompt forbids -- the prompt
governs what the agent *reads*, and this arrived without a read.

Recorded as the open question rather than answered here, because it changes the instrument: the
generation step probably has to leave the harness and go through a direct API call with a stated
system prompt, which would also make the wave reproducible by someone who is not this session.

**Answered 2026-12-19.** Generation left the harness: `benchmark/generate.py` sends one request per
task carrying exactly `benchmark/system-prompt.txt` and the task's own `prompt.txt` -- no tools, no
files, no memory, no skills, no environment block, no conversation -- and records the model and the
effort rather than assuming them.

The second half matters more than the first, and this report is why. **`screen.sh` checks the output
and the contamination was in the input**, so `benchmark/verify.py` reads the other side: it re-reads
every request body and asserts the context is a system prompt plus one user message, that the message
is the task's `prompt.txt` byte for byte, that the system prompt matches by hash, and that no
Ziman-only spelling appears in either. Contamination was planted four ways to confirm it fails -- a
hint appended to a task, a `tools` array, a second conversation turn, a swapped system prompt -- and
all four are caught. `--dry-run` writes the request bodies and the manifest without calling anything,
so the claim "this context held no Ziman knowledge" is checkable by anyone with no key and no spend.

**No wave has been run through it.** This session had no API credential, so the instrument is built
and audited (50 request bodies written, `verify.py` clean on them and exit 1 on each tampered copy)
but not fired. The number in this report stands as void rather than as replaced.

## What still holds

The instrument's own self-check passed, before and after: `run.sh reference` scores **50 compiled,
50 correct**. Sixty-four days of language change -- full overloading through §19, switch desugaring,
nested `if` patterns, `charset`, byte streams, the terminal module, `lib/ui`, `lib/graphics`, and a
dotted `use` alias added the same day -- have moved nothing under the task set. That is worth having
and is the only number this run earned.
