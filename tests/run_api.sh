#!/usr/bin/env bash
# `ziman --api`, which answers "what does this module offer" from the parsed declarations.
#
# A script rather than a fixture because tests/run_tests.sh runs a .zm file, and this is a command
# that takes no program at all. The cases are the ones the 2026-10-09 generation benchmark showed
# cost real time: the names under `fs` (eight candidates brute-forced before `write_text`), the
# accessor under a map, and whether `array_sort` needs its type argument spelled out.
#
# usage: tests/run_api.sh [ziman-binary]   (default ./ziman)
set -uo pipefail
cd "$(dirname "$0")/.."
BIN=${1:-./ziman}

pass=0 fail=0
# A failure says how big the text it searched was, and what the listing's last line is.
#
# **This used to fail intermittently, and the cause was the test, not the compiler.** On
# 2026-11-19 a full `make check-fast` reported `fn mutable_array_new` missing from `--api builtins`
# while the adjacent `fn mutable_array_filled` was found in the same captured text; on 2026-12-11
# it happened again with the two names the other way round. It never reproduced standalone.
#
# The check used to be `printf '%s' "$text" | grep -qF -- "$pattern"`, under `set -o pipefail`.
# `grep -q` exits the moment it matches. bash's `printf` flushes in stdio-sized chunks, so 18 KB of
# listing is about five writes -- and both names that ever failed are in the *first* chunk, at
# lines 28 and 34 of 345. When the scheduler let grep run and exit before printf finished, the
# remaining writes took SIGPIPE, printf exited 141, and `pipefail` made the pipeline's status 141
# even though grep had succeeded. A pass reported as a failure, more likely under the load of a
# full gate, and impossible to reproduce by running the one script on an idle machine.
#
# Demonstrated rather than reasoned: with a large text and an early match, 25 of 25 runs report
# failure under `pipefail` and 0 of 25 without it.
#
# `has` therefore uses bash's own substring test. No pipe, no second process, no SIGPIPE, and the
# same fixed-string semantics `grep -F` had. The size and tail stay in the message: they are what
# identified this, by showing the capture was complete.
has() { # has <name> <pattern> <text>
    if [[ "$3" == *"$2"* ]]; then pass=$((pass + 1)); echo "ok   $1"
    else
        fail=$((fail + 1))
        printf 'FAIL %s: no %s in the output (%s bytes, %s lines; last line: %s)\n' \
            "$1" "'$2'" \
            "$(printf '%s' "$3" | wc -c)" \
            "$(printf '%s' "$3" | wc -l)" \
            "$(printf '%s' "$3" | tail -n 1)" >&2
    fi
}

# The other direction: a line matching the extended regex must not be there. **From a here-string and
# not a pipe, for the reason above turned round**: these were `if printf .. | grep -q ..; then FAIL`,
# where the same SIGPIPE made a leak that grep had found read as "not found", and the check passed.
# With the leaked name on the first line of the builtins listing that happened in 265 of 12,000
# tries on a loaded machine.
lacks() { # lacks <name> <what leaked> <regex> <text>
    if grep -qE -- "$3" <<<"$4"; then fail=$((fail + 1)); echo "FAIL $2" >&2
    else pass=$((pass + 1)); echo "ok   $1"
    fi
}

listing=$("$BIN" --api 2>&1)
has "a bare --api lists bundled modules" "fs" "$listing"
has "and points at the builtins"         "ziman --api builtins" "$listing"

# The gap wave three of the benchmark found: --api listed modules, so a run hunting a string's
# characters never saw `chars` (a builtin) and used split(word, "") instead, which type-checks and
# fails at runtime. Another concluded "there is no keys function" when the builtin existed -- it
# was spelled `map_keys` then, and F194 made it `keys` over both Map worlds, which is the repair
# that benchmark argued for rather than a rename on top of it.
builtins=$("$BIN" --api builtins 2>&1)
has "builtins lists chars"               "chars" "$builtins"
has "builtins lists keys"                "fn keys<K: Eq + Hash, V>(m: Map<K, V>)" "$builtins"
has "and the MutableMap half beside it"  "fn keys<K: Eq + Hash, V>(m: MutableMap<K, V>)" "$builtins"
has "builtins names the lowercase types" "int  float  bool  string" "$builtins"

