#!/usr/bin/env python3
"""Generates the library manual, docs/lib/, from the bundled modules' own source.

Each module under lib/ becomes docs/lib/<name>.md: its header comment is the introduction, every
`pub` item is an entry (its signature, then its own comment), and a `// ---- title` divider line in
the source starts a section. A module's worked example, when there is one, is
docs/lib/examples/<name>_example.zm (a program the test suite runs); it is included in the page.
docs/lib/README.md is the index. Nothing here is written by hand except the example programs and
the grouping in GROUPS below, so the manual cannot drift from the code: regenerate it with
`make corelib-reference`; `make lib-manual-check` fails if the committed pages differ.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "docs", "lib")

GROUPS = [
    ("Data and formats", "core", ["json", "codec", "paging", "expr", "ndjson", "csv", "toml", "yaml", "xml", "ini", "markdown", "properties",
                                   "number", "math", "bits", "encoding", "uuid", "regex", "compress", "crypto", "jwt", "otp",
                                   # Beside `encoding` on purpose: the two are a pair a reader
                                   # mixes up, and the pages say which is which. `encoding` is
                                   # base-N over bytes with no meaning as text; `charset` is text
                                   # and the bytes that stand for it in a named character set.
                                   "charset",
                                   "mime"]),
    # The group's directory is where the source is read from, so a module listed here lives in
    # lib/<dir>/. `schedule` sits under Time because it is built on `time` and `clock` and reads
    # as part of that family; `clock` stays under System with `random` and `uuid`, the other thin
    # wrappers over a native primitive.
    ("Time", "time", ["time", "zone", "schedule"]),
    # `terminal` and `window` used to be here and are now under User interface, where they went when
    # lib/ui gained a folder per backend: both are a way of putting an interface on a screen.
    # The old note, kept because the reasoning still applies to `io` and `os`:
    # `terminal` is under System with `io` and `os`, not a group of its own: it is a wrapper over a
    # native primitive (termios) in the same way `clock` and `random` are, and a reader meets it by
    # wanting to read a key rather than by writing a kind of application.
    ("System", "core", ["io", "fs", "os", "process", "thread", "log", "metrics", "random", "clock", "locale"]),
    ("Networking", "core", ["net", "url"]),
    ("HTTP", "http", ["http", "server", "client"]),
    # **`rest` is its own group, not a line under HTTP**: it is the framework over the server --
    # endpoints, the table, dispatch, the request bindings -- and a reader meets it by writing a
    # resource API rather than by reaching for a socket. Split out of `server` on 2026-11-01; see
    # lib/http/rest/rest.zm for the two misplaced functions that made the case.
    ("REST", "http", ["rest"]),
    ("Databases", "db", ["db", "datasource", "migrate", "sqlite", "pg", "mysql", "memdb", "sql", "eql"]),
    # **`batch` lives in lib/core, not lib/db.** It keeps its runs in a table and reaches them
    # through `datasource`, which is why it was filed with the database family at first -- but that
    # is where it *stores* something, not what it is about. `lib/db` is for talking to a database;
    # this is a job repository, and a reader meets it by having work that must survive a crash.
    # `schedule` decides *when* something runs and this records *what happened*: the two compose
    # and neither contains the other.
    ("Jobs", "core", ["batch"]),
    ("Testing", "core", ["test"]),
    # Its own group rather than a line under Data, because the rules and the generator are one
    # feature: you meet `validate` either by writing `#[derive(Validate)]` on a request struct or
    # by calling a rule directly, and the two readings want the same page.
    ("Validation", "core", ["validate", "derive_validate"]),
    # The compiler's own metamodel and the generators written against it -- `meta` is what
    # `src/derive.c` hands a generator, and `derive_ord` is the first generator to be written in
    # Ziman rather than C. A reader reaches these through `#[derive(Ord)]`, not by importing them,
    # which is why they are their own group rather than filed under Data.
    #
    # **The three SQL generators live in `lib/db/`** (moved 2026-10-29): what `derive_row`,
    # `derive_entity` and `derive_repository` write is `SqlValue`, `Row`, `eql.Entity` and
    # queries, so they belong beside `eql` and `db` rather than beside `meta`. They stay in this
    # group because a reader still reaches them through `#[derive(Row)]` rather than by importing
    # one -- the group is about how you meet a module, the folder about what it is built on.
    ("Deriving", "core", ["meta", "template", "derive_ord", "derive_properties", "derive_json", "derive_xml", "derive_reflect"]),
    ("Deriving for SQL", "db", ["derive_row", "derive_entity", "derive_repository"]),
    # Beside the SQL generators and for the same reason: what `#![derive(Routes)]` writes is
    # `rest.Endpoint`s over `codec`'s decoders, so it belongs with `rest` rather than with
    # `meta` -- and it is still its own group because a reader meets it through the attribute.
    ("Deriving for HTTP", "http", ["derive_routes"]),
    ("Graphics", "graphics", ["geom", "shape", "svg", "paint", "scene", "chart", "qr", "pdfobj", "pdf", "truetype", "font", "image", "stroker", "raster", "layout"]),
    # `widget` is a layer *above* the 2D model rather than part of it: it produces a `Scene` and
    # knows nothing about how one is rasterised. Its own group, in `lib/ui/`, because F272-F277 add
    # focus, text editing and accessibility beside it and none of those are graphics either.
    # `theme` is last in the group because it is read last: the control set defines
    # `Style` and never builds one, and this is every look built from it. Split out of
    # `controls` on 2026-11-17.
    ("User interface", "ui", ["widget", "focus", "edit", "a11y", "controls", "navigate", "icons", "chooser", "theme"]),
    # A folder per backend under lib/ui: what only one of them does. `terminal` moved here from
    # lib/core and `window` from lib/core too -- both are a way of putting a user interface on a
    # screen, which is what this group is.
    ("User interface: desktop", "ui", ["window", "desktop", "chrome", "atspi", "ibus"]),
    ("User interface: terminal", "ui", ["terminal"]),
]


def read_lines(path):
    with open(path) as f:
        return f.read().split("\n")


def comment_text(lines):
    """The text of a run of `//` lines, one string per line, with the marker and one space removed."""
    out = []
    for l in lines:
        t = l[2:]
        if t.startswith(" "):
            t = t[1:]
        out.append(t)
    return out


def render_comment(text_lines):
    """Comment lines as markdown: an indented run that follows a blank line becomes a code block,
    other lines pass through."""
    out = []
    i = 0
    while i < len(text_lines):
        l = text_lines[i]
        after_blank = i == 0 or not text_lines[i - 1].strip()
        if l.startswith("  ") and l.strip() and after_blank:
            block = []
            while i < len(text_lines) and (text_lines[i].startswith("  ") or not text_lines[i].strip()):
                block.append(text_lines[i] if text_lines[i].strip() else "")
                i += 1
            indent = min(len(b) - len(b.lstrip()) for b in block if b)
            block = [b[indent:] for b in block]
            while block and not block[-1]:
                block.pop()
            out.append("")
            out.append("```")
            out.extend(block)
            out.append("```")
            out.append("")
        else:
            out.append(l)
            i += 1
    return "\n".join(out).strip("\n")


def signature(lines, i):
    """The declaration starting at lines[i] and the index after it (a struct or enum runs to its
    closing brace, a function to the end of its signature)."""
    first = lines[i]
    if re.match(r"(pub )?(struct|enum) ", first):
        j = i
        while lines[j] != "}":
            j += 1
        return "\n".join(lines[i : j + 1]), j + 1
    sig = first
    j = i
    while sig.count("(") > sig.count(")"):
        j += 1
        sig += "\n" + lines[j]
    sig = re.sub(r" \{$", "", sig)
    if re.search(r"\{\s*$", sig.split("\n")[-1]):
        sig = re.sub(r"\s*\{\s*$", "", sig)
    return sig, j + 1


def prelude_parts():
    """lib/prelude/<part>.zm, in the Makefile's PRELUDE_PARTS order.

    Read from the Makefile rather than listed here, so the manual cannot come to disagree with
    what is actually built -- the same reason src/lsp.c's completion list and the VS Code grammar
    are generated. A part missing from PRELUDE_PARTS is not in the binary, so it must not be in
    the manual either."""
    mk = read_lines(os.path.join(ROOT, "Makefile"))
    for line in mk:
        if line.startswith("PRELUDE_PARTS :="):
            names = line.split(":=", 1)[1].split()
            paths = [os.path.join(ROOT, "lib", "prelude", n + ".zm") for n in names]
            missing = [p for p in paths if not os.path.exists(p)]
            if missing:
                sys.exit("gen_lib_manual.py: PRELUDE_PARTS names a file that is not there: %s"
                         % ", ".join(missing))
            return paths
    sys.exit("gen_lib_manual.py: no PRELUDE_PARTS line in the Makefile -- it was renamed, and "
             "this tool reads it rather than keeping its own copy")


def module_parts(name, folder):
    """lib/<folder>/<name>/<part>.zm, in the Makefile's <NAME>_PARTS order.

    Read from the Makefile for the reason `prelude_parts` is: a part missing from the list is not
    in the binary, so it must not be in the manual either.

    **The folder is a parameter because a folder module is no longer always under lib/http.**
    `charset` became several files on 2026-11-14, when its single-byte tables were generated
    rather than written, and this hardcoded `lib/http` until then."""
    key = name.upper() + "_PARTS :="
    for line in read_lines(os.path.join(ROOT, "Makefile")):
        if line.startswith(key):
            names = line.split(":=", 1)[1].split()
            paths = [os.path.join(ROOT, "lib", folder, name, n + ".zm") for n in names]
            missing = [p for p in paths if not os.path.exists(p)]
            if missing:
                sys.exit("gen_lib_manual.py: %s names a file that is not there: %s"
                         % (key.strip(" :="), ", ".join(missing)))
            return paths
    sys.exit("gen_lib_manual.py: lib/%s/%s/ is a folder module with no %s line in the Makefile"
             % (folder, name, key.strip(" :=")))


def parse(path):
    # A list of paths is the prelude, which is several files that make one page: each part becomes
    # a section, and only the first part's header describes the page (every part repeats the same
    # "merged bare into every program" paragraph, which would otherwise be printed ten times).
    paths = path if isinstance(path, list) else [path]
    # `builtin fn` belongs here for the same reason it exists: a builtin with no documented
    # signature is one a reader cannot find. See docs/design/journal/'s "`native` and builtin are two
    # different mechanisms".
    # `pub` is required of a prelude declaration too since 2026-10-22: a non-`pub` one cannot be
    # called from outside the prelude, so listing it in the manual would advertise as vocabulary
    # something a reader's program is refused for using. It was optional here while natives were
    # advertised whatever their visibility said -- 143 of them carried no modifier -- and that
    # sweep is what made one rule serve both.
    decl = r"pub (native fn|builtin fn|fn|struct|enum|val) "
    header = []
    entries = []  # (section, comment lines, signature)
    for part_index, part_path in enumerate(paths):
        hdr, part_entries = parse_one(part_path, decl,
                                      os.path.basename(part_path) if len(paths) > 1 else None)
        if part_index == 0:
            header = hdr
        entries += part_entries
    return header, entries


def parse_one(path, decl, fixed_section):
    lines = read_lines(path)
    i = 0
    header = []
    # **`use` lines above the module's own comment are stepped over.** This loop began at line 0, so
    # a module whose imports come first had no header found at all: `lib/core/number.zm` and
    # `lib/ui/chooser.zm` are the only two of 120 that are written that way, and both pages shipped
    # with no introduction and `.` for their README description -- while docs/CORELIB.md, generated
    # from the same sources by a different reader, carried both in full. `chooser` lost a twenty-line
    # architectural intro that way (the 2026-12-16 review's B9).
    #
    # Skipping the imports fixes the shape rather than those two files. It cannot disturb the other
    # 118: their first non-blank line is already a comment, so this loop stops immediately and the
    # header is read exactly where it was.
    #
    # **What it does extend is an existing hazard**, measured while testing the guard below: with the
    # imports skipped, a module whose intro is *deleted* gets the next comment run promoted -- a
    # declaration's comment becomes the page's introduction, quietly, instead of leaving the summary
    # empty for `require_summary` to catch. That was already true at line 0 for a module whose first
    # line was a declaration comment; this moves the same trapdoor past the imports. The page reads
    # visibly wrong when it happens, which is the only thing standing in for a rule here.
    while i < len(lines) and (not lines[i].strip() or lines[i].startswith("use ")):
        i += 1
    while i < len(lines) and lines[i].startswith("//"):
        header.append(lines[i])
        i += 1
    entries = []  # (section, comment lines, signature)
    section = fixed_section
    pending = []
    # **Text blocks are skipped, because a string may contain Ziman.** This scanner reads
    # declarations off raw lines, which was safe while no module's strings looked like code --
    # and `lib/core/derive_ord.zm` holds code templates, so `pub fn @{snake}_compare..` inside a
    # `"""` block was read as a declaration and crashed the name regex. A module whose output is
    # Ziman source is the first thing to break the assumption; the fix is to honour the one rule
    # the syntax gives (a `"""` ending a line opens a block, the next `"""` closes it) rather
    # than to loosen the regex, which would have put the template's text in the manual.
    in_text_block = False
    while i < len(lines):
        l = lines[i]
        if in_text_block:
            if '"""' in l:
                in_text_block = False
            i += 1
            continue
        if l.rstrip().endswith('"""'):
            in_text_block = True
            i += 1
            continue
        if l.startswith("//"):
            m = re.match(r"// -{3,}\s*(.*?)\s*-*$", l)
            if m and (m.group(1) or l.strip("/ -") == ""):
                if m.group(1) and fixed_section is None:
                    section = m.group(1)
                pending = []
            else:
                pending.append(l)
            i += 1
            continue
        if l.startswith("#["):
            # An attribute belongs to the declaration after it, so it must not come between a doc
            # comment and the thing that comment describes: `pending` is carried across it rather
            # than cleared. Without this, every documented declaration carrying one loses its whole
            # description from the manual -- `thread.zm`'s `#[thread_key] ThreadLocal<T>` and
            # `server.zm`'s `#[deprecated] open_session_with_timeout` are both written that way.
            i += 1
            continue
        if re.match(decl, l):
            sig, i = signature(lines, i)
            entries.append((section, pending, sig))
            pending = []
            continue
        pending = []
        i += 1
    return header, entries


