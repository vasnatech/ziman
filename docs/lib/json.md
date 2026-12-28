# `json`

JSON as a `Json` tree: a native parser and serializer, and Ziman helpers for
reading and building trees.

`Json` is a recursive enum: `JArray([Json])` and
`JObject(Map<string, Json>)`. An object is a built-in `Map`, so a field lookup is
near-O(1) (not a scan), a duplicate key has one defined meaning (the last one
wins; `parse_strict` rejects it instead), and iteration -- and so
`format` -- keeps the order keys first appeared in the document.

Numbers: `JNumber(Number)`, where a `Number` says how the number was written and so what it can
be read back as exactly: `Int(int)` for an integer that fits in 64 bits, `Bigint(bigint)` for a
larger one (never a float that has lost its low digits), `Float(float)` for a fraction or an
exponent, and `Decimal(decimal)`, which `parse_exact` produces for a fraction or an exponent
(every digit and the scale kept: `19.90` is `19.90`) and `decimal_to_json` builds. The `*_from_json`
functions decide what is lossless: `int_from_json` accepts any `Number` that is a whole number in
int's range, `bigint_from_json` any whole number, `decimal_from_json` and `float_from_json` any
number (a float reading a decimal or bigint is rounded, as a cast to `float` is).

A number is read as JSON's grammar says: `0`, or a digit 1-9 and more digits, so `01` is an error, as
are `+1`, `.5`, `5.` and `NaN`. An integer or exact decimal may have at most 1000 digits.

Strings: the full JSON escape set is read (`\" \\ \/ \b \f \n \r \t` and `\uXXXX`,
including surrogate pairs, decoded to UTF-8) and written (control characters as
`\u00XX`). `\u0000` is rejected: a Ziman string cannot hold a 0 byte. A CR counts
as structural whitespace between tokens, so a CRLF body parses.

`Json` does NOT support `==`/`!=` -- array equality requires a scalar element type
(see docs/syntax/ "Arrays"), and `[Json]`'s element is an enum. A known limitation.

This is the general engine; a schema-specific parser for one request shape is
expected to be built on top of it (see `get`, `get_path` and the
`json_require_*` helpers below, or `#[derive(Json)]`), not inside this module.

`use json` -- or `use json.Name` to bring one item in bare.

## Example

```
use json
use json.Json
use json.int_to_json

// Parse text into a tree, read from it, build a new tree and print it. Parsing and the `require_*`
// readers all answer a plain string on failure, so one `try` chain covers the reading.
fn demo() -> Result<unit, string> {
    val doc = try json.parse("""
        {
          "name": "Ada",
          "langs": ["en", "fr"],
          "age": 36
        }
        """)

    print(try json.require_string(doc, "name"))
    print(try json.require_int(doc, "age"))

    // A missing field is a value you can test, not a crash.
    print(Option.is_None(json.get(doc, "email")))
    print(is_ok(json.require_string(doc, "email")))

    // A path into nested values.
    val first = json.get_path(doc, "langs")
    print(Option.is_Some(first))

    // Build a tree and write it out, compact or indented.
    val out = Json.JObject(Map<string, Json> { "ok": Json.JBool(true), "count": int_to_json(2) })
    print(json.format(out))
    print(json.format(out, 2))

    // Bad input is an Err carrying where it went wrong.
    print(is_ok(json.parse("{\"a\": ")))
    return unit
}

fn main() {
    if Err(e) = demo() {
        printf("json example failed: {}\n", e)
    }
}
```

Output:

```
Ada
36
true
false
true
{"ok":true,"count":2}
{
  "ok": true,
  "count": 2
}
false
```

### `Number`

```
pub enum Number {
    Int(int)
    Float(float)
    Bigint(bigint)
    Decimal(decimal)
}
```

A JSON number, by how it was written or built: an `Int` that fits 64 bits, a `Bigint` that does not, a
`Float` (a fraction or exponent parsed the usual way), or a `Decimal` (exact digits and scale).

### `Json`

