# Distinct types: a change of meaning should be a change of shape

Status: **shelved, 2026-12-29. Not to be built.** The maintainer's decision, after an A/B run of a
prototype with a fresh agent (twelve tasks, three sessions per arm): both arms answered every task
correctly, the distinct-type arm never met one of its errors, and the plain arm never fell into a
trap. It showed no value to an agent, and the `as` conversions it needs at every boundary make the
code harder for a person to read. The note is kept as the record of what was asked and measured;
reopen it only with evidence of agents actually making the mistakes it prevents.

Proposed 2026-12-28. Nothing below is built. Every claim about what an implementation costs, breaks
or gets for free was measured on a throwaway prototype (about 120 lines across `src/parser.c`,
`src/typecheck.c`, `src/interpreter.c` and `src/ast.h`, not committed); §6 says what it found. Every
claim about today's language was run against `1afeb531`.

Asked for because of one incident. On 2026-12-12, `e1e86004` made `fs.extension("a.pdf")` answer
`pdf` where it had answered `.pdf`. The change was right, and every caller in every repository still
type-checked, because a string is still a string. Three callers in two other programs broke, and
every one of them broke silently. In the same month a struct gaining a field broke the health-record
front end in six places, and the compiler named all six before anything ran. The difference is that
the field changed the *shape* of a value and the dot changed only its *meaning*.

The idea is to let a library put the meaning into the type, so that changing the meaning changes the
type. That only pays if wrapping a primitive is cheap enough that people actually do it. Today it is
not (§2), and this note asks what the cheap version should be.

## 1. The incident, replayed

| repo | site | what it did with the answer | what happened after `e1e86004` |
| --- | --- | --- | --- |
| curly | `storage.zm` `list_json_names` | `fs.extension(entry) == ".json"` | false for ever: **the environment listing came back empty** |
| curly | `storage.zm` `list_history` | `fs.extension(entry) == ".jsonl"` | false for ever: **the request history came back empty** |
| health-record | `document_form.zm` `suffix_of` | `val dotted = fs.extension(name)`, `if dotted == "" {..}`, then `substring(dotted, 1, len(dotted))` | cut a letter instead of the dot: `pdf` became `df`, **every attachment lost its media type** |

The replay puts the library on both sides of the change and keeps the callers exactly as they were.
Before the change, `extension` answers a `Suffix`, the dotted form. After it, it answers an
`Extension`, the bare form, and `Suffix` stays as a deprecated name. The callers are the three above,
written against `Suffix`:

```ziman ignore: needs the prototype
fn is_environment(entry: string) -> bool {
    return files.extension(entry) == ".json" as files.Suffix
}

fn suffix_of(name: string) -> string {
    val dotted = files.extension(name)
    if dotted == "" as files.Suffix {
        return ""
    }
    val text = dotted as string
    return substring(text, 1, len(text))
}
```

Before the change this prints `true` and `pdf`. After it, the prototype refuses both functions:

```
type error at 5:35 in callers.zm: cannot compare files.Extension and files.Suffix for equality
type error at 11:15 in callers.zm: cannot compare files.Extension and files.Suffix for equality
```

**All three callers are caught, and the reasons are not equally strong.** Both curly sites are caught
because a literal has to say what type it is (`".json" as files.Suffix`), and that name is the one
that changed. health-record's helper is caught **by its `dotted == ""` guard, not by the `substring`
that did the damage**: `dotted as string` unwraps any distinct string, so without the guard that
helper would have compiled and cut the letter. §4.2 comes back to this, because it is the one place
where the spelling of the unwrap decides whether the language catches the bug.

The same replay under the other designs:

| design | curly x2 | health-record | why |
| --- | --- | --- | --- |
| today (`string`) | silent | silent | nothing in the type says "dotted" |
| Go defined type: literals adopt the type, operators carry over | silent | silent | the callers would be written exactly as they are today: `== ".json"` compiles, so does `dotted == ""` |
| TypeScript brand | silent | silent | the branded type *is* a string, so the comparison and `substring` both accept it |
| Nim `distinct` with `==` and `substring` borrowed | silent | silent | the borrow brings back the operations the incident used |
| **this proposal**: explicit `as` both ways, no literal adoption, `==` only within one type | **caught** | **caught** (by the guard) | the literal names the type, and the type is what changed |