def first_sentence(text):
    t = " ".join(x.strip() for x in text if x.strip())
    m = re.match(r"(.+?[.!?])(\s|$)", t)
    return (m.group(1) if m else t).strip()


def intro(header, name):
    text = comment_text(header)
    if text:
        first = re.sub(r"^%s\.zm\s*--\s*" % re.escape(name), "", text[0])
        text[0] = first[:1].upper() + first[1:]
    return text


def is_experimental(lines):
    """Whether the module carries `#![experimental]` -- the module-level attribute is the single
    place that claim lives, so this manual and tools/gen_corelib_reference.sh both read it from the
    source instead of each repeating it by hand (docs/roadmap/)."""
    return any(l.strip() == "#![experimental]" for l in lines)


def summary_of(text):
    """One line for the index: the first sentence, cut at its first colon, dash or parenthesis."""
    s = first_sentence(text)
    m = re.search(r"(:| -- | \(|;)", s)
    if m and m.start() >= 30:
        s = s[: m.start()]
    return s.rstrip(",;: ").rstrip(".") + "."


def require_summary(name, summary):
    """Stops the build when a module's one-line description is empty or a bare full stop.

    That is what an absent module comment produces: `summary_of` is handed nothing, strips it and
    adds the full stop it always adds. The two cases are the same bug and both read as a module
    nobody described.
    """
    if summary.strip() in ("", "."):
        sys.exit("gen_lib_manual.py: module '%s' has no summary -- its page would ship with no "
                 "introduction and '.' for its description in README.md. Put a `//` comment at the "
                 "top of the module (above or below its `use` lines, either is read)." % name)


