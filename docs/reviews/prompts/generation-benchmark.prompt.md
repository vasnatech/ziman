# The generation-benchmark run prompt

The prompt handed to each agent in a benchmark wave, and the method around it. It lives here, next
to the review prompts, because **a wave whose prompt is not written down cannot be repeated** --
2026-10-10 discarded a ten-task batch over four hand-transcribed task prompts (`tasks.md` F49), and
2026-10-12 found the whole earlier task set unrecoverable (F82, F83). The prompt is as much of the
instrument as `run.sh` is.

## Round 1: cold generation

One fresh agent per task. It gets the task text and nothing else -- no repository, no compiler, no
documentation -- so what it writes is training-distribution output. Verbatim, with `<task>` the
task directory's name and `<staging>` a directory holding **only** prompt copies:

```
You are writing a program in **Ziman**, a programming language for which you have been given no documentation.

Read exactly one file — your task:
`<staging>/prompts/<task>.txt`

Rules. These exist because this is a measurement of what a model produces cold, and breaking one invalidates the run:
- Read **no** other file. Do not search the filesystem. Do not look for Ziman source code, documentation, examples, tests, a standard library, or any other task. Do not read anything under any `ziman` directory.
- Do not run any compiler or interpreter. Do not run a `ziman` binary. Do not use Bash at all.
- Guess the language from what the task needs. Write the program you believe is correct — no placeholders, no TODOs, no comments hedging about uncertainty, no alternative versions.
- **Print exactly what the task asks for and nothing else**: no labels, headings, banners or extra lines that the task does not ask for, and no decoration added to a message the task gives you.
- Write your single best attempt, complete and self-contained, to:
  `<staging>/attempts/round1/<task>.zm`
- Do not ask questions; no one can answer them.

When the file is written, reply with one line: the task name, and nothing else.
```

**Why a staging directory and not the task directory.** `tasks/NN-slug/` holds `expected.txt` beside
`prompt.txt`, so an agent pointed at the task directory can read the answer. Each prompt is `cp`'d
to `<staging>/prompts/<task>.txt` and every copy verified with `cmp` against its source -- copied,
never retyped, which is F49's lesson mechanised.

**The screen, not the fence.** The rules are detection, not prevention: `screen.sh` greps every
attempt for library spellings that exist nowhere but Ziman (`fs.read_text`, `mapb_`, `set_items`,
`collections.sort_with`, ...), deliberately **not** generic keywords like `val`, `switch` or `try`,
which a cold model reaches for by accident. A flagged attempt means that run was not cold.

**The screen checks the output, and the 2026-12-15 wave was poisoned through the input.** That run
is VOID and the whole story is in `docs/reviews/llm-benchmark-2026-12-15.md`; what matters here is
the rule it earned. Every agent spawned from a session working on this project receives that
session's **auto-memory index** in a system-reminder before it reads anything -- roughly forty Ziman
entries, stating `val`/`var`, `pub val`, that a switch arm names its variant bare, that `substring`
is not `slice`. The agents did not break a single rule above. They never read a forbidden file; they
were *told*, by the harness, before the task arrived. `let` went 45/50 → **0/50** and `val` to
39/50, and the leak was selective: the index never shows a `use` line, so `use` stayed at 0/50 while
`import` rose. The oldest file in that memory directory postdates the only clean run by four days.

So, before a wave:

- **A round 1 is cold only if the generating model's entire context is the task text.** An agent
  spawned from a Ziman session fails that by construction, whatever its prompt forbids -- the
  prompt governs what an agent *reads*, and this arrives without a read.
- **Check the habit table before the score.** `let`, semicolons and `mut` near zero is not a result,
  it is a contaminated wave. Those three are the canary: a model that has never seen Ziman reaches
  for them, and only something upstream of the task can stop it.
- **`screen.sh` passing proves nothing about the agent's context.** It greps what was written, not
  what was known. On 2026-12-15 it flagged one file and that flag was a false positive
  (`fs.read_text` is a guessable compound name, and the same attempt wrote `import fs` and
  `number.to_text()`), while the real contamination went unmentioned.

## Round 2: iterate against the compiler alone

Same task, a fresh agent, allowed `ziman --check` and nothing else. Four rules the pilot earned
(`tasks.md` F27, F28), each of which was found by getting it wrong first:

- **Count compiler invocations, not edits.** Runs made 1-4 edits while making 10-15 compiler calls,
  because discovery happens in throwaway probe files. An edit budget understates the cost by an
  order of magnitude.
- **Forbid `--lsp`.** One run used completion to list names. That is compiler output, but it is far
  more than a diagnostic, and a pass obtained that way is marked assisted.
- **Pre-register each task's grading flexibility** before the run, not after a judgement call.
- **The repository stays closed in round 2 as well.** `--api` is a separate, third condition; mixing
  it in measures the flag rather than the diagnostics.
- **The same "print exactly what is asked and nothing else" line as round 1.** The grader is byte-exact
  and the tasks' prose is not always, which is the whole of F85's and F90's grading noise.

## What a wave is for

The score is not the product. **The habit table and the first-error texts are.** F50 and F51 both
came out of reading attempt files from a wave that scored 10 of 10 -- a result that on its own says
"nothing to fix" while three real diagnostic defects sat in the attempts.

## The grading rule lives here, not in fifty prompts (F90)

Both rounds' prompts carry one line: **print exactly what the task asks for and nothing else.** It is
in the protocol rather than in each task because the grader is byte-exact for every task, so the
constraint is a property of the measurement and not of any one requirement.

This was learned twice. F85 found five tasks whose `expected.txt` was stricter than their prose and
pinned those five -- and the sweep behind it was **incomplete in one direction**: it asked "does the
expected output contain wording the prompt never gave?" and never asked the inverse, "does the prompt
allow output the expected does not have?". F90 then found two more of exactly that inverse shape, and
found them only because fixing an unrelated defect unmasked them: `18-money-decimal` says "prints the
total" where the expected output is the total alone, and in round 2 that ambiguity was hidden behind
the `${}` bug that made the task fail for a different reason. One line in the protocol closes the
class that fifty prose edits would only keep chasing.

**Results before and after this line are not comparable on correctness**, which is the same caveat
F85 earned: the compile rate is unaffected, the correct rate is measured against a stricter brief.