**One precondition is a library convention, not a language rule.** A distinct type gives a library
somewhere to put a meaning. It does not force the library to move that meaning somewhere else when it
changes. Had `e1e86004` kept one type called `Extension` and changed what it holds, nothing above
would have been caught. So the rule that pays is: *a change of meaning is a new type name*, with the
old one left `#[deprecated]` so that the error points the reader at the new one. That is the same
rule this repository already follows for functions (`list_dir` was split into `list_names` and
`list_paths` rather than changed), applied to types.

## 2. What Ziman offers today

**There is no type declaration of any kind.** `type` is an ordinary identifier, and the parser
answers `type Point = {` with a pointer to `struct` and `enum` (tasks.md F51, fixture
`diag_type_declaration`). There is no alias and no newtype.

**A one-field struct works, and it is not cheap.** Measured on `1afeb531`:

```ziman ignore: what wrapping costs today
#[derive(Json)]
struct Extension {
    value: string
}
```

- Construction is `Extension { value: "pdf" }` and reading it back is `.value`.
- `==` and `hash` carry over, because a struct compares and hashes field by field.
- `sort` does not: `type argument Extension does not satisfy bound 'Ord'` until you add
  `#[derive(Ord)]`.
- **It changes the wire.** An `Attachment` holding one encodes as `{"name":"scan","ext":{"value":"pdf"}}`,
  so adopting the wrapper in a type that is already serialised is a breaking change to the JSON. This
  is the strongest reason nobody wraps.
- At run time it is a real `StructObj`: one allocation per value, and `[Extension]` is a boxed array
  where `[string]` would hold the strings directly.

**And nobody does wrap.** These are all the one-field structs whose field is a scalar:

| where | count | what they are |
| --- | --- | --- |
| `lib/` | 14 | 9 native handles (`Socket`, `Listener`, `Process`, `Connection`, `Window`, `MutableString`, ...; an `int` index into a native table), 5 with a meaning (`ZoneOffset`, `Density`, `BitSet`, `BigBitSet`, `Redirect`) |
| health-record front end (157,631 lines) | 8 | all JSON request or response bodies (`RoleRequest { role: string }`) |
| health-record backend (62,235 lines) | 15 | 14 JSON bodies or config sections, plus `Landing` |
| curly (22,437 lines) | 1 | `Storage { root: string }` |

**Across 242,000 lines of application code there is not one newtype written for its meaning.** The
one-field structs that exist are there for the JSON shape, the opposite of what a newtype is for.

## 3. Prior art

| language | declaration | in, and out | what carries over | right | wrong, for code an agent writes |
| --- | --- | --- | --- | --- | --- |
| Haskell | `newtype Ext = Ext String` | `Ext s`; pattern match or a record accessor | nothing, until `deriving (Eq, Ord, Show)`; `deriving newtype Num` (an extension) to lift more | each capability is opted into by name, the declaration lists them, erased at run time | the useful forms need language extensions, which an agent may not turn on, or may turn on everywhere |
| Rust | `struct Ext(String);` | `Ext(s)`; `.0` | `#[derive(PartialEq, Eq, Hash, PartialOrd, Ord)]`; everything else needs an `impl` | the derive list is explicit; `#[repr(transparent)]` makes it free | `impl Deref for Ext` brings back every `&str` method and is a widely copied pattern, so the wrapper ends up wrapping nothing |
| Go | `type Celsius float64` | `Celsius(f)`; `float64(c)` | **all the operators of the underlying type**; methods do not; an untyped constant becomes a `Celsius` with no conversion | one line to declare; no ceremony | `Celsius * Celsius` is a `Celsius`; `time.Second * time.Second` compiles and means nothing; `c == 100` compiles whatever `c` means. The incident in §1 is invisible |
| Nim | `type Dollars = distinct float` | `Dollars(f)`; `float(d)` | **nothing**, including `==`, until a `{.borrow.}` proc per operation | the default is right; `distinctBase` names the underlying | a borrow per operator is boilerplate, so code grows `borrowAll` templates; a borrow declares its own result type, and the one the manual's examples teach is the distinct type, so a borrowed `substr` would claim its result is still an extension |
| Kotlin | `@JvmInline value class Ext(val value: String)` | `Ext(s)`; `.value` | `==` and `hashCode`; nothing else | familiar class syntax | boxed when used as a generic or a nullable, so "free" depends on the position |
| Swift | none; a struct, often `RawRepresentable` | `Ext(rawValue:)`; `.rawValue` | what you declare | | `typealias` looks like the answer and is only an alias |
| F# | `[<Measure>] type kg` | `5.0<kg>`; `float x` | arithmetic, **with dimensions**: `kg * m / s^2` | the only design here that does unit algebra, and it is erased | numbers only; a type-level algebra with inference is a large thing to add and to explain in an error |
| TypeScript | `type Ext = string & { __brand: "Ext" }` | `s as Ext` (unchecked); none needed out | **everything**: it is a string | costs nothing | only one direction is guarded: a branded value goes anywhere a string goes, so `ext === ".json"` compiles |

