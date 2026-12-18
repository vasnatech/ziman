#!/usr/bin/env python3
"""Drives `ziman --lsp` over stdio and checks diagnostics, formatting, symbols,
definition, hover, completion and shutdown."""
import json, os, re, subprocess, sys, tempfile

ZIMAN = sys.argv[1] if len(sys.argv) > 1 else "./ziman"
cache = tempfile.mkdtemp()
proc = subprocess.Popen([ZIMAN, "--lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                        env=dict(os.environ, XDG_CACHE_HOME=cache))
_id = 0
pending = []

def send(obj):
    body = json.dumps(obj).encode()
    proc.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
    proc.stdin.flush()

def read():
    n = 0
    while True:
        line = proc.stdout.readline()
        if not line:
            raise SystemExit("server closed the pipe")
        if line in (b"\r\n", b"\n"):
            break
        if line.lower().startswith(b"content-length:"):
            n = int(line.split(b":")[1])
    return json.loads(proc.stdout.read(n))

def request(method, params):
    global _id
    _id += 1
    send({"jsonrpc": "2.0", "id": _id, "method": method, "params": params})
    while True:
        m = read()
        if m.get("id") == _id:
            return m
        pending.append(m)

def notify(method, params):
    send({"jsonrpc": "2.0", "method": method, "params": params})

def diagnostics_for(uri):
    while True:
        for i, m in enumerate(pending):
            if m.get("method") == "textDocument/publishDiagnostics" and m["params"]["uri"] == uri:
                del pending[i]
                return m["params"]["diagnostics"]
        pending.append(read())

failures = 0
def check(name, cond, detail=""):
    global failures
    print(("ok   " if cond else "FAIL ") + name + ("" if cond else "  " + str(detail)))
    if not cond:
        failures += 1

tmp = tempfile.mkdtemp()
main_path = os.path.join(tmp, "main.zm")
util_path = os.path.join(tmp, "util.zm")
main_uri, util_uri = "file://" + main_path, "file://" + util_path

init = request("initialize", {"processId": None, "rootUri": "file://" + tmp, "capabilities": {}})
check("initialize advertises capabilities", init["result"]["capabilities"]["definitionProvider"])
notify("initialized", {})

util_src = ('pub struct Point {\n    x: int\n    y: int\n}\n\npub fn double(n: int) -> int {\n    return n * 2\n}\n'
            '\npub fn total(ns: variadic int) -> int {\n    var sum = 0\n    for n in ns { sum = sum + n }\n    return sum\n}\n')
main_bad = 'use util\n\nfn main() {\n    val a: int = "no"\n    print(util.double(a))\n    print(missing)\n}\n'
notify("textDocument/didOpen", {"textDocument": {"uri": util_uri, "languageId": "ziman", "version": 1, "text": util_src}})
diagnostics_for(util_uri)
notify("textDocument/didOpen", {"textDocument": {"uri": main_uri, "languageId": "ziman", "version": 1, "text": main_bad}})
d = diagnostics_for(main_uri)
check("two errors reported at once", len(d) == 2, d)
check("first error on line 4", d and d[0]["range"]["start"]["line"] == 3, d)

main_ok = 'use util\n\nfn main() {\n    val a = 21\n    print(util.double(a))\n    print(util.total(1, 2))\n}\n'
notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 2}, "contentChanges": [{"text": main_ok}]})
check("fixing the buffer clears diagnostics", diagnostics_for(main_uri) == [])

r = request("textDocument/definition", {"textDocument": {"uri": main_uri}, "position": {"line": 4, "character": 16}})
check("go to definition crosses files", r["result"] and r["result"]["uri"] == util_uri and r["result"]["range"]["start"]["line"] == 5, r)

r = request("textDocument/hover", {"textDocument": {"uri": main_uri}, "position": {"line": 4, "character": 16}})
check("hover shows the signature", r["result"] and "fn double(n: int) -> int" in r["result"]["contents"]["value"], r)

# **Hover and definition survive an edit that breaks the parse**, which is what a typing editor does
# between almost every keystroke. `cache_graph` is called inside `analyze`'s `setjmp` block and after
# the load, so a parse failure longjmps past it and the previous graph stays cached -- that is the
# last-good tree, and nothing pinned it until now.
#
# The 2026-12-14 language-design review's P2-12 reports hover and definition answering `null` for
# "*any* position in a document that has a parse error anywhere". Measured, that holds only for a
# document that has **never** parsed -- its `print(fs.)` experiment opens one such -- which no cache
# can serve, because there is nothing to fall back to. A document that parsed once keeps answering,
# and these two checks are what would notice if the cache were moved out of the recovered block.
broken_src = main_ok.replace("    print(util.total(1, 2))", "    print(util.total(1, 2))\n    val q = .")
notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 9},
                                  "contentChanges": [{"text": broken_src}]})
broken_diags = diagnostics_for(main_uri)
check("a broken edit does report a diagnostic", len(broken_diags) > 0, broken_diags)

r = request("textDocument/hover", {"textDocument": {"uri": main_uri}, "position": {"line": 4, "character": 16}})
check("hover survives a parse error elsewhere in the file",
      r["result"] and "fn double(n: int) -> int" in r["result"]["contents"]["value"], r)

r = request("textDocument/definition", {"textDocument": {"uri": main_uri}, "position": {"line": 4, "character": 16}})
check("definition survives a parse error elsewhere in the file",
      r["result"] and r["result"]["uri"] == util_uri and r["result"]["range"]["start"]["line"] == 5, r)

# Back to the good text, so every check after this one sees the document it expects.
notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 10},
                                  "contentChanges": [{"text": main_ok}]})
check("and the diagnostics clear again", diagnostics_for(main_uri) == [])

