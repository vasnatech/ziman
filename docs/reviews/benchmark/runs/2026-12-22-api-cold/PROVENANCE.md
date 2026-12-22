# 2026-12-22 cold run, from `generate.py`

**The strict baseline**: fifty independent API calls, each holding only `system-prompt.txt` and one
task's `prompt.txt`. No tools, no files, no memory, no Claude Code system prompt, no earlier answer
to follow -- the two differences that kept round 1 (2026-12-21, a Claude Code session) from being
this.

- **Model:** `claude-opus-5-5`, effort medium, `max_tokens` 16000, SDK 2.23.0 -- from
  `manifest.json`, not assumed. Authenticated with an `ant auth login` sign-in, no API key.
- **`verify.py`:** 50 request bodies checked against `tasks/` and `system-prompt.txt`; no
  contamination found. `requests/` holds every body exactly as sent.
- **Every call ended `end_turn`**: 50 written, 0 refused, 0 errored.
- **Usage** (summed from `manifest.json`): 11,314 input and 19,897 output tokens; output per task
  156 / 320 / 2,077 (min / median / max). **Cost $0.44**, read by the user from the console.

## Score

`run.sh` with the compiler at ziman `main` (fb365af7): **50 tasks: 1 compiled, 1 correct, 0
missing.** The one is `26-defer-order`: `fn`, `print` and `defer` written as in Go, which Ziman
happens to share. `screen.sh`: 50 screened, 0 flagged.

## Where each answer stops (first error, `FIRST-ERRORS.txt`)

    12  'let'                       (Ziman: val / var) -- 10 of them at the top level of a script
     6  'import'                    (Ziman: use)
     5  ';' ending a statement
     4  a lowercase type name -- 'str' for string
     2  '..=' inclusive range
     2  '|' closures or bitwise or
     2  '@' attributes
    16  ten smaller shapes

## Against round 1 (same tasks, same model, a Claude Code session)

    files using     round 1 (Claude Code)   this run (API, no tools)
    fn main                  50                    37
    let                      37                    47
    import                   23                     7
    println                  49                    11
    .unwrap()                14                     0
    ; line endings            0                     6

**The same model guesses a different language depending on where it is asked.** Inside Claude Code
it wrote Rust: `fn main` in every file, `println`, `.unwrap()`, `import`. Over the bare API it
writes something closer to a scripting language -- 13 of 50 have no `main` at all, just top-level
`let` statements, `print`, `str` -- which is why the first error moved from `import` (20 in round 1)
to `let` at the top level (10 here). Both score the same: with no knowledge of Ziman, essentially
nothing compiles. So the score is not the finding; **which habits arrive first is**, because those
are the messages the compiler has to be best at. Top-level `let` already gets a message naming
`val`.

One run each: whether 1/50 against 0/50 is a difference or noise needs repeats, and at $0.44 a run
those are cheap.