Two things follow for code written by an agent. **An agent reproduces the defaults it sees, not the
opt-ins.** Go's and TypeScript's are permissive, so the code compiles and the error is silent. Nim's
and Haskell's are strict, so the code fails to compile and the error message has to carry the
repair. A compile error is the failure that costs this project least, since every diagnostic here is
written to say what to write instead (principle 5). **And an opt-in list per type, such as borrow
pragmas or derive clauses, is a judgement made separately at every declaration.** An agent makes it
differently each time, and Ziman's principle 2 argues against a second way to say "this carries
over".

## 4. The proposal

### 4.1 Syntax

```ziman ignore: proposed syntax
type Extension = distinct string
pub type UserId = distinct int
#[deprecated("the dot is gone: fs.extension answers an Extension")]
pub type Suffix = distinct string
```

```
top_level_decl := [ "pub" | "internal" ] ( ... | distinct_decl )
distinct_decl  := "type" TYPE_IDENT "=" "distinct" type
```

- **`type` and `distinct` are both soft keywords**, recognised only as the opening of this one
  declaration. They have to be: `type` is a field or parameter name 549 times across `lib/` and the
  three dependent applications (`type: string` in JSON shapes), and `distinct` is a prelude function
  (`distinct(xs)`) called 11 times. The prototype recognises `type` followed by an identifier at the
  start of a top-level declaration, the way `internal` is recognised, and all three applications
  type-check unchanged.
- **`type X = T` without `distinct` is refused**, with a message saying that Ziman has no type alias.
  An alias is a second name for the same thing (principle 2), and a reader cannot tell it from a
  distinct type without going to the declaration.
- **F51 must survive.** `type Point = {` and `type Light = Red | Green` still need the message that
  points at `struct` and `enum`. The prototype replaced it with its own message and broke
  `diag_type_declaration`, which was the only fixture it disturbed (§6).
- The attributes a struct takes are allowed where they make sense: `#[deprecated]` is the important
  one (§1). `#[derive]` is not needed, because §4.3 gives a distinct type its comparisons without
  one, and §4.5 gives it its encodings through the underlying type.
- **The formatter needs nothing.** It is a text formatter. `pub type   Meters=distinct    float` comes
  out as `pub type Meters = distinct float` from the prototype with no formatter change.

### 4.2 Construction and unwrapping: `as`, in both directions

```ziman ignore: proposed
val e = "pdf" as Extension         // in
val text = e as string             // out
val s = (e as string) as Suffix    // across: two casts, said twice on purpose
```

**`as` is already the one cast in the language.** It names its target, it chains, and an agent
already knows it from Rust, Swift, Kotlin and TypeScript. The prototype needed no new expression
form, only a rule in `check_cast`. The rule is that `as` moves between a distinct type and exactly
its underlying type. `Meters as int` is refused even though `float as int` is legal, and a cast
between two distinct types is refused with the two-step spelling in the message.

