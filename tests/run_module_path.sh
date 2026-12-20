#!/usr/bin/env bash
# How `use` finds a module that is not beside the importing file: ZIMAN_MODULE_PATH, and a
# `ziman.toml` marking the project root (docs/roadmap/'s `ziman test` entry).
#
# Why this is a script and not a fixture: tests/run_tests.sh runs a directory fixture's entry at
# `name/main.zm`, which is the top of that directory -- so the marker's directory and the entry's
# directory are the same one, and the marker can never change an answer. The whole point here is an
# entry *below* the root, which only a script can set up.
#
# usage: tests/run_module_path.sh [ziman-binary]   (default ./ziman)
set -uo pipefail
cd "$(dirname "$0")/.."
BIN=$(cd "$(dirname "${1:-./ziman}")" && pwd)/$(basename "${1:-./ziman}")

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/src/util" "$work/test"
cat > "$work/src/util/math.zm" <<'ZM'
pub fn double(n: int) -> int {
    return n * 2
}
ZM
cat > "$work/test/double_test.zm" <<'ZM'
use src/util/math

fn main() {
    print(math.double(21))
}
ZM
cat > "$work/test/beside_test.zm" <<'ZM'
use math

fn main() {
    print(math.double(4))
}
ZM

pass=0 fail=0
check() { # check <name> <expected> <actual>
    if [ "$2" = "$3" ]; then pass=$((pass + 1)); echo "ok   $1"
    else fail=$((fail + 1)); echo "FAIL $1: expected '$2', got '$3'" >&2; fi
}

# Without a marker the project-relative path cannot resolve, and the error says where it looked.
out=$("$BIN" "$work/test/double_test.zm" 2>&1 | head -1)
case "$out" in
    *"cannot find module 'src/util/math'"*) check "no marker: refused, and names the path" yes yes ;;
    *) check "no marker: refused, and names the path" yes "no ($out)" ;;
esac

# With one, the same `use` resolves from the marker's directory.
touch "$work/ziman.toml"
check "marker: a test under test/ uses src/util/math" "42" "$("$BIN" "$work/test/double_test.zm" 2>&1 | head -1)"

# The marker is a search path, not a new root: a module beside the importing file still wins, which
# is what keeps every program that resolved before the marker existed resolving the same way.
cp "$work/src/util/math.zm" "$work/test/math.zm"
check "beside the importing file still resolves" "8" "$("$BIN" "$work/test/beside_test.zm" 2>&1 | head -1)"
rm "$work/test/math.zm"

# ZIMAN_MODULE_PATH keeps working, with and without a marker present.
check "ZIMAN_MODULE_PATH, marker present" "8" \
    "$(ZIMAN_MODULE_PATH=$work/src/util "$BIN" "$work/test/beside_test.zm" 2>&1 | head -1)"
rm "$work/ziman.toml"
check "ZIMAN_MODULE_PATH, no marker" "8" \
    "$(ZIMAN_MODULE_PATH=$work/src/util "$BIN" "$work/test/beside_test.zm" 2>&1 | head -1)"

# A *relative* entry path, which is how the README and every handwritten invocation spell it. Every
# case above names the entry file absolutely, which is the only reason F33 could ship with the
# marker doing nothing in the common invocation: the upward walk ran out of slashes at the first
# path component and never probed the current directory, so `ziman src/test/x_test.zm` from a
# project root found no marker while `ziman /abs/src/test/x_test.zm` found one (tasks.md F52).
touch "$work/ziman.toml"
check "marker: relative entry path from the project root" "42" \
    "$(cd "$work" && "$BIN" test/double_test.zm 2>&1 | head -1)"
check "marker: relative entry path spelled './...'" "42" \
    "$(cd "$work" && "$BIN" ./test/double_test.zm 2>&1 | head -1)"