# The keyword, not the `...` this rendered until 2026-10-12 (docs/reviews/tasks/ F94). Hover is
# how the editor answers "what does a caller write here", which for a variadic parameter is the one
# thing its declared (element) type does not say.
r = request("textDocument/hover", {"textDocument": {"uri": main_uri}, "position": {"line": 5, "character": 16}})
check("hover spells a variadic parameter with the keyword",
      r["result"] and "fn total(ns: variadic int) -> int" in r["result"]["contents"]["value"], r)

r = request("textDocument/documentSymbol", {"textDocument": {"uri": util_uri}})
names = sorted(s["name"] for s in r["result"])
check("document symbols", names == ["Point", "double", "total"], names)

# **Hover says when a "value" struct is not one.** A struct holding a builder handle gives no
# independent copy -- `with`, assignment and passing by value all alias the handle -- and until
# 2026-12-18 only a comment distinguished one (the 2026-12-14 language-design review's 2.1, which
# calls this its headline finding; this is its option (b), after (a) amended docs/syntax/).
#
# Both directions, because a marker that appears on everything says nothing: `Holder` holds a
# `MutableArray` and `Pair` is all scalars.
shares_src = ("struct Holder {\n    tag: int\n    data: MutableArray<int>\n}\n\n"
              "struct Pair {\n    a: int\n    b: int\n}\n\n"
              "fn main() {\n"
              "    val h = Holder { tag: 1, data: mutable_array_filled<int>(2, 0) }\n"
              "    val p = Pair { a: 1, b: 2 }\n"
              "    print(str(h.tag + p.a))\n"
              "}\n")
shares_path = os.path.join(tmp, "shares.zm")
open(shares_path, "w").write(shares_src)
shares_uri = "file://" + shares_path
notify("textDocument/didOpen", {"textDocument": {"uri": shares_uri, "languageId": "ziman",
                                                 "version": 1, "text": shares_src}})
check("the shares-storage fixture compiles", diagnostics_for(shares_uri) == [])


def struct_hover(line, char):
    rr = request("textDocument/hover", {"textDocument": {"uri": shares_uri},
                                        "position": {"line": line, "character": char}})
    v = (rr or {}).get("result")
    return (v.get("contents", {}).get("value") if v else None) or ""


shares_lines = shares_src.split("\n")
holder_line = next(i for i, l in enumerate(shares_lines) if "= Holder {" in l)
pair_line = next(i for i, l in enumerate(shares_lines) if "= Pair {" in l)

h = struct_hover(holder_line, shares_lines[holder_line].index("Holder") + 2)
check("hover marks a struct whose copies share storage",
      "struct Holder" in h and "copies share its storage" in h, h[:120])

h = struct_hover(pair_line, shares_lines[pair_line].index("Pair") + 2)
check("hover leaves a genuine value struct unmarked",
      "struct Pair" in h and "copies share its storage" not in h, h[:120])

r = request("textDocument/completion", {"textDocument": {"uri": main_uri}, "position": {"line": 4, "character": 15}})
labels = [i["label"] for i in r["result"]["items"]]
check("completion after `util.`", "double" in labels and "Point" in labels, labels)

# **`value.` on a struct.** Before 2026-12-17 every one of these answered an empty list -- not the
# keyword list, nothing at all -- which in a language with no methods is the commonest dot in the
# source (the 2026-12-16 developer-experience review's item 17; its B11 reports 204 items for this,
# which does not reproduce in any of the forms below).
#
# The server has no type information for a local: hover answers nothing for one. So the type is read
# off the line that declares it, which covers the shapes a declaration is written in and refuses the
# ones only inference can answer. Both halves are checked here, because a completion list that
# guesses is worse than one that is empty.
fields_src = ("use time\n"
              "use util\n"
              "\n"
              "struct Local {\n"
              "    depth: int\n"
              "    tag: string\n"
              "}\n"
              "\n"
              "fn shift(pt: Local, by: int) -> int {\n"
              "    return pt.depth + by\n"
              "}\n"
              "\n"
              "fn make() -> Local {\n"
              "    return Local { depth: 0, tag: \"z\" }\n"
              "}\n"
              "\n"
              "fn main() {\n"
              "    val built = Local { depth: 1, tag: \"a\" }\n"
              "    print(str(built.depth))\n"
              "    var alias = built\n"
              "    print(str(alias.depth))\n"
              "    val typed: util.Point = util.Point { x: 1, y: 2 }\n"
              "    print(str(typed.x))\n"
              "    val z: time.ZoneOffset = time.zoneoffset_utc()\n"
              "    print(str(z.total_seconds))\n"
              "    val inferred = make()\n"
              "    print(str(inferred.depth))\n"
              "    val nums = [1, 2]\n"
              "    print(str(len(nums)))\n"
              "}\n")
fields_path = os.path.join(tmp, "fields.zm")
open(fields_path, "w").write(fields_src)
fields_uri = "file://" + fields_path
notify("textDocument/didOpen", {"textDocument": {"uri": fields_uri, "languageId": "ziman",
                                                 "version": 1, "text": fields_src}})
# Once: `diagnostics_for` consumes the notification, so a second call waits for one that will
# never come and hangs the suite.
fields_diags = diagnostics_for(fields_uri)
check("the field-completion fixture compiles", fields_diags == [], fields_diags)

fields_lines = fields_src.split("\n")


def labels_after_dot(needle):
    """Completion with the cursor just past the dot in `needle`."""
    li = next(i for i, l in enumerate(fields_lines) if needle in l)
    cc = fields_lines[li].index(needle) + needle.index(".") + 1
    rr = request("textDocument/completion",
                 {"textDocument": {"uri": fields_uri}, "position": {"line": li, "character": cc}})
    return [i["label"] for i in rr["result"]["items"]]


