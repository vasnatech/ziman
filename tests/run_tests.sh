#!/usr/bin/env bash
# Runs every fixture in tests/lang/.
#
# Single-file fixtures: for each name.zm:
#   - if name.out exists, the program must exit 0 (or the code in a sibling name.exit,
#     for a fixture whose successful, exact-stdout-checked output -- `ziman test`'s
#     PASS/FAIL report, say -- comes with a non-zero exit, such as one or more failed
#     tests) and print exactly that on stdout.
#   - if name.err exists, the program must exit non-zero and that file's content
#     must appear as a substring somewhere in stderr.
#   - if name.diag exists, the program must exit non-zero and its `--json`
#     diagnostics must match that file line for line: `<phase> <line>:<col>`
#     and an optional message substring, one line per diagnostic in order
#     (`...` as a last line allows more after those). `--json` is added to the
#     run automatically, since that is what a .diag fixture is for.
#
#     This is the one kind that can assert *where* an error was reported. A .err
#     fixture says a message appeared somewhere in stderr and nothing about its
#     position, so a diagnostic that names the right problem at the wrong place
#     passes it -- which is exactly what tasks.md F50 and F53 turned out to be.
#     Leaving the substring off asserts position alone, so a fixture about where
#     an error lands does not break when someone rewords the message.
#
# Either kind may have a sibling name.env (KEY=VALUE lines) exported for its run, a sibling
# name.timeout (one number, seconds) for a fixture that is meant to take longer than the five
# seconds every other one gets, and a sibling name.in holding its standard input (every fixture
# without one reads /dev/null).
#
# SKIP="name1 name2" leaves those fixtures out, reporting each as skipped. For a fixture that
# cannot hold under a particular build rather than one that is broken: `make asan` uses it for
# stack_depth_deep_recursion_works, whose frames are several times larger under the sanitizer than
# the stack its own --stack-mb=256 asks for (docs/reviews/tasks/ F14).
#
# Names given as arguments run just those fixtures -- tests/lang/<name>.zm or tests/lang/<name>/main.zm
# -- and nothing else: no worked examples, none of the signal, terminal, window or a11y runners. How
# tests/run_gc_stress_sweep.sh spreads the fixtures over several of these at once; the runners it
# leaves out share a session bus and a terminal, and are why the suite itself runs serially.
#
# JOBS=N runs the tests/lang fixtures N at a time (default 1, one after another; `make test` and
# `make test-nogc` pass the number of cores). Each shard is this script again, given a few names and
# its own log, and the logs are printed whole at the end, so two reports are never interleaved. Only
# the fixtures: the worked examples and the signal, terminal, window and a11y runners stay serial
# after them. The few fixtures with a .timeout run beside the N rather than among them. A fixture
# that asserts on elapsed time, gives a real connection a sub-second deadline, or counts something
# every program shares (process_output_temp_file, files in /tmp) has an empty sibling name.serial and runs by itself once the shards are done.
#
# Multi-file fixtures: a directory tests/lang/name/ with an entry point at
# name/main.zm (and whatever other .zm files it `use`s underneath it) is run
# the same way, checked against sibling name.out / name.err files (outside
# the directory, so the naming convention matches single-file fixtures).
set -uo pipefail
cd "$(dirname "$0")/.."

BIN=${BIN:-./ziman}
SKIP=${SKIP:-}
JOBS=${JOBS:-1}
# Seconds each fixture gets before it is called a deadlock. Five is right for an ordinary
# build and far too tight under a sanitizer: db_cursor_finalizer_no_self_deadlock, a
# 1500-round finalizer stress fixture, runs in well under a second normally and 5.1-5.2s
# under ziman-tsan-gc. Raising it for every build would weaken the guard; the sanitizer
# targets pass a larger one instead.
TIMEOUT=${TIMEOUT:-5}

# **`timeout(1)` is GNU coreutils, and macOS does not have it.** Without this every fixture died
# at `env: timeout: No such file or directory` before the interpreter was invoked -- 1,443 of them,
# reported as the compiler failing. Homebrew installs the same program as `gtimeout`. With neither,
# the suite still runs and says what it has given up: a deadlocked fixture will hang instead of
# being killed, which is worth knowing rather than discovering.
if command -v timeout >/dev/null 2>&1; then
    TIMEOUT_CMD=timeout
elif command -v gtimeout >/dev/null 2>&1; then
    TIMEOUT_CMD=gtimeout