# The limit of a relative walk, stated so it is a decision and not a surprise: it cannot rise above
# the directory it starts in, because a relative path has no way to spell the parent. Run from the
# project root, or name the entry file absolutely.
out="$(cd "$work/test" && "$BIN" double_test.zm 2>&1 | head -1)"
case "$out" in
    *"cannot find module 'src/util/math'"*) check "relative walk does not rise above the cwd" yes yes ;;
    *) check "relative walk does not rise above the cwd" yes "no ($out)" ;;
esac
rm "$work/ziman.toml"

# A **directory module** -- `use foo` finding foo/foo.zm -- through each of the three routes. Until
# 2026-10-14 the rewrite that turns `foo` into `foo/foo` consulted only the importing file's own
# directory, so a directory module resolved when the entry sat beside it and did not when the same
# directory was named by ZIMAN_MODULE_PATH or by a marker. That is the one arrangement those two
# exist for -- "letting tests live in a directory of their own", as the manual puts it -- so every
# directory module in a project was unreachable from a test directory. Found while writing the
# health-record backend's first `#[test]` units, where `use common` is exactly this shape
# (docs/reviews/tasks/ F134).
mkdir -p "$work/src/common"
cat > "$work/src/common/common.zm" <<'ZM'
pub fn greet() -> string {
    return "hello from a directory module"
}
ZM
cat > "$work/test/dir_module_test.zm" <<'ZM'
use common

fn main() {
    print(common.greet())
}
ZM
want="hello from a directory module"
check "directory module via ZIMAN_MODULE_PATH" "$want" \
    "$(ZIMAN_MODULE_PATH=$work/src/common "$BIN" "$work/test/dir_module_test.zm" 2>&1 | head -1)"

# The parent of the directory is what gets named in practice (`ZIMAN_MODULE_PATH=src/main/ziman`
# for `src/main/ziman/common/common.zm`), so that spelling is the one that matters most.
check "directory module via ZIMAN_MODULE_PATH naming its parent" "$want" \
    "$(ZIMAN_MODULE_PATH=$work/src "$BIN" "$work/test/dir_module_test.zm" 2>&1 | head -1)"

# And via a marker, the other half of the same search path. The marker is found by walking up from
# the entry file, so the module has to sit directly under the marker's own directory.
mkdir -p "$work/common"
cp "$work/src/common/common.zm" "$work/common/common.zm"
touch "$work/ziman.toml"
check "directory module via a ziman.toml marker" "$want" \
    "$("$BIN" "$work/test/dir_module_test.zm" 2>&1 | head -1)"
rm "$work/ziman.toml"
rm -r "$work/common"

# Still refused when no route names it, with the message naming what it looked for.
out="$("$BIN" "$work/test/dir_module_test.zm" 2>&1 | head -1)"
case "$out" in
    *"cannot find module 'common'"*) check "directory module: refused when nothing names it" yes yes ;;
    *) check "directory module: refused when nothing names it" yes "no ($out)" ;;
esac

# --- the marker's own contents, added 2026-12-19 -------------------------------------------------
#
# `ziman.toml` was a marker whose contents were not read until two keys moved into it: `module_path`
# and `resource_path`, the two facts that were otherwise repeated as environment variables 64 times
# across this project and its two sibling applications -- 11 of them in one shell script.
#
# The marker's *directory* joining the search path (tested above) is not the same thing: it says
# where the root is, and these say where the sources and resources are under it. A project with code
# in `src/main/ziman` still had to repeat that on every invocation.

cat > "$work/ziman.toml" <<'TOML'
# A comment, which the reader must skip.
module_path = "src"
TOML
check "module_path from ziman.toml" "$want" \
    "$("$BIN" "$work/test/dir_module_test.zm" 2>&1 | head -1)"

# **The file beats the environment**, the same precedence the marker's own directory already has and
# for the same reason: a file committed in the tree describes that tree better than a variable a
# harness happened to export. `$work/nowhere` holds no module, so if the environment won this fails.
check "module_path in the file beats ZIMAN_MODULE_PATH" "$want" \
    "$(ZIMAN_MODULE_PATH=$work/nowhere "$BIN" "$work/test/dir_module_test.zm" 2>&1 | head -1)"

