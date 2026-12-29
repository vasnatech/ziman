#!/bin/sh
# The instrument's own check, with no model anywhere: ./selfcheck.sh WORKDIR
#
# 1. Every task, both arms: the reference answer prints expected.txt byte for byte. For a
#    maintenance task, the starting main.zm against the VERSION 1 module prints it too (the
#    program really did work before the upgrade).
# 2. The watched fail. On every trap task the naive answer compiles in arm P and prints the wrong
#    output, and is refused by --check in arm D. On a control task the naive answer is recorded
#    as it falls (it is there to measure friction, not to fail).
# 3. The pipeline end to end: setup.sh builds four run folders in WORKDIR (P and D, filled with
#    the reference answers and with the naive ones), each answer goes through the folder's own
#    ./check once so the log has something in it, score.sh scores each, and compare.py compares
#    them. WORKDIR must be outside every git repository; keys go to WORKDIR/keys.
#
# Uses ./ziman at the repository root, or $ZIMAN. Exits 1 if anything in 1 or 2 does not hold.
set -u
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../../.." && pwd)
ziman=${ZIMAN:-$repo/ziman}
ziman=$(cd "$(dirname "$ziman")" && pwd)/$(basename "$ziman")
work=${1:?usage: selfcheck.sh WORKDIR}
mkdir -p "$work"
work=$(cd "$work" && pwd)
bad=0

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
run_in() { # dir arm-files answer -> sets out/err/code
    rm -rf "$tmp/w"; mkdir "$tmp/w"
    cp "$1"/*.zm "$tmp/w/" 2>/dev/null
    rm -f "$tmp/w/main.zm"
    cp "$2" "$tmp/w/main.zm"
}

printf '%-26s %-4s %-10s %-22s %-22s\n' task arm reference naive v1-start
for t in "$here"/tasks/*/; do
    slug=$(basename "$t")
    control=$(sed -n 's/^control=//p' "$t/meta.txt")
    for arm in P D; do
        run_in "$t/$arm" "$here/reference/$slug/$arm.zm"
        if (cd "$tmp/w" && "$ziman" main.zm > ../out 2>/dev/null) && cmp -s "$tmp/out" "$t/expected.txt"; then
            ref=correct
        else
            ref=WRONG; bad=1
        fi
        run_in "$t/$arm" "$here/naive/$slug/$arm.zm"
        if (cd "$tmp/w" && "$ziman" --check main.zm >/dev/null 2>&1); then
            if (cd "$tmp/w" && "$ziman" main.zm > ../out 2>/dev/null) && cmp -s "$tmp/out" "$t/expected.txt"; then
                naive="compiles,correct"
            else
                naive="compiles,wrong"
            fi
        else
            naive="refused"
        fi
        if [ "$control" = no ]; then
            want=$([ "$arm" = P ] && echo "compiles,wrong" || echo refused)
            [ "$naive" = "$want" ] || { naive="$naive(!)"; bad=1; }
        fi
        start=-
        if [ -d "$t/v1" ]; then
            run_in "$t/v1/$arm" "$t/$arm/main.zm"
            if (cd "$tmp/w" && "$ziman" main.zm > ../out 2>/dev/null) && cmp -s "$tmp/out" "$t/expected.txt"; then
                start=worked
            else
                start=BROKEN; bad=1
            fi
        fi
        printf '%-26s %-4s %-10s %-22s %-22s\n' "$slug" "$arm" "$ref" "$naive" "$start"
    done
done

echo
echo "pipeline, in $work:"
export ZBENCH_KEYS="$work/keys"
for kind in reference naive; do
    for arm in P D; do
        dest="$work/zbench-selfcheck-$kind-$(printf '%s' "$arm" | tr PD xy)"
        rm -rf "$dest"; rm -f "$ZBENCH_KEYS/$(basename "$dest").key"
        ZIMAN="$ziman" "$here/setup.sh" "$arm" "$dest" >/dev/null || { echo "setup failed for $dest"; bad=1; continue; }
        "$here/verify.sh" "$dest" > "$tmp/verify" 2>&1 || { cat "$tmp/verify"; bad=1; }
        for t in "$here"/tasks/*/; do
            slug=$(basename "$t")
            cp "$here/$kind/$slug/$arm.zm" "$dest/$slug/main.zm"
            (cd "$dest" && ./check "$slug/main.zm" >/dev/null 2>&1)
        done
        "$here/verify.sh" "$dest" --after > "$tmp/verify" 2>&1 || { cat "$tmp/verify"; bad=1; }
        "$here/score.sh" "$dest" > /dev/null || bad=1
        echo "  $kind arm $arm: $(tail -n +2 "$dest/SCORE.txt" | grep 'tasks:')  ($(grep 'casts' "$dest/SCORE.txt" | tail -1))"
    done
done
echo
echo "compare.py on the two reference runs (one per arm):"
python3 -I "$here/compare.py" "$work"/zbench-selfcheck-reference-*/score.json
echo
echo "compare.py on the two naive runs (one per arm):"
python3 -I "$here/compare.py" "$work"/zbench-selfcheck-naive-*/score.json
exit $bad
