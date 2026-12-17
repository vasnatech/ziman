# `chooser`

A file chooser: a directory, what is in it, and the one path the user settles on.

**The first control here that touches the filesystem, which is why it is not in `controls`.**
`lib/ui/controls.zm` is a pure function from state to widgets and takes no I/O at all -- that is
what makes every control in it testable without a machine, and dragging `fs` into it to serve
one control would cost that for all of them. `lib/ui/icons.zm` reads the disk and sits out here
for the same reason.

**Built out of the controls rather than beside them**: a list, an entry and three buttons, which
is what every desktop's chooser is once the decoration is taken off. Nothing here draws a widget
of its own.

## What it gets wrong, and where each of those is held

Never the `list_dir` call. The four that matter are the **filtering** (a suffix matched
case-sensitively, so `SCAN.PDF` vanishes from a chooser asking for `pdf`), the **path
arithmetic** (a `parent_of` that walks past the root, or one that answers `""` for `/x`), what a
**name typed by hand** means, and the **ordering** -- a folder below a file, or `list_dir`'s own
order, which is whatever the directory happens to hold.

The first three are pure and are held without a directory: `shown`, `parent_of` and `meant` are
public for that reason and not because an application needs them. The ordering is not pure --
`entries_of` asks whether each name is a directory and how big it is -- so it is held against a
tree the test builds in `fs.temp_dir()`, which is the honest way round: the thing being checked
is what a real directory turns into.

## What it does not do

**No "places" sidebar, no bookmarks, no recent list, no thumbnails and no multiple selection.**
Each is a feature of a chooser and none is a property of choosing a file; the first application
to want one can say so. **No overwrite warning either** -- `Purpose.Save` answers a path and the
caller writes it, so the caller is the only thing that knows whether writing over something is
a problem. A chooser that asked would be asking on behalf of a decision it cannot see.

`use chooser` -- or `use chooser.Name` to bring one item in bare.

### `Purpose`

```
pub enum Purpose {
    // An existing file. A name that names nothing cannot be accepted.
    Open
    // A name in a directory, whether or not anything is there yet.
    Save
}
```

What the chooser is for, which changes two things: whether a name that is not there yet is a
valid answer, and what the accepting button says.

### `Entry`

```
pub struct Entry {
    // The bare name, which is what a row shows.
    name: string
    // The whole path, which is what a choice answers.
    path: string
    folder: bool
    // In bytes, and **0 for a folder** rather than absent: a directory's size on disk is a fact
    // about the filesystem rather than about its contents, and no chooser shows it.
    size: int
}
```

One row: a directory, or a file that passed the suffix filter.

### `Chooser`

```
pub struct Chooser {
    name: string
    purpose: Purpose
    // The directory being shown.
    at: string
    entries: [Entry]
    // Why the directory could not be read, or `""`. **A chooser that cannot read a directory still
    // draws**, showing the sentence where the rows would be: the way out is the path field and the
    // up button, and a chooser that vanished would take both with it.
    failure: string
    list: controls.List
    // The name being accepted, which the list writes into and the user may type over.
    typed: controls.Entry
    up: controls.Button
    accept: controls.Button
    cancel: controls.Button
    // Which file extensions to show, lower-cased and **without the dot**. Empty shows every file.
    suffixes: [string]
}
```

### `opening`

```
pub fn opening(name: string, purpose: Purpose, at: string, suffixes: [string]) -> Chooser
```

### `at_dir`

```
pub fn at_dir(c: Chooser, path: string) -> Chooser
```

The chooser standing in another directory, with that directory read.

**The typed name is cleared on the way**, because a name means a file in the directory it was
typed in: carrying `report.pdf` into another folder would make the accept button answer a path
to a file nobody has looked at.

## The reading

### `read_dir`

```
pub fn read_dir(path: string, suffixes: [string]) -> Result<[Entry], string>
```

What is in a directory, as rows: **folders first, then files, each alphabetical, and nothing
beginning with a dot.**

**The one impure function here.** Everything the ordering and the filtering do is `entries_of`,
which is given the names and answers the rows.

### `shown`

```
pub fn shown(name: string, suffixes: [string]) -> bool
```

Whether a file passes the suffix filter. **Lower-cased on both sides**, which is the whole point
of doing it here: a chooser filtering on `pdf` that hides `SCAN.PDF` is a chooser that cannot
find the file somebody is looking at in their file manager.

**The dot is not part of a suffix**, so `["pdf"]` and not `[".pdf"]` -- which is what
`fs.extension` answers, so the two need no reconciling. A caller may still write the dot, and
`bare` below takes it off: that is about this function's own input, not about `fs`.

## The path arithmetic

### `parent_of`

```
pub fn parent_of(path: string) -> string
```

The directory above this one, or the same one at the root.

**It stops at the root rather than answering `""`.** `fs.parent_dir("/")` is not a thing a
caller can navigate to, and an up button that emptied the path is one that drops the user
nowhere -- which is the defect this is written against.

### `home`

```
pub fn home() -> string
```

Where a chooser starts when it is given nothing: `$HOME`, or the root if there is no home.

### `meant`

```
pub fn meant(c: Chooser, typed: string) -> string
```

What a name typed into the field means, as a whole path.

**An absolute name is taken as it stands and anything else hangs off the directory shown**,
which is what every shell and every chooser does: typing `/etc/hosts` goes there, typing
`notes.txt` means the one in this folder.

### `chosen`

```
pub fn chosen(c: Chooser) -> string
```

The path this chooser would answer, or `""` if it would answer nothing.

**An `Open` chooser will not answer a path to something that is not there**, and a `Save` one
will: that is the whole difference between the two, and it is here rather than in the button so
that a caller can ask without pressing anything.

## The drawing

### `widget_of`

```
pub fn widget_of(c: Chooser, f: controls.Frame) -> widget.Widget
```

### `actions_widget`

```
pub fn actions_widget(c: Chooser, f: controls.Frame) -> widget.Widget
```

## The input

### `Step`

```
pub struct Step {
    chooser: Chooser
    // The path the user settled on, once.
    chose: Option<string>
    cancelled: bool
}
```

### `input`

```
pub fn input(
    c: Chooser,
    name: string,
    input: controls.Input,
    laid: widget.Laid,
    f: controls.Frame
) -> Step
```

## The pieces

### `said`

```
pub fn said(e: Entry) -> string
```

One row's words: the name, and for a file the size after it.

**A size and not a date.** Both are worth showing and only one fits in a `Value.Text`; a size is
what tells somebody they have the right file, and a date is what tells them which of two copies
is newer -- a question a chooser cannot answer well in any case, because it has no column to
sort by.

### `said_size`

```
pub fn said_size(bytes: int) -> string
```

A size in the largest unit that leaves it above one, to one decimal place above kilobytes.

**Powers of 1024 and the `KB`/`MB` spelling**, which is what a file manager shows and what the
person reading it will have seen elsewhere. The pedantically-correct `KiB` would be this control
being right about something nobody asked.
