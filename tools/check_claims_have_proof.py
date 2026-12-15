#!/usr/bin/env python3
"""Every "we cannot do X" claim in docs/syntax/ must name a fixture that proves it.

`check_not_yet.py` beside this one catches a narrower shape -- a "Not yet" list naming a specific
`pub` identifier that already exists -- and its own docstring records the blind spot: a claim made
in prose, with no backticked name that could ever collide with a declaration, "is unverifiable this
way and correctly never flagged; that class of staleness still needs a human doc sweep".

The 2026-12-14 language-design review did that sweep and found three live mismatches sitting in
exactly that blind spot (P1-16):

  * "Not yet supported: ... or as a value"  -- `switch` as a value works, and is documented two
    files away in modules.md's value blocks.
  * "Not yet: HTTP/2, multipart, compression, trailers" -- three of the four had shipped:
    multipart.zm has five `pub` functions, respond.zm has `compressed()`, and server.zm documents
    trailers as read and ignored.
  * "An arm's value ... may be `foo()?`" -- there is no postfix `?`; writing one says so.

A human sweep finds these once. What keeps them found is a `.err` fixture asserting the refusal,
because a claim with a fixture behind it fails the suite on the day it stops being true. So this
script requires one: a claim carries `<!-- proof: name ... -->`, naming fixtures under tests/lang/,
and the names must exist.

`<!-- proof: none -- <reason> -->` is accepted and is not a loophole: an unimplemented wire
protocol has no refusal to assert, and `make check` cannot tell "we do not speak HTTP/2" from
"nobody asked us to". The reason is required so that the exemption is an argument rather than a
shrug, and the list of them is short enough to read.

Deliberately narrow: three phrasings, all of them unambiguous claims about something the language
refuses. "cannot" appears 43 times in docs/syntax/ and is mostly descriptive -- "a local cannot
shadow a global val" is a rule the type checker enforces in fixtures of its own -- so widening this
to every negation would bury the nine claims that matter in prose that is already checked elsewhere.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SYNTAX = ROOT / "docs" / "syntax"
FIXTURES = ROOT / "tests" / "lang"

# The claim shapes. Each is a statement that Ziman refuses or lacks something specific.
CLAIMS = (
    re.compile(r"\bNot yet\b", re.IGNORECASE),
    re.compile(r"\bis a syntax error\b"),
    re.compile(r"\bnot supported\b"),
)
PROOF = re.compile(r"<!--\s*proof:\s*(.*?)\s*-->", re.DOTALL)
# A claim inside double quotes is a citation of a wording, not a claim -- the same exemption
# check_not_yet.py makes, and for the same reason: this file quotes three stale sentences above.
QUOTED = re.compile(r'"[^"]*(Not yet|is a syntax error|not supported)[^"]*"', re.IGNORECASE)

failures = []
checked = 0
exempt = 0

for path in sorted(SYNTAX.glob("*.md")):
    lines = path.read_text().splitlines()
    for i, line in enumerate(lines):
        if not any(c.search(line) for c in CLAIMS):
            continue
        if QUOTED.search(line):
            continue
        checked += 1
        # The marker may be on the claim's line or in the few that follow it, since a claim is
        # often a bullet whose sentence wraps.
        window = "\n".join(lines[i:i + 6])
        m = PROOF.search(window)
        rel = f"{path.relative_to(ROOT)}:{i + 1}"
        if m is None:
            failures.append(f"{rel}: claim with no '<!-- proof: ... -->' marker\n    {line.strip()}")
            continue
        body = " ".join(m.group(1).split())
        if body.startswith("none"):
            if not re.search(r"none\s*--\s*\S", body):
                failures.append(f"{rel}: 'proof: none' must give a reason after '--'")
            else:
                exempt += 1
            continue
        names = body.split()
        for name in names:
            if not (FIXTURES / f"{name}.zm").exists():
                failures.append(f"{rel}: names fixture '{name}', which does not exist")

if failures:
    print("check_claims_have_proof.py: a claim in docs/syntax/ is not backed by a fixture\n")
    for f in failures:
        print(f"  {f}")
    print("\nAdd a `.err` fixture asserting the refusal and name it in a `<!-- proof: ... -->`")
    print("marker, or `<!-- proof: none -- why no fixture can assert this -->`.")
    sys.exit(1)

print(f"check_claims_have_proof.py: {checked} claim(s) in docs/syntax/, each with a fixture "
      f"({exempt} exempt with a stated reason)")