# A key the file does not set changes nothing: the environment is still read.
cat > "$work/ziman.toml" <<'TOML'
resource_path = "res"
TOML
check "a file without module_path leaves ZIMAN_MODULE_PATH working" "$want" \
    "$(ZIMAN_MODULE_PATH=$work/src "$BIN" "$work/test/dir_module_test.zm" 2>&1 | head -1)"

# **`resource_path` takes the other route.** `ZIMAN_RESOURCE_PATH` is read in Ziman (`fs.resolve`,
# and through it `properties.load` and `migrate.apply`), not in C, and the project root is not
# reachable from Ziman at all -- so the loader prepends the file's paths to that variable and every
# existing consumer works unchanged. Prepended, not replaced, so the precedence matches `module_path`.
mkdir -p "$work/res"
printf 'from the project file\n' > "$work/res/marker.txt"
cat > "$work/ziman.toml" <<'TOML'
resource_path = "res"
TOML
cat > "$work/test/res_test.zm" <<'ZM'
use fs

fn main() {
    if Some(p) = fs.resolve("marker.txt") {
        print(p)
    } else {
        print("not resolved")
    }
}
ZM
out="$("$BIN" "$work/test/res_test.zm" 2>&1 | head -1)"
case "$out" in
    */res/marker.txt) check "resource_path from ziman.toml" yes yes ;;
    *) check "resource_path from ziman.toml" yes "no ($out)" ;;
esac

# **Appended and not prepended -- the opposite of `module_path`, and a real failure settled it.**
# `health-record-backend-ziman`'s `auth_test.zm` writes a modified `application.properties` into a
# temp directory and points the server it forks at `<tempdir>:src/main/resources` so the modified
# copy is found first. Prepending broke that: the forked server is itself a ziman process, finds the
# same `ziman.toml`, and put `src/main/resources` back in front -- so the unmodified file won,
# startup succeeded, and the case hung to its 20-second timeout.
#
# For modules the file wins, because nothing overrides a project's source layout at run time. For
# resources, overriding is a designed use, so the file is the baseline and an explicit path takes
# precedence. Testing it needs a competing file in both directories, or either order passes.
mkdir -p "$work/env-res"
printf 'from the environment\n' > "$work/env-res/marker.txt"
out="$(ZIMAN_RESOURCE_PATH=$work/env-res "$BIN" "$work/test/res_test.zm" 2>&1 | head -1)"
case "$out" in
    */env-res/marker.txt) check "an explicit resource path beats the file's" yes yes ;;
    *) check "an explicit resource path beats the file's" yes "no ($out)" ;;
esac

# And the file's own paths are still reachable behind an explicit one rather than dropped.
rm "$work/env-res/marker.txt"
out="$(ZIMAN_RESOURCE_PATH=$work/env-res "$BIN" "$work/test/res_test.zm" 2>&1 | head -1)"
case "$out" in
    */res/marker.txt) check "the file's paths survive behind an explicit one" yes yes ;;
    *) check "the file's paths survive behind an explicit one" yes "no ($out)" ;;
esac
printf 'from the environment\n' > "$work/env-res/marker.txt"
printf 'from the project file\n' > "$work/res/marker.txt"

# An unterminated string is not a value, and must not take the rest of the file with it.
cat > "$work/ziman.toml" <<'TOML'
module_path = "src
TOML
check "an unterminated value is ignored, not guessed at" "$want" \
    "$(ZIMAN_MODULE_PATH=$work/src "$BIN" "$work/test/dir_module_test.zm" 2>&1 | head -1)"

# A `[table]` header is skipped, so a later manifest can add sections without this misreading them.
cat > "$work/ziman.toml" <<'TOML'
[package]
name = "whatever"
module_path = "src"
TOML
check "a [table] header does not stop the keys being read" "$want" \
    "$("$BIN" "$work/test/dir_module_test.zm" 2>&1 | head -1)"
rm -f "$work/ziman.toml" "$work/test/res_test.zm"
rm -rf "$work/res" "$work/env-res"

echo "--- $pass passed, $fail failed"
[ "$fail" -eq 0 ]