```
pub enum Json {
    JNull
    JBool(bool)
    JNumber(Number)
    JString(string)
    JArray([Json])
    JObject(Map<string, Json>)
}
```

A JSON value: null, a boolean, a number (`JNumber`), a string, an array, or an object (a `Map<string,
Json>`).

## Parsing

### `parse`

```
pub fn parse(s: string) -> Result<Json, string>
```

Parses one JSON document. A repeated key in an object is allowed: the last one wins, keeping
the position of the first. Errors say what was expected and the byte position
(`expected ',' or ']' at position 12`); nesting deeper than 512 levels is an error. The whole
input must be one value: `trailing content at position N` otherwise.
Also called: loads, load, unmarshal, decode, deserialize, from_str, from_string.

### `default_charset`

```
pub fn default_charset() -> charset.Charset
```

The charset a JSON document is in when nothing says otherwise.

**UTF-8, because RFC 8259 requires it**: "JSON text exchanged between systems that are not part
of a closed ecosystem MUST be encoded using UTF-8". A document out of a closed ecosystem that
used something else is read by naming it -- `parse(data, set)` below.

### `parse_strict`

```
pub fn parse_strict(s: string) -> Result<Json, string>
```

parse, but a repeated key in any object is an error -- for input where a duplicate
means something is wrong (a signed or audited document, a config file).

### `parse`

```
pub fn parse(data: [byte]) -> Result<Json, string>
```

`parse` over the bytes of a document, with no string made first: what a file read with `fs.read_bytes` or a body read
off a socket is. The same rules and the same errors (the position is a byte offset).

```
pub fn parse(data: [byte], set: charset.Charset) -> Result<Json, string>
```

`parse` over bytes in a named charset, for a document that is not UTF-8 -- which RFC 8259 says
should not happen and files out of a closed system do anyway.

**This decodes and then parses the text; `parse(data)` parses the bytes natively.** Those are
two different trades and naming the set picks the second: the native path is what a body off a
socket deserves and it only speaks UTF-8, so a caller who has to say `iso-8859-2` is already
paying for a decode. Passing `Charset.Utf8` here is therefore *slower* than passing nothing,
and that is the whole difference between the two doors.

No comparison against the default decides it, deliberately: `Charset` carries a table in its
`SingleByte` variant, so comparing two of them is comparing arrays, and a dispatch that looked
cheap would not be.

### `parse_strict`

```
pub fn parse_strict(data: [byte]) -> Result<Json, string>
```

`parse_strict` over bytes.

### `parse_exact`

```
pub fn parse_exact(s: string) -> Result<Json, string>
```

`parse`, but a number with a fraction or an exponent is a `Number.Decimal` with every digit and its scale kept, not a
`Number.Float` (`0.1234567890123456789` and `19.90` survive, and `decimal_from_json` reads them exactly). What to parse
money, doses and lab values with; an integer is still `Int` or, past 64 bits, `Bigint`. At most 1000 digits per number, and
an exponent of at most 100000 in size.

```
pub fn parse_exact(data: [byte]) -> Result<Json, string>
```

`parse_exact` over the bytes of a document.

## Writing

### `to_bytes`

```
pub fn to_bytes(j: Json) -> [byte]
```

`j` as compact JSON text, as bytes: the body of an HTTP message, or what `fs.write_bytes` takes.

### `format`

```
pub fn format(j: Json) -> string
```