got = labels_after_dot("built.depth")
check("fields of a `val x = T { .. }`", sorted(got) == ["depth", "tag"], got)

got = labels_after_dot("pt.depth")
check("fields of a parameter `pt: T`", sorted(got) == ["depth", "tag"], got)

# `var alias = built` has no type written down; it is followed one hop to the declaration that does.
got = labels_after_dot("alias.depth")
check("fields through a `var` alias", sorted(got) == ["depth", "tag"], got)

# A struct from another module is written `util.Point`, which is the ordinary way to name one.
got = labels_after_dot("typed.x")
check("fields of a qualified type `util.Point`", sorted(got) == ["x", "y"], got)

got = labels_after_dot("z.total_seconds")
check("fields of a bundled module's struct", got == ["total_seconds"], got)

# **The refusals matter as much.** A type that only inference knows must answer nothing rather than
# guess: these two are what keeps the textual shortcut honest.
got = labels_after_dot("inferred.depth")
check("a type from a call answers nothing, not a guess", got == [], got)

# A non-struct gets its own document, because `nums.x` cannot appear in a fixture that is required
# to compile -- an array has no fields. A trailing dot is a syntax error too, and answering nothing
# is still the right answer; an editor asks for completions while the text is mid-edit.
nonstruct_src = ("fn main() {\n"
                 "    val nums = [1, 2]\n"
                 "    nums.\n"
                 "}\n")
nonstruct_path = os.path.join(tmp, "nonstruct.zm")
open(nonstruct_path, "w").write(nonstruct_src)
nonstruct_uri = "file://" + nonstruct_path
notify("textDocument/didOpen", {"textDocument": {"uri": nonstruct_uri, "languageId": "ziman",
                                                 "version": 1, "text": nonstruct_src}})
r = request("textDocument/completion",
            {"textDocument": {"uri": nonstruct_uri}, "position": {"line": 2, "character": 9}})
got = [i["label"] for i in r["result"]["items"]]
check("a non-struct answers nothing", got == [], got)

# And the module and enum qualifiers still win, which is why fields are offered last.
r = request("textDocument/completion",
            {"textDocument": {"uri": fields_uri}, "position": {"line": 1, "character": 8}})
check("a module qualifier is unaffected", isinstance(r["result"]["items"], list), r)

# navigation: `use` lines, aliases, bundled modules, locals, per-name imports
nav = ('use util as u\nuse mime\nuse util.double as twice\n\nfn helper(count: int) -> int {\n    return count\n}\n\n'
       'fn main() {\n    val a = 21\n    for i, item in [a] {\n        print(item + i)\n    }\n'
       '    print(u.double(a))\n    print(mime.essence(mime.text_plain()))\n    print(twice(a))\n    print(helper(a))\n}\n')
notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 4}, "contentChanges": [{"text": nav}]})
diagnostics_for(main_uri)

def goto(line, character):
    r = request("textDocument/definition", {"textDocument": {"uri": main_uri}, "position": {"line": line, "character": character}})
    return r["result"]

r = goto(0, 8)
check("ctrl+click on a `use` path opens the module file", r and r["uri"] == util_uri and r["range"]["start"]["line"] == 0, r)
r = goto(1, 6)
check("ctrl+click on a bundled module path opens its cached source", r and r["uri"].endswith("/ziman/core/mime.zm"), r)
r = goto(13, 13)
check("an alias qualifier resolves to the aliased module", r and r["uri"] == util_uri and r["range"]["start"]["line"] == 5, r)
r = goto(13, 11)
check("the alias itself opens the module", r and r["uri"] == util_uri and r["range"]["start"]["line"] == 0, r)
r = goto(14, 18)
check("a call into a bundled module opens its source", r and r["uri"].endswith("/ziman/core/mime.zm") and r["range"]["start"]["line"] > 0, r)
r = goto(15, 11)
check("a name imported with `use mod.Name as alias` resolves", r and r["uri"] == util_uri and r["range"]["start"]["line"] == 5, r)
r = goto(2, 22)
check("ctrl+click on an imported name in its `use` line", r and r["uri"] == util_uri and r["range"]["start"]["line"] == 5, r)
r = goto(15, 17)
check("a local variable goes to its `val`", r and r["uri"] == main_uri and r["range"]["start"]["line"] == 9, r)
r = goto(11, 15)
check("a for-loop binder goes to its `for`", r and r["uri"] == main_uri and r["range"]["start"]["line"] == 10, r)
r = goto(5, 11)
check("a parameter goes to the function header", r and r["uri"] == main_uri and r["range"]["start"]["line"] == 4, r)
r = goto(16, 12)
check("a function of the same file", r and r["uri"] == main_uri and r["range"]["start"]["line"] == 4, r)

r = request("textDocument/hover", {"textDocument": {"uri": main_uri}, "position": {"line": 14, "character": 18}})
check("hover works on bundled modules", r["result"] and "fn essence(" in r["result"]["contents"]["value"], r)
r = request("textDocument/completion", {"textDocument": {"uri": main_uri}, "position": {"line": 14, "character": 17}})
labels = [i["label"] for i in r["result"]["items"]]
check("completion after a bundled module's qualifier", "essence" in labels and "parse" in labels, labels[:10])

# Completion with no qualifier offers the names a program can call with no `use`. Until F167 that
# list was hand-kept in src/lsp.c and nothing tested or gated it, so it had drifted to 88 entries
# against 157 builtins: no `sort`, no `filter`, no `map`, none of the names F162-F167 unprefixed,
# and three that F151 had deleted months earlier. It is now derived from the builtin table and the
# prelude's own declarations, and these four checks are what keeps it so.
r = request("textDocument/completion", {"textDocument": {"uri": main_uri}, "position": {"line": 16, "character": 14}})
labels = [i["label"] for i in r["result"]["items"]]
missing = [n for n in ("sort", "filter", "map", "sort_with", "sort_by", "is_sorted", "binary_search",
                       "fold", "distinct", "narrow", "swap", "mutable") if n not in labels]