else
    TIMEOUT_CMD=""
    echo "run_tests.sh: no timeout(1) or gtimeout on PATH -- fixtures run without a deadlock guard"
fi
pass=0
fail=0
skipped=0

# **What this build can do, asked rather than assumed.** Every probe in tests/needs/ is a program
# that exits 0 when its capability is present, and a fixture with a sibling `<name>.needs` naming
# a token that is missing is skipped with that reason.
#
# This replaces hand-written `SKIP=` lists, of which there were four across two workflows, naming
# the same fixtures for different reasons and all needing an edit whenever a fixture was renamed or
# split. The build knows what it has; a fixture states what it wants, once, beside itself; and a
# new platform needs no list at all.
#
# One process per probe, deliberately: an absent native raises rather than answering, so a single
# program asking every question would die on the first absence and report nothing about the rest.
# A handful of launches per run, and immune to a raise. tests/needs/README.md says the rest.
# A shard is told the answer (ZIMAN_TESTS_AVAILABLE) rather than asking again.
AVAILABLE="${ZIMAN_TESTS_AVAILABLE:-}"
for probe in tests/needs/needs_*.zm; do
    [ -z "${ZIMAN_TESTS_AVAILABLE+set}" ] || break
    [ -f "$probe" ] || continue
    token=$(basename "$probe" .zm)
    token=${token#needs_}
    # A probe may carry a sibling `.args`, exactly as a fixture does, for a capability that is only
    # visible when the compiler is asked to do something: `settable_stack` is whether `--stack-mb`
    # is honoured, and no program can see that without being run with it.
    probe_args=()
    if [ -f "${probe%.zm}.args" ]; then
        read -r -a probe_args < "${probe%.zm}.args"
    fi
    if ${TIMEOUT_CMD:+$TIMEOUT_CMD $TIMEOUT} "$BIN" ${probe_args[@]+"${probe_args[@]}"} "$probe" >/dev/null 2>&1; then
        AVAILABLE="$AVAILABLE $token"
    fi
done

# The tokens a fixture needs and this build has not got; empty when it can run.
missing_needs() {
    local needs_file="tests/lang/$1.needs" want missing=""
    [ -f "$needs_file" ] || return 0
    while IFS= read -r want || [ -n "$want" ]; do
        case "$want" in ""|\#*) continue ;; esac
        case " $AVAILABLE " in
            *" $want "*) ;;
            *) missing="${missing:+$missing, }$want" ;;
        esac
    done < "$needs_file"
    printf '%s' "$missing"
}

