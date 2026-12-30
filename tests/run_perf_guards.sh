#!/usr/bin/env bash
# Blowups that were measured, fixed, and would come back silently: two at compile time, one at run
# time, and two in peak memory.
#
# Why a script and not a `tests/lang` fixture. The first guard *could* ride the suite's five-second
# default timeout, and an earlier draft did exactly that -- but the second one runs `--fmt`, and the
# lang suite only ever runs the interpreter, so there is no fixture shape that reaches the
# formatter. One script covering them all beats one fixture and two gaps.
#
# **Every bound is deliberately loose.** The healthy times on the machine these were fixed on are
# 0.01 s, 0.29 s and 0.32 s; the bounds are 5 s, 8 s and 5 s. That is 15x to 500x of headroom,
# because a timing test tuned close to its measurement is a test that fails on a loaded CI box and
# gets deleted. What these numbers have to separate is not fast-from-slow but *linear from not* --
# or, for (c), one cost per element from another: the regressions they guard were 52 s, 27 s and
# 15 s on the same inputs, so any plausible slow machine still passes and any return of the old
# cost still fails.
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
        echo "FAIL $name: still running after ${limit}s -- the cost this guards is back"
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

# (c) A packed array ([byte], [bool], [int], [float]) crossing a thread used to be unpacked element
# by element into one 24-byte Value each, in both directions, so a `server.serve` handler holding a
# 410,712-byte font paid ~9.9 MB of allocation per direction per connection -- the 2026-12-16
# review's P0 (B1), measured at ~23 ns per captured byte and costing the reference backend 97% of
# its throughput on connection-per-request load. src/value_copy.c now memcpys the raw buffer. 800
# crossings of an 800 KB capture took 14.7 s then and take 0.32 s now; the unit of the regression is
# the *element*, so an array big enough to see it is the whole test. The `[byte]` arm stands for all
# four: one `crossing_pack_fields`/`pack_elem_size` pair serves every kind, so a regression that
# reaches one reaches them all, and tests/lang/thread_crossing_packed_arrays.zm checks each kind's
# contents arrive intact.
cat > "$work/capture.zm" <<'ZM'
fn hand(done: Channel<int>, f: fn() -> int) {
    send(done, f())
}

fn main() {
    var s = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
    while len(s) < 800000 {
        s = concat(s, s)
    }
    val blob = slice(to_bytes(s), 0, 800000)
    val done: Channel<int> = channel_new()
    for r in 0..800 {
        spawn hand(done, fn() -> int { len(blob) }) on_error fn(m: string) { }
        val _ = receive(done)
    }
}
ZM
run_guard "crossing: 800 threads given an 800 KB capture copy the buffer, not the elements" 5 "$work/capture.zm"

# (d), (e) The collector's mark stack was as wide as the widest MutableArray or MutableMap: their
# markers pushed every element, at 40 bytes each, onto a stack that doubles and is never given back.
# It cost decimal_churn (300,000 rows) 39 MB of its 138. The container here holds *one* struct two
# million times, so it is itself small and the stack is most of what there is to see. The loop after
# it only makes the collector run.
run_memory_guard() {
    local name="$1" limit_mb="$2" file="$3" peak
    if ! peak=$(timeout 30 python3 - "$BIN" "$file" <<'PY'
import resource, subprocess, sys
subprocess.run(sys.argv[1:], stdout=subprocess.DEVNULL, check=True)
peak = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
print(peak // (1024 * 1024 if sys.platform == "darwin" else 1024))
PY
    ); then
        echo "FAIL $name: the program did not finish"
        fails=$((fails + 1))
    elif [ "$peak" -gt "$limit_mb" ]; then
        echo "FAIL $name: peaked at ${peak} MB, limit ${limit_mb} MB -- the cost this guards is back"
        fails=$((fails + 1))
    else
        echo "ok   $name (${peak} MB, limit ${limit_mb} MB)"
    fi
}

write_wide() {
    cat <<ZM
struct Row {
    id: int
}

fn main() {
    val row = Row { id: 1 }
    val keep = $1
    for i in 0..2000000 {
        $2
    }
    var last = row
    for i in 0..1000000 {
        last = Row { id: i }
    }
    print(len(keep) + last.id)
}
ZM
}
write_wide "mutable_array_new<Row>()" "push(keep, row)" > "$work/wide_array.zm"
write_wide "mutable_map_new<int, Row>()" "set(keep, i, row)" > "$work/wide_map.zm"
run_memory_guard "collector: marking a 2,000,000-element MutableArray takes one stack entry" 195 "$work/wide_array.zm"
run_memory_guard "collector: marking a 2,000,000-entry MutableMap takes one stack entry" 285 "$work/wide_map.zm"

if [ "$fails" -ne 0 ]; then
    echo "run_perf_guards.sh: $fails guard(s) failed"
    exit 1
fi
echo "run_perf_guards.sh: all five blowups stay cheap"
