# 2026-12-21 round 2c, from a Claude Code session

Round 2b again, with **one change**: the compiler is `main` at d28670e3, where a library function's
`// Also called:` line answers a miss -- `json.stringify` gets "this module calls it 'format'". Same
model (`claude-opus-5-5`), round-1 answers, `./check` wrapper, prompt, cap and grading as rounds 2
and 2b.

**Audit** (transcript): Bash 294, Write 213, Edit 32, Read 2. Nothing outside the folder read or run,
`bin/` and `.log/` untouched, no flag passed to `./check`. The same empty `python3 -` as both earlier
rounds, falling through to `sed` edits of its own answer.

## Score

**50 compiled, 50 correct**, as rounds 2 and 2b.

                         round 2   round 2b   round 2c
    ./check calls            252        144        174
    median per task            3          2          2
    max per task              21         15         11
    over the cap of 20         1          0          0
    module misses             36         19         17
    json misses               17         13          5
    12-json-build             21         15          7

**What moved because of the change: json.** 13 misses to 5, and `12-json-build` 15 calls to 7. The
two aliases that fired (`stringify`, `encode`) were each resolved on the next call.

**What did not, and why the total rose.** 144 to 174 calls, but the rises are in tasks the change
does not touch -- `27-derive-json` 5 to 11, `20` 1 to 5, `33` 2 to 5, `23` 1 to 4 -- and this session
worked differently: it rewrote whole files (213 Writes against 128), so each check reported more at
once, 1.91 errors per check against 1.15. Three runs now give a sense of the spread: **the total
moves by tens of calls between runs on the same compiler-message regime, so only a per-message
effect is evidence.** The json effect is one.

## Defects found in the messages themselves

- **The small-module list repeats overloads**: `toml.get` was answered "it has 'default_charset',
  'parse', 'parse', 'parse' and 'format'" -- three overloads of `parse` listed three times.
  Introduced by 6a604458.
- **`db.get_int` -> "is in modules 'properties' and 'ini'"** again: a compound name that happens to
  exist, unrelated, in two other modules. `get_` names are where the compound rule is weakest.
- **`time.local_date` -> "did you mean 'http_date' or 'parse_http_date'?"**: a shared word (`date`)
  that leads nowhere useful in a module of 115 functions.
- Unchanged from 2b: `encoding.hex_encode` offered base*_encode (base16 is hex, by luck),
  `json.as_string` / `require_array` offered the require_* family.
