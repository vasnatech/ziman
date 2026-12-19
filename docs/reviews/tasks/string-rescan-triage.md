# The string-rescan sites, triaged

`char_at(s, i)` and `is_char_at(s, i, ..)` walk to `i` before reading: `len` counts code points, so
an index into a string is a character index, and on text that is not all ASCII reaching position `i`
means decoding from the start. A loop that does it per position is quadratic.

**This file exists because the lint that finds them was wrong twice, and the second version changed
the size of the problem.** The rule as first written keyed on the loop's condition --
`while i < len(s)` -- and had two holes:

- it missed `for i in 0..len(s) { .. char_at(s, i) .. }`, the same defect spelled with a range,
  which is how `lib/core/mime.zm`'s `is_token` was written; and
- its own advice silenced it without fixing anything. "Hoist it (`val n = len(s)`)" leaves `char_at`
  walking, which is the dominant half -- hoisting `ini.list_of`'s bound took it from 407 ms to
  259 ms and left it quadratic. A gate a no-op change satisfies is not a gate.

Keyed on the indexing instead -- a string indexed by something other than a literal, inside a loop --
it finds **86 sites in 76 places** where the old rule found 26. The old rule was blind to about 70%
of them.

## The thing that decides each site is the subject's size, not the loop

Two different things wear this shape, and the measurements below separate them. A **scan** walks a
subject whose length the caller does not control; a **lookup** indexes a short constant table by a
computed value, which is one read and not a walk. And a scan over a subject that is always one line
is bounded by the line, not by the document -- which is why `yaml` and `toml` measure clean despite
carrying 18 sites between them.

Every row below is measured, not inferred. ASCII and non-ASCII are the same input in two alphabets.

## Fix: the subject is unbounded and the caller does not choose it

**Done.** All 29 now index an array of characters built once, so an index is an array index and no
longer a decode from the start. Positions keep their meaning -- an index into the characters *is*
the character index -- which is what made it safe for `sql.tokenize`, whose `Token.start`/`end` are
read by `eql`'s rewriting.

| site | sites | ASCII | non-ASCII before | after | ratio |
|---|---|---|---|---|---|
| `db/sql.zm` `tokenize` | 11 | 1 ms | **209 ms** | **1 ms** | 209x |
| `db/mysql.zm` `rewrite_placeholders` | 11 | 14 ms | **480 ms** | **20 ms** | 24x |
| `http/server/multipart.zm` `disposition_param` | 7 | 2 ms | **784 ms** | **5 ms** | 157x |

(`mysql` and `multipart` are x10 loops; `sql` is one parse of an 8,030-character statement. ASCII is
at parity in all three.)

**How each was verified**, since two of the three are unreachable from the suite:

- `sql.tokenize` -- the differential against **real SQLite** still agrees on all 196 recorded queries
  and all 26 LIKE ones. That is the strongest oracle in the repository and it covers this function
  on every query it runs.
- `mysql.rewrite_placeholders` -- private, and needs a live MySQL. The two versions were put side by
  side in one program over 25 statements: quoted strings, backtick identifiers, backslash escapes,
  doubled quotes, both comment forms, unclosed quotes and comments, and non-ASCII in each position.
  **25 same, 0 differ.**
- `disposition_param` -- private. Same method, 23 disposition lines x 3 keys = **69 comparisons, 0
  differ**, including a `;` inside a quoted filename, an escaped quote, an unclosed quote, and a
  non-ASCII parameter name.

Two small differences in `mysql` are deliberate and change no answer: `is_char_at(sql, i + 1, c)`
answered false past the end, so the array form writes `i + 1 < n` out; and `substring(sql, i, i + 2)`
for an escape pair became two appends, a pair of characters being what it was.

**`sql.tokenize` is the worst in the library** -- 209x, growing 3x per doubling -- and the input that
triggers it is ordinary rather than hostile: any statement carrying a non-ASCII string literal, which
is every app storing a name, a note or an address in a language that is not English.
`rewrite_placeholders` walks the same subject on every query execution and was not measured
separately only because it is the same function shape over the same string.