**No literal becomes a distinct value by itself.** `val x: Extension = "pdf"` is an error. Go allows
it (untyped constants), and it is the exact form both curly callers used: `== ".json"`. Allowing it
would give up two of the three catches in §1.

**What `as` costs: the unwrap names the underlying type, not the distinct one.** `dotted as string`
reads the same whether `dotted` is a `Suffix` or an `Extension`, which is why health-record's
`substring` was caught only by the line above it. An unwrap that names the source type would catch
it directly. Ziman already does this for enums: `Shape.unwrap_Circle(s)` names the enum on every use,
deliberately. The candidates are `Suffix.value(dotted)` or `dotted as string from Suffix`, and both
cost a word at every unwrap. The recommendation is to start with `as`. The incident's third caller
was caught by `as`, and the better protection against that shape of bug is for the library to offer
the operation itself (`mime.of_extension(e: fs.Extension)`), so that the common path never unwraps.
This is open question 1.

### 4.3 What carries over

**The rule: a distinct type keeps what makes a value an identity, and none of what computes with
one.** Equality, hashing, ordering and printing carry over. Operators, `str` and the underlying
type's functions do not. Nothing is opted into per type, because one rule an agent learns once beats
a choice it makes again at every declaration.

| operation | carries over | measured on the prototype |
| --- | --- | --- |
| `==` `!=` | yes, and only between two values of the **same** distinct type | `e == "pdf" as Extension` is `true`; `e == "pdf"` and `Extension == Suffix` are refused |
| `hash`, a `Map` key, a `Set` member | yes | `MutableMap<UserId, string>`, `MutableSet<Extension>`, `hash(3 as UserId) == hash(3)` |
| `<` `>` `<=` `>=`, `compare`, `sort`, an `Ord` bound | yes, when the underlying type is ordered | `sort([3 as UserId, 1 as UserId])` is `[1, 3]`; `fn biggest<T: Ord>` accepts `[Meters]`; `Meters < Feet` is refused |
| `print`, `format("{}", x)` | yes; both are generic over `T`, so this needed no code | `format("ext={}", e)` is `ext=pdf` |
| `str(x)` | **no**; `str` is an overload set over the scalars, and a distinct type is not one of them | `'str' expects an int, float, bool, bigint, decimal, or byte, found Extension` |
| `+ - * / %`, unary `-` | **no** | `Meters + Meters` is refused (§4.4) |
| the underlying type's functions (`len`, `substring`, `starts_with`, `split`, ...) | **no**, which is Nim's default with no borrow pragma to change it | `argument 1 of 'substring' expects string, found Extension` |
| generic functions | yes, with `T` the distinct type | `first`, `last`, `reverse`, `sort_by`, `min_by`, `distinct`, `contains`, `get`, `get_or`, `Option`, `Channel` and `spawn` all work, and `get_or` answers a `UserId`, not an `int` |
| overloading | a distinct type is its own type in resolution | `describe(x: Meters)`, `describe(x: Feet)` and `describe(x: float)` form a valid set, and each call picks the right one |

**Why not Go's "everything the underlying type has".** What an agent gets wrong under it: it compares
a `Suffix` to a literal and the comparison compiles; it multiplies two `Meters` and gets `Meters`; it
passes a `UserId` to a function taking `int` that meant a row count, and the call compiles. Each of
those is a silent wrong answer, which is the kind of failure this whole proposal exists to remove.

**Why not Nim's borrow.** It is the right default with the wrong escape hatch. What an agent gets
wrong under it: it borrows too much, so the type stops protecting anything (Rust's `Deref` pattern
again). It borrows inconsistently, with a different set on every type. And it borrows functions whose
result is no longer the distinct type: a borrowed `substring` on an `Extension` would answer an
`Extension`, which is the health-record bug again with a type to vouch for it. Under this proposal an
agent gets a compile error and a message naming `as` (§4.6), and nothing to decide.

**The cost is `as` noise at boundaries.** Code that mostly computes on a value should keep the
primitive. A distinct type is for values that are mostly *passed, compared and looked up*: names,
ids, extensions and paths. §5 finds that this is where the candidates are.

### 4.4 Units

