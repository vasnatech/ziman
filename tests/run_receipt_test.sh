#!/usr/bin/env bash
# `--receipt FILE`: each run of tests/receipt/drive.zm under it, and the receipt read back.
#
# Why a script and not tests/lang fixtures: a receipt holds absolute paths, hashes, times and a
# port the kernel chose, so no fixed expected file can pin one -- each assertion here asks one
# question of the JSON instead (python3, which every other gate here already needs). Some cases
# need what a fixture cannot do at all: a signal sent mid-run, an inode compared before and after,
# a directory listed afterwards for files that should not be there.
#
# Every receipt any case writes is then held to docs/syntax/receipt.schema.json twice: by python's
# jsonschema when it is installed (skipped with a word when not), and by the closed decoder
# tests/receipt/receipt.zm derives -- the declaration that schema is generated from, which must
# also still generate exactly the committed file.
#
# usage: tests/run_receipt_test.sh [ziman-binary]   (default ./ziman)
set -uo pipefail
cd "$(dirname "$0")/.."
BIN=$(cd "$(dirname "${1:-./ziman}")" && pwd)/$(basename "${1:-./ziman}")
DRIVER=$(realpath tests/receipt/drive.zm)
TYPES=$(pwd)/tests/receipt/receipt.zm
SCHEMA=$(pwd)/docs/syntax/receipt.schema.json

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/keep"
fail=0
pass=0
kept=0

fresh() {
    rm -rf "$work/t"
    mkdir -p "$work/t/out"
}

# run RC FLAGS... -- ARGS...: $PROG (drive.zm unless set) in $work/t with FLAGS, the receipt at $work/t/r.json; the
# exit status must be RC. The receipt is kept for the schema checks at the end.
run() {
    local want=$1
    shift
    local flags=()
    while [ "$1" != "--" ]; do flags+=("$1"); shift; done
    shift
    (cd "$work/t" && "$BIN" "${flags[@]}" "${PROG:-$DRIVER}" -- "$@" > "$work/out" 2> "$work/err")
    local rc=$?
    if [ "$rc" -ne "$want" ]; then
        echo "FAIL ${CASE}: exit $rc, expected $want"
        sed 's/^/    err: /' "$work/err" | head -5
        fail=1
    fi
    if [ -f "$work/t/r.json" ]; then
        kept=$((kept + 1))
        cp "$work/t/r.json" "$work/keep/$kept.json"
    fi
}

# expect DESCRIPTION PYTHON-EXPRESSION: true of the receipt R (and C, its crossings).
expect() {
    if python3 -I - "$work/t/r.json" "$2" <<'EOF'
import json, sys
try:
    R = json.load(open(sys.argv[1]))
except Exception as e:
    print("    receipt unreadable:", e)
    sys.exit(1)
C = R["crossings"]
def one(**kw):
    found = [c for c in C if all(c.get(k) == v for k, v in kw.items())]
    return found[0] if len(found) == 1 else None
sys.exit(0 if eval(sys.argv[2]) else 1)
EOF
    then
        pass=$((pass + 1))
    else
        echo "FAIL ${CASE}: $1"
        echo "    $2"
        fail=1
    fi
}

check() { # check DESCRIPTION COMMAND...: a shell condition
    local what=$1
    shift
    if "$@"; then pass=$((pass + 1)); else echo "FAIL ${CASE}: $what"; fail=1; fi
}

T=$(cd "$work" && mkdir -p t && cd t && pwd -P)
sha() { sha256sum | cut -d' ' -f1; }

# --- no flag, no receipt ------------------------------------------------------------------------
CASE=no-flag
fresh
run 0 -- kinds
check "a run without --receipt writes no receipt and no temporary file" \
    test -z "$(cd "$work/t" && ls -A | grep -v '^out$')"

