#!/usr/bin/env python3
"""A line-coverage figure for lib/, merged across the whole fixture suite.

Two things make this possible, and neither is obvious (docs/reviews/tasks/ F135).

A module reached through `use` is normally the copy bundled into the binary, and a bundled
declaration carries a NULL `source_file` -- which `src/coverage.c` uses to decide what to count, so
`lib/` was invisible to `--coverage` exactly as it was to `--lint` (F133). Pointing
ZIMAN_MODULE_PATH at the sources loads them from disk with real paths and they are counted.

And coverage is per process, while the suite is 1,330 separate ones. F13 added `--coverage-lcov`
for this: each fixture writes its own .info and they are merged here by taking, for every line, the
highest hit count any run gave it.

**What this figure is over, which is not all of lib/.** A fixture only contributes coverage for the
modules it actually loads from disk, and a large part of lib/ cannot be loaded from disk at all: a
*multi-part* module (lib/core/charset, lib/http/server, lib/http/client, lib/http/rest,
lib/ui/desktop, lib/ui/theme) is several files concatenated into the binary, while on disk the
loader's directory-module rule reads only `<name>/<name>.zm` and never its siblings -- so
`use charset` under ZIMAN_MODULE_PATH loads half a module and fails on the first name the other half
defines. 201 of the 1,330 fixtures fail exactly that way and would otherwise have contributed. The totals below therefore cover the
single-file modules the suite reaches and say so; `reached` on the summary line is the honest
denominator, not the size of lib/.

Usage: tools/lib_coverage.py [--lcov out.info]. Prints a per-module table and the total.
"""
import os
import subprocess
import sys
import tempfile
from collections import defaultdict

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")

# **Every directory under lib/, discovered rather than listed.** The hand-written list said
# `core, db, http, time` and so reported nothing at all about `lib/ui`, `lib/graphics` and
# `lib/prelude` -- which between them are most of the library. A list is what went stale when lib/
# grew; asking the filesystem cannot.
LIB = os.path.join(ROOT, "lib")
DIRS = ["lib/" + name for name in sorted(os.listdir(LIB))
        if os.path.isdir(os.path.join(LIB, name))]

# The fixture suite. **`tests/lang`, not `tests/fixtures`** -- the latter exists but holds a `jpeg`
# directory and not one `.zm`, so this globbed it, found nothing, ran nothing, and exited 1 saying
# the module path must be wrong. It was not: there were no fixtures. (The 2026-12-16 review's P1-9.)
FIXTURES = os.path.join(ROOT, "tests", "lang")


def fixtures():
    for name in sorted(os.listdir(FIXTURES)):
        if name.endswith(".zm"):
            yield os.path.join(FIXTURES, name)


def args_for(path):
    side = path[:-3] + ".args"
    if os.path.exists(side):
        return open(side).read().split()
    return []


def merge(info_path, hits):
    current = None
    for line in open(info_path):
        line = line.strip()
        if line.startswith("SF:"):
            current = line[3:]
        elif line.startswith("DA:") and current:
            n, count = line[3:].split(",")
            key = (current, int(n))
            hits[key] = max(hits.get(key, 0), int(count))


def main():
    env = dict(os.environ, ZIMAN_MODULE_PATH=":".join(os.path.join(ROOT, d) for d in DIRS))
    hits = {}
    ran = 0
    multipart = 0
    expected = 0
    other = 0
    total_fixtures = 0
    with tempfile.TemporaryDirectory() as tmp:
        for i, fx in enumerate(fixtures()):
            total_fixtures += 1
            out = os.path.join(tmp, "%d.info" % i)
            try:
                r = subprocess.run([os.path.join(ROOT, "ziman"), "--coverage",
                                    "--coverage-lcov=" + out] + args_for(fx) + [fx],
                                   env=env, capture_output=True, timeout=20)
            except subprocess.TimeoutExpired:
                other += 1
                continue
            if os.path.exists(out):
                merge(out, hits)
                ran += 1
            elif os.path.exists(fx[:-3] + ".err"):
                # A fixture with a `.err` sibling is *meant* not to compile -- 638 of the 1,330 are
                # diagnostics tests. Counting those as failures made the summary read as though half
                # the suite were broken, which is the sort of alarming number that gets ignored.
                #
                # **Asked before the multi-part test below, not after.** Either way these contribute
                # no coverage, but a `.err` fixture that happens to trip the multi-part blocker on
                # its way to failing was being counted against that blocker -- which inflated the one
                # number that is supposed to mean "coverage this is costing us" by 74 (275 -> 201).
                expected += 1
            elif b"charset/charset.zm" in (r.stderr or b""):
                # The multi-part blocker above, counted rather than shrugged at: it is the single
                # biggest reason this figure is narrow, and a number nobody can explain is worse
                # than no number.
                multipart += 1
            else:
                other += 1

    per_file = defaultdict(lambda: [0, 0])  # [hit, total]
    for (sf, _line), count in hits.items():
        rel = os.path.relpath(sf, ROOT) if os.path.isabs(sf) else sf
        if not rel.startswith("lib/"):
            continue
        per_file[rel][1] += 1
        if count > 0:
            per_file[rel][0] += 1

    if not per_file:
        print("lib_coverage.py: no lib/ lines were counted at all -- is ZIMAN_MODULE_PATH reaching "
              "the sources?", file=sys.stderr)
        sys.exit(1)

    hit = sum(v[0] for v in per_file.values())
    total = sum(v[1] for v in per_file.values())
    for rel in sorted(per_file, key=lambda r: per_file[r][0] / max(per_file[r][1], 1)):
        h, t = per_file[rel]
        print("  %-28s %5d/%-5d %3d%%" % (rel, h, t, round(100 * h / t) if t else 0))
    # **How many modules exist, beside how many were reached.** Without this the percentage reads as
    # "the library is 61% covered" when it is 61% of a fifth of it -- which is how a figure that
    # flatters stays unchallenged. `on_disk` counts single-file modules only; a multi-part module is
    # one module however many files it is.
    on_disk = 0
    for d in DIRS:
        full = os.path.join(ROOT, d)
        for name in os.listdir(full):
            if name.endswith(".zm"):
                on_disk += 1
            elif os.path.isdir(os.path.join(full, name)):
                on_disk += 1
    print("lib_coverage.py: %d/%d lines (%d%%) across %d of lib/'s %d modules, "
          "from %d of %d fixtures"
          % (hit, total, round(100 * hit / total), len(per_file), on_disk, ran, total_fixtures))
    print("  (%d of the rest expect a compile error and are diagnostics tests; %d could not load a "
          "multi-part lib module from disk -- see this file's own docstring, and it is why lib/http "
          "and lib/ui are absent above; %d failed for some other reason)"
          % (expected, multipart, other))
    # The two database drivers are not reachable from `tests/lang/` at all -- they need a live
    # server, and their suites are `tests/run_pg_tests.sh` and `run_mysql_tests.sh`. Reporting one
    # number that silently includes a thousand lines nothing here could ever execute would make the
    # figure look worse than the suite is, and would hide movement in everything else.
    drivers = {r: v for r, v in per_file.items() if r in ("lib/db/pg.zm", "lib/db/mysql.zm")}
    if drivers:
        dh = sum(v[0] for v in drivers.values())
        dt = sum(v[1] for v in drivers.values())
        print("  (of which %d/%d lines are the pg and mysql drivers, which this suite cannot reach: "
              "%d/%d = %d%% without them)"
              % (dh, dt, hit - dh, total - dt, round(100 * (hit - dh) / (total - dt))))


if __name__ == "__main__":
    main()
