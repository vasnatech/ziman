#!/usr/bin/env python3
"""Fails when a lib/ comment says a shipped feature does not exist.

`docs/reviews/tasks/` is the record of what shipped: a feature is `- [x] **F277**` once it is done.
A comment in `lib/**/*.zm` that says F277 does not exist is then simply false -- and `lib/` comments
are not private notes, because `tools/gen_lib_manual.py` republishes them verbatim into
`docs/lib/*.md` and `ziman --api` prints them to whoever asks. A reader is told, by the library's
own manual, that a feature they are already using has not been written.

Found by the 2026-12-16 developer-experience review (item 25 / B10), which named `widget.zm` saying
F277 "does not exist" and "there are no controls yet" while `lib/ui/controls.zm` is 539 KB with 233
`pub fn`, every one of them built on exactly the `Focusable` that comment predicted.

**Why only this narrow class, when the review also lists prose that is stale in other ways.** A
claim of the form "F<n> does not exist" is mechanically checkable against a checkbox: nothing has to
read the sentence. The rest of B10 -- `time.zm` saying "no BCE" while the code says otherwise,
`layout.md` naming a `split` that is `split_block` -- needs a human to read two things and compare
them, and a guard that pretended to do that would be the kind that cannot fail.

**Past tense is correct and must not be flagged.** "`verify_claims_pem` until F239" and "it did from
F199 until F212" are history, and history is what these comments are for. A first attempt at this
check keyed on `until` and `when` as well and reported 16 lines, 15 of them correct history; only
the two present-tense denials were real. That is why DENIALS below is a short list of phrasings that
assert something is *not there now*, and why adding a looser one would make this worse than nothing.

Run directly, or via `make docs-check`.
"""
import glob
import io
import os
import re
import sys

TASKS = "docs/reviews/tasks/*.md"
LIB = "lib/**/*.zm"

# `- [x] **F277**` in the task records. The unchecked form is tracked too, so that a comment saying
# a *pending* feature does not exist stays legal -- that one is true.
SHIPPED = re.compile(r"^- \[x\] \*\*(F\d+)\*\*", re.M)

# Phrasings that assert non-existence in the present. Deliberately not `until`/`when`/`will`.
DENIALS = re.compile(
    r"(?:does not exist|do not exist|doesn't exist|does not yet exist|do not yet exist"
    r"|is not here yet|are not here yet|is not built yet|are not built yet"
    r"|there (?:is|are) no\b[^.]{0,60}?\byet\b"
    r"|\bno\b[^.]{0,40}?\byet\b[^.]{0,30}?\badds?\b)", re.I)

FEATURE = re.compile(r"\bF(\d+)\b")

# **A comment that quotes a claim it is correcting is not making it.** Recording what a sentence
# used to say is the most useful thing these comments do -- "this said X until <date>, and here is
# what is true now" is how the next reader learns the fact *and* that it was once wrong. To a
# regex that is indistinguishable from the claim itself: fixing the two widget.zm comments made
# this check report three failures instead of none, every one of them the correction.
#
# Quote-stripping alone does not do it, because a quotation wraps across comment lines and the
# opening and closing quotes land on different ones. So a line is exempt when it carries an
# explicit historical marker. The cost, stated plainly: the marker can be written beside a live
# claim and would excuse it. That is a deliberate sentence someone has to compose, which is a
# different thing from prose quietly going stale, and this check only ever claimed to catch the
# second.
HISTORY = re.compile(r"(?:this said|used to say|this used to|said \"|until \d{4}-\d{2}-\d{2}"
                     r"|Until \d{4}-\d{2}-\d{2})", re.I)


def shipped_features():
    found = set()
    for path in sorted(glob.glob(TASKS)):
        text = io.open(path, encoding="utf-8", errors="replace").read()
        found.update(SHIPPED.findall(text))
    # `SHIPPED`'s group already carries the F. Prefixing another one here built a set of `FF277`
    # and the check passed on a tree with two known-false comments in it -- caught only by running
    # it against those two before trusting it, which is the discipline this whole file is about.
    return found


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    os.chdir(root)

    shipped = shipped_features()
    if not shipped:
        print("check_feature_claims: found no '- [x] **F<n>**' lines in %s at all." % TASKS)
        print("  Either the task records moved or their format changed. Refusing to pass: a check")
        print("  with nothing to check against cannot fail, which is worse than not having it.")
        return 1

    bad = []
    for path in sorted(glob.glob(LIB, recursive=True)):
        lines = io.open(path, encoding="utf-8", errors="replace").read().splitlines()
        for n, line in enumerate(lines, 1):
            stripped = line.strip()
            if not stripped.startswith("//") or not DENIALS.search(stripped):
                continue
            if HISTORY.search(stripped):
                continue
            for m in FEATURE.finditer(stripped):
                name = "F" + m.group(1)
                if name in shipped:
                    bad.append((path, n, name, stripped))

    if bad:
        print("%d comment(s) say a shipped feature does not exist:\n" % len(bad))
        for path, n, name, text in bad:
            print("  %s:%d" % (path, n))
            print("      %s" % text)
            print("      -- %s is '- [x]' in docs/reviews/tasks/, so this is published as fact by"
                  % name)
            print("         docs/lib/ and by `ziman --api`.\n")
        return 1

    print("feature claims: %d shipped features, no lib/ comment denies one" % len(shipped))
    return 0


if __name__ == "__main__":
    sys.exit(main())