A distinct type gives a unit **the refusal to mix**. `Meters` cannot reach a `Feet` parameter. And a
storage change becomes a type change: health-record's `3927104c` moved glucose from mg/dL to mmol/L
across "a data migration plus both backends, every importer and exporter, and all three clients", by
grep. Had the stored value been a `MmolPerLitre`, the compiler would have listed every reader that
still expected the old number.

It gives **no unit algebra**. `Meters * Meters` is not `SquareMeters`, and `Meters / Seconds` is not
a speed. The recommendation is to **keep unit algebra out**, and to not carry over even `+`:

- Arithmetic is meaningful for some units and not others. `Celsius + Celsius` adds two absolute
  temperatures, which is meaningless, and `Meters * Meters` changes the dimension. A rule that admits
  `+` and `-` would be wrong for every point-like quantity (temperatures, instants, positions), and an
  agent cannot tell which kind a declaration meant.
- F#'s design is the right one if units matter, and it is a type-level algebra with inference.
  Nothing in §5's survey asks for it. The library's time quantities are already structs
  (`time.Duration`, `time.Instant`), and the other candidates are strings and ids.
- Unwrap, compute, rewrap (`((a as float) + (b as float)) as Meters`) is longer, and it says at the
  one place where it happens that the result is still in metres. That is the claim a reviewer has to
  check anyway.

### 4.5 Derives

**The prototype shows what happens today.** A distinct field inside a `#[derive(Json)]` struct fails
to compile with `module 'units' has no function 'name_to_json'`. The generator is handed
`meta.Type.Named` and asks for the named type's own converter, as it would for a struct. The fix is
one new case in the model and one rule in every generator:

- `meta.Type` gains `Distinct(DistinctType { name: string, underlying: Type })`, reified in C where
  `named_type` is.
- **Every generator encodes a distinct field as its underlying type**, adding `x.f as T` on the way
  out and `(...) as Name` on the way in. Eight generator files match on `Named(` at 26 sites, and the
  new case is added beside each one. Being an exhaustive `switch`, each missing case is a compile error
  in the generator, which is the point of making it a variant.

Per derive:

- **Json: transparent.** `{"ext":"pdf"}`, the same wire as a `string` field, so **adopting a distinct
  type is not a wire change**. That is the property the wrapper struct of §2 lacks. `closed:` is about
  keys and is unaffected.
- **Json schema (`33c46d1c`): the underlying schema, in place, saying nothing more.** A `$defs` entry
  per distinct type would make the schema longer without giving a validator anything to check. The
  wire cannot tell an `Extension` from a `string`, so the schema should not claim it can. A `title`
  naming the type might help a model that reads a tool's `input_schema`, and that is open question 4,
  not a default.
- **Row, Entity, Repository: the underlying column type.** Binding goes through `as` like encoding
  does, and a derived query's parameter (`find_by_patient_id(conn, id: PatientId)`) binds the
  underlying value.
- **Validate: field attributes apply to the underlying value.** `#[max_length(8)] ext: Extension`
  checks the string. Nothing new is written.
- **Xml: the underlying text.**
- **Routes: a path parameter parses as the underlying type and is then cast.** `{id}` into a `UserId`
  parses an `int`, and a parse failure is the same 400 the `int` gives today.
- **Ord** needs nothing, since a distinct field already orders (§4.3).

### 4.6 Errors

A misuse is a compile error and nothing else. So the whole agent story is in what the message says,
and the rule is this codebase's: say what is wrong, then ` -- ` and what to write instead, in quotes.
The prototype's messages are first drafts in that shape. These are the ones to ship:

```
cannot compare fs.Extension with string: 'fs.Extension' is a distinct type over string, and a
plain string is not one -- compare like with like: 'ext == "json" as fs.Extension', or
'ext as string' to compare as text
```

```
cannot compare fs.Extension with fs.Suffix: they are different types over string, which is
the point of declaring them. fs.Suffix is deprecated: the dot is gone, fs.extension answers an
Extension -- if the meaning really carries over, convert in two steps: '(x as string) as fs.Suffix'
```

(The second sentence is the type's own `#[deprecated]` text, which is how the incident's error tells
the reader *why* the types differ.)