check_fixture() {
    local name="$1" entry="$2"
    for s in $SKIP; do
        if [ "$s" = "$name" ]; then
            echo "SKIP $name"
            skipped=$((skipped + 1))
            return
        fi
    done
    local lacks
    lacks=$(missing_needs "$name")
    if [ -n "$lacks" ]; then
        echo "SKIP $name (needs $lacks)"
        skipped=$((skipped + 1))
        return
    fi
    local out_file="tests/lang/$name.out"
    local err_file="tests/lang/$name.err"

    # An optional tests/lang/<name>.env holds KEY=VALUE lines (blank lines and
    # #-comments ignored) exported for just this fixture's run -- how a fixture
    # exercises os.getenv / environment-variable overrides, since a Ziman program
    # can't set its own environment.
    local env_args=()
    local env_file="tests/lang/$name.env"
    if [ -f "$env_file" ]; then
        while IFS= read -r line; do
            case "$line" in ""|\#*) continue ;; esac
            env_args+=("$line")
        done < "$env_file"
    fi

    # An optional tests/lang/<name>.args holds command-line options (space
    # separated) passed to ziman before the file -- how a fixture exercises
    # --check, --json and --emit-derived.
    local cli_args=()
    local args_file="tests/lang/$name.args"
    if [ -f "$args_file" ]; then
        read -r -a cli_args < "$args_file"
    fi
    # A .diag fixture asserts the structured diagnostics, so it gets --json whether it asked or
    # not: forgetting it would make the fixture compare an empty JSON stream against expectations
    # and fail for a reason that has nothing to do with what it is testing.
    local diag_file="tests/lang/$name.diag"
    if [ -f "$diag_file" ]; then
        cli_args=("--json" "${cli_args[@]+"${cli_args[@]}"}")
    fi

    # An optional tests/lang/<name>.timeout holds a number of seconds for this fixture alone,
    # multiplied by the same factor a sanitizer build raises $TIMEOUT by so one file does not have
    # to know which build it is in. For a fixture that is *meant* to be slow -- `meta_boundary`
    # runs the whole generator path under --gc-stress, which collects at every safe point -- where
    # raising $TIMEOUT for all 1,400 would weaken the deadlock guard for every one of them.
    #
    # **Size it from measurement, not from how long it takes on your machine.** `meta_boundary`
    # asked for 30s, which held here and was within a whisker of not holding anywhere else.
    # Measured 2026-12-11, from the CI logs' own timestamps:
    #
    #     this development machine   14.9s   2.0x the budget
    #     Linux CI, three jobs       20.8s, 21.9s, 22.0s   ~1.4x
    #     macOS CI, the run it passed 25.5s   1.18x
    #     macOS CI, the next run     >30s -- exit 124, reported as "possible deadlock"
    #
    # So it had been one slow runner away from a red gate on every platform, and the first machine
    # slower than this one to meet it called the suite's slowest fixture a deadlock. It is 60s now:
    # >=2.3x every duration anyone has observed, and 6 minutes under a sanitizer build, which is
    # still a useful guard against something that would otherwise hang forever.
    local fixture_timeout="$TIMEOUT"
    local timeout_file="tests/lang/$name.timeout"
    if [ -f "$timeout_file" ]; then
        local want
        read -r want < "$timeout_file"
        fixture_timeout=$((want * TIMEOUT / 5))
        [ "$fixture_timeout" -lt "$want" ] && fixture_timeout="$want"
    fi

    # An optional tests/lang/<name>.in is the program's standard input -- how a fixture exercises
    # io.stdin(), which has nothing else it could read. **Every other fixture gets /dev/null**, and
    # that is the half of this that matters: until now a fixture inherited the *runner's* stdin, so
    # a program that read it would have consumed the suite's own input or blocked forever on a
    # terminal. Empty-by-default makes "reads nothing" the deterministic answer.
    local stdin_file="tests/lang/$name.in"
    [ -f "$stdin_file" ] || stdin_file=/dev/null

    local stdout status stderr
    # `timeout` guards against a genuine deadlock in a spawn/Channel fixture
    # (a mistake in the interpreter's channel/thread handling) hanging the
    # whole suite forever instead of just failing that one fixture.
    # An optional <name>.progargs holds the program's own arguments (after `--`).
    local prog_args=()
    if [ -f "tests/lang/$name.progargs" ]; then
        read -r -a prog_args < "tests/lang/$name.progargs"
        prog_args=(-- ${prog_args[@]+"${prog_args[@]}"})
    fi
    local guard=()
    [ -n "$TIMEOUT_CMD" ] && guard=("$TIMEOUT_CMD" "$fixture_timeout")
    stdout=$(env ${env_args[@]+"${env_args[@]}"} ${guard[@]+"${guard[@]}"} "$BIN" "${cli_args[@]+"${cli_args[@]}"}" "$entry" "${prog_args[@]+"${prog_args[@]}"}" <"$stdin_file" 2>/tmp/ziman_test_stderr.$$)
    status=$?
    stderr=$(cat /tmp/ziman_test_stderr.$$)
    rm -f /tmp/ziman_test_stderr.$$
    if [ "$status" -eq 124 ]; then
        stderr="$stderr"$'\n'"(timed out after ${fixture_timeout}s -- possible deadlock)"
    fi

    if [ -f "$out_file" ]; then
        local expected expected_status
        expected=$(cat "$out_file")
        expected_status=0
        [ -f "tests/lang/$name.exit" ] && expected_status=$(cat "tests/lang/$name.exit")
        if [ "$status" -eq "$expected_status" ] && [ "$stdout" = "$expected" ]; then
            echo "PASS $name"
            pass=$((pass + 1))
        else
            echo "FAIL $name (expected exit $expected_status with matching stdout)"
            echo "  exit=$status"
            echo "  --- expected stdout ---"; echo "$expected" | sed 's/^/  /'
            echo "  --- actual stdout ---"; echo "$stdout" | sed 's/^/  /'
            echo "  --- actual stderr ---"; echo "$stderr" | sed 's/^/  /'
            fail=$((fail + 1))
        fi
    elif [ -f "$diag_file" ]; then
        local report
        printf '%s\n' "$stderr" > "/tmp/ziman_diag_actual.$$"
        report=$(python3 tools/check_diag.py "$diag_file" "/tmp/ziman_diag_actual.$$" 2>&1)
        local diag_status=$?
        rm -f "/tmp/ziman_diag_actual.$$"
        # Diagnostics do not always mean failure. A `#[deprecated]` use is a warning on an ordinary
        # compile, so the program type-checks and exits 0 while still reporting something -- which
        # this branch used to call a failure, because when .diag was added (F57) every diagnostic was
        # an error. `name.exit` names the status to require, exactly as it does for a .out fixture;
        # with no such file the rule is the original "must have failed" (F68).
        local diag_expected_status=""
        [ -f "tests/lang/$name.exit" ] && diag_expected_status=$(cat "tests/lang/$name.exit")
        local status_ok=0
        if [ -n "$diag_expected_status" ]; then
            [ "$status" -eq "$diag_expected_status" ] && status_ok=1
        else
            [ "$status" -ne 0 ] && status_ok=1
        fi
        if [ "$status_ok" -eq 1 ] && [ "$diag_status" -eq 0 ]; then
            echo "PASS $name"
            pass=$((pass + 1))
        else
            echo "FAIL $name (diagnostics do not match $diag_file)"
            echo "  exit=$status${diag_expected_status:+, wanted $diag_expected_status}"
            [ -n "$report" ] && echo "$report"
            fail=$((fail + 1))
        fi
    elif [ -f "$err_file" ]; then
        local needle
        needle=$(cat "$err_file")
        if [ "$status" -ne 0 ] && [[ "$stderr" == *"$needle"* ]]; then
            echo "PASS $name"
            pass=$((pass + 1))
        else
            echo "FAIL $name (expected failure containing: $needle)"
            echo "  exit=$status"
            echo "  --- actual stderr ---"; echo "$stderr" | sed 's/^/  /'
            fail=$((fail + 1))
        fi
    else
        echo "SKIP $name (no .out, .diag or .err fixture)"
    fi
}