**`disposition_param` is the one an attacker chooses.** It is handed a `Content-Disposition` line
from an upload, capped at `max_part_header_bytes` = 8,192, and **a body may carry many parts** -- so
the 44 ms is per part and multiplies. It is the same class as the `mime` sites fixed in 4dfbc3c3,
where a crafted `Content-Type` cost a server 180 ms per request.

## Leave: measured clean, because the subject is one line

| site | sites | ASCII | non-ASCII |
|---|---|---|---|
| `core/yaml.zm` `tokenize` and friends | 10 | 9 ms | **8 ms** |
| `core/toml.zm` `parse_radix`, `check_underscores`, … | 7 | 24 ms | **22 ms** |
| `db/migrate.zm` `split_statements`, `line_at` | 6 | 0 ms | **2 ms** |

25 KB documents, 1,000 keys. There is no non-ASCII penalty at all, because these tokenize a line at
a time: the quadratic term is bounded by the longest line, not by the file. Worth stating plainly
because these are 23 of the 76 and a reader counting findings would reach for them first.

## Declined, with the measurement that declined them

- **`core/regex.zm` `expand`** (4 sites). Rewritten on a character array, verified identical over 20
  replacement shapes, 120 ms -> 6 ms on the pathological case -- and **reverted**. Alternating
  binaries on the realistic path, 20,000 matches with a four-character replacement, measured
  **113 ms -> 167 ms**, a 1.48x regression, three pairs out of three. Hoisting the array to the
  caller did not help, which found the reason: `substring` on a string returns a **view**, while
  slicing a character array allocates. The array shape is wrong for this function. The input is also
  programmer-authored -- a replacement string, not a header -- so the pathological case needs
  someone to write a 2,000-sigil non-ASCII replacement.
- **`core/template.zm` `parse_line`** (2 sites). 6 holes in 230 characters measures **10 ms against
  10 ms**: no difference. It reaches 4.8x only at 100 holes in 4.5 KB, and a template is
  programmer-authored. The earlier 3.8x figure came from a 2,000-sigil benchmark as unrealistic as
  regex's.

## `lint-ok`: a lookup, not a scan

- `core/encoding.zm:46` `char_at(alphabet, digit)` and `:153` `char_at(base32_alphabet, index)` --
  a 16- or 32-character constant ASCII alphabet, indexed **by value**. One read, not a walk. Note
  that these are the *encoders*; `encoding.zm`'s third site, `:175` in `base32_decode`, is a real
  scan over the caller's text and is listed as unassessed below. The group decoder beside it was
  fixed in 5b4298fb and this one was missed, because the old lint did not see its range form.
- `core/random.zm:222` `char_at(alphabet, ..)` -- the same, generating text from an alphabet.

## `lint-ok`: the deliberate ASCII path

- `prelude/string.zm:612,617` -- `replace_by_char`, whose caller has already established
  `len(s) == byte_len(s)`. Linear there by construction; the byte path beside it is what runs
  otherwise (see 6fc19c95).

## Assessed and done

All 13 measured. **Eight fixed**, the largest being `regex.escape` -- **237 ms against 2 ms** over
8,000 characters, a public function over arbitrary text, now equal to ASCII. Then
`encoding.base32_decode` (25 -> 5 ms, and public, so the length is the caller's),
`properties.distance` (the inner loop indexed *both* strings, so each of the n*m cells paid two
walks -- cubic, not quadratic; the characters are now taken once outside both loops),
`number.insert_thousands`, `derive_xml`'s two, `zone.valid_zone_name`, and `fs.path_join`, where
`is_char_at(appended, len(appended) - 1, ..)` walked the whole piece to read its last character and
is now `ends_with`.

**Five marked**, each with the bound it relies on: `http.zm`'s two are pinned at 32 characters by
`all_hex`'s own length check (`all_hex(trace_id, 32) || all_zeros(trace_id)` short-circuits, so the
second never runs on a length the sender still chooses); `time.zm`'s subject is a formatted date read
back against a pattern; and `ui/edit.zm`'s two are bounded by the caret -- **200 caret moves at the
end of a 20,000-character non-ASCII buffer took 42 ms, 0.21 ms per keystroke** against 0.005 ms in
ASCII. Linear per keystroke rather than quadratic, and converting to an array would not help, since
`chars(text)` per call is the same walk; the fix, if ever wanted, is for `Editor` to hold its text as
characters.

