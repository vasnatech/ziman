# `fs`

The filesystem: files, directories and paths.

Every function that can fail returns a `Result` carrying an `FsError`, so a missing directory, a
permission problem or a full disk is something a program handles, not a crash -- and the cases worth
branching on are variants rather than substrings of the OS's message, which is what they used to be.
`fs_error_message(e)` is the message to show a human, and keeps the OS's own wording inside it. An action with no value
to report returns `Ok(unit)` (or `Ok(bytes)` for the ones that write), the same shape `net`
uses. The path predicates (`exists`, `is_dir`, `is_file`) return a plain bool: false covers
"does not exist" and "cannot be checked" alike.

Text is UTF-8 in a `string`, which cannot hold a NUL byte; anything else -- images, archives,
files that might contain NUL -- is read and written as `[byte]`.

`use fs` -- or `use fs.Name` to bring one item in bare.

## Example

```
use fs

// Every call that can fail returns a Result carrying the operating system's message. The work lives
// in a function that propagates with `try`, so `main` reports a failure once instead of each call
// asserting it cannot happen.
fn demo(dir: string) -> Result<unit, fs.FsError> {
    try fs.make_dirs(fs.path_join(dir, "notes"))
    val path = fs.path_join(dir, "notes", "todo.txt")

    try fs.write_text(path, "buy milk\n")
    try fs.append_text(path, "call Ada\n")
    print(trim(try fs.read_text(path)))
    print(fs.file_name(path))
    print(fs.extension(path))
    print(try fs.list_names(fs.parent_dir(path)))

    // Read a big file one line at a time instead of all at once. A line is itself a Result -- the
    // file can fail halfway through -- so `if Ok(..) =` tests it and names the text in one step.
    var count = 0
    for line in try fs.lines(path) {
        if Ok(text) = line && contains(text, "milk") {
            count = count + 1
        }
    }
    print(count)

    // Walk a directory tree, and read a file in blocks. Both iterators yield Results for the same
    // reason, and their error is a plain string rather than this function's FsError.
    for file in try fs.walk(dir) {
        if Ok(name) = file {
            print(name)
        }
    }
    var bytes = 0
    for chunk in try fs.chunks(path, 4) {
        if Ok(block) = chunk {
            bytes = bytes + len(block)
        }
    }
    print(bytes)

    print(is_ok(fs.read_text(fs.path_join(dir, "missing.txt"))))

    try fs.remove(path)
    try fs.remove(fs.parent_dir(path))
    try fs.remove(dir)
    print(fs.exists(dir))
    return unit
}

fn main() {
    if Err(e) = demo("/tmp/ziman_manual_fs_example") {
        printf("fs example failed: {}\n", fs.fs_error_message(e))
    }
}
```

Output:

```
buy milk
call Ada
todo.txt
txt
[todo.txt]
1
/tmp/ziman_manual_fs_example/notes/todo.txt
18
false
false
```

## Errors

### `FsError`

```
pub enum FsError {
    NotFound(string)
    Denied(string)
    IsDirectory(string)
    NotDirectory(string)
    Exists(string)
    Other(string)
}
```

What went wrong, in the shape `net` uses for `NetError`. The three a program actually branches on --
"it is not there", "I am not allowed", "that is a directory" -- were reachable only by matching
substrings of `strerror`, which is neither stable across platforms nor meant to be parsed. `Exists`
covers the create-a-thing-that-is-already-there case; anything else is `Other`, carrying the OS's
message unchanged.

### `fs_error_message`

```
pub fn fs_error_message(e: FsError) -> string
```

The message to show a human. Every variant already carries the OS's own wording, so this adds nothing
but passes it through uniformly -- the counterpart of `net_error_message`.

## Text files

### `read_text`

```
pub fn read_text(path: string) -> Result<string, FsError>
```

### `read_text_in`

```
pub fn read_text_in(path: string, set: charset.Charset) -> Result<string, FsError>
```

The whole file as a string, read in a named character set.

**`read_text` is this function with UTF-8 wired in, and it refuses anything else** -- which it
did not until 2026-11-14: a file whose bytes are not UTF-8 came back as `Ok` with a string that
`chars` raises on, far from the call that read it. Refusing is right, and refusing with no
alternative would have been a capability removed, so here is the alternative.

