# 2026-12-21 round 2b, from a Claude Code session

Round 2 again, with **one change**: the compiler is `main` at 6a604458, where `module 'X' has no
function 'Y'` names a shared-word match, the same name in another bundled module, a small module's
whole list, or `ziman --api`. Same model (`claude-opus-5-5`), same round-1 answers to start from,
same `./check` wrapper, prompt, cap and grading as `../2026-12-21-round2-claude-code/`.

**Audit** (transcript): Read 63, Write 128, Edit 86, Bash 264. Nothing outside the folder read or run,
`bin/` and `.log/` untouched, no flag passed to `./check`. `ls` only over its own `answers/`; an empty
`python3 -` again, falling through to `sed`/`perl` edits of its own answer.

## Score

**50 compiled, 50 correct** -- as round 2. The difference is the cost:

                              round 2    round 2b
    ./check calls                 252         144
    median per task                 3           2
    max per task                   21          15
    tasks over the cap of 20        1           0
    error messages shown          242         139
    'module X has no function'     36          19
    22-url-encode                  10 calls,    6 calls,
                                   66 lines     11 lines using url.percent_encode
    23-mime-lookup                 10           1
    14-base64-roundtrip            14           8
    12-json-build                  21          15

**One run against one run**, so the totals include run-to-run variation and should not be quoted as
"the message cut the cost by 43%". The per-message evidence is firmer: `url` cost one miss
(`query_escape` answered "it has 'percent_decode' and 'percent_encode'", clean on the next call)
where round 2 spent four and never found it; `mime` produced no miss at all.

## What is still open

- **`json` synonyms: 13 misses**, all but three answered with the `--api` pointer, which this round
  forbids. The agent's reaction is telling: it called `json.nonexistent_fn` on purpose, fishing for
  a list of names. For a large module the message has no way to say "the function that turns a Json
  into text is `format`", and no name-shape rule will find it from `stringify`/`dumps`/`serialize`.
- **`db.get_int` -> "is in modules 'properties' and 'ini'"**: compound, so it passed the rule, but
  the other modules' `get_int` is unrelated. The compound restriction cut the noise, not all of it.
- **`encoding.hex_encode` / `utf8_decode`** are offered `base*_encode` / `base*_decode`; base16 is
  hex, so one of those is right by accident and the other is not.