# --- each kind of crossing, with its count ------------------------------------------------------
CASE=kinds
fresh
run 0 --receipt r.json -- kinds
expect "the header" 'R["receiptVersion"] == 1 and R["mode"] == "run" and R["exitStatus"] == 0 and R["ending"] == {"kind": "returned"}'
expect "the binary's sha256" "R['ziman']['binarySha256'] == '$(sha < "$BIN")'"
expect "the entry file and its sha256" "R['program']['entry'] == '$DRIVER' and any(s['path'] == '$DRIVER' and s['sha256'] == '$(sha < "$DRIVER")' for s in R['sources'])"
expect "the working directory" "R['workingDirectory'] == '$T'"
expect "write 1" "one(capability='fs-write', operation='write', target='$T/out/a.txt')['count'] == 1"
expect "append 1" "one(capability='fs-write', operation='append', target='$T/out/a.txt')['count'] == 1"
expect "read 2, one entry" "one(capability='fs-read', operation='read', target='$T/out/a.txt')['count'] == 2"
expect "list, stat" "one(operation='list', target='$T/out')['count'] == 1 and one(operation='stat', target='$T/out/a.txt')['count'] == 1"
expect "rename, both ends" "one(operation='rename-from', target='$T/out/a.txt') and one(operation='rename-to', target='$T/out/b.txt')"
expect "delete, make-dir" "one(operation='delete', target='$T/out/b.txt') and one(operation='make-dir', target='$T/out/sub')"
expect "env read by name, 2" "one(capability='env', operation='read', target='RECEIPT_NAME_ONLY')['count'] == 2"
expect "env set by name" "one(capability='env', operation='set', target='RECEIPT_SET')['count'] == 1"
expect "clock 3, random 1, sysinfo 1" "one(capability='clock', target='clock.now_raw')['count'] == 3 and one(capability='random', target='random.bytes')['count'] == 1 and one(capability='sysinfo', target='os.cpu_count')['count'] == 1"
expect "process: one entry per argv, its count and hash" "one(capability='process', target='/bin/true', argvSha256='$(printf '%s\0' /bin/true one two | sha)')['count'] == 2 and one(capability='process', argvSha256='$(printf '%s\0' /bin/true three | sha)')['argvCount'] == 2"
expect "process: no argv without --receipt-args" "all('argv' not in c for c in C)"
expect "children are not followed, and the receipt says so" "R['childrenUnrecorded'] is True"
expect "net: listen 1, connect 3, accept 3, one address" "len({c['target'] for c in C if c['capability'] == 'net'}) == 1 and [c['count'] for c in C if c['capability'] == 'net'] == [1, 3, 3]"
expect "no entry for a pure native, a source load or the receipt itself" "not any('drive.zm' in c['target'] or 'r.json' in c['target'] or c['target'].startswith('print') for c in C)"
expect "an env value never appears" "'value-set-here' not in open('$work/t/r.json').read()"

CASE=no-process
fresh
run 0 --receipt r.json -- writes 1
expect "childrenUnrecorded only when a process was started" "'childrenUnrecorded' not in R"

# --- aggregation -----------------------------------------------------------------------------
CASE=aggregation
fresh
run 0 --receipt r.json -- writes 10000
expect "10,000 writes to one file are ONE entry with count 10,000" "len(C) == 1 and C[0]['count'] == 10000 and C[0]['target'] == '$T/out/w.txt'"
check "and the receipt stays small" test "$(wc -c < "$work/t/r.json")" -lt 4000

CASE=threads
fresh
run 0 --receipt r.json -- threads 1000
expect "four threads: each file 1,000, the clock 4,000, exactly" "all(one(target='$T/out/t%d.txt' % i)['count'] == 1000 for i in range(4)) and one(capability='clock')['count'] == 4000"

CASE=bounded
fresh
run 0 --receipt r.json --receipt-max-entries=10 -- distinct 50
expect "past the limit, the rest fold into one overflow entry" "len(C) == 11 and one(target='*', overflow=True)['count'] == 40 and R['overflowed'] == 40"

CASE=swap
fresh
run 0 --receipt r.json -- swap
expect "a directory link repointed between two writes: two entries, each where it landed" "one(operation='write', target='$T/out/a/f.txt')['count'] == 2 and one(operation='write', target='$T/out/b/f.txt')['count'] == 2"
expect "...and nothing recorded under the link's own name" "not any(c['target'].startswith('$T/out/d/') or c['target'] == '$T/out/l' for c in C if c['operation'] == 'write')"

