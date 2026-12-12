#!/usr/bin/env bash
# The terminal tests that need a real terminal: raw mode actually entered, a real escape sequence
# assembled into a key, and -- the one that matters -- the settings put back however the program
# ends. A .zm fixture cannot do any of it, because the suite's stdin is not a terminal and a Ziman
# program cannot signal itself. Run by tests/run_tests.sh; prints PASS/FAIL lines in its format.
#
# tests/stdlib/terminal_test.zm covers the escape-sequence table, which is pure. This covers the
# half that is not. See docs/design/terminal.md §3.1 and §10.
#
# **This script has no `have` check, unlike run_shutdown_test.sh and run_keepalive_test.sh, and
# that is on purpose rather than unfinished.** Both of these tests fail on wasm32 -- "raw mode was
# not actually entered (echo/canon)" and "the alternate screen was never left" -- because
# NODERAWFS does not implement termios. So the capability is ziman's raw mode working, and there is
# no sound way to ask for it here:
#
#   * **A probe cannot ask.** Every probe in tests/needs/ runs with the suite's stdin, which is
#     /dev/null, and entering raw mode on a non-terminal fails on every platform. The probe would
#     report "absent" everywhere and skip these two tests for good.
#   * **This script must not ask by doing it.** It has the pty machinery, so it could run a small
#     program in one and check -- and that is the trap the `fine_clock` probe was rewritten to
#     avoid: a check that performs the thing under test means a regression in raw mode makes the
#     check fail, which skips the tests, which hides the regression.
#   * **Asking a different question is worse.** wasm32 also has no `processes` and no `sockets`,
#     and either would "work" as a stand-in here -- which is exactly the proxy mistake that made
#     `locale_data` answer "present" on a platform with no locale data and `fine_clock` answer
#     "present" on a clock that cannot order two events in a millisecond. Twice is enough.
#
# What would settle it is a probe that distinguishes "termios is not implemented" (ENOSYS) from
# "this is not a terminal" (ENOTTY) -- the same call, two different errors -- which needs either a
# native that reports the errno or a stable way to read it from the message. Until then these two
# stay in wasm32's failure list, which is at least true.
set -uo pipefail
cd "$(dirname "$0")/.."
BIN=${BIN:-./ziman}
fail=0

run_case() {
    local name="$1" mode="$2" program="$3"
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