`j` as compact JSON text (no spaces), objects in key insertion order. A float is written
with the fewest digits that read back as the same number (`0.1`, `1e+20`) and always with a fraction or
an exponent, so a whole one stays recognisably a float (`1.0`, not `1`) -- JSON itself does not separate
integers from floats, but every reader built on it does, and `1` would arrive as an integer where the
value is a number with a fraction. It also keeps a text round trip through this module lossless:
`Number.Float(1.0)` comes back as a `Float`, not an `Int`. **Lossless for anything that came from
JSON text**, which is the whole claim and is now true in both directions: `parse` refuses a
literal that overflows a double (`1e400`) rather than reading it as an infinity, so a parsed
document cannot hold a value this cannot write. NaN and infinity, which JSON cannot represent,
are still written as `null` -- so a float a *program* computed can still be unwritable, and
`math.log(0.0)` is the one to know about, since it is `-inf` rather than the NaN the maths manual
claimed until 2026-12-17. Guard a computed float with `math.is_finite` before formatting it. A bigint is written as its digits and a
decimal as its digits at its own scale (`19.90`). Control characters in strings are
escaped (`\b \f \n \r \t`, else `\u00XX`); valid non-ASCII is written as is. A byte sequence that
is not valid UTF-8 -- which only `append_byte` can produce now that the read family counts
characters (2026-10-23), and which it accepts on purpose so that text can be assembled from a
decoder -- is replaced by U+FFFD rather than copied through, so the output is always valid UTF-8
and so always parses elsewhere.
Also called: stringify, dumps, dump, marshal, encode, serialize, generate, to_string.

## Reading a tree

### `get`

```
pub fn get(j: Json, key: string) -> Option<Json>
```

The core convenience lookup provided beyond parse/serialize -- looking
up a field by key is common enough (every schema-specific parser
built on this module needs it at least once per field) to be worth
including, without turning this into a general "Json query language."

### `get_path`

```
pub fn get_path(j: Json, path: variadic string) -> Option<Json>
```

Follows `path` down from `j`: each segment is an object key, or -- when the current
value is an array -- a decimal index. None if any step is missing or of the wrong
kind: `get_path(j, "items", "0", "name")`.

### `FieldProblem`

```
pub struct FieldProblem {
    field: string
    problem: string
}
```

One thing a value got wrong, as `<type>_from_json_all` reports them: the field's key on the wire
and what was wrong with it. `field` is empty when the value as a whole was wrong -- not an object,
or an enum's tag that names no variant -- since there is no field to blame.

**A pair rather than the `"key: problem"` line it was until 2026-12-22**, because a server answers
a bad request body with one entry per field (`{"errors": {"title": "missing field 'title'"}}`) and
splitting a line back into its key is guessing. `field_problem_text` is the line, for a person.

### `field_problem`

```
pub fn field_problem(field: string, problem: string) -> FieldProblem
```

### `field_problem_text`

```
pub fn field_problem_text(p: FieldProblem) -> string
```

`key: problem`, or the problem alone when it is about the whole value.

## A closed object

### `refuse_unknown_keys`

```
pub fn refuse_unknown_keys(j: Json, known: variadic string) -> Result<unit, string>
```

Ok when every key of the object `j` is one of `known`; otherwise the first key that is not, in
document order, with the nearest known key when one is close:
`unexpected key 'zpCode' -- did you mean 'zipCode'?`. A value that is not an object has no keys,
so it passes -- saying what `j` should have been is the caller's message, not this one's.

