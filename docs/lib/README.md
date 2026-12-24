# Bundled library manual

One page per module. Every page is generated from the module's own source -- its header
comment is the introduction and each `pub` item's comment is its entry -- so it is kept
true by `make corelib-reference`. For the language itself see [syntax/README.md](../syntax/README.md); for
a bare signature list see [CORELIB.md](../CORELIB.md), and for which module uses which see
[dependencies.md](dependencies.md).

Any program can `use` these with no local file. Names are flat: a module is called by its file
name (`use db`, `use pg`), whatever folder it lives in. A file of your own with the same name
wins over the bundled one.

Everything that can fail returns a `Result`, and an absent value is an `Option`; nothing here
throws. See [syntax/README.md](../syntax/README.md) for `?`, `Result` and `Option`.

## Data and formats

| Module | What it is |
|---|---|
| [`json`](json.md) | JSON as a `Json` tree: a native parser and serializer, and Ziman helpers for reading and building trees. |
| [`codec`](codec.md) | A value as bytes, in a named media type, and back. |
| [`paging`](paging.md) | One page of a long list: the request that asks for a page, the page that comes back, and the either/or a list endpoint answers -- all of it, or the page that was asked for. |
| [`expr`](expr.md) | An expression language over `Json`, for rules and text that are *data* rather than source. |
| [`ndjson`](ndjson.md) | Newline-delimited JSON: one JSON value per line, written on top of `json`. |
| [`csv`](csv.md) | CSV (RFC 4180) as `Json`: a table is a `Json` array of objects, one per data row and keyed by the header row, so any `#[derive(Json)]` type decodes from a row with its own `_from_json` and encodes back. |
| [`toml`](toml.md) | TOML 1.0 on top of `json`: a document is a `Json` object, so any `#[derive(Json)]` type decodes from it with its own `_from_json`. |
| [`yaml`](yaml.md) | A strict YAML 1.2 subset on top of `json`. |
| [`xml`](xml.md) | XML 1.0 as a document tree: a reader, a writer, and a small path finder. |
| [`ini`](ini.md) | The freedesktop desktop-entry format. |
| [`markdown`](markdown.md) | Markdown as a document tree: a reader over a declared subset, a writer, and the escaping that makes generated documents safe. |
| [`properties`](properties.md) | Spring-Boot-style configuration. |
| [`number`](number.md) | Numbers as text and as bytes: formatting and parsing with separators, hex, shortest-text floats, and the fixed-width big-endian integers binary protocols use. |
| [`math`](math.md) | Floating-point math beyond the four basic operators, the rounding functions. |
| [`bits`](bits.md) | Bitwise and/or/xor/not/shift on `byte`, `int` and `bigint`, and the two scalar-backed sets they back, `BitSet`. |
| [`encoding`](encoding.md) | Base 2, 8, 16, 32 and 64 over `[byte]`, one door per base, each an `_encode` answering text and a `_decode` answering `Result<[byte], string>`. |
| [`uuid`](uuid.md) | UUIDs: random version 4, time-ordered version 7, and the canonical text form. |
| [`regex`](regex.md) | Regular expressions: a native engine that runs in time linear in the text (no backreferences), with patterns compiled once and cached. |
| [`compress`](compress.md) | Gzip and zlib (deflate) compression, on zlib, and reading a ZIP archive. |
| [`crypto`](crypto.md) | Hashes, message authentication, key derivation, password hashing, one authenticated cipher and base64, on OpenSSL's libcrypto. |
| [`jwt`](jwt.md) | JSON Web Tokens (RFC 7519), in two families: **a shared secret** (HS256, HS384, HS512) and **a P-256 key pair** (ES256, added 2026-10-29). |
| [`otp`](otp.md) | Time-based one-time passwords (RFC 6238, over RFC 4226's HOTP) of the kind authenticator apps show: six digits that change every 30 seconds, from a secret shared once, by QR code or by typing it. |
| [`charset`](charset.md) | Text and bytes, across the character encodings a program meets at a boundary. |
| [`mime`](mime.md) | Media types (MIME types, RFC 6838): `application/json`, `text/html; charset=utf-8`. |

## Time

| Module | What it is |
|---|---|
| [`time`](time.md) | Dates, times, durations and instants, modeled on java.time and written in ordinary Ziman. |
| [`zone`](zone.md) | The IANA time zone database, read from the operating system's compiled zone files. |
| [`schedule`](schedule.md) | Periodic background work inside a long-running process. |

## System

| Module | What it is |
|---|---|
| [`io`](io.md) | Byte streams: a pull source of `[byte]` chunks, one error for every layer over it, and the layers themselves. |
| [`fs`](fs.md) | The filesystem: files, directories and paths. |
| [`os`](os.md) | The process and its environment. |
| [`process`](process.md) | Starting another program, waiting for it, signalling it. |
| [`thread`](thread.md) | What a thread can ask about itself, and values that are different on every thread. |
| [`log`](log.md) | Levelled logging to stderr or to a file. |
| [`metrics`](metrics.md) | Counters, gauges and histograms that the threads of a server share, and a render of them in the Prometheus text format for something to scrape. |
| [`random`](random.md) | Randomness from the operating system. |
| [`clock`](clock.md) | The system clock and sleeping, the two things Ziman cannot do in pure code. |
| [`locale`](locale.md) | A `Locale`, and the process-wide default that locale-aware functions use when given none. |

## Networking

| Module | What it is |
|---|---|
| [`net`](net.md) | Blocking TCP: connect, listen/accept, read, write, close. |
| [`url`](url.md) | The percent-encoding both `http` and `db` need, in one place. |

## HTTP

| Module | What it is |
|---|---|
| [`http`](http.md) | What an HTTP server and an HTTP client have in common. |
| [`server`](server.md) | An HTTP/1.1 *server* toolkit, written in Ziman on top of `net`. |
| [`client`](client.md) | An HTTP/1.1 *client*, written in Ziman on top of `net`, so a Ziman program can call another service. |

## REST

| Module | What it is |
|---|---|
| [`rest`](rest.md) | A REST toolkit over `http` and `server`. |

## Databases

| Module | What it is |
|---|---|
| [`db`](db.md) | What every database module shares. |
| [`datasource`](datasource.md) | The module a program calls to use a database, the shape of JDBC. |
| [`migrate`](migrate.md) | Versioned schema migrations: a directory of plain `.sql` files, applied in order, once each. |
| [`sqlite`](sqlite.md) | The SQLite driver behind `datasource`. |
| [`pg`](pg.md) | A PostgreSQL client, the second backend behind the `datasource` module, which reaches it through the `db.Driver` that `driver()` below answers. |
| [`mysql`](mysql.md) | A MySQL / MariaDB client, the third engine behind the `datasource` module, which reaches it through the `db.Driver` that `driver()` below answers. |
| [`memdb`](memdb.md) | A small SQL engine in pure Ziman, holding its tables in memory, for tests. |
| [`sql`](sql.md) | SQL as a value: a statement tree, a parser that reads one, and a formatter that writes it back. |
| [`eql`](eql.md) | An **entity query language**: JPQL's shape, over a Ziman struct instead of a Java class. |

## Jobs

| Module | What it is |
|---|---|
| [`batch`](batch.md) | A job repository: a record of what ran, how it went and where it got to, so work that outlives the request that started it can be polled, resumed and told apart from work that died. |

## Testing

| Module | What it is |
|---|---|
| [`test`](test.md) | Assertions for #[test] functions. |

## Validation

| Module | What it is |
|---|---|
| [`validate`](validate.md) | The rules `#[derive(Validate)]` generates calls to, and the messages they answer. |
| [`derive_validate`](derive_validate.md) | `#[derive(Validate)]`, written in Ziman. |

## Deriving

| Module | What it is |
|---|---|
| [`meta`](meta.md) | A declaration, as a generator sees it. |
| [`template`](template.md) | Templates for generated code: the shape of the output, visible in the source. |
| [`derive_ord`](derive_ord.md) | `#[derive(Ord)]`, written in Ziman. |
| [`derive_properties`](derive_properties.md) | `#[derive(Properties)]`, written in Ziman. |
| [`derive_json`](derive_json.md) | `#[derive(Json)]`, written in Ziman. |
| [`derive_xml`](derive_xml.md) | `#[derive(Xml)]`, written in Ziman. |
| [`derive_reflect`](derive_reflect.md) | `#[derive(Reflect)]`: prints the declaration a generator was handed, and generates nothing. |

## Deriving for SQL

| Module | What it is |
|---|---|
| [`derive_row`](derive_row.md) | `#[derive(Row)]`, written in Ziman. |
| [`derive_entity`](derive_entity.md) | `#[derive(Entity)]`, written in Ziman. |
| [`derive_repository`](derive_repository.md) | `#![derive(Repository(Entity))]`, written in Ziman. |

## Deriving for HTTP

| Module | What it is |
|---|---|
| [`derive_routes`](derive_routes.md) | `#![derive(Routes)]` on a module, and `#[route(..)]` on the functions it routes to. |

## Graphics

| Module | What it is |
|---|---|
| [`geom`](geom.md) | Points, rectangles and affine transforms. |
| [`shape`](shape.md) | Paths, and the five segment types everything drawable reduces to. |
| [`svg`](svg.md) | An SVG file as shapes: one `d` attribute, or a whole document. |
| [`paint`](paint.md) | What fills a region, and how a line is drawn. |
| [`scene`](scene.md) | The display list: drawing operations as values, and a scene as a tree of them. |
| [`chart`](chart.md) | A line, bar or dot chart, drawn into a scene. |
| [`qr`](qr.md) | QR codes (ISO/IEC 18004, model 2): text or bytes in, a square of dark and light modules out, and that square drawn at any size. |
| [`pdfobj`](pdfobj.md) | PDF's object layer: objects, dictionaries, streams, the cross-reference table. |
| [`pdf`](pdf.md) | A `scene.Scene` rendered to a PDF document. |
| [`truetype`](truetype.md) | Reading the TrueType tables the rest of `lib/graphics` needs, and nothing else. |
| [`font`](font.md) | The font model: which faces a document may use, and what they measure. |
| [`image`](image.md) | A pixel buffer, PNG in and out, JPEG in. |
| [`stroker`](stroker.md) | The outline of a stroked path, as a path. |
| [`raster`](raster.md) | The second backend: a `Scene` to an `Image`. |
| [`layout`](layout.md) | Flows, wrapping, tables and pagination. |

## User interface

| Module | What it is |
|---|---|
| [`widget`](widget.md) | A widget tree: what a window is made of, laid out, and turned into a `Scene`. |
| [`focus`](focus.md) | Which control has the keyboard, what a click lands on, and where Tab goes next. |
| [`edit`](edit.md) | A text field's state and every edit you can make to it. |
| [`a11y`](a11y.md) | The accessibility tree: what a screen reader is told about a window drawn from `lib/ui/widget`. |
| [`controls`](controls.md) | The widget set: what an input does to a control, and what a control looks like. |
| [`navigate`](navigate.md) | Where an application is, and what changing that owes the user. |
| [`icons`](icons.md) | The desktop's own icons, by name. |
| [`chooser`](chooser.md) | A file chooser: a directory, what is in it, and the one path the user settles on. |
| [`theme`](theme.md) | The looks the control set ships with, and the register of them. |

## User interface: desktop

| Module | What it is |
|---|---|
| [`window`](window.md) | A window, the pixels in it, and what the user did. |
| [`desktop`](desktop.md) | The desktop backend's adapter, both ways. |
| [`chrome`](chrome.md) | The window's own title bar: a bar the application draws, in a window the window manager has been asked not to frame. |
| [`atspi`](atspi.md) | Publishing an accessibility tree so a screen reader can read it. |
| [`ibus`](ibus.md) | Composing text through an ibus input method, so that Japanese, Chinese and Korean reach `edit`'s pre-edit model. |

## User interface: terminal

| Module | What it is |
|---|---|
| [`terminal`](terminal.md) | Raw mode, one key at a time, and putting back what we changed. |

## Always available

| Module | What it is |
|---|---|
| [`prelude`](prelude.md) | The functions and types every Ziman program has without a `use`, split across this directory by the type each name is about. |
