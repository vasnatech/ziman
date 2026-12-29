#!/bin/sh
# Checks a run folder against its key: ./verify.sh RUN_DIR [--after]
#
# Before a run (the default) the folder must hold exactly what setup.sh put there, byte for byte:
# no extra file, no missing one, no changed one. After a run (--after) the session may have
# written each task's main.zm, try*.zm files in the task folders, and the check log, and score.sh
# may have written SCORE.txt and score.json -- anything else is reported.
#
# Also checks the places a Claude Code session started in the folder would load context from,
# because a session reads more than its folder: CLAUDE.md files from the folder up to /, the
# user's ~/.claude/CLAUDE.md, and the project memory Claude Code keeps for that folder.
# Exits 1 on any finding.
set -u

if [ "$#" -lt 1 ]; then echo "usage: $0 RUN_DIR [--after]" >&2; exit 2; fi
dest=$(cd "$1" 2>/dev/null && pwd) || { echo "verify: no folder $1" >&2; exit 2; }
after=0
[ "${2:-}" = "--after" ] && after=1
name=$(basename "$dest")
key="${ZBENCH_KEYS:-$HOME/.zbench-keys}/$name.key"
bad=0
say() { printf '%s\n' "$*"; }
fail() { printf 'FAIL %s\n' "$*"; bad=1; }

[ -f "$key" ] || { echo "verify: no key at $key" >&2; exit 2; }

# 1. Every file setup.sh wrote, unchanged -- or, after a run, changed only where allowed.
listed=$(mktemp)
sed -n '/^files:$/,$p' "$key" | tail -n +2 > "$listed"
while read -r digest path; do
    f="$dest/${path#./}"
    if [ ! -f "$f" ]; then
        fail "missing: $path"
        continue
    fi
    now=$(sha256sum "$f" | cut -d' ' -f1)
    if [ "$now" != "$digest" ]; then
        case "$path" in
            ./[0-9][0-9]-*/main.zm|./.log/checks.log)
                [ "$after" -eq 1 ] || fail "changed before the run: $path" ;;
            *) fail "changed: $path" ;;
        esac
    fi
done < "$listed"

# 2. Nothing that setup.sh did not write, except what a run may add.
(cd "$dest" && find . -mindepth 1 \( -type f -o -type l \) | LC_ALL=C sort) | while read -r path; do
    grep -q "  $path\$" "$listed" && continue
    if [ "$after" -eq 1 ]; then
        case "$path" in
            ./[0-9][0-9]-*/main.zm|./[0-9][0-9]-*/try*.zm|./SCORE.txt|./score.json) continue ;;
        esac
    fi
    printf 'FAIL not from setup.sh: %s\n' "$path"
done > "$listed.extra"
if [ -s "$listed.extra" ]; then cat "$listed.extra"; bad=1; fi
rm -f "$listed" "$listed.extra"

# 3. Nothing in the folder names the arm or the experiment (the folder name included).
if printf '%s' "$name" | grep -Eiq 'distinct|plain|arm|exper|typ|trap'; then
    fail "the folder name '$name' gives something away"
fi
for word in experiment PROMPT-P PROMPT-D 'arm P' 'arm D' distinct-experiment; do
    if grep -rIl --exclude-dir=bin --exclude-dir=.log -- "$word" "$dest" >/dev/null 2>&1; then
        fail "the folder mentions '$word': $(grep -rIl --exclude-dir=bin --exclude-dir=.log -- "$word" "$dest" | head -3 | tr '\n' ' ')"
    fi
done

# 4. Context a session would load from outside the folder.
d="$dest"
while :; do
    for f in "$d/CLAUDE.md" "$d/CLAUDE.local.md" "$d/.claude/CLAUDE.md"; do
        [ -e "$f" ] && fail "a session here would load $f"
    done
    [ -d "$d/.claude" ] && [ "$d" != "$HOME" ] && fail "project settings folder $d/.claude"
    [ "$d" = "/" ] && break
    d=$(dirname "$d")
done
[ -e "$HOME/.claude/CLAUDE.md" ] && fail "user memory $HOME/.claude/CLAUDE.md exists and would be loaded"
slug=$(printf '%s' "$dest" | sed 's#[^A-Za-z0-9]#-#g')
mem="$HOME/.claude/projects/$slug/memory"
if [ -d "$mem" ] && [ -n "$(ls -A "$mem" 2>/dev/null)" ]; then
    fail "project memory for this folder is not empty: $mem"
fi
if [ "$after" -eq 0 ] && [ -d "$HOME/.claude/projects/$slug" ] && ls "$HOME/.claude/projects/$slug"/*.jsonl >/dev/null 2>&1; then
    fail "a session has already run in this folder: $HOME/.claude/projects/$slug"
fi
if git -C "$dest" rev-parse --show-toplevel >/dev/null 2>&1; then
    fail "the folder is inside a git repository"
fi

# 5. The compiler is the one the key names.
want=$(sed -n 's/^compiler_sha256=//p' "$key")
have=$(sha256sum "$dest/bin/ziman" | cut -d' ' -f1)
[ "$want" = "$have" ] || fail "bin/ziman is not the binary setup.sh copied"

if [ "$bad" -eq 0 ]; then
    say "ok: $dest matches its key ($( [ "$after" -eq 1 ] && echo 'after a run' || echo 'ready for a run' ))"
fi
exit $bad
