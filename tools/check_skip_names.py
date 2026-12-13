#!/usr/bin/env python3
"""Every fixture a workflow skips must exist.

`tests/run_tests.sh` compares each `SKIP=` word against each fixture name and leaves out what
matches. A word that matches nothing is not an error there and never could be sensibly -- the
runner cannot tell a typo from a fixture somebody deleted -- so it is silently a no-op, and the
skip it was meant to be stops happening. Which shows up as a platform going red for a reason the
workflow believed it had already accounted for.

**This became worth guarding on 2026-12-11**, when `crypto_passwords` was split into one fixture
per feature guard (`_bcrypt_verify`, `_bcrypt_hash`, `_argon2`) and four skip lists across two
workflows had to be rewritten at once -- one of them the release build's, which guards a shipping
binary. Twelve names, hand-edited, each of which fails silently if wrong.

The reverse is deliberately NOT checked. A fixture no workflow skips is the normal case, and a
platform that stops needing a skip should simply drop it.

    python3 tools/check_skip_names.py
"""

import glob
import io
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORKFLOWS = (".github/workflows/gate.yml", ".github/workflows/release.yml")


def fixture_names():
    """Every name the suite can skip: fixtures, and what the test scripts declare they report.

    **The second half was missing and the gap was real.** $SKIP reached only tests/lang fixtures,
    so naming a test printed by one of tests/run_*.sh skipped nothing and warned nobody -- which
    this check caught on 2026-12-12 by refusing two such names in gate.yml. The scripts honour
    $SKIP now (tests/needs.sh, `skip_requested`), and each one that reports names declares them in
    a `# reports:` line, because nothing else in the tree knows those names exist.
    """
    names = set()
    for zm in glob.glob(os.path.join(ROOT, "tests/lang/*.zm")):
        names.add(os.path.basename(zm)[:-3])
    for entry in glob.glob(os.path.join(ROOT, "tests/lang/*/main.zm")):
        names.add(os.path.basename(os.path.dirname(entry)))
    for script in glob.glob(os.path.join(ROOT, "tests/run_*.sh")):
        for line in io.open(script, encoding="utf-8").read().splitlines():
            if line.startswith("# reports:"):
                names.update(line[len("# reports:"):].split())
    return names


def main():
    names = fixture_names()
    if not names:
        print("check_skip_names.py: found no fixtures at all, so this read the wrong thing",
              file=sys.stderr)
        return 1
    problems = []
    checked = 0
    for wf in WORKFLOWS:
        path = os.path.join(ROOT, wf)
        if not os.path.exists(path):
            problems.append("%s does not exist; this check names it" % wf)
            continue
        text = io.open(path, encoding="utf-8").read()
        # A SKIP= list may be split over lines with a trailing backslash, which the shell joins.
        for block in re.findall(r'SKIP="([^"]*)"', text, re.S):
            for word in block.replace("\\", " ").split():
                checked += 1
                if word not in names:
                    problems.append("%s skips %r, which is not a fixture -- so it skips nothing"
                                    % (os.path.basename(wf), word))
    for p in problems:
        print("check_skip_names.py: %s" % p, file=sys.stderr)
    if problems:
        return 1
    print("check_skip_names.py: all %d skipped fixture names exist" % checked)
    return 0


if __name__ == "__main__":
    sys.exit(main())