check("unqualified completion offers the dispatching builtins", not missing, missing)
# A plain `fn` in lib/prelude.zm is callable with no `use` just as a `builtin fn` is, so the list
# is both sources, not the builtin table alone.
# `bytes_concat` was the first entry here until F213 deleted it, `concat` having always taken
# `variadic [T]`.
missing = [n for n in ("inverse", "filter_present", "filter_ok", "filter_err") if n not in labels]
check("unqualified completion offers the prelude's own functions", not missing, missing)
# The parser's desugaring targets are not names anyone writes.
internal = [n for n in labels if n.startswith("$")]
check("unqualified completion hides the internal builtins", not internal, internal)
# A name that was removed cannot linger here, which is the half of a removal that kept being
# missed: the compiler is happy either way, so only this notices.
gone = [n for n in ("mutable_array_from", "mutable_map_from", "mutable_set_from", "array_join",
                    "sort_by_keys", "mutable_array_truncate", "concat_arrays", "mutable_array_swap",
                    "array_sort_indices", "array_sort_indices_desc", "sort_indices",
                    "array_present", "iter_of_array")
        if n in labels]
check("unqualified completion has dropped the deleted names", not gone, gone)
# F172: `internal` is not deletion -- these five are still callable, and
# tests/lang/prelude_internal_still_callable.zm pins that. They are out of *completion* because
# offering `sort_positions` and `sort_scalars` beside `sort` and `sort_by` is the confusion the
# same change took out of `--api builtins`, and an editor is where it would cost the most.
hidden = [n for n in ("is_sortable_scalars", "sort_scalar_order", "sort_scalars", "permute",
                      "sort_positions") if n in labels]
check("unqualified completion hides the internal prelude natives", not hidden, hidden)
# F173: and what is left of the dispatcher's prefix layer, for the same reason -- completing the
# prefixed spelling offers a worse name for a call the editor could have spelled `add`. This was a
# list of nine until F208; the other eight have no declaration in any spelling any more, so
# naming them here asserted nothing. Only the C symbols still carry the prefix.
hidden = [n for n in ("mutable_set_add",) if n in labels]
check("unqualified completion hides the prefix layer", not hidden, hidden)
# The two with no bare form stay: `mutable_array_new`/`_filled` are constructors, and an editor
# that stopped offering them would leave no way to discover how a builder is made. It was four
# until F209 deleted `mutable_array_get`/`_set`, element access having become an index rather than
# a call the sugar rewrote onto.
missing = [n for n in ("mutable_array_new", "mutable_array_filled") if n not in labels]
check("unqualified completion keeps the prefixed names with no bare form", not missing, missing)
gone = [n for n in ("mutable_array_get", "mutable_array_set") if n in labels]
check("unqualified completion no longer offers the element accesses", not gone, gone)
# The seam a caller would actually want is still there, and so is what it implements.
missing = [n for n in ("sort", "sort_by", "array_order_of") if n not in labels]
check("unqualified completion keeps the sorts the internals implement", not missing, missing)
# The keyword/type half of the list is the one part `src/lsp.c` keeps **by hand** -- this process
# is the compiler and has no `--api builtins` to read -- so it is the part that rots. On
# 2026-10-21 it had `unit` twice, no `internal` (one of exactly three visibility levels, the gap
# the editor grammar closed in F75) and four of the fourteen built-in generic types, **`Option`
# among the ten missing**, which is as written as `Result`.
missing = [n for n in ("Channel", "Guard", "Iter", "Map", "MapEntry", "Mutable", "MutableArray",
                       "MutableMap", "MutableSet", "MutableString", "Option", "Result", "Selected",
                       "Set") if n not in labels]
check("unqualified completion offers every built-in generic type", not missing, missing)
missing = [n for n in ("pub", "internal", "native", "variadic", "use", "try", "defer", "switch",
                       "with", "unit") if n not in labels]
check("unqualified completion offers the modifiers and soft keywords", not missing, missing)
# `builtin` is not among them on purpose: a program cannot declare one, so completing it would
# offer a keyword that does not type-check outside the prelude.
check("unqualified completion does not offer 'builtin'", "builtin" not in labels, "offered")
# A duplicate is invisible in an editor's own dedup but means the list was edited without being
# read, which is how the other two defects arrived.
dupes = sorted({n for n in labels if labels.count(n) > 1})
check("unqualified completion has no duplicate labels", not dupes, dupes)

r = request("workspace/symbol", {"query": "doub"})
check("workspace symbols by name", any(x["name"] == "double" and x["location"]["uri"] == util_uri for x in r["result"]), r)
r = request("textDocument/documentHighlight", {"textDocument": {"uri": main_uri}, "position": {"line": 9, "character": 8}})
# Exactly five, not "at least": `val a = 21` and its four uses. The `>= 5` this replaces passed
# just as happily on the textual version, which answered with every word that matched -- so the
# assertion sanctioned the defect it was meant to cover (docs/reviews/tasks/ F77).
check("document highlight finds every use of a name", len(r["result"]) == 5, r)

# The shape that showed the old handler was textual: a field declaration, a struct-literal field
# label, `p.x`, and a shadowing binding with its own use, all spelled `x`. Seven hits before, two
# now -- the declaration and its one real use.
shadow = ('struct Holder {\n    x: int\n}\n\nfn main() {\n    val x = 1\n    val p = Holder { x: 9 }\n'
          '    print(x + p.x)\n    if true {\n        val x = 2\n        print(x)\n    }\n}\n')
notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 9}, "contentChanges": [{"text": shadow}]})
diagnostics_for(main_uri)
r = request("textDocument/documentHighlight", {"textDocument": {"uri": main_uri}, "position": {"line": 5, "character": 8}})
lines = sorted(h["range"]["start"]["line"] for h in r["result"])
check("document highlight resolves rather than matching text", lines == [5, 7], lines)
# And from the shadow's own side: its declaration and its use, not the outer binding's.
r = request("textDocument/documentHighlight", {"textDocument": {"uri": main_uri}, "position": {"line": 10, "character": 14}})
lines = sorted(h["range"]["start"]["line"] for h in r["result"])
check("document highlight sees the inner binding from inside the shadow", lines == [9, 10], lines)

# Semantic tokens. The point of the layer is `mutable` on a `var`'s *uses*, which no regex grammar
# can mark because it would have to resolve the name to its declaration -- and the use site is
# where a one-character val/var typo does its damage (docs/design/journal/'s own note, F76, F78).
legend = init["result"]["capabilities"]["semanticTokensProvider"]["legend"]
types, mods = legend["tokenTypes"], legend["tokenModifiers"]
check("semantic tokens are advertised with a legend", "variable" in types and "mutable" in mods, legend)

sem = ('fn helper(count: int) -> int {\n    return count\n}\n\nfn main() {\n    val fixed = 1\n'
       '    var moving = 2\n    moving = moving + fixed\n    print(helper(moving))\n}\n')
notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 11}, "contentChanges": [{"text": sem}]})
diagnostics_for(main_uri)
r = request("textDocument/semanticTokens/full", {"textDocument": {"uri": main_uri}})
data = r["result"]["data"]
check("semantic tokens come back delta-encoded in fives", data and len(data) % 5 == 0, len(data) if data else data)

# Decode to (line, col, text, type, [modifiers]) so the assertions below read as what they mean.
decoded, line_n, col_n = [], 0, 0
src_lines = sem.split("\n")
for k in range(0, len(data), 5):
    dl, dc, length, ty, mo = data[k:k + 5]
    line_n += dl
    col_n = dc if dl else col_n + dc
    decoded.append((line_n, col_n, src_lines[line_n][col_n:col_n + length], types[ty],
                    sorted(mods[i] for i in range(len(mods)) if mo >> i & 1)))

moving = [d for d in decoded if d[2] == "moving"]
check("every occurrence of a `var` is marked mutable, not just its declaration",
      len(moving) == 4 and all("mutable" in d[4] for d in moving), moving)
check("the `var`'s declaration is the only one marked as such",
      sum(1 for d in moving if "declaration" in d[4]) == 1, moving)
fixed_toks = [d for d in decoded if d[2] == "fixed"]
check("a `val` is readonly at its uses too",
      len(fixed_toks) == 2 and all("readonly" in d[4] for d in fixed_toks), fixed_toks)
check("a parameter is a parameter and is readonly",
      all(d[3] == "parameter" and "readonly" in d[4] for d in decoded if d[2] == "count"),
      [d for d in decoded if d[2] == "count"])
check("a function is a function", any(d[2] == "helper" and d[3] == "function" for d in decoded), decoded)

# `defaultLibrary` replaces a hand-maintained list of names with a fact, and `deprecated` gives the
# compiler's own warning a place in the editor.
lib = ('use net\n\nfn main() {\n    val l = unwrap(net.listen("127.0.0.1", 0))\n    print(str(net.listener_port(l)))\n}\n')
notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 12}, "contentChanges": [{"text": lib}]})
diagnostics_for(main_uri)
r = request("textDocument/semanticTokens/full", {"textDocument": {"uri": main_uri}})
data = r["result"]["data"]
lib_lines = lib.split("\n")
line_n = col_n = 0
seen = {}
for k in range(0, len(data), 5):
    dl, dc, length, ty, mo = data[k:k + 5]
    line_n += dl
    col_n = dc if dl else col_n + dc
    seen[lib_lines[line_n][col_n:col_n + length]] = sorted(mods[i] for i in range(len(mods)) if mo >> i & 1)
check("a bundled-module function is marked defaultLibrary",
      "defaultLibrary" in seen.get("listen", []), seen)

# a folder holds its own module under its own name: `use shapes` is shapes/shapes.zm
os.makedirs(os.path.join(tmp, "shapes"))
shapes_path = os.path.join(tmp, "shapes", "shapes.zm")
open(shapes_path, "w").write("pub struct Point {\n    x: int\n}\n\npub fn origin() -> Point {\n    return Point { x: 0 }\n}\n")
folder_main = "use shapes\nuse shapes.Point\n\nfn main() {\n    val p = shapes.origin()\n    print(p.x)\n}\n"
notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 5}, "contentChanges": [{"text": folder_main}]})
check("a folder module type-checks", diagnostics_for(main_uri) == [])
r = goto(0, 6)
check("ctrl+click on a folder module's path", r and r["uri"] == "file://" + shapes_path and r["range"]["start"]["line"] == 0, r)
r = goto(1, 14)
check("a name imported from a folder module", r and r["uri"] == "file://" + shapes_path and r["range"]["start"]["line"] == 0, r)
r = goto(4, 21)
check("a call into a folder module", r and r["uri"] == "file://" + shapes_path and r["range"]["start"]["line"] == 4, r)

