#!/usr/bin/env python3
"""Check that AGENTS.md still describes this compiler.

AGENTS.md opens by promising that everything in it is a command you can run and
nothing is a fact you have to take on trust. That promise decays on its own: a flag gets
renamed, a document moves, and the file keeps saying so with complete confidence. This is
what stops it.

Two things, both cheap and certain:

  * every `--flag` the document names is a flag `ziman --help` knows;
  * every repository path it points at exists.

What this deliberately does NOT do is run the commands and compare their output. That
would be the stronger check and it would duplicate the fixture suite, which already holds
`--check`, `--json`, `--lint`, `--fmt` and `--emit-derived` to their exact behaviour --
tests/lang has a fixture per flag. The gap this closes is the one nothing else covers: a
document naming something that is no longer there.

    python3 tools/check_agents_doc.py            # uses ./ziman
    python3 tools/check_agents_doc.py ./ziman-nogc
"""

import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOC = os.path.join(ROOT, "AGENTS.md")

# A flag as the document writes it. `--api` and friends appear inside fenced blocks and in
# prose, both as `--flag` and as `` `--flag` ``.
FLAG = re.compile(r"--[a-z][a-z0-9-]*")

# A repository path the document points at: a markdown link target that is not a URL, and the
# `docs/...` paths named in the table.
LINK = re.compile(r"\]\(([^)#]+)\)")
PATH = re.compile(r"`((?:docs|tests|lib|src|tools)/[A-Za-z0-9_./-]+)`")


def flags_the_compiler_knows(binary):
    help_text = subprocess.run([binary, "--help"], capture_output=True, text=True).stdout
    return set(FLAG.findall(help_text))


def main(argv):
    binary = argv[1] if len(argv) > 1 else os.path.join(ROOT, "ziman")
    if not os.path.isfile(binary):
        print("check_agents_doc.py: %s is not built; run `make` first" % binary, file=sys.stderr)
        return 2
    if not os.path.isfile(DOC):
        print("check_agents_doc.py: AGENTS.md is missing", file=sys.stderr)
        return 1

    doc = open(DOC, encoding="utf-8").read()
    known = flags_the_compiler_knows(binary)
    problems = []

    # `--write` and `--canonical` are modifiers of --fmt rather than flags of their own, and
    # --help describes them in prose; they are listed here so the check stays about names the
    # compiler really has.
    for flag in sorted(set(FLAG.findall(doc))):
        if flag not in known:
            problems.append("AGENTS.md names %s, which `ziman --help` does not" % flag)

    for path in sorted(set(LINK.findall(doc)) | set(PATH.findall(doc))):
        if path.startswith(("http://", "https://", "mailto:")):
            continue
        if not os.path.exists(os.path.join(ROOT, path.rstrip("/"))):
            problems.append("AGENTS.md points at %s, which is not in the repository" % path)

    for p in problems:
        print("check_agents_doc.py: %s" % p, file=sys.stderr)
    if problems:
        print("check_agents_doc.py: AGENTS.md is out of step with the compiler (%d problem(s))"
              % len(problems), file=sys.stderr)
        return 1
    print("check_agents_doc.py: AGENTS.md's flags and paths all exist")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
