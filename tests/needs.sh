# `have <token>` for the test scripts the suite runs as whole programs.
#
# A fixture states what it needs in a `tests/lang/<name>.needs` file and run_tests.sh skips it.
# These scripts cannot be skipped that way: the suite execs each one and counts the PASS/FAIL lines
# it prints, so there is no per-test name to hang a marker on -- run_shutdown_test.sh alone prints
# three. So they ask the same question in code, against the same probes in tests/needs/.
#
# **$AVAILABLE when the suite has already probed**, which is the usual case and the reason this is
# not just "run the probe": run_tests.sh runs each probe once for the whole suite, and a script
# that re-ran them would pay for that again per script. Unset means nobody has probed -- somebody
# is running this script by hand -- and then it probes for itself, so running it directly still
# works. `${AVAILABLE+set}` rather than a test for emptiness, because "probed, and nothing is
# available" is a real answer and must not be mistaken for "not probed".
have() {
    if [ "${AVAILABLE+set}" = set ]; then
        case " $AVAILABLE " in
            *" $1 "*) return 0 ;;
            *) return 1 ;;
        esac
    fi
    "${BIN:-./ziman}" "tests/needs/needs_$1.zm" >/dev/null 2>&1
}