**The files this is for are real and common**: a Java `.properties` file is ISO-8859-1 by
specification, a spreadsheet writes UTF-16 with a byte order mark, and a system log is often
whatever the machine's locale was. `charset.sniff` reads a mark if there is one, and
`charset.charset_named` turns an HTTP `charset=` parameter or an XML declaration into a set.

A leading mark **is dropped**, because a whole file is where a mark can only be a mark --
`charset.decode`'s own rule, and the opposite of what a chunk of a stream may assume.

### `lines_in`

```
pub fn lines_in(
    path: string,
    set: charset.Charset
) -> Result<Iter<Result<string, io.IoError>>, FsError>
```

The lines of a file read in a named character set, which is `lines` with the set wired in --
`io.lines_in` over `chunks`, so a file of any size still uses memory for one line and a
character split across two reads is held back until the rest of it arrives.

### `lines`

```
pub fn lines(path: string) -> Result<Iter<Result<string, io.IoError>>, FsError>
```

### `chunks`

```
pub fn chunks(path: string, size: int) -> Result<Iter<Result<[byte], io.IoError>>, FsError>
```

### `io_error`

```
pub fn io_error(e: FsError) -> io.IoError
```

This module's own error as `io`'s, for a caller that wants one type across a whole pipeline --
`try map_err(fs.chunks(path, 4096), fs.io_error)` and everything downstream speaks `IoError`.

**The converter lives here rather than in `io`**, which is the one thing the design document got
backwards: `io` offering `of_fs` would mean importing `fs` for the type while `fs` imports `io`
for the chunk's error, and a cycle. The module that owns an error owns its conversion, so the
dependency points one way and `io` stays at layer 0.

### `walk`

```
pub fn walk(dir: string) -> Result<Iter<Result<string, string>>, FsError>
```

### `write_text`

```
pub fn write_text(path: string, text: string) -> Result<int, FsError>
```

### `append_text`

```
pub fn append_text(path: string, text: string) -> Result<int, FsError>
```

### `write_text_atomic`

```
pub fn write_text_atomic(path: string, text: string) -> Result<int, FsError>
```

### `write_text_private`

```
pub fn write_text_private(path: string, text: string) -> Result<int, FsError>
```

## Binary files

### `read_bytes`

```
pub fn read_bytes(path: string) -> Result<[byte], FsError>
```

### `write_bytes`

```
pub fn write_bytes(path: string, data: [byte]) -> Result<int, FsError>
```

### `append_bytes`

```
pub fn append_bytes(path: string, data: [byte]) -> Result<int, FsError>
```

## Inspecting

### `exists`

```
pub native fn exists(path: string) -> bool
```

True if something (a file, directory, ...) exists at `path`.

### `is_dir`

```
pub native fn is_dir(path: string) -> bool
```

True if `path` is a directory.

### `is_file`

```
pub native fn is_file(path: string) -> bool
```

True if `path` is a regular file.

## Symbolic links

### `is_symlink`

```
pub native fn is_symlink(path: string) -> bool
```

True if `path` is itself a symbolic link, whether or not its target exists.

### `read_link`

```
pub fn read_link(path: string) -> Result<string, FsError>
```

