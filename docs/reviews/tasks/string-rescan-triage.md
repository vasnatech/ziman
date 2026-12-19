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

## Not yet assessed

13 sites whose subjects are short or whose cost has not been measured: `core/encoding.zm:175`
`base32_decode` (1), `core/derive_xml.zm` (2), `core/fs.zm` (1), `core/number.zm` (1),
`core/properties.zm` (1), `core/regex.zm:278` `escape` (1), `http/http.zm` `all_hex`/`all_zeros` (2),
`time/time.zm` (1), `time/zone.zm` (1), `ui/edit.zm` (2).

Two of these are the ones to measure first, and for the same reason as the fix list: their subject
arrives from outside. `http.zm`'s `all_hex` and `all_zeros` read chunked-encoding sizes off the
network, and `base32_decode` decodes whatever its caller was given.

    fix        29   sql 11, mysql 11, multipart 7
    leave      23   yaml 10, toml 7, migrate 6          measured clean
    declined    6   regex expand 4, template 2          measured; see above
    lint-ok     5   encoding 2, random 1, string 2
    unassessed 13
    ----------------
                76

## Why the lint is not shipped

`tools/lint_lib.py` exits 1 on any finding and `make lint-lib-check` runs it inside `check-fast`, so
committing the corrected rule turns the gate red until every row above is either fixed or marked.
The rule itself is kept, with its fixture, at the end of this programme rather than at the start of
it -- the same reason the first version stayed parked.