if [ "$#" -gt 0 ]; then
    for name in "$@"; do
        if [ -f "tests/lang/$name.zm" ]; then
            check_fixture "$name" "tests/lang/$name.zm"
        elif [ -f "tests/lang/$name/main.zm" ]; then
            check_fixture "$name" "tests/lang/$name/main.zm"
        else
            echo "FAIL $name (no tests/lang/$name.zm or tests/lang/$name/main.zm)"
            fail=$((fail + 1))
        fi
    done
    echo "----"
    if [ "$skipped" -gt 0 ]; then echo "$pass passed, $fail failed, $skipped skipped"; else echo "$pass passed, $fail failed"; fi
    [ "$fail" -eq 0 ]
    exit
fi

names=()
for zm in tests/lang/*.zm; do
    names+=("$(basename "$zm" .zm)")
done
for dir in tests/lang/*/; do
    [ -f "$dir/main.zm" ] && names+=("$(basename "$dir")")
done

run_named() {
    if [ -f "tests/lang/$1.zm" ]; then
        check_fixture "$1" "tests/lang/$1.zm"
    else
        check_fixture "$1" "tests/lang/$1/main.zm"
    fi
}

if [ "$JOBS" -le 1 ]; then
    for name in "${names[@]}"; do run_named "$name"; done
