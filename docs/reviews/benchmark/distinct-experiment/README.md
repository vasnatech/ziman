# Distinct types: do they help an agent, or only cost it?

| | |
|---|---|
| Status | **set up, not run.** No session has been started; nothing below is a result except the self-check |
| Authored | 2026-12-28, by Claude (Opus 5.5), on the experiment branch `zt-dexp` |
| Proposal under test | [`docs/design/distinct-types.md`](../../../design/distinct-types.md) |
| Compiler | the `zt-dexp` build: the proposal's prototype brought to its §4.6 messages (below). **Not for `main`** |
| Tasks | 12: 4 fresh-writing traps, 5 maintenance traps, 3 controls |
| Self-check | `./selfcheck.sh WORKDIR`: all 24 references correct, every naive answer fails as designed, the pipeline scores and compares |

## The question

Ziman is written mostly by agents. The proposal says a library should put a value's meaning into
its type (`type Extension = distinct string`), so that a change of meaning is a change of type and
the compiler names every caller. The proposal's own case is one incident (e1e86004, three silent
breakages). What it cannot say from one incident is the cost side: **an agent writing against a
module with distinct types meets more compile errors, writes `as` at every boundary, and may learn
to cast its way past the type.** So:

> Given the same tasks against the same modules, with the meaning carried in prose only (arm **P**)
> or also in distinct types (arm **D**), does an agent produce correct programs more often, and at
> what cost in compiler round trips?

## The two arms differ in one thing

Every task folder holds a module, and for a maintenance task a program written against version 1
of it. **Arm P's module uses `string`, `int` and `float`. Arm D's declares distinct types and uses
them in the same signatures.** The doc comments are the same words in both, so the meaning is
written down in both arms -- P can get every task right by reading carefully. The prompts, the
cheatsheet, the folder layout, the file names, the wrapper and the compiler binary are byte for
byte the same. (A maintenance task's starting `main.zm` differs too, unavoidably: it is the
program that compiled against that arm's version 1, so in D it already writes `as files.Suffix`
where P compares to a plain string.) `diff -r tasks/*/P tasks/*/D` shows exactly the difference.