What `#[derive(Json(closed: true))]` calls first in `<type>_from_json` (JSON Schema's
`additionalProperties: false`, serde's `deny_unknown_fields`), and usable by hand: the
leniency it closes is that a misspelled key on an `Option` field decodes to `None` and nothing
says so.

**An object that passes pays one lookup per known key and allocates nothing.** Every known key it
holds is counted, and when that count is the object's size there is no other key to find; only an
object that fails builds a set to name the culprit. Linear either way -- a list scanned once per
key would be quadratic in the size of the type. `known` must not repeat a key, or the count
overshoots; a derived decoder never repeats one.

### `unknown_key_problems`

```
pub fn unknown_key_problems(j: Json, known: variadic string) -> [FieldProblem]
```

Every key of the object `j` that is not one of `known`, each as its own problem with the key as
its `field`, in document order: what `<type>_from_json_all` adds to its list for a closed type.
Empty for an object that has only known keys and for a value that is not an object.

### `require`

```
pub fn require(j: Json, key: string) -> Result<Json, string>
```

get, treating a missing field as an error instead of
None -- pulled out of two near-identical copies that grew
independently in health-record-backend-ziman's own request/response
mapping layers before moving here. The common case for a *required*
field in a request/response shape, where "not present" is always a
failure worth a clear message, not an Option every caller has to
unwrap into one anyway.

### `require_string`

```
pub fn require_string(j: Json, key: string) -> Result<string, string>
```

require, further requiring the value be a JSON string --
the single most common required-field shape (an id, a name, a
status), so a request/response mapping layer doesn't have to spell
out the is_JString check every time.

### `require_int`

```
pub fn require_int(j: Json, key: string) -> Result<int, string>
```

The integer in field `key` of object `j`; an Err naming the field when `j` is not an object,
lacks it, or it is not an integer.

### `require_float`

```
pub fn require_float(j: Json, key: string) -> Result<float, string>
```

The number in field `key` of object `j` (an integer is widened); an Err naming the field when it
is missing or not a number.

### `require_bigint`

```
pub fn require_bigint(j: Json, key: string) -> Result<bigint, string>
```

The whole number in field `key` of object `j`, of any size; an Err naming the field when it is
missing or is not a whole number. It reads an `Int`, a `Bigint`, and a `Float` or `Decimal` that
happens to be whole -- the same breadth as `bigint_from_json`, so a field written `3`, `3.0` or
`30000000000000000000` all read.

### `require_decimal`

```
pub fn require_decimal(j: Json, key: string) -> Result<decimal, string>
```

The exact number in field `key` of object `j`; an Err naming the field when it is missing or not
a finite number.

**This is the one to require for money.** `require_float` answers the nearest binary float, and
shortest-round-trip display hides that: `19.99` prints back as `19.99`, and even `19.99 + 19.99`
prints `39.98`, because the nearest double to 39.98 happens to be that sum. `0.1 + 0.2` is where
it shows -- `0.30000000000000004` through floats, `0.3` through decimals. This reader takes an
`Int`, `Bigint` or `Decimal` exactly and a `Float` as its shortest text, so the digits written
are the digits that come back and the arithmetic is the arithmetic that was meant.

### `require_bool`

```
pub fn require_bool(j: Json, key: string) -> Result<bool, string>
```

The boolean in field `key` of object `j`; an Err naming the field when it is missing or not a
boolean.

### `to_map`

```
pub fn to_map<V>(j: Json, decode: fn(Json) -> Result<V, string>) -> Result<Map<string, V>, string>
```

An object as a Map, each value decoded by `decode`: `to_map(j, int_from_json)` -- `V` comes
from `decode`'s own return type, so writing it is optional.

### `from_map`

```
pub fn from_map<V>(m: Map<string, V>, encode: fn(V) -> Json) -> Json
```

The other direction: a Map as a JSON object, each value encoded by `encode`.

### `to_string_map`

```
pub fn to_string_map(j: Json) -> Result<Map<string, string>, string>
```

A JSON object of strings as a Map<string, string>.

### `snake_keys`

```
pub fn snake_keys(j: Json) -> Result<Json, string>
```

`{"middleName": ..}` -> `{"middle_name": ..}`, recursively, through objects and through objects
inside arrays. Anything that is not an object is returned unchanged.

**It serves both directions of one problem.** `#[derive(Json)]` writes camelCase keys, because
JSON is read by other systems and that is their convention. So building a document a *Ziman*
reader addresses means rekeying the output -- `snake_keys(patient_to_json(p))` -- and writing a
rule or a template hole that walks a derived tree means the rule has to say `user.middleName`
where the struct says `middle_name` (docs/design/expressions.md §15). One rekey answers both,
and it works on any `Json`, including one parsed off the wire, where a second generated encoder
would only ever cover a declaration this program compiled.

**The rule is the exact inverse of `meta.camel_case`, and only of what that produces.** A
capital becomes `_` plus its lower case, except at the start, where there is nothing to
separate: `middleName` -> `middle_name`, `Name` -> `name`, `line1Address` ->
`line1_address`, and a key already in snake_case has no capitals and so is returned untouched.
A *run* of capitals is out of scope on purpose: `userID` becomes `user_i_d`, which is not
wrong so much as not a shape `camel_case` can produce -- its input is a Ziman field name, and
`camel_case("user_id")` is `userId`. `tests/lang/json_snake_keys` pins the round trip over a
table of real field names rather than trusting that claim.

**A collision is refused rather than resolved.** `{"userName": 1, "user_name": 2}` has two keys
that want to be one, and a `Map` would simply keep the last -- losing a field silently, inside
the one use (validating a document against rules) where a field that is quietly absent reads as
a rule that passed. The error names both keys and the path they are at.

### `format`

```
pub fn format(j: Json, indent: int) -> string
```

Indented output: `indent` spaces per level, one array element or object field per
line; an empty array or object stays `[]` / `{}`.

### `json_to_json`

```
pub fn json_to_json(j: Json) -> Json
```

Identity wrappers, named to match #[derive(Json)]'s own <type>_to_json/
<type>_from_json convention -- so a struct field declared plain `Json`
composes with derive like any other field type (tier 1 of its
priority order: does the field's type have its own _to_json/
_from_json), instead of derive having no way to handle a bare `Json`
field at all. The escape hatch this is for: a struct shared across
several callers where one field's *concrete* type genuinely differs
per caller (e.g. one response envelope shared by several resources,
each embedding its own distinct error enum) -- that field is declared
`Json` instead of the type that can't be unified, each caller
converts its own value to `Json` before constructing the struct, and
decodes it back with its own from_json after reading the shared
struct back out.

### `json_from_json`

```
pub fn json_from_json(j: Json) -> Result<Json, string>
```

`j` itself, so a `Json` field of a derived struct passes through unchanged.

### `int_to_json`

```
pub fn int_to_json(n: int) -> Json
```

Converter functions for the scalar types. A generic #[derive(Json)] type takes
one converter per type parameter (`page_to_json<int>(page, int_to_json)`), and
a builtin type has no function of its own to pass -- these are those.

### `number_of`

```
pub fn number_of(j: Json) -> Option<Number>
```

The `Number` in `j`, or None if `j` is not a JSON number.

### `int_from_json`

```
pub fn int_from_json(j: Json) -> Result<int, string>
```

An int from a JSON number that is a whole number in int's range: an `Int`, or a `Float`, `Bigint` or `Decimal` with no
fraction (`3.0`, `1e3`, `3.00`). An Err otherwise.

### `bigint_to_json`

```
pub fn bigint_to_json(n: bigint) -> Json
```

`n` as a JSON number, a bigint of any size, written as its digits.

### `bigint_from_json`

```
pub fn bigint_from_json(j: Json) -> Result<bigint, string>
```

A bigint from a JSON number that is a whole number, of any size. An Err otherwise.

### `float_to_json`

```
pub fn float_to_json(f: float) -> Json
```

`f` as a JSON number.

### `float_from_json`

```
pub fn float_from_json(j: Json) -> Result<float, string>
```

A float from any JSON number (a bigint or decimal is rounded to the nearest float); an Err otherwise.

### `decimal_to_json`

```
pub fn decimal_to_json(d: decimal) -> Json
```

`d` as a JSON number, exactly: every digit and its scale (`19.90d` is written `19.90`).

### `decimal_from_json`

```
pub fn decimal_from_json(j: Json) -> Result<decimal, string>
```

A decimal from any JSON number, exactly for an `Int`, `Bigint` or `Decimal`. A `Float` is read as its shortest text (`0.1` is
`0.1`, not the float's exact binary value), which is all the digits a float has; NaN and infinity are an Err.

### `bool_to_json`

```
pub fn bool_to_json(b: bool) -> Json
```

`b` as a JSON boolean.

### `bool_from_json`

```
pub fn bool_from_json(j: Json) -> Result<bool, string>
```

A bool from a JSON boolean; an Err otherwise.

### `string_to_json`

```
pub fn string_to_json(s: string) -> Json
```

`s` as a JSON string.

### `string_from_json`

```
pub fn string_from_json(j: Json) -> Result<string, string>
```

A string from a JSON string; an Err otherwise.