# a name bound by `if Some(x) = ...` goes to its pattern
bind_main = "fn main() {\n    val o: Option<int> = Option<int>.Some(1)\n    if Some(x) = o {\n        print(x)\n    }\n}\n"
notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 6}, "contentChanges": [{"text": bind_main}]})
check("an `if Some(x) = o` block type-checks", diagnostics_for(main_uri) == [])
r = goto(3, 14)
check("a name bound by `if Some(x) = o` goes to the pattern", r and r["uri"] == main_uri and r["range"]["start"]["line"] == 2, r)

# and one bound by a switch arm
arm_main = "fn main() {\n    val o: Option<int> = Option<int>.Some(1)\n    switch o {\n        Some(v) { print(v) }\n        None { print(0) }\n    }\n}\n"
notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 7}, "contentChanges": [{"text": arm_main}]})
diagnostics_for(main_uri)
r = goto(3, 24)
check("a switch arm binder goes to its arm", r and r["uri"] == main_uri and r["range"]["start"]["line"] == 3, r)

# **The generated-code memo tracks an edit** (src/generators.c). Derived text is cached across
# reparses, keyed on the module's source hash -- without which `--lsp` re-ran all 292 of the North
# Star's generator calls on every keystroke, 1,847 ms of it. The risk a cache carries is serving
# yesterday's generated code, which is a silent wrong compile rather than a slow one, so: edit a
# `#[derive(Json)]`d struct so the *generated* function must change, and the diagnostic has to
# follow. Back to the first version afterwards, because an entry is *replaced* when its file is
# edited (so the table stays the size of the project, not of the session) and reverting must then
# regenerate rather than find a hole.
derive_v1 = ('use json\n\n#[derive(Json)]\nstruct User {\n    name: string\n}\n\n'
             'fn main() {\n    val u = User { name: "a" }\n    print(json.format(user_to_json(u)))\n}\n')
derive_v2 = derive_v1.replace("    name: string", "    label: string")
notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 20}, "contentChanges": [{"text": derive_v1}]})
check("a #[derive(Json)] struct and its generated function type-check", diagnostics_for(main_uri) == [])
notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 21}, "contentChanges": [{"text": derive_v2}]})
d = diagnostics_for(main_uri)
check("renaming the field re-runs the generator rather than serving the memo", len(d) > 0, d)
notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 22}, "contentChanges": [{"text": derive_v1}]})
check("reverting the edit regenerates, the replaced entry being gone", diagnostics_for(main_uri) == [])

messy = 'fn main(){\nval x=1\nprint(x)\n}\n'
notify("textDocument/didChange", {"textDocument": {"uri": main_uri, "version": 3}, "contentChanges": [{"text": messy}]})
diagnostics_for(main_uri)
r = request("textDocument/formatting", {"textDocument": {"uri": main_uri}, "options": {"tabSize": 4}})
check("formatting returns an edit", r["result"] and "fn main() {" in r["result"][0]["newText"], r)

# --- a shadowing block: the two layer-3 features, which were wrong in opposite directions ---
#
# The 2026-11-16 colouring review's finding 8. `find_local` walked back line by line with no notion
# of a block, so from the use *after* an `if` block the nearest `var v` above was the one inside it,
# which had gone out of scope at the `}`: the use read `mutable` when it was the outer `val`. And
# `line_declares` only matches a name *before* the cursor, so a declaration never matched on its own
# line and a shadowing `var v` resolved to the binding it shadows -- reported readonly, with no
# `declaration` modifier, and highlighted the outer binding's uses.
#
# The mutability marker is the one thing the token layer exists to provide, so being off by one
# declaration across a shadowing boundary is the whole feature being wrong where it matters most.
shadow_src = ("fn main() {\n"
              "    val v = 1\n"
              "    if true {\n"
              "        var v = 2\n"
              "        print(v)\n"
              "    }\n"
              "    print(v)\n"
              "}\n")
shadow_path = os.path.join(tmp, "shadow.zm")
open(shadow_path, "w").write(shadow_src)
shadow_uri = "file://" + shadow_path
notify("textDocument/didOpen", {"textDocument": {"uri": shadow_uri, "languageId": "ziman",
                                                 "version": 1, "text": shadow_src}})

r = request("textDocument/semanticTokens/full", {"textDocument": {"uri": shadow_uri}})
data = r["result"]["data"]
seen = {}
sline = schar = 0
for k in range(0, len(data), 5):
    dl, dc, ln, ty, mo = data[k:k + 5]
    sline += dl
    schar = dc if dl else schar + dc
    if shadow_src.splitlines()[sline][schar:schar + ln] == "v":
        names = {legend["tokenModifiers"][b] for b in range(len(legend["tokenModifiers"])) if mo >> b & 1}
        seen[sline + 1] = names

check("the outer val declares and is readonly", seen.get(2) == {"declaration", "readonly"}, str(seen.get(2)))
check("the shadowing var declares and is mutable", seen.get(4) == {"declaration", "mutable"}, str(seen.get(4)))
check("a use inside the block is mutable", seen.get(5) == {"mutable"}, str(seen.get(5)))
check("a use after the block is the outer val, so readonly", seen.get(7) == {"readonly"}, str(seen.get(7)))

def highlight_lines(line, character):
    got = request("textDocument/documentHighlight",
                  {"textDocument": {"uri": shadow_uri}, "position": {"line": line, "character": character}})
    return sorted(h["range"]["start"]["line"] + 1 for h in (got.get("result") or []))

check("the outer binding highlights itself and the use after the block",
      highlight_lines(1, 8) == [2, 7], str(highlight_lines(1, 8)))
check("the shadowing binding highlights itself and the use inside it",
      highlight_lines(3, 12) == [4, 5], str(highlight_lines(3, 12)))