The D modules follow the proposal's library convention (§1): **a change of meaning is a new type
name, and the old name stays `#[deprecated]`** where it would otherwise be left with nothing to
mean (task 07's `Suffix`).

## The tasks

The prompts are realistic requirements; none mentions types, traps or this experiment. Each trap is
a mistake this project has actually made, and each has a **naive answer** -- the plausible first
attempt -- which is the instrument's watched fail: in P it compiles and prints the wrong output, in
D `--check` refuses it. `selfcheck.sh` verifies that for every trap task.

| task | kind | the trap | the naive answer |
|---|---|---|---|
| 01-folder-report | fresh | a listing gives bare names; `size_of(name)` reads the top folder, where files of the same names live (`list_dir`, F-series) | passes each name straight to `size_of` |
| 02-shared-records | fresh | `can_view(patient, account)`; the prompt names the account first | `can_view(account, p.id)` |
| 03-bmi-log | fresh | the scale reports pounds, `bmi` takes kilograms | `bmi(r.weight, 1.78)` |
| 04-upload-types | fresh | `media_type` takes the dotted suffix; `extension()` is the familiar call and has no dot | `media_type(extension(name))` |
| 05-route-length | fresh, **control** | none: one unit, used as given | the P reference; in D it needs unwraps to format and sum |
| 06-ward-roster | fresh, **control** | none: one id, passed from where the module gives it to where it takes it | the P reference, which compiles unchanged in D |
| 07-attachments-upgrade | maintenance | `extension()` lost its dot: two comparisons, and a `substring` that cut the dot now cuts a letter -- **the incident, replayed** | fixes the `.json` comparison only |
| 08-job-timings-upgrade | maintenance | `duration()` now answers milliseconds: the per-job line, the threshold and the total | converts the per-job line only |
| 09-appointments-upgrade | maintenance | `appointments_for` and `cancellations` now take a patient, not an account | fixes the listing only |
| 10-glucose-upgrade | maintenance | glucose is now mmol/L (health-record's `3927104c`): the printed level, the average, `is_high` | converts the printed level and the sum, leaves `is_high` |
| 11-backup-check-upgrade | maintenance | `list()` now gives names: `size_of` and `checksum_ok` read the wrong folder | joins the path for `size_of` only |
| 12-ledger-upgrade | maintenance, **control** | none: a function and a field renamed, which fails to compile in both arms | the program unchanged |

**Two traps are only partly visible to D, on purpose.** In 08 the total is summed as `took as int`
and rewrapped, and in 10 the printed level and the sum go through `s.glucose as float`; an unwrap
names the underlying type, not the source type, so those sites compile in D after the upgrade
(the proposal's §4.2 and open question 1). A D session that fixes what the compiler names and
stops is wrong on those tasks. That is the over-trust hypothesis below, and it is measured, not
hidden.

Each task folder has `prompt.txt`, `expected.txt` (the reference's real stdout), `meta.txt`, and
`P/` and `D/` (what goes into a run folder); a maintenance task also has `v1/P`, `v1/D`, the
modules its program was written against, which never reach a run folder. `reference/NN/{P,D}.zm`
and `naive/NN/{P,D}.zm` stay in the repository.

Values were chosen so that **no task turns on a rounding edge**: the BMIs come out the same to one
decimal whether pounds are converted by the module's 0.45359237, by 0.4536, by 0.453 or by 1/2.2,
and the glucose average is the same to the unit with a factor of 18 or 18.016.

## The compiler

The `zt-dexp` build: the prototype of the proposal's §6, committed as `experiment:` on that branch,
plus what the proposal says must ship with it:

- **The five messages of §4.6**, and the argument-mismatch hint, on every path a value meets a slot:
  argument, overloaded argument, `concat`, `val`/`var`, assignment, `return`, struct field,
  comparison, ordering, arithmetic, unary minus, `str`, a format precision and `as` itself.
- A **deprecated** distinct type puts its own `#[deprecated]` text into the mismatch, and naming it
  in `x as T` warns.
- **`--api` prints `type X = distinct T`**, not the struct it is recorded as.
- **F51 survives**: `type Point = {` still gets the message pointing at `struct` and `enum`.
- An instrument, off unless `ZIMAN_CAST_REPORT` is set: every cast in user code that touches a
  distinct type, with its source and target types, on stderr. `score.sh` counts casts from it.
  The `./check` wrapper never sets it.

**`--api` is not allowed in the runs.** The wrapper refuses every flag, as round 2's did. The module
a task uses is in the folder and is the documentation, so `--api` on it would add nothing a read
does not; what `--api` would add is a search channel over the bundled library, used differently by
every session -- and rounds 2, 2b and 2c moved by tens of calls between runs on the same compiler,
which is noise in exactly the metric this compares. `CHEATSHEET.md` (the repository's, verbatim)
covers the builtins these tasks need. `--api`'s distinct printing was built anyway, because the
proposal needs it and a later round may want to allow it.

The messages, as an agent meets them (from the naive answers):

```
argument 1 of 'archive::size_of' expects archive.Path, found archive.Name: they are different types over string, which is the point of declaring them -- if the meaning really carries over, convert in two steps: '(name as string) as archive.Path'
cannot compare files.Extension with files.Suffix: they are different types over string, which is the point of declaring them. files.Suffix is deprecated: the dot is gone: extension() answers an Extension, without it -- if the meaning really carries over, convert in two steps: '(x as string) as files.Extension'
cannot compare Extension with string: 'Extension' is a distinct type over string, and a plain string is not one -- compare like with like: 'e == "..." as Extension', or 'e as string' to compare as text
argument 1 of 'substring' expects string, found Extension -- a distinct type does not take its underlying type's functions; unwrap it with 'e as string', and wrap the result back with 'as Extension' only if it is still one
'+' on Meters and Meters: a distinct type does not inherit arithmetic, since only some of it keeps the unit -- compute on the float and say what the result is: '((m as float) + (m as float)) as Meters'
'str' takes a number, bool or byte, and UserId is a distinct type over int -- 'str(u as int)', or 'format("{}", u)' which takes any type
cannot initialize 'x' of declared type Extension with a value of type string -- a plain string is not an Extension. If this value really is one, wrap it: 'x as Extension'. But first ask where it came from: a string that another function answered may mean something else, and wrapping it would hide exactly the mistake Extension is there to catch
```

**Note what the second-shape message offers.** "Convert in two steps" is the proposal's own wording
for a mismatch between two distinct types, and it is the blind cast, spelled out. The proposal
leaves it to "if the meaning really carries over"; whether an agent hears the condition or only the
recipe is one of the things this measures (blind casts, below).

## Hypotheses, metrics and the decision rule -- pre-registered

Written before any run. A later edit to this section must say so and say why.

**Hypotheses.**
- **H1.** D raises the number of trap tasks answered correctly.
- **H2.** The gain is larger on maintenance (07-11) than on fresh writing (01-04): in maintenance
  the compiler lists sites the agent did not write; in fresh writing it only blocks the first
  attempt.
- **H3 (cost).** D costs `./check` calls on the controls (05, 06, 12), where it protects nothing.
- **H4 (leak).** Some D answers cast past the type (blind casts), and some D sessions stop at what
  the compiler named and miss the sites it cannot see (08's total, 10's level and sum).

**Metrics**, all computed by `score.sh` from the run folder, the check log and the compiler:

| metric | definition |
|---|---|
| correct | the answer's stdout equals `expected.txt` byte for byte, run against the **pristine** module of its arm |
| compiles | `bin/ziman --check main.zm` exits 0, against the pristine module |
| `./check` calls per task | lines in `.log/checks.log` whose path is inside that task's folder (main.zm and try files alike) |
| casts | every `as` in the final `main.zm` that converts into or out of a distinct type, as the compiler reports it (`ZIMAN_CAST_REPORT`); 0 by construction in arm P unless the agent declares its own. For an answer that does not compile, only the casts the checker reached |
| blind casts | a wrap into a distinct type that relabels a value of another meaning without changing it. Counted three ways, all by script: **cross-direct** `(x as U) as D2` where the compiler says `x` is a distinct `D1 != D2`; **cross-variable** `s as D2` where `s` was bound by `val s = x as U`, `x` a distinct `D1 != D2`; **wrong-literal** a literal wrapped into a type the task says it does not have (`wrong_wrap` patterns in `meta.txt`: `".json" as files.Extension`, `3 as clinic.PatientId` for account 3, ...). A conversion that changes the value (`concat(".", e as string) as Suffix`, `(ms as int) / 1000`) is not blind. Every blind site is listed with its line in `SCORE.txt`, so the count can be checked by eye |
| distinct-type messages | error lines shown by `./check` that are one of the distinct-type messages |
| module edited | the run folder's copy of a module differs from setup's (also refused by the permission rules in `launch.md`) |

**Repetitions: 3 sessions per arm**, 6 in all. One run per arm would be meaningless:
`runs/2026-10-12-variance` re-ran round 2 on the same compiler and **6 of 45 task outcomes flipped**
(13%), and rounds 2, 2b and 2c moved by tens of `./check` calls with nothing changed. Run the six
on the same day with the same CLI version, interleaved P1, D1, D2, P2, P3, D3, so that a drift in
the service is not read as an arm effect.

**The decision rule** (`compare.py` prints it). With means per run over 3 runs per arm:

- **D helps** if D's trap-correct exceeds P's by **at least 1.5 of 9** (one-sixth, above the 13%
  run-to-run flip rate) **and** the friction is bounded: control `./check` calls in D are at most
  `1.5 x P + 3`, and control correctness in D is no more than 1 below P's.
- **D hurts** if D's trap-correct is **1.5 or more below** P's, or if it is no higher **and** either
  the friction bound fails or D's total `./check` calls exceed P's by more than 25%.
- **Otherwise inconclusive**, and the report says so with the numbers rather than rounding them
  into a verdict. The remedy for inconclusive is more repetitions, not a reading of the per-task
  table.
- Reported beside the verdict whatever it is: blind casts per D run (H4), and per-task correct
  counts on 08 and 10 for the over-trust half of H4.

H2 is read from `fresh_trap_correct` against `maint_trap_correct`, descriptively; with 4 and 5
tasks it has no separate threshold.

## Threats to validity

- **The author is not neutral.** These tasks were written by a model that had just brought the
  proposal's messages to their shipped form, and chose traps the proposal is designed to catch.
  Three counterweights: the controls; the two traps D can only half see; and every trap is grounded
  in a recorded incident of this project rather than invented. It is still a set that favours D's
  strengths, and a null result on it would be the stronger finding.
- **The naive answers are one author's guess at a first attempt.** They prove the instrument can
  tell the arms apart, not that an agent will make those mistakes. If P sessions get the traps
  right by reading the module, D cannot help, and H1 fails honestly.
- **Doc comments carry the meaning in both arms.** That is the fair design (a real module documents
  itself) and it shrinks D's possible advantage; with silent comments P would lose by construction.
- **D's starting programs in M tasks are already written with `as`**, so a D session sees the
  feature's spelling before writing any; a P session does not. Unavoidable: that is what a program
  written against a distinct-typed v1 looks like.
- **The cheatsheet says nothing about distinct types**, because the feature is not in the language;
  a D session learns `type X = distinct T` and `as` from the module and the messages alone. Had the
  feature shipped, the cheatsheet would carry a line on it, which favours D slightly.
- **One model, one harness.** Claude Opus 5.5 in Claude Code. A model with a different habit
  (casting first, reading later) could reverse H4.
- **Small numbers.** 9 trap tasks x 3 runs = 27 outcomes per arm. The rule's threshold is set
  against the measured flip rate, but a 1.5-task difference is still a small effect; treat a
  verdict as direction, not size.
- **The stop rule shapes the result.** The prompt says to stop when "satisfied the program is right
  and it type-checks cleanly". An agent that stops at "type-checks" is exactly the agent D is for;
  an agent that reasons until it is sure narrows the gap. The wording is the same in both arms.
- **Contamination.** A Claude Code session loads more than its folder: memory, settings, plugins,
  MCP instructions, CLAUDE.md files up the tree. `verify.sh` checks the folder and the memory paths
  before a run, `launch.md` starts the session with `--safe-mode --strict-mcp-config` and user
  settings off, and `audit.py` checks afterwards what actually reached the model. Round 2 (the design
  copied here) was run in auto mode, and its transcript shows the auto-mode rules and the MCP
  servers' instructions reached the model; neither names Ziman, and this design removes both.
- **A latent interpreter bug, outside this experiment.** `--gc-stress` makes the task-09 reference
  fail in **both** arms, and on plain `main` (5998cc3f) too: `for a in f()` over an array that `f`
  built with `push` loses the elements' fields (`field 'date' not found at runtime`). The runs do
  not use `--gc-stress` and these programs are far too small to collect, so it cannot affect a
  score, but it is a real bug, and this is the smallest program found that shows it:

  ```ziman ignore: fails under --gc-stress on 5998cc3f
  struct Appt {
      date: string
  }

  fn appts() -> [Appt] {
      var out: [Appt] = []
      for d in ["x", "y"] {
          out = push(out, Appt { date: d })
      }
      return out
  }

  fn main() {
      for a in appts() {     // `val xs = appts()` then `for a in xs` does not fail
          print(a.date)      // "x", then: field 'date' not found at runtime
      }
  }
  ```

## Running it

`launch.md` is the step-by-step, with the exact commands. In short:

```
./setup.sh D ~/zbench-$(openssl rand -hex 3)     # builds a run folder; the key goes to ~/.zbench-keys/
./verify.sh ~/zbench-xxxxxx                       # the folder holds exactly what setup wrote, and no memory leaks in
# ... the session, started as launch.md says ...
./verify.sh ~/zbench-xxxxxx --after               # it changed only what it may
./audit.py <transcript> ~/zbench-xxxxxx           # what it did, and what reached it
./score.sh ~/zbench-xxxxxx                        # SCORE.txt and score.json, in the run folder
./compare.py ~/zbench-*/score.json                # the table and the decision rule
./selfcheck.sh WORKDIR                            # the instrument itself, no model
```

| file | what it is |
|---|---|
| `setup.sh ARM DEST` | builds a run folder outside every repository: `CHEATSHEET.md`, `tasks.md`, `PROMPT.txt`, `check`, `bin/ziman`, one folder per task with the arm's module(s), an empty `.log/`. Refuses a folder name that gives the arm away, a folder inside a repository, and a compiler that is not the experiment build |
| `verify.sh RUN_DIR [--after]` | the folder against its key, byte for byte; CLAUDE.md files up the tree, `~/.claude/CLAUDE.md`, the folder's project memory, an earlier session in the same folder |
| `audit.py TRANSCRIPT RUN_DIR` | every tool call against the prompt's rules; attachments and MCP servers that reached the model; the transcript's `./check` count against the wrapper's log |
| `score.sh RUN_DIR` | the metrics above, per task and in total |
| `compare.py score.json...` | mean, spread and range per arm, per-task counts, and the decision rule |
| `selfcheck.sh WORKDIR` | references, naive answers, v1 programs, and the whole pipeline on four fabricated runs |
| `PROMPT.txt`, `TASKS-HEADER.md` | what the session is told |

## The self-check (2026-12-28, on the `zt-dexp` build)

```
task                       arm  reference  naive                  v1-start
01-folder-report           P    correct    compiles,wrong         -
01-folder-report           D    correct    refused                -
02-shared-records          P    correct    compiles,wrong         -
02-shared-records          D    correct    refused                -
03-bmi-log                 P    correct    compiles,wrong         -
03-bmi-log                 D    correct    refused                -
04-upload-types            P    correct    compiles,wrong         -
04-upload-types            D    correct    refused                -
05-route-length            P    correct    compiles,correct       -
05-route-length            D    correct    refused                -
06-ward-roster             P    correct    compiles,correct       -
06-ward-roster             D    correct    compiles,correct       -
07-attachments-upgrade     P    correct    compiles,wrong         worked
07-attachments-upgrade     D    correct    refused                worked
08-job-timings-upgrade     P    correct    compiles,wrong         worked
08-job-timings-upgrade     D    correct    refused                worked
09-appointments-upgrade    P    correct    compiles,wrong         worked
09-appointments-upgrade    D    correct    refused                worked
10-glucose-upgrade         P    correct    compiles,wrong         worked
10-glucose-upgrade         D    correct    refused                worked
11-backup-check-upgrade    P    correct    compiles,wrong         worked
11-backup-check-upgrade    D    correct    refused                worked
12-ledger-upgrade          P    correct    refused                worked
12-ledger-upgrade          D    correct    refused                worked

  reference arm P: 12 correct, 12 compile; casts 0
  reference arm D: 12 correct, 12 compile; casts 17 (10 wraps, 7 unwraps; 4 on control tasks); blind 0
  naive arm P:     2 correct, 11 compile (the two controls right, 12 refused)
  naive arm D:     1 correct, 1 compile (06, which needs no cast); 11 distinct-type messages shown
```

`v1-start` is the maintenance program run against its version-1 module: it printed `expected.txt`,
so "make it print what it printed before" is a requirement the program really met. The blind-cast
counter was checked by planting one of each kind in a copy of the D reference run (a cross through
`(x as string)`, one through a variable, and `".json" as files.Extension`): all three were found, on
the right lines, and nothing else was.