else
    # The fixtures with a .timeout are the slow ones, so they are handed out first: one started
    # last would be running alone after every other shard had finished.
    slow=() rest=() serial=()
    for name in "${names[@]}"; do
        if [ -f "tests/lang/$name.serial" ]; then serial+=("$name")
        elif [ -f "tests/lang/$name.timeout" ]; then slow+=("$name")
        else rest+=("$name"); fi
    done
    shard_logs=$(mktemp -d "${TMPDIR:-/tmp}/ziman_tests.XXXXXX")
    trap 'rm -rf "$shard_logs"' EXIT
    # **A shard gets four times the deadlock guard.** Sharing the machine, a fixture can land on a
    # core far slower than the one it was timed on: db_cursor_finalizer_no_self_deadlock is 0.3s
    # alone, 2.5s alone on one of a laptop's two low-power cores, and passed 5s there with every
    # other core busy (2026-12-30). A deadlock never finishes, so 20s catches it as surely as 5.
    shard_timeout=$((TIMEOUT * 4))
    run_shards() { # run_shards <names per shard> <name>...
        local size="$1"; shift
        [ "$#" -gt 0 ] || return 0
        printf '%s\n' "$@" | BIN="$BIN" SKIP="$SKIP" TIMEOUT="$shard_timeout" LOGS="$shard_logs" \
            ZIMAN_TESTS_AVAILABLE="$AVAILABLE" \
            xargs -P "$JOBS" -n "$size" sh -c 'tests/run_tests.sh "$@" > "$LOGS/$1.log" 2>&1' shard || true
    }
    # One pool each, side by side: a single xargs cannot give two sizes of shard.
    run_shards 1 ${slow[@]+"${slow[@]}"} &
    run_shards 5 ${rest[@]+"${rest[@]}"}
    wait

    # Each shard's own summary is added up, and **a shard that died before writing one is a
    # failure**: its fixtures did not run, and counting only what was printed would hide that.
    reported=0
    for log in "$shard_logs"/*.log; do
        summary=$(tail -n 1 "$log")
        if [[ "$summary" =~ ^([0-9]+)\ passed,\ ([0-9]+)\ failed(,\ ([0-9]+)\ skipped)?$ ]]; then
            pass=$((pass + BASH_REMATCH[1]))
            fail=$((fail + BASH_REMATCH[2]))
            skipped=$((skipped + ${BASH_REMATCH[4]:-0}))
            sed -e '$d' "$log" | sed -e '$d'
        else
            cat "$log"
            echo "FAIL shard starting at $(basename "$log" .log) (ended without a summary)"
            fail=$((fail + 1))
        fi
        reported=$((reported + $(grep -cE '^(PASS|FAIL|SKIP) ' "$log")))
    done
    expected_reports=$((${#slow[@]} + ${#rest[@]}))
    if [ "$reported" -lt "$expected_reports" ]; then
        echo "FAIL shards ($reported fixtures reported of $expected_reports)"
        fail=$((fail + 1))
    fi
    for name in ${serial[@]+"${serial[@]}"}; do run_named "$name"; done
fi

# The worked examples printed in the library manual (docs/lib/examples/<folder>/<module>_example.zm) are real
# programs: each must print exactly its <module>.out, which the manual shows beside it.
for zm in docs/lib/examples/*/*_example.zm; do
    [ -f "$zm" ] || continue
    name=$(basename "$zm" .zm)
    # An example may carry a `.needs` beside itself, exactly as a fixture does -- `use sqlite` in a
    # manual's worked example is as unavailable on a build without SQLite as it is in a fixture.
    # The file lives next to the example rather than in tests/lang/, because that is where the
    # thing it describes lives and a marker apart from its subject is a marker that goes stale.
    example_lacks=""
    if [ -f "${zm%.zm}.needs" ]; then
        while IFS= read -r want || [ -n "$want" ]; do
            case "$want" in ""|\#*) continue ;; esac
            case " $AVAILABLE " in
                *" $want "*) ;;
                *) example_lacks="${example_lacks:+$example_lacks, }$want" ;;
            esac
        done < "${zm%.zm}.needs"
    fi
    if [ -n "$example_lacks" ]; then
        echo "SKIP $name (needs $example_lacks)"
        skipped=$((skipped + 1))
        continue
    fi
    if [ "$($TIMEOUT_CMD ${TIMEOUT_CMD:+$TIMEOUT} "$BIN" "$zm" 2>&1)" = "$(cat "${zm%.zm}.out")" ]; then
        echo "PASS $name"; pass=$((pass + 1))
    else
        echo "FAIL $name (${zm} does not print its .out)"; fail=$((fail + 1))
    fi
done

# Real-signal tests (a fixture can't signal its own process).
while IFS= read -r line; do
    echo "$line"
    case "$line" in
        PASS*) pass=$((pass + 1)) ;;
        FAIL*) fail=$((fail + 1)) ;;
    esac
done < <(BIN="$BIN" AVAILABLE="$AVAILABLE" SKIP="$SKIP" tests/run_shutdown_test.sh 2>&1)

# Real-terminal tests (the suite's own stdin is a /dev/null, by design -- see the .in note above).
# tests/stdlib/terminal_test.zm covers the escape-sequence table, which is pure; this covers raw
# mode actually being entered and, the part that matters, the settings being put back however the
# program ends. A system with no pty prints SKIP and is not counted either way.
while IFS= read -r line; do
    echo "$line"
    case "$line" in
        PASS*) pass=$((pass + 1)) ;;
        FAIL*) fail=$((fail + 1)) ;;
        SKIP*) skipped=$((skipped + 1)) ;;
    esac