fs=$("$BIN" --api fs 2>&1)
has "fs names write_text"                "fn write_text(" "$fs"
has "fs names read_text with its Result" "-> Result<string, FsError>" "$fs"
has "fs declares its error enum"         "enum FsError {" "$fs"

tst=$("$BIN" --api test 2>&1)
has "a generic signature carries its type parameter and bound" "fn assert_eq<T: Eq>(expected: T, actual: T)" "$tst"

net=$("$BIN" --api net 2>&1)
has "an enum variant carries its payload type" "Io(string)" "$net"
has "the unix-socket entry point is listed"    "fn connect_unix(path: string)" "$net"

# A private declaration is not API, so it must not appear. `net` has raw natives behind its pub
# wrappers, which is exactly that case.
lacks "a non-pub declaration stays out" "a non-pub declaration leaked into --api" "connect_unix_raw" "$net"

# F172: `internal` in the prelude means reachable but not advertised. The five natives behind the
# sorts are the case it was added for -- callable (tests/lang/prelude_internal_still_callable.zm
# pins that) but not vocabulary, because their only callers are the six sort functions above them.
# Asserted by name rather than by count so that adding a builtin does not look like a regression.
for internal_name in is_sortable_scalars sort_scalar_order sort_scalars permute sort_positions; do
    lacks "an internal prelude native stays out: $internal_name" "an internal prelude native is advertised: $internal_name" "^(builtin )?fn $internal_name\b" "$builtins"
done
# `items`, not `a`: F179 converted `sort` from a `builtin fn` pair into two ordinary
# declarations, which publish the implementation's own parameter name. Nothing broke for a caller
# -- a builtin took no named arguments, so no call site could have been using `a:` -- and the
# whole converted family now names its parameter for what it is rather than for which world it
# came from. Still asserted by signature rather than by name alone: that `sort` stayed *listed*
# at all is the thing F172 added this for, and converting it silently unlisted it once already.
has "and the sort it is the inside of is still listed" "fn sort<T: Ord>(items: [T]) -> [T]" "$builtins"

# F173: the same rule over what is left of the dispatcher's prefix layer. That layer was nine
# names here until F178-F180 turned most of it into the overloads themselves and F208 took the
# last three builder appenders (`mutable_array_push`/`_insert`/`_remove`); the C symbols keep the
# prefix, but no declaration carries it, so a loop over those nine was asserting that names which
# do not exist are not advertised -- which is the rot tools/check_builtins.py exists to stop, one
# file over. `mutable_set_add` is the one still declared: `add` owns the bare name since F199 and
# the prefixed native stays reachable under it. Hidden, not deleted:
# tests/lang/prelude_internal_still_callable.zm calls it.
for internal_name in mutable_set_add; do
    lacks "a prefix-layer native stays out: $internal_name" "a prefix-layer native is advertised: $internal_name" "^(builtin )?fn $internal_name\b" "$builtins"
done
# The two that stay: real constructors with no bare form. It was four until F209, when `b[i]` and
# `b[i] = value` stopped being a rewrite onto `mutable_array_get`/`_set` and became an index the
# interpreter evaluates, so the two calls they stood for have no declaration to list -- and the
# traceback frame that made listing them necessary is gone with them.
for kept in mutable_array_new mutable_array_filled; do
    has "the prefixed name with no bare form is still listed: $kept" "fn $kept" "$builtins"
done

# Works on a file, not only a bundled name.
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
cat > "$work/mine.zm" <<'ZM'
struct Point {
    x: int
    y: int
}

pub fn shift(p: Point, by: int) -> Point {
    return Point { x: p.x + by, y: p.y }
}