# --- refusals ----------------------------------------------------------------------------------
CASE=refused
fresh
mkdir -p "$work/t/outside"
PROG=$(realpath tests/receipt/escape.zm) run 1 --receipt r.json --deny all --allow-write out -- outside/escape.txt
expect "the attempt outside the root is its own entry, refused" "one(operation='write', target='$T/outside/escape.txt', refused=True)['count'] == 1"
expect "the write inside is not refused" "'refused' not in one(operation='write', target='$T/out/inside.txt')"
expect "the policy in force" "R['policy'] == {'deny': ['net', 'process', 'fs-read', 'env', 'sysinfo', 'ui', 'clock', 'random'], 'allowWrite': ['$T/out'], 'allowRead': []}"
expect "it ended with the runtime error" "R['ending']['kind'] == 'error' and R['ending']['phase'] == 'runtime' and 'outside the directories' in R['ending']['message'] and R['exitStatus'] == 1"
check "and nothing was written there" test ! -e "$work/t/outside/escape.txt"
check "the receipt is written outside out/: the runner writes it, not the program" test -s "$work/t/r.json"

CASE=refused-before-run
fresh
run 1 --receipt r.json --deny fs-write -- kinds
expect "a program the check refuses: no crossings, the capability error as its ending" "C == [] and R['ending']['phase'] == 'capability' and R['exitStatus'] == 1"

# --- environment values and arguments -----------------------------------------------------------
SECRET=s3cr3t-sentinel-RCPT-91
for mode in hashed full; do
    CASE=secret-$mode
    fresh
    flags=(--receipt r.json)
    [ "$mode" = full ] && flags+=(--receipt-args)
    RECEIPT_SECRET=$SECRET run 1 "${flags[@]}" -- secret "$SECRET"
    check "the value is nowhere in the receipt" sh -c "! grep -q '$SECRET' '$work/t/r.json'"
    expect "the name is" "one(capability='env', target='RECEIPT_SECRET')['count'] == 1"
    expect "where the value went, its name stands" "'\$RECEIPT_SECRET' in R['ending']['message'] and one(capability='fs-write', target='$T/out/\$RECEIPT_SECRET.txt')"
done
expect "--receipt-args: argv and arguments in full, the value scrubbed" "one(capability='process')['argv'] == ['/bin/true', '\$RECEIPT_SECRET'] and R['program']['args']['values'] == ['secret', '\$RECEIPT_SECRET']"

CASE=args
fresh
run 0 --receipt r.json -- writes 2
expect "arguments: a count and the sha256 of each followed by NUL, and no values" "R['program']['args'] == {'count': 2, 'sha256': '$(printf '%s\0' writes 2 | sha)'}"
fresh
run 0 --receipt r.json --receipt-args -- writes 2
expect "with --receipt-args, the values too" "R['program']['args']['values'] == ['writes', '2'] and R['program']['args']['sha256'] == '$(printf '%s\0' writes 2 | sha)'"

# --- every way out -----------------------------------------------------------------------------
CASE=exit
fresh
run 3 --receipt r.json -- exit 3
expect "os.exit(3)" "R['exitStatus'] == 3 and R['ending'] == {'kind': 'exit'} and one(target='$T/out/before-exit.txt')"

CASE=error
fresh
run 1 --receipt r.json -- error 7
expect "a runtime error" "R['exitStatus'] == 1 and R['ending']['kind'] == 'error' and R['ending']['phase'] == 'runtime' and 'out of bounds' in R['ending']['message'] and one(target='$T/out/before-error.txt')"

CASE=check
fresh
run 0 --receipt r.json --check -- pure
expect "--check: a receipt of loading" "R['mode'] == 'check' and R['ending'] == {'kind': 'returned'} and C == []"

# --lint leaves through exit(), 0 or 1 by the findings. With glibc the status comes from on_exit
# whatever; without it (musl, macOS) only from the note main.c makes there -- so these two are the
# cases that catch a lost note when this script is run against a ZIMAN_RECEIPT_NO_ON_EXIT build.
CASE=lint-clean
fresh
PROG=$(pwd)/tests/receipt/escape.zm run 0 --receipt r.json --lint -- x
expect "--lint, no findings: status 0" "R['mode'] == 'lint' and R['exitStatus'] == 0 and R['ending'] == {'kind': 'exit'}"
CASE=lint-findings
fresh
run 1 --receipt r.json --lint -- x
expect "--lint, findings: status 1" "R['mode'] == 'lint' and R['exitStatus'] == 1"