**The target a symbolic link holds, exactly as it was written** -- `../usr/share/zoneinfo/UTC`
stays relative, and nothing is checked to exist. An Err for a path that is not a link
(`FsError.Other`, carrying the OS's "Invalid argument") or is not there (`NotFound`).

Resolving it is a separate question with its own answer: a relative target is relative to the
link's *directory*, not to the working directory, so `path_join(parent_dir(link), target)` is
the file it names -- or ask `real_path`, which follows every link on the way.

### `make_symlink`

```
pub fn make_symlink(target: string, link: string) -> Result<unit, FsError>
```

A new symbolic link at `link` holding `target`. The target is stored as given and need not
exist; a relative one is read from the link's own directory when the link is followed. An Err
(`Exists`) when something is already at `link`.

**The argument order is `ln -s`'s, POSIX `symlink`'s and Rust's**: what it points at, then where
the link goes.

### `real_path`

```
pub fn real_path(path: string) -> Result<string, FsError>
```

`path` made absolute, with every `.`, `..` and symbolic link along it resolved -- POSIX
`realpath`, Python's `os.path.realpath`, Rust's `canonicalize`. The path must exist: a dangling
link, or a missing component, is an Err.

### `size`

```
pub fn size(path: string) -> Result<int, FsError>
```

### `modified_seconds`

```
pub fn modified_seconds(path: string) -> Result<int, FsError>
```

### `list_names`

```
pub fn list_names(path: string) -> Result<[string], FsError>
```

**The bare names in `path`**, sorted, without "." or "..": `["a.json", "sub"]`. Files and
directories alike -- ask `is_dir` which is which. For something you can open, see `list_paths`.

### `list_paths`

```
pub fn list_paths(path: string) -> Result<[string], FsError>
```

**The full paths in `path`**, sorted: `["/tmp/x/a.json", "/tmp/x/sub"]`. The same entries as
`list_names`, each joined to the directory it came from, which is what a caller that intends to
open, read or stat them needs.

**Two functions rather than one, because one was read two ways.** The old `list_dir` answered
bare names, and every caller in this repository wanted that and joined them itself with
`path_join` -- while a caller outside it read the name as a path, passed it to `read_text`, and
silently read relative to the working directory instead. Nothing raised; the listing just
appeared empty while saving worked. Neither of these names can be read the other way.

### `list_dir`

```
pub fn list_dir(path: string) -> Result<[string], FsError>
```

Bare names, as `list_names` answers them.

### `resolve`

```
pub fn resolve(name: string) -> Option<string>
```

`name` (a file or a directory), found by searching `ZIMAN_RESOURCE_PATH` -- a colon-separated list of
directories, checked in order, the first one that has `name` winning -- the same idea as `PATH`, or a
Java classpath. With `ZIMAN_RESOURCE_PATH` unset, `name` is returned exactly as given, unchecked, so a
program that never sets it behaves exactly as if this function did not exist: whatever it does next
with the path (`read_text`, `exists`, `list_dir`, ...) fails or succeeds precisely as it always did.
With it set and no listed directory having `name`, `None`. `properties.load` and `migrate.run` both
resolve their own file/directory argument through this, so `application.properties` and a migrations
directory follow the same convention as anything else that calls this directly.

## Changing

### `remove`

```
pub fn remove(path: string) -> Result<unit, FsError>
```

### `remove_all`

```
pub fn remove_all(path: string) -> Result<unit, FsError>
```

### `make_dir`

```
pub fn make_dir(path: string) -> Result<unit, FsError>
```

### `make_dirs`

```
pub fn make_dirs(path: string) -> Result<unit, FsError>
```

### `rename`

```
pub fn rename(from: string, to: string) -> Result<unit, FsError>
```

### `copy_file`

```
pub fn copy_file(from: string, to: string) -> Result<int, FsError>
```

### `temp_dir`

```
pub fn temp_dir() -> string
```

**The directory for temporary files**: `$TMPDIR` without its trailing slash, or `/tmp`.

Hardcoding `/tmp` was what `process.zm` did, and it is wrong twice over -- a system may put the
writable temporary directory elsewhere and say so through `TMPDIR`, and a sandbox may make
`/tmp` unwritable. Reading the variable costs nothing and is what every other runtime does.

This answers a directory, not a unique path inside one: combine it with something of your own
(`os.pid()` is the usual ingredient) via `path_join`.

## Paths

### `path_join`

```
pub fn path_join(pieces: variadic string) -> string
```

Joins path pieces with single slashes: `path_join("a/", "/b", "c.txt")` is "a/b/c.txt". A
piece that starts with "/" after the first one is treated as relative, not as a new root.

### `file_name`

```
pub fn file_name(path: string) -> string
```

The last segment of a path: `file_name("a/b/c.txt")` is "c.txt". A trailing slash is ignored.

### `parent_dir`

```
pub fn parent_dir(path: string) -> string
```

Everything before the last segment: `parent_dir("a/b/c.txt")` is "a/b"; "." for a bare name,
"/" for a top-level absolute path.

### `extension`

```
pub fn extension(path: string) -> string
```

The extension of the last segment WITHOUT the dot, or "" if it has none:
`extension("a/b.tar.gz")` is `gz`; `extension(".bashrc")` and `extension("a/b")` are "".

**It used to include the dot**, and that was the wrong call: `extension(p) == "json"` is what
every caller writes and it was silently false for ever, while the one caller in this repository
that got it right named its variable `dotted` to remember. A comparison is the whole point of
asking for an extension, so the value should be the thing compared. Add the dot back with
`concat(".", extension(p))` if a display needs it.
