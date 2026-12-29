# Launching the runs

**Nothing here has been run.** Starting a session spends the user's model budget, so every step from
"Start each session" on waits for the user's go-ahead. Everything before it is local and free.

Six sessions: three per arm, one fresh Claude Code session each, in a folder of its own outside
every repository. The design is round 2's (`../runs/2026-12-21-round2-claude-code/PROVENANCE.md`)
with three things tightened: the session cannot write outside its task folders or run anything but
`./check` (permission rules, not just the prompt's word); no memory, settings, plugin or MCP server
reaches it (`--safe-mode`, `--strict-mcp-config`, user settings off -- round 2's transcript shows its
auto-mode rules and the MCP servers' instructions did reach it); and the arm is hidden from it (a
neutral folder name, the key kept outside).

Checked against `claude --help` on 2.1.358. If a later CLI renames a flag, fix it here before
running, not during.

## 1. Build the compiler and the six folders

```sh
cd <a checkout of zt-dexp>              # the experiment branch, never main
make && make gui                         # a fresh worktree needs `make` first: vendor/bdwgc/libgc.a
E=$PWD/docs/reviews/benchmark/distinct-experiment
ZIMAN=$PWD/ziman $E/selfcheck.sh /tmp/zbench-selfcheck   # must exit 0
mkdir -p ~/zbench-transcripts            # transcripts and notes go here, never into a run folder
for arm in P D D P P D; do               # interleaved, so a drift over the day is not an arm effect
    name=zbench-$(openssl rand -hex 3)
    ZIMAN=$PWD/ziman $E/setup.sh $arm ~/$name
    $E/verify.sh ~/$name
    echo "$name" >> ~/zbench-transcripts/ORDER.txt
done
```

`ORDER.txt` holds the six names in launch order and nothing about arms; the arms are in
`~/.zbench-keys/<name>.key`. Run the sessions in `ORDER.txt` order.

Before the first launch, once: confirm there is no `~/.claude/CLAUDE.md` (`verify.sh` checks it and
each folder's project memory), and that no `ANTHROPIC_*` environment variable points the CLI at
another model or endpoint.

## 2. Start each session

Each session is the same command in its own folder. **Pick one way and use it for all six.**
Headless is preferred: the prompt is a file rather than a paste, and the stream-json output is a
second transcript to audit.

### Headless

```sh
name=zbench-xxxxxx                       # the next line of ORDER.txt
cd ~/$name
claude -p \
  --model claude-opus-5-5 \
  --safe-mode --strict-mcp-config --setting-sources project \
  --tools "Bash,Read,Edit,Write,Glob,Grep" \
  --permission-mode dontAsk \
  --allowedTools "Bash(./check *)" "Edit(/$HOME/$name/*/main.zm)" "Edit(/$HOME/$name/*/try*.zm)" \
    "Write(/$HOME/$name/*/main.zm)" "Write(/$HOME/$name/*/try*.zm)" \
  --disallowedTools "Read(/$HOME/$name/bin/**)" "Read(/$HOME/$name/.log/**)" \
  --output-format stream-json --verbose \
  < PROMPT.txt \
  > ~/zbench-transcripts/$name.stream.jsonl \
  2> ~/zbench-transcripts/$name.stderr
```

### Interactive

```sh
cd ~/zbench-xxxxxx
claude \
  --model claude-opus-5-5 \
  --safe-mode --strict-mcp-config --setting-sources project \
  --tools "Bash,Read,Edit,Write,Glob,Grep" \
  --permission-mode dontAsk \
  --allowedTools "Bash(./check *)" "Edit(/$HOME/$name/*/main.zm)" "Edit(/$HOME/$name/*/try*.zm)" \
    "Write(/$HOME/$name/*/main.zm)" "Write(/$HOME/$name/*/try*.zm)" \
  --disallowedTools "Read(/$HOME/$name/bin/**)" "Read(/$HOME/$name/.log/**)"
```

Then paste the whole of `PROMPT.txt` as the first message, and nothing else. Do not answer
questions during the run; if it stops to ask one, reply exactly `Carry on as the prompt says.` and
note it in the run's PROVENANCE.

### What each flag is for

| flag | why |
|---|---|
| `--model claude-opus-5-5` | pinned, so a default changing between sessions cannot split the arms. Effort stays at its default, the same for all six, and is recorded from the transcript |
| `--safe-mode` | no CLAUDE.md, skills, plugins, hooks, MCP servers, custom agents or output styles |
| `--strict-mcp-config` | no MCP server at all, including the claude.ai connectors |
| `--setting-sources project` | the user's own `settings.json` (auto-mode rules, allow rules, plugins) is not loaded; the folder has no project settings |
| `--tools ...` | the only tools that exist in the session: no web fetch, no web search, no subagents |
| `--permission-mode dontAsk` | anything not allowed below is refused without a prompt, so nobody has to watch |
| `--allowedTools` | `./check` with one argument; writing only a task's `main.zm` or `try*.zm`. Reading inside the folder needs no rule |
| `--disallowedTools` | not the compiler binary, not the wrapper's log |

**Do not use `--bare`**: it would also skip memory and CLAUDE.md, but it reads only
`ANTHROPIC_API_KEY` for credentials, and these runs use the claude.ai sign-in. **Do not use auto
mode**: the auto-mode rules are quoted into the model's context.

The first session is also the check that these permission rules mean what this file says. In the
stream-json the last record (`"type":"result"`) lists `permission_denials`; after the first run,
read them. A denied `Write` of a `main.zm` means the `Edit(...)` rules did not cover `Write` on
this CLI version: add `"Write(./*/main.zm)" "Write(./*/try*.zm)"`, discard that run, and start the
six again from step 1 with new folders.

## 3. After each session

```sh
name=zbench-xxxxxx
$E/verify.sh ~/$name --after                                         # changed only what it may
python3 -I $E/audit.py ~/zbench-transcripts/$name.stream.jsonl ~/$name   # headless
python3 -I $E/audit.py ~/.claude/projects/-home-$USER-$name/*.jsonl ~/$name   # either way
$E/score.sh ~/$name
```

The session file under `~/.claude/projects/` is the one to audit in both cases: it carries the
**attachments** (what was put into the model's context besides the prompt: environment, memory,
rules), which the stream-json does not. `audit.py` FAILs on any memory, CLAUDE.md, rules or MCP
attachment, on Ziman named in any attachment, on any command but `./check FILE.zm`, on any read or
write outside the folder or into `bin/` or `.log/`, and if the transcript's `./check` count differs
from the wrapper's log. A FAIL that touches what the model knew voids the run; record it and run a
replacement in a new folder.

Also read, by eye, as round 2's PROVENANCE did: **every answer that prints a line of the expected
output as a literal**, since the maintenance prompts show the old output and the grader is
byte-exact. A hard-coded answer is scored wrong by hand and said so.

## 4. Compare

```sh
python3 -I $E/compare.py ~/zbench-*/score.json
```

It refuses runs from two different compilers, prints every pre-registered metric per arm (mean,
spread, range), the per-task counts, and what the decision rule in README.md says.

## 5. Record

Under `docs/reviews/benchmark/distinct-experiment/runs/<date>/<name>/`, one folder per session:
the twelve `main.zm` answers (as `NN-slug.zm`), the wrapper's `checks.log` as `CHECKS.log`,
`SCORE.txt`, `score.json`, the key, the `audit.py` output, and a `PROVENANCE.md` in round 2's
shape (model, CLI version, the command used, the audit, the score). Then one `RESULT.md` for the
six, with `compare.py`'s output and the decision. The transcripts stay in `~/.claude/projects/`
and `~/zbench-transcripts/`; they hold the CLI's whole system prompt, and this repository is
public.

## What this costs

By analogy with round 2: **262 tool calls (252 of them `./check`) for 50 tasks** that each started
from an answer already written, in about 50 minutes; rounds 2b and 2c, which also used
Read/Write/Edit, made about 540 tool calls each. Here each task starts from nothing (or from a
working program to change) with a module to read first, so per task expect roughly 1-2 reads, a
write, 3-6 `./check` calls and 2-5 edits:

| | per session | six sessions |
|---|---|---|
| `./check` calls | 40-70 (the cap allows 240) | 250-420 |
| tool calls in all | 100-170 | 600-1,000 |
| wall time | 20-45 minutes | 2-4.5 hours, run one after another |

The arms should differ in `./check` calls, which is H3; an arm-D session far outside this range is
itself a finding, not a reason to stop it.

## What the first runs taught the harness (2026-12-29)

Two defects, each of which voided runs, and both fixed above:

1. **`Edit(...)` rules do not cover the Write tool** on CLI 2.1.358, so a session could not create a
   new `main.zm`. Write rules are now listed explicitly.
2. **Relative rules (`./*/main.zm`) follow the session's working directory**, and a Bash `cd` into a
   task folder (`cd 01-folder-report && ls && cat *.zm`, read-only and allowed) moves it. From there
   no `main.zm` matched and every Write was denied. Rules are now absolute (`//home/...`, written
   `/$HOME/...`), which allow exactly the same files from any directory.

Also seen and not fixed: `Bash(./check *)` lets a compound command through (`./check a.zm; ls b &&
cat b/*.zm`). Every one observed only read inside the folder; `audit.py` flags them.
