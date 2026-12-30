#!/usr/bin/env bash
# Every tests/lang fixture under `--gc-stress=N`: the GcHeap collects at every Nth safe point
# instead of when it has grown, so a value that is reachable only through something the collector
# does not look at -- a C local the stack scan misses, a builder's contents, an iterator's state --
# is reclaimed within a few statements of the mistake rather than once in a long while, and the
# fixture that uses it prints garbage or crashes. `make gc-stress-sweep` runs it; the Gate
# workflow runs that as its own job.
#
# N is 64 by default. N=1, a collection at every safe point, is the stronger test and takes
# about forty times as long; run it by hand with GC_STRESS=1 when changing the collector.
#
#   BIN        the interpreter (default ./ziman)
#   GC_STRESS  N (default 64)
#   JOBS       fixtures run at once (default: the number of cores)
#   TIMEOUT    seconds per fixture, scaled for a .timeout fixture exactly as run_tests.sh scales
#              it (default 60: a stressed run is several times slower than an ordinary one, and
#              this is a deadlock guard, not a speed check)
#   SKIP       fixture names to leave out, as for run_tests.sh
#
# **A fixture that holds a large live set while it allocates is quadratic here**: every 64th
# statement marks all of it. gc_mark_deep_chain_on_thread (300,000 links, built one statement at a
# time) and csv_extended (a 20,000-row table) take 77-130 s each on a fast machine, the same on
# 19d9b574 as now, against a second or two normally. Each carries a `.timeout` of 40, which an
# ordinary run reads as 40 s and this one, at TIMEOUT=60, as 480 s. Those two set the sweep's wall
# time, so they are what to look at first if it grows.
#
# The fixtures are handed out ten at a time to JOBS copies of tests/run_tests.sh, each given just
# those names, and each writes its own log: the output is printed shard by shard at the end so a
# failure's report is never interleaved with another's. A fixture with a sibling name.serial cannot
# share the machine (tests/run_tests.sh says why), so those run by themselves after the shards.
set -uo pipefail

BIN=${BIN:-./ziman}
GC_STRESS=${GC_STRESS:-64}
JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}
export TIMEOUT=${TIMEOUT:-60}
export SKIP=${SKIP:-}

work=$(mktemp -d "${TMPDIR:-/tmp}/ziman_gc_stress.XXXXXX")
trap 'rm -rf "$work"' EXIT

# run_tests.sh runs "$BIN" as one word, so the flag goes in through a wrapper.
real_bin=$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")
printf '#!/bin/sh\nexec "%s" --gc-stress=%s "$@"\n' "$real_bin" "$GC_STRESS" > "$work/ziman"
chmod +x "$work/ziman"
export BIN="$work/ziman"

for zm in tests/lang/*.zm; do basename "$zm" .zm; done > "$work/all"
for dir in tests/lang/*/; do
    [ -f "$dir/main.zm" ] && basename "$dir"
done >> "$work/all"
serial=()
while IFS= read -r name; do
    if [ -f "tests/lang/$name.serial" ]; then serial+=("$name"); else echo "$name" >> "$work/names"; fi
done < "$work/all"
mkdir "$work/logs"
export LOGS="$work/logs"

start=$(date +%s)
# The exit status is each shard's, which the summary below recounts from the logs.
xargs -a "$work/names" -P "$JOBS" -n 10 sh -c 'tests/run_tests.sh "$@" > "$LOGS/$$.log" 2>&1' shard || true
if [ "${#serial[@]}" -gt 0 ]; then
    tests/run_tests.sh "${serial[@]}" > "$LOGS/serial.log" 2>&1 || true
fi
elapsed=$(( $(date +%s) - start ))

cat "$work"/logs/*.log | grep -v -e '^----$' -e '^[0-9]* passed, '
pass=$(cat "$work"/logs/*.log | grep -c '^PASS ')
fail=$(cat "$work"/logs/*.log | grep -c '^FAIL ')
skipped=$(cat "$work"/logs/*.log | grep -c '^SKIP ')
echo "----"
echo "gc-stress=$GC_STRESS, $JOBS at once, ${elapsed}s: $pass passed, $fail failed, $skipped skipped"
[ "$fail" -eq 0 ] && [ "$pass" -gt 0 ]
