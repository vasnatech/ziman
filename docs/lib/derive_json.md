# `derive_json`

> **Experimental** -- see docs/design/journal/'s "Experimental modules" entry. Generated from this
> module's own `#![experimental]` attribute, so this page cannot claim otherwise than the source does.

`#[derive(Json)]`, written in Ziman: `<name>_to_json`, `<name>_from_json` and the accumulating
`<name>_from_json_all`.

**The largest of the five and the last ported** -- 418 lines of C against `Row`'s 128 -- and
the only one that reaches arrays, maps, sets, generics and type variables. Structs and enums
are both here, so with this module `src/derive.c` no longer generates any JSON at all.

Keys are camelCase (`middle_name` -> `middleName`) unless `#[json(name: "..")]` says otherwise;
`Row`'s column names are the field names as written, and the difference is deliberate -- JSON is
read by other systems and a SQL column is not.

`#[derive(Json(closed: true))]` makes both decoders refuse a key no field reads --
`unexpected key 'zpCode' -- did you mean 'zipCode'?` -- where the default ignores it. What that
means for renamed, skipped and nested fields and for an enum is in
docs/syntax/attributes-and-testing.md, and argued beside `is_closed` in this file.

`#[derive(Json(schema: true))]` adds `<name>_json_schema()`: the JSON Schema (Draft 2020-12) of
what the decoder accepts, for an LLM tool's `input_schema` or anyone validating against the same
contract. The rules are argued beside `schema` at the end of this file.

`use derive_json` -- or `use derive_json.Name` to bring one item in bare.

## The decoder

### `from_json`

```
pub fn from_json(d: meta.Decl, members: [meta.Field]) -> Result<string, string>
```

`<name>_from_json`: stops at the first bad field.

### `from_json_all`

```
pub fn from_json_all(d: meta.Decl, members: [meta.Field]) -> Result<string, string>
```

`<name>_from_json_all`: reports every bad field, as `Result<T, [string]>`.

Each field decodes inside a **lambda**, which is what makes this cheap to generate: the
emitters above end a failing field with `return err(..)`, and inside a lambda that returns
from the lambda -- so `field_read` is reused exactly, with no second recording mode to keep in
step with it. The cost is one closure per field, paid only by callers of this function.

## The enum halves

### `enum_to_json`

```
pub fn enum_to_json(d: meta.Decl, variants: [meta.Variant]) -> Result<string, string>
```

`<name>_to_json` for an enum: a chain of variant tests, each returning its own object.

The encoder tests variants and the decoder compares tags, so only the encoder has a shape for
"the last one" -- the decoder always needs its `else` for a tag that matches nothing.

### `enum_from_json`

```
pub fn enum_from_json(d: meta.Decl, variants: [meta.Variant]) -> Result<string, string>
```

`<name>_from_json` for an enum: read the tag, then build the variant it names.

### `generate`

```
pub fn generate(d: meta.Decl) -> Result<string, string>
```

Three functions for a struct and three for an enum: every derived type has `_from_json_all`, so
a caller that wants every problem -- `#[derive(Routes)]`, decoding a request body -- need not know
which kind of type it holds. An enum's calls its `_from_json` and has one problem at most, about
the whole value: a tag selects one variant, so there is nothing else to report.

`#[derive(Json(schema: true))]` adds two more, `<name>_json_schema` and `_json_schema_into`; a
type without it gets exactly the text it always did.

## `#[json(..)]`

### `attributes`

```
pub fn attributes() -> [meta.AttrSpec]
```

**One attribute, every choice an argument of it** -- the shape `#[xml(..)]` and
`#[properties(..)]` also take, so a field that is on two wires reads the same way for both.
This generator had none at all until 2026-10-31: the key was `camel_case` of the field name,
full stop, and a model answering an external API that spells one key its own way had to be
written out by hand.

`name:` is the key. The three `skip` arguments are separate booleans rather than one
`skip: "out"`, because an argument has one kind in the spec; `skip: true` is both directions,
and the one-direction pair is what a write-only secret (`new_password`) and a read-only
computed field need.

### `to_json`

```
pub fn to_json(d: meta.Decl, members: [meta.Field]) -> Result<string, string>
```

`<name>_to_json` for a struct. The five pieces are exported individually as well as through
`generate`, so `tests/lang/derive_json_in_ziman` can hold each to the bytes the C emitted.