# **A label and a field access are not the local whose name they borrow.** The token path resolved
# both through `find_local`, so `P { step: 2 }` and `p.step` beside a local `val step` were emitted
# as `variable readonly` -- the same answer as the local itself, and the opposite of what
# `documentHighlight` says about the same document (the 2026-12-17 style report's finding 2).
#
# **A parameter declaration is kept, which is what makes this fix narrow.** `looks_like_label` asks
# whether the name sits after a `{`, `,` or `(` and before a `:`, and `fn g(step: int)` looks exactly
# like that -- applying it before resolution took `declaration` off every parameter in the file. So
# the two cases here are tested together: the labels go, the parameters stay.
label_src = ("struct P {\n"
             "    step: int\n"
             "}\n"
             "\n"
             "fn g(step: int, size: int) -> int {\n"
             "    return step + size\n"
             "}\n"
             "\n"
             "fn main() {\n"
             "    val step = 7\n"
             "    var size = 2\n"
             "    val p = P { step: 2 }\n"
             "    print(g(step: step, size: size) + p.step)\n"
             "}\n")
label_path = os.path.join(tmp, "labels.zm")
open(label_path, "w").write(label_src)
label_uri = "file://" + label_path
notify("textDocument/didOpen", {"textDocument": {"uri": label_uri, "languageId": "ziman",
                                                 "version": 1, "text": label_src}})

r = request("textDocument/semanticTokens/full", {"textDocument": {"uri": label_uri}})
data = r["result"]["data"]
emitted = set()
lline = lchar = 0
for k in range(0, len(data), 5):
    dl, dc, ln, ty, mo = data[k:k + 5]
    lline += dl
    lchar = dc if dl else lchar + dc
    emitted.add((lline + 1, lchar, label_src.splitlines()[lline][lchar:lchar + ln],
                 legend["tokenTypes"][ty]))

at = {(line, col): (word, kind) for line, col, word, kind in emitted}
check("a struct-literal label is not emitted as the local it spells",
      (12, 16) not in at, str(at.get((12, 16))))
check("a field access is not emitted as the local it spells",
      (13, 39) not in at, str(at.get((13, 39))))
check("a named-argument label is not emitted either",
      (13, 12) not in at, str(at.get((13, 12))))
check("but the argument's value is, and carries the local's mutability",
      at.get((13, 18)) == ("step", "variable") and at.get((13, 30)) == ("size", "variable"),
      str((at.get((13, 18)), at.get((13, 30)))))
check("and a parameter declaration keeps its token",
      at.get((5, 5)) == ("step", "parameter") and at.get((5, 16)) == ("size", "parameter"),
      str((at.get((5, 5)), at.get((5, 16)))))

# **A `for` binder is an immutable local, not a parameter.** `declaring_keyword` answered 0 for
# anything not introduced by `val`/`var`, and the token path reads 0 as "a parameter", so
# `for i in 0..n` emitted `i` as `parameter readonly` (the 2026-12-17 style report's finding 3).
# `for` is three characters like the two keywords already compared, so the enclosing construct is
# the cheap test here.
#
# **A `switch` arm's payload binder is still a `parameter`, and that is on purpose.** The cheap test
# for it -- "the name sits inside a capitalised head" -- was tried and measured wrong: it also fires
# on `Shape.Circle(r)` and `Some(r)`, reporting a *use* of `r` as its own declaration, and on an enum
# declaration's payload type, reporting `float` in `Circle(float)` as a variable declaration. Telling
# an arm pattern from a construction needs the enclosing `switch`, which the textual walk cannot see.
# The two `parameter` expectations below record that, so a later fix changes them deliberately.
binder_src = ("fn f(p: int) -> int {\n"
              "    var total = 0\n"
              "    for i in 0..p {\n"
              "        total = total + i\n"
              "    }\n"
              "    val add = fn(lam: int) -> int { lam + 1 }\n"
              "    switch Some(total) {\n"
              "        Some(got) { total = got }\n"
              "        None { total = 0 }\n"
              "    }\n"
              "    return add(total)\n"
              "}\n")
binder_path = os.path.join(tmp, "binders.zm")
open(binder_path, "w").write(binder_src)
binder_uri = "file://" + binder_path
notify("textDocument/didOpen", {"textDocument": {"uri": binder_uri, "languageId": "ziman",
                                                 "version": 1, "text": binder_src}})

r = request("textDocument/semanticTokens/full", {"textDocument": {"uri": binder_uri}})
data = r["result"]["data"]
kinds = {}
bline = bchar = 0
for k in range(0, len(data), 5):
    dl, dc, ln, ty, mo = data[k:k + 5]
    bline += dl
    bchar = dc if dl else bchar + dc
    word = binder_src.splitlines()[bline][bchar:bchar + ln]
    kinds.setdefault(word, set()).add(legend["tokenTypes"][ty])

check("a `for` binder is a variable, not a parameter",
      kinds.get("i") == {"variable"}, str(kinds.get("i")))
check("a function parameter is still a parameter",
      kinds.get("p") == {"parameter"}, str(kinds.get("p")))
check("a lambda parameter is still a parameter",
      kinds.get("lam") == {"parameter"}, str(kinds.get("lam")))
check("a switch payload binder is still a parameter -- the half left unfixed, on purpose",
      kinds.get("got") == {"parameter"}, str(kinds.get("got")))