```
argument 1 of 'substring' expects string, found fs.Extension -- a distinct type does not take its
underlying type's functions; unwrap it with 'ext as string', and wrap the result back with
'as fs.Extension' only if it is still an extension
```

```
'+' on Meters and Meters: a distinct type does not inherit arithmetic, since only some of it keeps
the unit -- compute on the float and say what the result is: '((a as float) + (b as float)) as Meters'
```

```
'str' takes a number, bool or byte, and UserId is a distinct type over int -- 'str(id as int)',
or 'format("{}", id)' which takes any type
```

The argument mismatch has to say something extra in one case. When a *plain* value reaches a distinct
parameter (`argument 1 of 'of_extension' expects fs.Extension, found string`), the message suggests
`as` but also asks where the string came from. A blind cast is the one repair that defeats the type,
and the likeliest source is another library function whose answer has a different meaning.

### 4.7 Generics: out

- **`type Names = distinct [string]`.** Out. Indexing, `len`, `for` and slicing would each be a borrow
  decision, and §4.3's rule has no answer for a container that is not also wrong for some caller.
- **`type Id<T> = distinct int`, a phantom parameter** (`Id<User>` against `Id<Order>`). Out. It is a
  real technique, but Ziman does not have type parameters that appear in no field, and one id type
  per entity costs one line each under this proposal.
- **A distinct type over a non-generic struct or enum.** This one should not be ruled out, because the
  biggest real candidate needs it. health-record's backend writes `_id: Uuid` 589 times across 17
  names, `patient_id` alone 468 times, and `Uuid` is a struct. The prototype was widened to allow it,
  and it worked unchanged: `type PatientId = distinct uuid.Uuid` refuses
  `argument 1 of 'load' expects PatientId, found UserId`, keeps `==`, hashes, and runs clean under
  `--gc-stress`. The 2026-12-14 language-design review asked for exactly this shape for
  `datasource.release(conn, taken)`: "a distinct `Borrowed` wrapper, free at runtime". There the
  underlying type is an enum. The exception is a `#[thread_bound]` handle, whose distinct type must
  stay thread-bound and must not compare. The prototype inherits that through the field loop, but it
  was not tested.

## 5. The standard library

### 5.1 What is a candidate

Measured over `lib/**/*.zm`, 2,417 `pub fn`, of which 1,162 take or return a `string`:

| kind | `pub fn` | where | verdict |
| --- | --- | --- | --- |
| a filesystem path as `string` | about 53 | `fs` 33; then `csv`, `migrate`, `chooser`, `os`, `net` (unix sockets), `sqlite`, `sql`, `mime`, `ndjson`, `zone` | the big one, and the costliest (§5.2) |
| a name versus a path | `list_names`, `list_paths`, `file_name`, `parent_dir`, `path_join` | `fs` | the `list_dir` trap: a bare name read as a path silently reads the wrong directory |
| an extension | `fs.extension`, `mime.of_extension` | `fs`, `mime` | the incident; the smallest ripple of all |
| ids | `uuid.Uuid` is already a struct | | the applications' ids, not the library's (§4.7) |
| a time in seconds or ms as `int` | 28 | `time` 8, `otp` 5, `net` 3, ... | mostly covered by `time.Duration` already; leave |
| a byte count or size as `int` | 17 | `icons` 6, `compress` 5, ... | nobody has confused one; leave |
| a URL, host or origin as `string` | 29 | `net` 10, `client` 6, ... | `client.Url` exists as a struct; revisit with evidence |
| native handles (`Socket`, `Process`, ...) | 9 structs | | **must stay structs**: they are identities, not values, and `#[thread_bound]` exists to stop them comparing |

### 5.2 The ripple, in the three dependent repositories

Every `fs.` call in each:

| | health-record front end | health-record backend | curly |
| --- | --- | --- | --- |
| `fs.` calls | 80 | 116 | 159 |
| of them `fs.extension` | 1 | 0 | 3 |
| of them `list_names`/`list_paths` | 1 | 3 | 6 |
| with a string literal as the path | 6 | 1 | 4 |

### 5.3 The order, by what pays first