done < <(BIN="$BIN" AVAILABLE="$AVAILABLE" SKIP="$SKIP" tests/run_terminal_test.sh 2>&1)

# Real-window tests. tests/stdlib/window_test.zm covers the event protocol, which is pure; this
# covers `present` reaching the screen with its channels in the right order, which is checked by
# screenshotting the window and reading four pixels out of it. Skipped -- not failed -- on a
# headless machine, on a ziman built without the backend (`make gui`), or without ImageMagick.
while IFS= read -r line; do
    echo "$line"
    case "$line" in
        PASS*) pass=$((pass + 1)) ;;
        FAIL*) fail=$((fail + 1)) ;;
        SKIP*) skipped=$((skipped + 1)) ;;
    esac
done < <(BIN="$BIN" AVAILABLE="$AVAILABLE" SKIP="$SKIP" tests/run_window_test.sh 2>&1)

# F275's half that only another process can check: the accessibility tree is published over AT-SPI
# and read back off the session's bus by `tests/tools/atspi_dump.c`, the way a screen reader reads
# it. Skipped -- not failed -- without the backend (`make gui`), without a session accessibility
# bus, or without libatspi to build the reader against.
while IFS= read -r line; do
    echo "$line"
    case "$line" in
        PASS*) pass=$((pass + 1)) ;;
        FAIL*) fail=$((fail + 1)) ;;
        SKIP*) skipped=$((skipped + 1)) ;;
    esac
done < <(BIN="$BIN" AVAILABLE="$AVAILABLE" SKIP="$SKIP" tests/run_a11y_test.sh 2>&1)

# F328's half that only two processes can check: a selection is a live promise between windows, so
# a single program that put text somewhere and read it back would pass with the whole protocol
# missing. Two of the cases use `xclip` as the other end, because two ziman programs agreeing on a
# mistake looks exactly like two ziman programs being right.
while IFS= read -r line; do
    echo "$line"
    case "$line" in
        PASS*) pass=$((pass + 1)) ;;
        FAIL*) fail=$((fail + 1)) ;;
        SKIP*) skipped=$((skipped + 1)) ;;
    esac
done < <(BIN="$BIN" AVAILABLE="$AVAILABLE" SKIP="$SKIP" tests/run_clipboard_test.sh 2>&1)

# The keep-alive pool's half that only another implementation can check: a peer that sends a FIN
# and then never closes, so a write from here still succeeds and only the read finds out. `net` has
# no half-close, so the other end is python3 (skipped without it). `httpclient_basic` and
# `httpclient_binary` already post on a parked connection their server has closed, and both passed
# on Linux for months while failing on macOS -- because which of two packets won decided whether
# the failure landed on a stage that may be retried. This one removes the race from the
# measurement rather than running the same coin flip again.
while IFS= read -r line; do
    echo "$line"
    case "$line" in
        PASS*) pass=$((pass + 1)) ;;
        FAIL*) fail=$((fail + 1)) ;;
        SKIP*) skipped=$((skipped + 1)) ;;
    esac
done < <(BIN="$BIN" AVAILABLE="$AVAILABLE" SKIP="$SKIP" tests/run_keepalive_test.sh 2>&1)

# F274's half that only a daemon and an engine can check: keys go to a real input method and what
# comes back fits `edit`'s pre-edit model. The plumbing runs wherever ibus does; the composition
# itself is opt-in, because switching the engine changes what the user's other windows do -- see
# tests/run_ibus_test.sh. Skipped -- not failed -- without the backend (`make gui`) or a daemon.
while IFS= read -r line; do
    echo "$line"
    case "$line" in
        PASS*) pass=$((pass + 1)) ;;
        FAIL*) fail=$((fail + 1)) ;;
        SKIP*) skipped=$((skipped + 1)) ;;
    esac
done < <(BIN="$BIN" AVAILABLE="$AVAILABLE" SKIP="$SKIP" tests/run_ibus_test.sh 2>&1)

echo "----"
if [ "$skipped" -gt 0 ]; then echo "$pass passed, $fail failed, $skipped skipped"; else echo "$pass passed, $fail failed"; fi
[ "$fail" -eq 0 ]
