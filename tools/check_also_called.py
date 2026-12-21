#!/usr/bin/env python3
"""Holds the library's `// Also called: a, b, c.` lines to the shape the compiler reads.

The line names what other languages call a function (`json.format` is JavaScript's `stringify`,
Python's `dumps`), and `module 'json' has no function 'stringify'` answers from it with "this
module calls it 'format'". src/loader.c's `declared_alias` reads it **as text**, so a line in the
wrong place or the wrong shape is not an error there -- it is silently never consulted, which is the
failure a convention nobody checks always has. This is the check.

Per file, for every line starting `// Also called: `:
  1. the very next line declares `pub fn NAME` or `pub native fn NAME`, the only position read;
  2. the names are plain identifiers, comma-separated, and the line ends with a full stop;
  3. no name is itself a `pub fn` in the same file -- an alias is consulted only when the name does
     not exist, so one that does is dead;
  4. no name is claimed by two functions in the same file, which would make the answer depend on
     which comes first.

Exits 1 and names each problem."""
import pathlib, re, sys

MARK = "// Also called: "
DECL = re.compile(r"^pub (?:native )?fn ([A-Za-z_][A-Za-z0-9_]*)")
IDENT = re.compile(r"^[a-z_][a-z0-9_]*$")


def check(path, text):
    problems, lines = [], text.split("\n")
    pub = {m.group(1) for l in lines for m in [DECL.match(l)] if m}
    claimed = {}
    for i, line in enumerate(lines):
        if not line.startswith(MARK):
            continue
        where = "%s:%d" % (path, i + 1)
        m = DECL.match(lines[i + 1]) if i + 1 < len(lines) else None
        if m is None:
            problems.append("%s: the next line must declare a `pub fn` -- the compiler reads it nowhere else" % where)
            continue
        body = line[len(MARK):]
        if not body.endswith("."):
            problems.append("%s: end the list with a full stop" % where)
        for name in (n.strip() for n in body.rstrip(".").split(",")):
            if not IDENT.match(name):
                problems.append("%s: %r is not a plain name" % (where, name))
            elif name in pub:
                problems.append("%s: %r is a function in this file, so the alias can never be consulted" % (where, name))
            elif name in claimed and claimed[name] != m.group(1):
                problems.append("%s: %r is already an alias of %r" % (where, name, claimed[name]))
            else:
                claimed[name] = m.group(1)
    return problems


def main(root):
    problems, found = [], 0
    for path in sorted(pathlib.Path(root).rglob("*.zm")):
        text = path.read_text(encoding="utf-8")
        found += text.count("\n" + MARK) + text.startswith(MARK)
        problems += check(path, text)
    for p in problems:
        print("also-called-check: " + p)
    if problems:
        return 1
    print("also-called-check: %d line(s), all in the shape the compiler reads" % found)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "lib"))