1. **`fs.Extension`, with `mime.of_extension` taking one.** Five call sites in total: `lib/ui/chooser.zm`,
   health-record's `picking.zm` (`mime_of(fs.extension(name))`) and curly's three. Two of curly's
   are the literal comparisons from §1, which become `== "json" as fs.Extension`. The third is
   `!= ""`, which asks for `fs.has_extension(path) -> bool` rather than a comparison with an empty
   extension. This is the incident's own type, it is small enough to do by hand, and it tests the
   whole path: declaration, `as`, the messages, `--api` and the docs.
2. **`fs.Name` against a path in the listing functions.** `list_names -> [fs.Name]`, with
   `path_join(dir, name: fs.Name)` as an overload. That is ten listing call sites plus whatever they
   feed, and it removes the `list_dir` failure mode by type rather than by naming discipline.
3. **A `Path` everywhere, not yet.** About 53 library functions and 355 call sites in these three
   repositories alone, plus every path built by `concat` or `format`, all needing `as` at every
   boundary. Decide after (2) has shown whether `Name` alone catches what goes wrong.
4. **The applications' own ids**, once §4.7's distinct over a struct is in: `PatientId`, `UserId`. It
   costs the applications something and the library nothing, and it is the one that would catch the
   most mistakes, if they happen. Nothing in health-record's 1,144 commits records an id swapped for
   another. That is an argument to measure first, not to skip it.

## 6. The prototype: what was hard

**The representation was easy, because it rode on `struct`.** A distinct declaration is parsed into a
`StructDecl` with an `is_distinct` flag and one field, `value: T`. Everything that keys on a struct's
name therefore worked with no change: the loader's qualification of names, named imports, `pub`,
cross-module use (`units.Meters`), generic instantiation (`Option<units.Meters>`, `Channel<Meters>`)
and overload resolution, including the declaration-site check that a set can be told apart.
`type_equals` is nominal on the name, so refusing a mix was free. The alternative, a new
`TY_DISTINCT` kind, would have touched every `switch` over `TypeKind` (19 of them list `TY_SET`, a fair
count of the exhaustive ones) and the loader's
struct-to-enum retyping, which exists because the parser cannot tell type names apart. So the
recommendation is the flag.

**The checker was small.** It needed `check_cast` (in, out, refuse a cross), `==` (a message for a
plain value against a distinct one), `<` and the ordering predicate (look through to the underlying
type), and refusals for a struct literal, a field access and `with` on a distinct value. That is 71
lines. Equality and hashing needed nothing, because a struct already compares and hashes through its
fields.

**The one hard part was erasure, and it crashed.** A distinct value is the underlying value at run
time: `"pdf" as Extension` returns the string untouched, and `[UserId]` stays a packed `int` array.
`value_equals`, `value_compare`, `hash` and the GC all look at the runtime value's own type, so they
are right for free. **But a generic native's result is stamped with the call's static type**
(`result.type = &e->resolved_type`, two sites in `interpreter.c`). With `V = UserId`,
`get_or(m, "a", 0 as UserId)` came back as an `int` labelled `UserId`, a struct, and the next `==` on
it read it as a struct and **segfaulted**. `get(mutable(5 as UserId))` did the same. The prototype
skips the stamp for a distinct type, after which every probe passes, under `--gc-stress` as well. A
real implementation should erase in the checker: record the erased type for the stamp, so that run
time never asks whether a type is distinct. The general lesson is that **"erased" is true only where
run time trusts the value and not the static type**, and those two stamping sites are where it
trusts the static type.

**What it disturbed.** The full suite with the prototype: **1,659 passed, 1 failed** (of 1,661, one
skipped). The failure was `diag_type_declaration`, the F51 message of §4.1, which the parser has to
keep. Everything else `make -k check-fast` runs passed: the unit tests, the LSP suite, the docs
checks and the TLS/PDF/JSON-schema gates. **The three dependent applications type-check unchanged**
(`--check` on the health-record backend and front end and on curly).

**What it showed is still missing.** `--api` prints the declaration as `struct Meters { value: float }`
(`main.c`), the LSP's hover does the same (`lsp.c`), and field completion would offer `.value`.
Derives fail as §4.5 describes. `str(x)` is refused (§4.3), and that is the right answer.