fn hidden() -> int {
    return 1
}
ZM
mine=$("$BIN" --api "$work/mine.zm" 2>&1)
has "a project file's own pub function"  "fn shift(p: Point, by: int) -> Point" "$mine"
lacks "a private function stays out of a file's api" "a private function leaked from a file" "hidden" "$mine"

# F89: a declaration's doc comment travels with its signature. Round 3 of the 2026-10-12 benchmark
# measured what leaving it out costs: 46-fold-average answered wrongly after picking
# `number.float_to_text` off its signature, not knowing a whole-number float prints as `18` -- which
# that function's own comment says, giving `150` as an example -- and 15-sha256-hex spent 14 extra
# compiles hand-rolling hex rather than trust `bytes_to_hex`'s unstated output format, which its
# comment states exactly. Both are asserted here because both are the reason this exists.
number=$("$BIN" --api number 2>&1)
has "a doc comment travels with its signature"  "The shortest text that reads back as exactly" "$number"
has "and the one that decided 15-sha256-hex"    "Lowercase hex text of a byte array" "$number"

# The contiguity rule: a `// ---- section` banner is separated from the next declaration by a blank
# line, so it must not be read as that declaration's documentation.
cat > "$work/doc.zm" <<'ZM'
// ---------------- a banner

// The real doc for one.
pub fn one() -> int {
    return 1
}
ZM
docs=$("$BIN" --api "$work/doc.zm" 2>&1)
has "a doc comment above a declaration"  "The real doc for one." "$docs"
lacks "a blank line keeps a banner out of the docs" "a section banner leaked into a declaration's docs" "a banner" "$docs"

# **An overload set prints as one block.** The listing is built from the prelude parts merged in
# file order, and the filing rule (2026-10-21) puts a name's declarations in the file for each
# one's first argument type -- so printing straight through scattered every split set: `filter` in
# two blocks 56 lines apart, `concat` in two, `get_or` in two, `snapshot` and `clear` in four each.
# All ten prelude headers had been citing this listing as the thing that made splitting safe, so
# the claim was false for a day. Checked by name, per set, rather than by eye: every declaration of
# the name must sit in one unbroken run of lines.
#
# Checked on the *sequence of signatures*, not on line numbers: an attribute prints on its own line
# between two signatures, so `concat`'s four and `remove`'s six are deliberately non-consecutive
# lines while still being one block. What must hold is that no other name's signature falls between
# a name's first and last.
"$BIN" --api builtins 2>/dev/null | sed -nE 's/^(builtin )?fn ([A-Za-z_][A-Za-z_0-9]*).*/\2/p' > "$work/order"
for name in filter concat snapshot clear get_or len contains remove mutable map set update; do
    count=$(grep -c "^$name$" "$work/order")
    first=$(grep -n "^$name$" "$work/order" | head -1 | cut -d: -f1)
    last=$(grep -n "^$name$" "$work/order" | tail -1 | cut -d: -f1)
    if [ "$count" -eq 0 ]; then
        fail=$((fail + 1)); echo "FAIL '$name' is not in the listing at all" >&2
    elif [ "$((last - first + 1))" -eq "$count" ]; then
        pass=$((pass + 1)); echo "ok   '$name' prints as one block ($count declarations)"
    else
        fail=$((fail + 1))
        intruders=$(sed -n "$((first + 1)),$((last - 1))p" "$work/order" | grep -v "^$name$" |
                    sort -u | tr '\n' ' ')
        echo "FAIL '$name' has $count declarations spread over $((last - first + 1)) slots, with" >&2
        echo "     $intruders between them -- a reader cannot see what the name accepts in one" >&2
        echo "     place, which is what all ten prelude headers promise this listing does" >&2
    fi
done

"$BIN" --api nosuchthing >/dev/null 2>&1
if [ $? -eq 1 ]; then pass=$((pass + 1)); echo "ok   an unknown name exits 1"
else fail=$((fail + 1)); echo "FAIL an unknown name should exit 1" >&2; fi

echo "--- $pass passed, $fail failed"
[ "$fail" -eq 0 ]