def example_block(folder, name, heading):
    """The worked example for one module, as manual lines -- empty when there is none.

    The prelude needs this per *part*: its ten parts are one page, so `array`'s example belongs in
    the `array.zm` section rather than at the top, where it would claim to be the prelude's. Every
    other module has one page and calls this once."""
    example = os.path.join(OUT, "examples", folder, name + "_example.zm")
    if not os.path.exists(example):
        return []
    with open(example) as f:
        out = [heading, "", "```", f.read().rstrip("\n"), "```", ""]
    expected = example[:-3] + ".out"
    if os.path.exists(expected):
        with open(expected) as f:
            out += ["Output:", "", "```", f.read().rstrip("\n"), "```", ""]
    return out


def page(name, path, kind):
    header, entries = parse(path)
    text = intro(header, name)
    out = ["# `%s`" % name, ""]
    with open(path[0] if isinstance(path, list) else path) as f:
        experimental = is_experimental(f.read().split("\n"))
    if experimental:
        out += ["> **Experimental** -- see docs/design/journal/'s \"Experimental modules\" entry. Generated from this",
                "> module's own `#![experimental]` attribute, so this page cannot claim otherwise than the source does.",
                ""]
    body = render_comment(text)
    if body:
        out += [body, ""]
    if name == "prelude":
        out += ["*This module is never imported: everything it declares is available bare in every program.*", ""]
    else:
        out += ["`use %s` -- or `use %s.Name` to bring one item in bare." % (name, name), ""]
    # Examples are grouped by the folder their module lives in, mirroring lib/. `kind` is that
    # folder; it is empty only for the prelude, which has a folder of its own.
    out += example_block(kind or "prelude", name, "## Example")
    current = object()
    last_name = None
    for section, comment, sig in entries:
        if section != current:
            current = section
            last_name = None
            if section:
                # A prelude part is a file name, so it reads as one rather than being
                # sentence-cased into "Prelude.zm".
                title = ("`%s`" % section if section.endswith(".zm")
                         else section[:1].upper() + section[1:])
                out += ["## %s" % title, ""]
                # A prelude part can carry its own example, under its own section -- except the
                # part sharing the page's name, whose example is already at the top of the page.
                if section.endswith(".zm") and section[:-3] != name:
                    out += example_block("prelude", section[:-3], "### Example")
        name_m = re.match(r"(?:pub )?(?:native fn|builtin fn|fn|struct|enum|val) (\w+)", sig)
        # `decl_name`, not `name`: `name` is this function's own parameter, the *module's* name,
        # and the last line uses it to strip the `<module>.zm --` prefix off the header comment.
        # Shadowing it here silently made every index summary read "Json.zm -- JSON as a ..."
        # instead of "JSON as a ...", because the prefix was then stripped with the last
        # declaration's name. Python has no -Wshadow; the generated README did.
        decl_name = name_m.group(1)
        # **One heading per name, however many signatures it has.** A `builtin fn` overload set is
        # several declarations under one name -- `len` has nine -- and a heading each would be nine
        # identical `### len` entries, which is worse than useless in a page with an anchor per
        # heading. Consecutive declarations of one name share its heading and stack their
        # signatures, which is also how a reader wants to see "what does len accept".
        if decl_name != last_name:
            out += ["### `%s`" % decl_name, ""]
            last_name = decl_name
        out += ["```", sig, "```", ""]
        c = render_comment(comment_text(comment))
        out += [c, ""] if c else []
    return "\n".join(out).rstrip("\n") + "\n", summary_of(intro(header, name))


