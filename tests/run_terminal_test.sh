#!/usr/bin/env bash
# The terminal tests that need a real terminal: raw mode actually entered, a real escape sequence
# assembled into a key, and -- the one that matters -- the settings put back however the program
# ends. A .zm fixture cannot do any of it, because the suite's stdin is not a terminal and a Ziman
# program cannot signal itself. Run by tests/run_tests.sh; prints PASS/FAIL lines in its format.
#
# tests/stdlib/terminal_test.zm covers the escape-sequence table, which is pure. This covers the
# half that is not. See docs/design/terminal.md §3.1 and §10.
#
# **Both tests want two things: a terminal to run in, and a build that implements raw mode.** The
# first the pty helper below provides. The second is `terminal.raw_mode_available()`, added for
# exactly this: `is_tty` cannot answer it, because a probe runs with the suite's stdin (/dev/null)
# and `is_tty` is false everywhere then. `raw_mode_available` asks `tcgetattr` and reads the errno --
# ENOTTY is "termios works, this is not a terminal", ENOSYS is "the call does not exist".
#
# It took a native because for a while there was nothing sound to ask. A probe could not test raw
# mode by entering it (no terminal); this script could have, having the pty, but a check that
# performs the thing under test means a regression in raw mode skips the tests that would catch it;
# and borrowing another token -- wasm32 also lacks `processes` and `sockets` -- is the proxy mistake
# that made `locale_data` answer "present" on a platform with no locale data, and that made a
# `fine_clock` probe answer "absent" on macOS, where the fixture it gated passes.
set -uo pipefail
cd "$(dirname "$0")/.."
BIN=${BIN:-./ziman}
. tests/needs.sh

# The names this script prints, declared so tools/check_skip_names.py can accept them in a
# workflow's SKIP= -- they are not tests/lang fixtures and nothing else knows they exist.
# reports: terminal_keys terminal_scope_restores terminal_crash_restores terminal_sigterm_restores terminal_screen_crash terminal_screen_sigterm

# **All six, named one at a time.** The suite counts the lines it is given, so a script that
# printed nothing would make these vanish from the totals rather than be reported as skipped -- and
# the first version of this guard named only the two that fail on wasm32, which would have silently
# dropped the other four. Every test this script can print has to be printed.
#
# That the other four PASS on a build with no raw mode is worth a second look by whoever gets to
# it: `terminal_scope_restores` and friends assert the settings are put BACK, which is trivially
# true of settings that were never changed. They may well be passing there for no reason.
if ! have raw_mode; then
    for t in terminal_keys terminal_scope_restores terminal_crash_restores \
             terminal_sigterm_restores terminal_screen_crash terminal_screen_sigterm; do
        echo "SKIP $t (needs raw_mode)"
    done
    exit 0
fi
fail=0

run_case() {
    local name="$1" mode="$2" program="$3"
    if skip_requested "$name"; then
        echo "SKIP $name"
        return 0
    fi
    if ! BIN="$BIN" timeout 30 python3 -I tests/terminal_pty.py "$name" "$mode" "$program"; then
        fail=1
    fi
}

run_case terminal_keys           keys        tests/integration/terminal/keys.zm
run_case terminal_scope_restores after_scope tests/integration/terminal/after_scope.zm
run_case terminal_crash_restores crash       tests/integration/terminal/crash.zm
run_case terminal_sigterm_restores sigterm   tests/integration/terminal/keys.zm
run_case terminal_screen_sigterm   screen_sigterm tests/integration/terminal/screen.zm
run_case terminal_screen_crash     screen_crash   tests/integration/terminal/screen_crash.zm

exit "$fail"
