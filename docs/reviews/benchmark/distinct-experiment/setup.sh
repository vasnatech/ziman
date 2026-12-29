#!/bin/sh
# Builds one run folder for the distinct-types experiment: ./setup.sh ARM DEST
#
#   ARM   P (plain types in the task modules) or D (distinct types)
#   DEST  a folder that does not exist yet, OUTSIDE every git repository -- e.g. ~/zbench-3f9a1c.
#         Its name must not give the arm or the experiment away: a Claude Code session sees its
#         working directory in its own context, so ~/distinct-bench-D1 would tell it both.
#
# The compiler is $ZIMAN, or ./ziman at the root of this repository. It must be the EXPERIMENT
# build (it has to accept `type X = distinct T`), and both arms of one comparison must be set up
# from the same binary: the folder records its sha256, and compare.py refuses to mix two.
#
# Nothing in DEST names the arm. The arm, the binary's hash and every file's hash go to a key
# file OUTSIDE DEST ($ZBENCH_KEYS, default ~/.zbench-keys/<name>.key), which verify.sh and
# score.sh read. The session is told not to read anything outside its folder, and the audit
# (launch.md) checks that it did not.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../../.." && pwd)

if [ "$#" -ne 2 ]; then
    echo "usage: $0 P|D DEST" >&2
    exit 2
fi
arm=$1
dest=$2
case "$arm" in P|D) ;; *) echo "setup: ARM is P or D, not '$arm'" >&2; exit 2 ;; esac
case "$dest" in /*) ;; *) dest="$(pwd)/$dest" ;; esac
name=$(basename "$dest")

# The name is in the session's context, so it must say nothing.
if printf '%s' "$name" | grep -Eiq 'distinct|plain|arm|exper|typ|trap|[-_.][PD][0-9]*$|^[PD][-_0-9]'; then
    echo "setup: '$name' gives something away -- use a neutral name such as zbench-\$(openssl rand -hex 3)" >&2
    exit 2
fi
if [ -e "$dest" ]; then
    echo "setup: $dest already exists; a run folder is built once, from nothing" >&2
    exit 2
fi
parent=$(dirname "$dest")
if [ ! -d "$parent" ]; then
    echo "setup: $parent does not exist" >&2
    exit 2
fi
if git -C "$parent" rev-parse --show-toplevel >/dev/null 2>&1; then
    echo "setup: $parent is inside a git repository ($(git -C "$parent" rev-parse --show-toplevel)); the run folder must be outside every repository" >&2
    exit 2
fi

ziman=${ZIMAN:-$repo/ziman}
if [ ! -x "$ziman" ]; then
    echo "setup: no compiler at $ziman (build the experiment branch with 'make', or set ZIMAN)" >&2
    exit 2
fi
probe_dir=$(mktemp -d)
printf 'type Probe = distinct int\n\nfn main() {\n    print(3 as Probe)\n}\n' > "$probe_dir/main.zm"
if ! "$ziman" --check "$probe_dir/main.zm" >/dev/null 2>&1; then
    rm -rf "$probe_dir"
    echo "setup: $ziman does not accept 'type X = distinct T' -- it is not the experiment compiler" >&2
    exit 2
fi
rm -rf "$probe_dir"

tasks="$here/tasks"
keys=${ZBENCH_KEYS:-$HOME/.zbench-keys}
mkdir -p "$keys"
key="$keys/$name.key"
if [ -e "$key" ]; then
    echo "setup: $key already exists -- pick another folder name" >&2
    exit 2
fi

mkdir -p "$dest/bin" "$dest/.log"
cp "$ziman" "$dest/bin/ziman"
chmod 755 "$dest/bin/ziman"
: > "$dest/.log/checks.log"
cp "$repo/docs/CHEATSHEET.md" "$dest/CHEATSHEET.md"
cp "$here/PROMPT.txt" "$dest/PROMPT.txt"

cat > "$dest/check" <<'EOF'
#!/bin/sh
# Type-checks one Ziman file in this folder: ./check 01-folder-report/main.zm
# The only command this exercise allows. Every call is logged.
here=$(cd "$(dirname "$0")" && pwd)
if [ "$#" -ne 1 ]; then echo "usage: ./check <file.zm>" >&2; exit 2; fi
case "$1" in
  -*) echo "check: flags are not allowed -- give one .zm file" >&2; exit 2 ;;
  /*|*..*) echo "check: give a .zm file inside this folder, by its relative path" >&2; exit 2 ;;
  *.zm) : ;;
  *) echo "check: give one .zm file" >&2; exit 2 ;;
esac
out=$(cd "$here" && "$here/bin/ziman" --check "$1" 2>&1); code=$?
{ printf '=== %s %s exit=%s\n' "$(date +%H:%M:%S)" "$1" "$code"; printf '%s\n' "$out"; } >> "$here/.log/checks.log"
printf '%s\n' "$out"
exit $code
EOF
chmod 755 "$dest/check"

# tasks.md: the instructions, then every task's prompt.txt exactly as it is in the repository.
{
    cat "$here/TASKS-HEADER.md"
    for t in "$tasks"/*/; do
        slug=$(basename "$t")
        printf '\n---\n\n## %s\n\nWrite the answer to: %s/main.zm\n\n' "$slug" "$slug"
        cat "$t/prompt.txt"
    done
} > "$dest/tasks.md"

for t in "$tasks"/*/; do
    slug=$(basename "$t")
    mkdir -p "$dest/$slug"
    cp "$t/$arm/"*.zm "$dest/$slug/"
done

# The key, outside the folder.
binsum=$(sha256sum "$dest/bin/ziman" | cut -d' ' -f1)
{
    printf 'arm=%s\n' "$arm"
    printf 'dest=%s\n' "$dest"
    printf 'created=%s\n' "$(date -Iseconds)"
    printf 'compiler=%s\n' "$ziman"
    printf 'compiler_sha256=%s\n' "$binsum"
    printf 'repo_commit=%s\n' "$(git -C "$repo" rev-parse HEAD 2>/dev/null || echo unknown)"
    printf 'files:\n'
    (cd "$dest" && find . -type f | LC_ALL=C sort | while read -r f; do
        printf '%s  %s\n' "$(sha256sum "$f" | cut -d' ' -f1)" "$f"
    done)
} > "$key"

echo "built $dest ($(find "$dest" -type f | wc -l) files); key: $key"
echo "next: $here/verify.sh $dest"
