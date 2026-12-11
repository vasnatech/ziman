#!/usr/bin/env python3
"""Every release URL written down names the newest tag.

A download link has to name a version -- `curl` needs a real URL, and GitHub's
`/releases/latest` skips pre-releases, so it cannot stand in for one. That makes these links
the one place in the repository that goes stale by someone *else* doing something: cut a tag,
and every `releases/download/v.../` in the tree is quietly a version behind.

The website avoids the problem by linking the releases page and naming no version. The README
cannot: a copy-and-paste command is most of its value. So this is the guard.

    python3 tools/check_release_links.py

With no tags in the clone -- a shallow CI checkout, say -- it says so and passes, because
`git describe` has nothing to compare against and a check that cannot run is not a failure.
"""

import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# Where a release URL may appear. The website is deliberately not here: it names no version.
FILES = ["README.md", "AGENTS.md", "docs/TUTORIAL.md", "docs/CHEATSHEET.md"]
URL = re.compile(r"releases/download/(v[0-9][^/\s)]*)/")


def newest_tag():
    r = subprocess.run(["git", "-C", ROOT, "tag", "--list", "v*", "--sort=-v:refname"],
                       capture_output=True, text=True)
    tags = [t for t in r.stdout.split() if t]
    return tags[0] if tags else None


def main():
    tag = newest_tag()
    if tag is None:
        print("check_release_links.py: no v* tags in this clone, so there is nothing to check")
        return 0

    problems = []
    for name in FILES:
        path = os.path.join(ROOT, name)
        if not os.path.isfile(path):
            continue
        for found in set(URL.findall(open(path, encoding="utf-8").read())):
            if found != tag:
                problems.append("%s links the %s binary, but the newest tag is %s"
                                % (name, found, tag))
    for p in sorted(problems):
        print("check_release_links.py: %s" % p, file=sys.stderr)
    if problems:
        print("check_release_links.py: a download link is behind the newest tag (%d)"
              % len(problems), file=sys.stderr)
        return 1
    print("check_release_links.py: every release link names %s" % tag)
    return 0


if __name__ == "__main__":
    sys.exit(main())