for sig in TERM INT; do
    CASE=signal-$sig
    fresh
    echo OLD > "$work/t/r.json"
    before=$(stat -c %i "$work/t/r.json")
    (cd "$work/t" && exec "$BIN" --receipt r.json "$DRIVER" -- sleep > "$work/out" 2> "$work/err") &
    pid=$!
    for _ in $(seq 1 100); do grep -q ready "$work/out" 2>/dev/null && break; sleep 0.05; done
    check "mid-run, the old receipt is untouched (never half of the new one)" grep -qx OLD "$work/t/r.json"
    kill -$sig $pid
    wait $pid
    rc=$?
    want=$([ $sig = TERM ] && echo 143 || echo 130)
    check "the process still ends by the signal ($want, got $rc)" test "$rc" -eq "$want"
    kept=$((kept + 1)); cp "$work/t/r.json" "$work/keep/$kept.json"
    expect "SIG$sig: written, and says so" "R['ending'] == {'kind': 'signal', 'signal': 'SIG$sig'} and R['exitStatus'] == $want and one(target='$T/out/before-signal.txt')"
    check "renamed into place, not rewritten in place (a new inode)" test "$(stat -c %i "$work/t/r.json")" != "$before"
    check "no temporary file left beside it" test -z "$(ls "$work/t" | grep '\.tmp\.')"
done

# --- usage --------------------------------------------------------------------------------------
CASE=usage
fresh
(cd "$work/t" && "$BIN" --receipt-args "$DRIVER" -- pure > /dev/null 2>&1)
check "--receipt-args without --receipt is a usage error" test $? -eq 2
(cd "$work/t" && "$BIN" --receipt no/such/dir/r.json "$DRIVER" -- writes 1 > /dev/null 2>&1)
check "a receipt that cannot be written is refused before the run" test $? -eq 2
check "...so the program did not run" test ! -e "$work/t/out/w.txt"

# --- the schema ---------------------------------------------------------------------------------
CASE=schema
"$BIN" "$TYPES" -- schema > "$work/schema.json"
# python3 and not `cmp`: diffutils is not in a minimal Fedora image, and the gate's container ran
# this as "cmp: command not found" -- a FAIL that said the schema was stale when nobody had looked.
same_bytes() { python3 -I -c 'import sys; sys.exit(open(sys.argv[1], "rb").read() != open(sys.argv[2], "rb").read())' "$1" "$2"; }
check "docs/syntax/receipt.schema.json is what tests/receipt/receipt.zm generates (regenerate: ziman tests/receipt/receipt.zm -- schema > docs/syntax/receipt.schema.json)" \
    same_bytes "$work/schema.json" "$SCHEMA"
"$BIN" "$TYPES" -- read "$work"/keep/*.json > "$work/read" 2>&1
rc=$?
check "every receipt decodes with the closed type ($kept receipts)" test $rc -eq 0
[ $rc -eq 0 ] || sed 's/^/    /' "$work/read" | grep -v '^    ok' | head -5
if python3 -c 'import jsonschema' 2>/dev/null; then
    if python3 -I - "$SCHEMA" "$work"/keep/*.json <<'EOF'
import json, sys
import jsonschema
schema = json.load(open(sys.argv[1]))
v = jsonschema.Draft202012Validator(schema, format_checker=jsonschema.FormatChecker())
bad = 0
for path in sys.argv[2:]:
    for e in v.iter_errors(json.load(open(path))):
        print("    %s: %s" % (path, e.message))
        bad += 1
sys.exit(1 if bad else 0)
EOF
    then pass=$((pass + 1)); else echo "FAIL schema: a receipt does not validate"; fail=1; fi
else
    echo "SKIP receipt schema validation: python3 has no jsonschema (pip install jsonschema)"
fi

if [ $fail -eq 0 ]; then
    echo "receipt: $pass assertions passed"
fi
exit $fail
