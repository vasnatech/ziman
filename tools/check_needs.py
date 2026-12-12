#!/usr/bin/env python3
"""Every capability a fixture asks for must be one something can answer.

A `tests/lang/<name>.needs` file names the tokens that fixture requires, and `tests/run_tests.sh`
keeps a token only if `tests/needs/needs_<token>.zm` exits 0. So a token with no probe is never
available and the fixture is skipped on every platform, for ever, silently -- the fixture still
reports, so nothing looks wrong, and the coverage is simply gone. A typo does exactly that.

The reverse is checked too: a `.needs` beside no fixture is a fixture that was renamed or deleted
with its marker left behind, which is a lie about a test that no longer exists.

A probe nobody uses is NOT an error. Writing the probe before the markers is the sane order, and a
capability that stops being scarce should keep its probe rather than have it deleted and rewritten.

    python3 tools/check_needs.py
"""

import glob
import io
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main():
    probes = set()
    for p in glob.glob(os.path.join(ROOT, "tests/needs/needs_*.zm")):
        probes.add(os.path.basename(p)[len("needs_"):-len(".zm")])
    if not probes:
        print("check_needs.py: found no probes in tests/needs/, so this read the wrong thing",
              file=sys.stderr)
        return 1

    problems = []
    tokens_seen = 0
    # Fixtures, and the library manual's worked examples, which the suite runs the same way and
    # which carry their markers beside themselves.
    files = sorted(glob.glob(os.path.join(ROOT, "tests/lang/*.needs")) +
                   glob.glob(os.path.join(ROOT, "docs/lib/examples/*/*.needs")))
    for needs in files:
        name = os.path.basename(needs)[:-len(".needs")]
        subject = needs[:-len(".needs")] + ".zm"
        multi = os.path.join(os.path.dirname(needs), name, "main.zm")
        if not os.path.exists(subject) and not os.path.exists(multi):
            problems.append("%s has no subject -- %s does not exist"
                            % (os.path.relpath(needs, ROOT), os.path.relpath(subject, ROOT)))
        for line in io.open(needs, encoding="utf-8").read().splitlines():
            token = line.strip()
            if not token or token.startswith("#"):
                continue
            tokens_seen += 1
            if token not in probes:
                problems.append("%s.needs wants %r, which has no tests/needs/needs_%s.zm -- so it "
                                "is never available and that fixture is skipped everywhere"
                                % (name, token, token))

    for p in problems:
        print("check_needs.py: %s" % p, file=sys.stderr)
    if problems:
        return 1
    print("check_needs.py: %d capability request(s) in %d file(s), all answerable by a probe"
          % (tokens_seen, len(files)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
