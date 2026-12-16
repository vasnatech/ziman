#!/usr/bin/env bash
# Two compile-time blowups that were measured, fixed, and would come back silently.
#
# Why a script and not a `tests/lang` fixture. The first guard *could* ride the suite's five-second
# default timeout, and an earlier draft did exactly that -- but the second one runs `--fmt`, and the
# lang suite only ever runs the interpreter, so there is no fixture shape that reaches the
# formatter. One script covering both beats one fixture and one gap.
#
# **Both bounds are deliberately loose.** The healthy times on the machine these were fixed on are
# 0.01 s and 0.29 s; the bounds are 5 s and 8 s. That is 100x of headroom, because a timing test
# tuned close to its measurement is a test that fails on a loaded CI box and gets deleted. What
# these numbers have to separate is not fast-from-slow but *linear from not*: the regressions they
# guard were 52 s and 27 s on the same inputs, so any plausible slow machine still passes and any
# return of the old complexity still fails.
#
# usage: tests/run_perf_guards.sh [ziman-binary]   (default ./ziman)
set -uo pipefail
cd "$(dirname "$0")/.."
BIN=$(cd "$(dirname "${1:-./ziman}")" && pwd)/$(basename "${1:-./ziman}")

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
fails=0

run_guard() {
    local name="$1" limit="$2" file="$3"; shift 3
    local start end elapsed
    start=$(date +%s.%N)
    timeout "$limit" "$BIN" "$@" "$file" >/dev/null 2>&1
    local rc=$?
    end=$(date +%s.%N)
    elapsed=$(awk "BEGIN{printf \"%.2f\", $end - $start}")
    if [ "$rc" -eq 124 ]; then
        echo "FAIL $name: still running after ${limit}s -- the super-linear cost is back"
        fails=$((fails + 1))
    else
        echo "ok   $name (${elapsed}s, limit ${limit}s)"
    fi
}

# (a) The loader was cubic in a dotted chain: `dotted_ident_chain` re-materialised the whole prefix
# at every recursion level and its caller invoked it once per node. 8,000 links is 16 KB of source
# and took 52-69 s under `--check`; it takes 0.01 s now. A syntax error is the expected outcome --
# `a` is not declared -- and irrelevant: this guard times the walk, not the verdict.
python3 -c "print('fn main() {'); print('    val x = a' + '.b'*8000); print('}')" > "$work/chain.zm"
run_guard "loader: a dotted chain of 8,000 links is linear" 5 "$work/chain.zm" --check

# (b) The formatter was quadratic in commas on one logical line: `char_count` rescanned from the
# line start once per candidate comma. 40,000 elements is 78 KB and took 27.5 s; it takes 0.29 s
# now. Five syntactic shapes reach the same loop (array literals, struct fields, enum variants,
# switch arms, parameters), so one of them guards all five.
python3 -c "
n = 40000
print('fn main() {')
print('    val x = [' + ','.join(['1'] * n) + ']')
print('}')" > "$work/commas.zm"
run_guard "formatter: 40,000 commas on one line is linear" 8 "$work/commas.zm" --fmt

if [ "$fails" -ne 0 ]; then
    echo "run_perf_guards.sh: $fails guard(s) failed"
    exit 1
fi
echo "run_perf_guards.sh: both compile-time blowups stay linear"