# **A request the server cannot answer must not kill the server.** (P1-3 of the 2026-12-14
# language-design review.)
#
# **This runs a SECOND server of its own, and that is the whole point.** The bug needs three things
# at once: a document with errors, then a request that parses something, in a session where
# `build_globals` has not run yet -- it caches on the first unqualified completion, and by this
# point in the file that has happened many times. A case added to the session above passed with the
# fix removed, which is a test that cannot fail; this one reproduces exit 1 and no answers.
#
# **It guards the pair, not each half, and that is measured rather than assumed.** There are two
# fixes and either alone is sufficient: clearing the error count after analysis stops this path
# raising, and guarding the dispatcher answers a JSON-RPC error if anything else ever does. Removing
# the reset alone leaves this passing; removing both fails it, 2 checks. So no single-removal test
# can redden here, which is a property of defence in depth and not a gap in the test.
#
# The mechanism: `run_analysis` reset the global error count on the way in and not on the way out,
# so a broken document left a tally behind. `ziman_finish_errors` ends every `parse` and exits when
# anything has been recorded -- taking the recovery jump only while an error sink is installed,
# which is true inside analysis and false in a request handler. So the first completion after a
# broken document parsed the (perfectly valid) prelude and died on the previous document's
# leftovers: no answer to the completion, no answer to the `shutdown`, no message, status 1.
#
# Character 14 is one past the `.`, which is where an editor's cursor sits the instant the server's
# own `.` trigger fires. Character 13 never reproduced it.
def fresh_session_survives_a_bad_document():
    broken = "use fs\n\nfn main() {\n    print(fs.)\n}\n"
    msgs = [
        {"jsonrpc": "2.0", "id": 1, "method": "initialize",
         "params": {"processId": None, "rootUri": None, "capabilities": {}}},
        {"jsonrpc": "2.0", "method": "textDocument/didOpen", "params": {"textDocument": {
            "uri": "file:///tmp/ziman_lsp_p1_3.zm", "languageId": "ziman", "version": 1,
            "text": broken}}},
        {"jsonrpc": "2.0", "id": 2, "method": "textDocument/completion", "params": {
            "textDocument": {"uri": "file:///tmp/ziman_lsp_p1_3.zm"},
            "position": {"line": 3, "character": 14}}},
        {"jsonrpc": "2.0", "id": 3, "method": "shutdown", "params": {}},
        {"jsonrpc": "2.0", "method": "exit", "params": {}},
    ]
    payload = b"".join(
        b"Content-Length: " + str(len(json.dumps(m).encode())).encode() + b"\r\n\r\n"
        + json.dumps(m).encode() for m in msgs)
    done = subprocess.run([sys.argv[1] if len(sys.argv) > 1 else "./ziman", "--lsp"],
                          input=payload, capture_output=True, timeout=30)
    ids = sorted({int(x) for x in re.findall(rb'"id":(\d+)', done.stdout)})
    return done.returncode, ids

code, ids = fresh_session_survives_a_bad_document()
check("a fresh session survives a request it cannot answer", code == 0, "exit %d" % code)
check("it answers the completion and the shutdown after it", ids == [1, 2, 3], str(ids))

# An oversized `Content-Length` used to end the server: it was `atol`'d, checked only for being
# negative, and handed straight to the allocator, so one header line from an untrusted client was a
# clean denial of service --
#
#     printf 'Content-Length: 999999999999\r\n\r\n{}' | ./ziman --lsp
#     ziman: out of memory: an allocation of 1000000000000 bytes failed
#
# The frame is bounded now, and an over-long one is *drained* rather than refused, so a client that
# honestly sends one oversized document keeps its session. This asserts that second half, which is
# the part a bound alone would not give: the request AFTER the bad frame must still be answered.
# P1 of docs/reviews/c-implementation-review-2026-12-15.md.
def survives_an_oversized_frame():
    big = b'{"x":"' + b"a" * (40 * 1024 * 1024) + b'"}'
    msgs = [
        {"jsonrpc": "2.0", "id": 1, "method": "initialize",
         "params": {"processId": None, "rootUri": None, "capabilities": {}}},
        {"jsonrpc": "2.0", "id": 2, "method": "shutdown", "params": {}},
        {"jsonrpc": "2.0", "method": "exit", "params": {}},
    ]
    payload = b"Content-Length: " + str(len(big)).encode() + b"\r\n\r\n" + big
    payload += b"".join(
        b"Content-Length: " + str(len(json.dumps(m).encode())).encode() + b"\r\n\r\n"
        + json.dumps(m).encode() for m in msgs)
    done = subprocess.run([sys.argv[1] if len(sys.argv) > 1 else "./ziman", "--lsp"],
                          input=payload, capture_output=True, timeout=120)
    ids = sorted({int(x) for x in re.findall(rb'"id":(\d+)', done.stdout)})
    return done.returncode, ids, done.stderr

# **The length that lies, which is the actual denial of service.** The 40 MB frame above exercises
# the drain, but it does NOT guard the bound: 40 MB allocates perfectly well, so that test passes
# with or without the fix -- it was written first and found to be unfalsifiable exactly that way.
# The bound is only load-bearing against a length no one could send the body for, which is what the
# review reported and what this sends.
def a_lying_length_does_not_exhaust_memory():
    payload = b"Content-Length: 999999999999\r\n\r\n{}"
    done = subprocess.run([sys.argv[1] if len(sys.argv) > 1 else "./ziman", "--lsp"],
                          input=payload, capture_output=True, timeout=60)
    return done.stderr

err_lying = a_lying_length_does_not_exhaust_memory()
check("a lying Content-Length does not exhaust memory", b"out of memory" not in err_lying,
      err_lying[-160:])
check("and does not warn about an impossible heap", b"Failed to expand heap" not in err_lying,
      err_lying[-160:])

code, ids, err = survives_an_oversized_frame()
check("an oversized frame does not exhaust memory", b"out of memory" not in err, err[-120:])
check("the session answers the request after an oversized frame", ids == [1, 2], str(ids))
check("and still exits 0 through shutdown", code == 0, "exit %d" % code)

r = request("shutdown", None)
notify("exit", None)
check("exit code 0 after shutdown", proc.wait(timeout=10) == 0)
print("%d failure(s)" % failures)
sys.exit(1 if failures else 0)
