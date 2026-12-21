# 2026-12-21 round 2, from a Claude Code session

Round 2 of the cold run in `../2026-12-21-round1-claude-code/`: a **fresh** session started from
those fifty round-1 answers and iterated against the compiler alone. Not a `generate.py` run.

## Setup

- **Model:** `claude-opus-5-5` (from the session transcript), default effort. A fresh Claude Code
  session in an empty folder outside every repository (`~/cold-bench-2026-12-21-round2/`).
- The folder held `tasks.md` (as round 1), `answers/` (the round-1 answers), `probes/`, and `./check`:
  a wrapper that type-checks **one `.zm` file**, refuses every flag (so no `--api`, no `--lsp`), and
  logs every call itself (`CHECKS.log`). The compiler was a **copy** of `./ziman` at `main` 4201a0fe,
  in the folder's `bin/`, so nothing pointed back at the repository.
- **Pre-registered:** byte-exact grading with no flexibility; the prompt carried "a program must
  print exactly what its task asks for and nothing else" (round 1's did not, so correctness is not
  comparable between the rounds -- compiling is); a cap of **20 `./check` calls per task**, probes
  included; starting from the round-1 answer rather than from scratch (October's round 2 started
  from scratch and had no cap -- task 01 alone took 64 calls then).

## Audit, from the transcript and the wrapper's own log

262 tool calls, all `Bash`: `cat`/`sed`/heredocs to read and write its own answers and probes, and
`./check`. Nothing outside the folder was read or run; `bin/` and `.log/` were never touched; no
flag was ever passed to `./check`. **One technical break:** a single `python3 -` with an empty script
that fell through to a `sed` edit of its own answer -- no effect on what it knew.

## Score

`run.sh` against ziman `main` on 2026-12-21: **50 tasks: 50 compiled, 50 correct, 0 missing.**

Checked for hard-coding, because the grader is byte-exact and a model can compute an answer in its
head: every answer whose source contains expected lines as literals was read. All are the task's own
data or messages (e.g. `26-defer-order`, which is *meant* to print literals in deferred order);
`17-bigint-factorial` computes with `bigint`, `12-json-build` builds a `json.Json` and formats it.

**252 `./check` calls** across 50 tasks: median 3, maximum 21 (`12-json-build`, the one task over
the cap). Against round 1's 0 of 50, the compiler's messages alone took the same model to 50 of 50.

## The finding: the most frequent message is the one without a hint

242 error messages were shown. The most frequent single shape:

    36  module 'X' has no function 'Y'        -- 4 of them with any hint

    by module: json 17, encoding 6, mime 5, url 4, codec 1, crypto 1, time 1, sqlite 1

Compare `call to undefined function 'println' -- did you mean 'print'?` (25 times, every one with a
suggestion). For a module function there is neither a suggestion nor a list of what the module has,
so the agent guessed names in a loop: `url.encode`, `url.query_encode`, `url.encode_query`,
`url.query_escape`, `encoding.url_encode`, `encoding.query_encode` -- and `encoding.percent_encode`,
**the right name in the wrong module**. The real function is `url.percent_encode`. It never found
it, and wrote 66 lines of percent-encoding by hand instead (`22-url-encode.zm`). `json` cost 17
misses and is why `12-json-build` alone ran past the cap.

So the one change this round points at: give `module 'X' has no function 'Y'` the same
"did you mean" the plain-function message already has -- and the same name found in *another*
bundled module would have answered `encoding.percent_encode` outright.