## 7. Cost

| component | change | estimate |
| --- | --- | --- |
| parser | the declaration, both soft keywords, keeping F51 for `type X = {` and `|`, `#[deprecated]` on it | 0.5 day (prototype: 38 lines) |
| AST | one flag on `StructDecl` | none |
| type checker | as in §6, plus the five messages of §4.6 and the argument-mismatch hint | 1.5 days (prototype: 71 lines) |
| interpreter | `as` is a no-op; erase the two native-result stamps, done in the checker | 0.5 day (prototype: 15 lines) |
| GC, `value_copy`, channels | none: the values are the underlying values | measured |
| formatter | none: it is a text formatter | measured |
| `--api`, `--api --json` | print `type X = distinct T` | 1-2 hours |
| LSP | hover, field completion (offer nothing), document symbols | 0.5 day |
| VS Code grammar | the declaration pattern in `tools/gen_vscode_grammar.py`, plus a `grammar-check` fixture | 2-3 hours |
| derives | `meta.Type.Distinct` and its reification in C; 8 generators, 26 `Named(` sites; tests per generator; the schema case | 2-3 days |
| docs | `docs/syntax/` (functions-and-types, the EBNF in lexical-and-grammar, semantic-rules), the CHEATSHEET, a journal entry, the corelib reference when the library adopts one | 1 day |
| tests | one fixture per refusal, carry-over, cross-module, erasure (`get_or`, `Mutable.get`) under `--gc-stress`, the incident replay | 1 day |
| **the language feature without derives** | | **about 4 days** |
| **with derives** | | **about 7 days** |
| stage 1 of §5.3 (`fs.Extension`) | the library change plus five call sites in three repositories | 0.5 day |

## 8. Open questions

1. **Should the unwrap name the source type?** `as string` does not, and §1 shows the one caller it
   would have missed but for a neighbouring line. `Suffix.value(x)` would, following the enum
   precedent, at a cost of a word at every unwrap. The decision should come from counting unwraps
   once stage 1 of §5.3 exists.
2. **Distinct over a struct or an enum: in the first version or the second?** The prototype says it
   costs nothing extra, and §5.3's stage 4 is the largest catch available. Holding it back keeps the
   first version easy to explain ("over a scalar").
3. **`str` and `format`.** `format("{}", id)` works and `str(id)` does not, which an agent will meet
   as an inconsistency. Either accept it and let the message carry the repair (the recommendation),
   or teach `str` a distinct type. That would be the first borrow, and §4.3 argues against taking it.
4. **A `title` in the JSON schema** for a distinct field, so that a model reading a tool's
   `input_schema` sees `Extension` rather than a bare string. Cheap, and changes no validation.
5. **Is a literal in a `switch`-like comparison chain too noisy?** `ext == "pdf" as Extension || ext ==
   "png" as Extension` is long. The incident argues against adoption, and a module-level `val pdf =
   "pdf" as Extension` is the idiomatic answer. Watch what agents actually write.

## 9. Recommendation

**Build a smaller thing first, in this order.**

1. The declaration `type X = distinct T` over a scalar, with explicit `as` both ways, no literal
   adoption, and `==`, `hash`, ordering and printing carried over. Nothing else carries over, and
   there is no borrowing. It comes with the five messages, `--api`, the LSP and the grammar, and with
   no derive support: a distinct field in a derived type stays a compile error, with a message saying
   so. That is about four days.
2. `fs.Extension` as its first user, which replays the incident for real and costs five call sites.
3. Derive support, which makes adoption free on the wire, then distinct over a non-generic struct or
   enum for the applications' ids.
4. Then `fs.Name`, and only after that a decision about `Path`.

Keep unit algebra, generic and phantom distinct types, and every form of borrowing out. The
prototype says the language can afford the feature: the representation rides on `struct`, the
checker change is small, and the one real hazard (the static-type stamp on a native's result) is
two lines once it is known. The evidence for building it is one incident in which a type would have
caught three silent bugs, and two codebases in which nobody writes a wrapper because today's costs
too much.