**A defect found by doing this**: two of the eight report a *position* in their refusal
(`derive_xml.check_name`, `encoding.base32_decode`), and replacing the index with a cursor dropped
the variable they named it with. `check_name` failed to build; `base32_decode` did not, because
**`make` does not typecheck `lib/` at all** -- a bundled module is checked when a program uses it, so
the build said 0 errors and 31 fixtures failed. Both now carry the position explicitly, and
`base32_decode` advances it before the `continue` that skips ignored characters, exactly where the
index form advanced.

    fixed      37   sql 11, mysql 11, multipart 7, and the eight above
    marked     39   every line the lint still reports, each with its reason
    ----------------
                76   (the two overlap: a file may hold both)

    of the marked: 23 measured clean (yaml, toml, migrate -- a line at a time)
                    6 declined with measurements (regex expand, template)
                    5 lookups into a constant alphabet, or the ASCII path
                    5 bounded by a guard the function itself makes

    lint_lib.py: 0 findings, exit 0. With regex.escape put back: 1 finding, exit 1.

## The lint ships

`tools/lint_lib.py` reports **no findings across 126 files under `lib/`, 48 suppressed**, and exits
0; with the regression put back into `regex.escape` it reports one and exits **1**. So
`make lint-lib-check`, which runs inside `check-fast`, now holds this line.

The marker goes **on the line the finding points at** -- `lint_lib.py` reads it there and nowhere
else, which is how a first attempt at marking these failed: the reasoning was written in the block
comment above each function, the lint went on reporting all 40, and only running it showed why. Each
of the 39 lines therefore carries its own short reason naming the group it is in, so a reader meeting
one knows whether it was measured or assumed. The long form stays here.

`tests/lang/lint_string_indexed_in_a_loop.diag` pins all three spellings at their exact positions --
`.diag` rather than `.err`, because a warning exits 0 and `.err` requires a failure, and because
asserting *where* each one lands is the point when the rule's whole history is that it missed two of
the three.

## The sibling pass, and the shape the lint cannot see

Two fixes in this series landed on one of a pair and left the other: `encoding`'s group decoder was
fixed while `base32_decode` beside it was not (caught later, and only because the corrected lint
could see its range form), and `mime`'s `read_value` was reported while `is_token` in the same file
was not. So the sites were searched again for untouched siblings.

**The literal siblings turned out to be safe, and the search found something larger.** The lint keys
on `char_at`/`is_char_at` -- a loop that *reads* a position. A loop that *jumps* between positions
reads none and is just as quadratic, because `index_of(s, needle, from)` and `substring(s, from, to)`
each walk to `from` first. **36 functions under `lib/` have that shape and the lint reports none of
them.** `regex.expand`, `template.parse_line` and `properties.resolve` are all of them, and all three
were found by hand rather than by the rule.

| candidate | verdict |
|---|---|
| `http/server/read.zm` `read_chunked`, `http/client/read.zm` `read_chunked` | **safe** -- `buf` is `[byte]`; `index_of` over bytes needs no character walk. A real sibling pair, and neither carries the defect. |
| `http/server/multipart.zm` `part_header` | **safe** -- scans from position 0 once per line; O(block) in total. The untouched sibling of `disposition_param`, which did carry it. |
| `core/properties.zm` `resolve` | **declined** -- 4 to 8 placeholders in a line measures 0-1 ms either way; 19x appears only at 200 placeholders in 7.4 KB, which a properties value does not have. |
| `db/db.zm` `parse_url`, `core/yaml.zm` `inline_value`, `core/template.zm` `parse_block`, the rest | bounded by a line, or by a connection string nobody types at length. |

**No lint is proposed for the second shape**, and the reason is the measurements above rather than
difficulty. Every instance found is either on bytes, bounded by a line, or immaterial at the size its
input actually reaches -- and two attempts to fix one of them (`regex.expand`, twice) made the common
path **1.48x slower**, because `substring` returns a *view* where slicing a character array
allocates. A rule over this shape would therefore emit 36 findings that nearly all want marking,
which is a marker-generator and not a defect-finder. What is worth keeping is this paragraph: the
shape exists, the lint does not see it, and anyone adding a scan in it should measure rather than
assume the gate has an opinion.