def has_parts(name):
    """Whether the Makefile declares this module as several files."""
    key = name.upper() + "_PARTS :="
    for line in read_lines(os.path.join(ROOT, "Makefile")):
        if line.startswith(key):
            return True
    return False


def find_module(folder, name):
    """The file for one module anywhere under lib/<folder>, or None if there is no single file.

    Recursive because lib/ui holds a folder per backend -- lib/ui/desktop, lib/ui/terminal -- and a
    module is no longer always one level down."""
    base = os.path.join(ROOT, "lib", folder)
    for root, _dirs, files in os.walk(base):
        if name + ".zm" in files:
            return os.path.join(root, name + ".zm")
    return None


def main():
    os.makedirs(OUT, exist_ok=True)
    index = ["# Bundled library manual", "",
             "One page per module. Every page is generated from the module's own source -- its header",
             "comment is the introduction and each `pub` item's comment is its entry -- so it is kept",
             "true by `make corelib-reference`. For the language itself see [syntax/README.md](../syntax/README.md); for",
             "a bare signature list see [CORELIB.md](../CORELIB.md), and for which module uses which see",
             "[dependencies.md](dependencies.md).", "",
             "Any program can `use` these with no local file. Names are flat: a module is called by its file",
             "name (`use db`, `use pg`), whatever folder it lives in. A file of your own with the same name",
             "wins over the bundled one.", "",
             "Everything that can fail returns a `Result`, and an absent value is an `Option`; nothing here",
             "throws. See [syntax/README.md](../syntax/README.md) for `?`, `Result` and `Option`.", ""]
    seen = set()
    for title, folder, names in GROUPS:
        index += ["## %s" % title, "", "| Module | What it is |", "|---|---|"]
        for name in names:
            # **A module may be a folder of parts** (lib/http/server/, lib/http/client/): one
            # module in several files, merged by the loader. The page is built from all of them,
            # the first part first, which is the order src/corelib.c's MODULE_PARTS has and the
            # order the module comment and the types are in.
            # **A module is several files exactly when the Makefile says so.** The test used to be
            # "is there a directory of this name", which was right until lib/ui gained a folder per
            # backend: `lib/ui/terminal/terminal.zm` makes `lib/ui/terminal` a directory with a
            # module's name, and the directory test claimed it as a folder module. Asking the
            # Makefile for a `<NAME>_PARTS` line is exact, and it is the same source of truth
            # `module_parts` already reads for the same reason -- a part not in that list is not in
            # the binary.
            #
            # Otherwise the file is searched for recursively, because a module is no longer always
            # one level under `lib/<folder>`.
            if has_parts(name):
                parts = module_parts(name, folder)
                text, summary = page(name, parts, folder)
                seen.update(parts)
            else:
                found = find_module(folder, name)
                if found is None:
                    sys.exit("gen_lib_manual.py: no lib/%s/**/%s.zm for the module named in GROUPS"
                             % (folder, name))
                text, summary = page(name, found, folder)
                seen.add(found)
            # **A module with no summary fails the build.** `number` and `chooser` shipped with `.`
            # here and an empty page for an unknown length of time, and `lib-manual-check` was happy
            # throughout because it regenerates the manual and diffs it against HEAD -- so output
            # that is *consistently* wrong reads as correct. A diff cannot notice a missing
            # introduction; only a rule about what the output must contain can (the 2026-12-16
            # review's B9, which asked for exactly this guard beside the fix).
            require_summary(name, summary)
            with open(os.path.join(OUT, name + ".md"), "w") as f:
                f.write(text)
            index.append("| [`%s`](%s.md) | %s |" % (name, name, summary.replace("|", "\\|")))
        index.append("")
    path = prelude_parts()
    text, summary = page("prelude", path, "")
    require_summary("prelude", summary)
    with open(os.path.join(OUT, "prelude.md"), "w") as f:
        f.write(text)
    index += ["## Always available", "", "| Module | What it is |", "|---|---|",
              "| [`prelude`](prelude.md) | %s |" % summary.replace("|", "\\|"), ""]
    seen.update(path)
    # **lib/ui is swept too, and was not before.** `desktop` was added to lib/ui/desktop and to the
    # Makefile and to corelib.c and the docs build said nothing, because this walk did not look at
    # lib/ui at all -- the module simply had no page. A module that is in no group should fail here,
    # whichever folder it is in.
    # **`graphics` was missing from this list too.** The comment above records `lib/ui` being added
    # after `desktop` slipped through with no page; `lib/graphics` was never added at all, so the
    # same hole stayed open for the thirteen modules under it. It is the shape of mistake that
    # repeats because the list is written out rather than derived -- the Makefile's own `vpath` is
    # the other copy of it.
    for folder in ("core", "db", "graphics", "http", "time", "ui"):
        for root, _dirs, files in os.walk(os.path.join(ROOT, "lib", folder)):
            for fn in sorted(files):
                p = os.path.join(root, fn)
                if fn.endswith(".zm") and p not in seen:
                    sys.exit("gen_lib_manual.py: %s is in no group; add it to GROUPS" % p)
    wanted = {n + ".md" for _, _, names in GROUPS for n in names} | {"prelude.md", "README.md", "dependencies.md"}
    for stale in sorted(os.listdir(OUT)):
        if stale.endswith(".md") and stale not in wanted and stale != "library-map.md":
            os.remove(os.path.join(OUT, stale))
    with open(os.path.join(OUT, "README.md"), "w") as f:
        f.write("\n".join(index).rstrip("\n") + "\n")


main()
