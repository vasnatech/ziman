# `qr`

QR codes (ISO/IEC 18004, model 2): text or bytes in, a square of dark and light modules
out, and that square drawn at any size.


```
if Ok(symbol) = qr.encode("otpauth://totp/Example:ada?secret=JBSWY3DPEHPK3PXP", qr.Level.Medium) {
    val ops = qr.ops(symbol, geom.rect_of(0.0, 0.0, 200.0, 200.0), 4, paint.black(), paint.white())
}
```

**The whole of model 2, all forty versions and all four levels**: the three modes that need no
character table (numeric, alphanumeric, byte), Reed-Solomon over GF(256) split into the standard's
blocks and interleaved, the finder, timing and alignment patterns, the format and version
information with their BCH codes, and the eight masks chosen by the standard's penalty score. The
smallest version that holds the data is chosen, or the smallest at or above a requested minimum.

**A symbol is a value, and drawing it is a separate step** -- the same split `chart` makes. The
encoder answers a `Symbol` (a size and a dark-or-light per module); `ops` turns one into scene
operations inside a box, so the same code goes into a window, a PDF and a PNG; `unit_path` is the
dark modules as one path in a unit box, which is the shape `widget.IconSource.Drawn` and
`widget.drawn_of` take. In a window, `widget.canvas_of(name, fn(r: Rect) -> [scene.Op] { return
qr.ops(symbol, r, 4, dark, light) })` draws it at whatever size the layout gives it.

**One mode per symbol, the most compact one the whole input fits.** Digits alone are numeric
(3.3 bits a character), digits with upper-case letters and ` $%*+-./:` are alphanumeric (5.5),
anything else is bytes (8). The standard also allows a symbol to switch modes part-way, which saves
a few percent on mixed input such as a URL with a long run of digits in it; that optimisation is
deliberately not here, because every reader decodes a single-mode symbol and the saving is rarely
a whole version.

**What is deliberately out**, so the omission reads as a decision:
* **Kanji mode.** It packs Shift-JIS double-byte characters into 13 bits, and needs the Shift-JIS
  table that `charset` leaves out for its own stated reasons. Japanese text encodes as UTF-8 bytes.
* **ECI.** Byte mode carries whatever bytes it is given -- `encode` gives it the text's UTF-8 --
  and writes no ECI header naming the character set. The standard's default for byte mode is
  ISO 8859-1, but readers in practice detect UTF-8, and an ECI header is something older readers
  refuse outright. Text that is plain ASCII, which every URI is, is the same in both.
* **Micro QR, rMQR and structured append** (one message across several symbols): separate symbol
  families, additive if a caller ever needs one.
* **Decoding.** This writes symbols; reading one from a picture is image processing.

**Held to an independent encoder, module for module**: `tests/stdlib/qr_test.zm` compares whole
symbols written by libqrencode (`tests/fixtures/qr/`), mask included, besides the standard's own
codeword, format and version tables. When this was built the comparison was run over every
version and level in all three modes -- 960 symbols, all identical -- and rendered symbols were
read back by ZBar and ZXing at every size tried, and by OpenCV below version 40 (it reads
libqrencode's own version 40 no better).

`use qr` -- or `use qr.Name` to bring one item in bare.

## Example

```
use geom
use paint
use qr
use raster

// Encoding a link as a QR code, and drawing it three ways: as text, as pixels, and as scene
// operations for a window or a PDF.
fn demo() -> Result<unit, string> {
    // The level is how much damage the symbol survives; the version (its size) is chosen for you.
    val symbol = try qr.encode("https://ziman.dev", qr.Level.Medium)
    printf("version {}, {} modules square, mask {}\n", symbol.version, symbol.size, symbol.mask)

    // `dark` answers outside the symbol too, as light, so a quiet zone is just a loop that starts
    // below zero -- one module of it here, where a reader wants four.
    for y in -1..(symbol.size + 1) {
        val row = mutable_array_new<string>()
        for x in -1..(symbol.size + 1) {
            push(row, if qr.dark(symbol, x, y) { "#" } else { "." })
        }
        print(join(pieces: row))
    }

    // Pixels: four a module with the standard four-module quiet zone, black on white, crisp because
    // every module edge lands on a whole pixel.
    val picture = try raster.render(qr.symbol_scene(symbol, 4.0, 4), raster.options())
    printf("{} x {} pixels\n", picture.width, picture.height)

    // Ops: a light square and the dark modules, centred in whatever box a layout hands over.
    val ops = qr.ops(symbol, geom.rect_of(0.0, 0.0, 200.0, 120.0), 4, paint.black(), paint.white())
    printf("{} ops\n", len(ops))

    // Digits alone pack tighter than text: the mode is chosen from the data.
    val digits = try qr.encode("123456789012", qr.Level.High)
    printf("{} digits at level H: version {}\n", 12, digits.version)
    return unit
}

fn main() {
    if Err(e) = demo() {
        printf("qr example failed: {}\n", e)
    }
}
```

Output:

```
version 2, 25 modules square, mask 1
...........................
.#######.#.##..###.#######.
.#.....#...#####...#.....#.
.#.###.#.###.#.#...#.###.#.
.#.###.#...#.#.#.#.#.###.#.
.#.###.#..#..###...#.###.#.
.#.....#.##......#.#.....#.
.#######.#.#.#.#.#.#######.
..........#.##.#.#.........
.#.#...##.###.####..#..#.#.
.######.#.###.####.##.#.##.
....#.###.#.#...###.#.##.#.
.####...#.#...#..##..##....
.##.#.####..###.##.#.....#.
..#..##.#.##.#..##.##...##.
.##.#.###.#..#####....##.#.
.....#..######.####.###....
.##.#.##.#.#..##.#####..#..
.........##...##.#...#...#.
.#######.##.#....#.#.#...#.
.#.....#...#..#..#...#..#..
.#.###.#...####.######..##.
.#.###.#...#.#...##..#.##..
.#.###.#.###.###..#.###.##.
.#.....#..####.#.#..##.....
.#######.#.#..##.#.#..#..#.
...........................
132 x 132 pixels
2 ops
12 digits at level H: version 1
```

### `Level`

```
pub enum Level {
    Low
    Medium
    Quartile
    High
}
```

How much of a symbol can be damaged and still read: roughly 7, 15, 25 and 30 percent of its
codewords. Each step costs room -- the same version holds less at a higher level.

**`Medium` is the sensible default** for a code shown on a screen: `Low` gives the most room and
the least tolerance for a reflection or a smudged lens, `High` is for a code printed small or with
a logo over its middle.

### `Mode`

```
pub enum Mode {
    // Digits 0-9, three to ten bits.
    Numeric
    // Digits, upper-case A-Z and the nine characters ` $%*+-./:`, two to eleven bits. **Not lower
    // case**: a lower-case URL goes in as bytes, and upper-casing it is the caller's decision to make,
    // since a path or a query is case-sensitive even where the host is not.
    Alphanumeric
    // Any byte, eight bits each.
    Byte
}
```

How the data is written into the bit stream.

### `Options`

```
pub struct Options {
    level: Level
    // The smallest and largest version to consider, 1 to 40. The symbol is the smallest version in
    // the range that holds the data. A fixed `min_version` keeps a symbol's size steady while the
    // data it carries varies a little -- a code that changes size as the user types looks broken.
    min_version: int
    max_version: int
    // `Some(m)` uses mask `m`, 0 to 7, instead of choosing by penalty. For reproducing a published
    // symbol, and for tests; a chosen mask is never worse to read than a forced one.
    mask: Option<int>
    // `Some(mode)` writes the data in that mode, and fails if the data has a byte the mode cannot
    // carry. `None` picks the most compact mode the data fits.
    mode: Option<Mode>
}
```

Everything `encode_with` can be told. `options(level)` is the usual start.

### `Symbol`

```
pub struct Symbol {
    version: int
    level: Level
    mode: Mode
    mask: int
    // 21 for version 1, four more per version: `17 + 4 * version`.
    size: int
    // Row by row, `size * size` of them, `true` where the module is dark. Read through `dark`, which
    // also answers for the quiet zone around the symbol.
    modules: [bool]
}
```

A finished symbol: `size` modules square, each dark or light.

### `options`

```
pub fn options(level: Level) -> Options
```

Every version, the level given, the mode and the mask chosen for the data.

### `encode`

```
pub fn encode(text: string, level: Level) -> Result<Symbol, string>
```

**Text, as its UTF-8 bytes**, at `level`. The usual door: a URI, an `otpauth://` provisioning
link, a Wi-Fi join string.

### `encode_bytes`

```
pub fn encode_bytes(data: [byte], level: Level) -> Result<Symbol, string>
```

Bytes, at `level`.

### `encode_with`

```
pub fn encode_with(data: [byte], o: Options) -> Result<Symbol, string>
```

Bytes, with every choice spelled out. Fails when the options are out of range, when a forced mode
cannot carry the data, or when the data does not fit the largest version allowed -- and the message
says how much room there was.

## Reading a symbol

### `dark`

```
pub fn dark(s: Symbol, x: int, y: int) -> bool
```

Whether the module at column `x`, row `y` is dark. **Anything outside the symbol is light**, which
is the quiet zone: a drawing loop can run from `-4` to `size + 4` and ask this every time.

### `size_of`

```
pub fn size_of(version: int) -> int
```

How many modules square a version is.

## Modes and room

### `mode_for`

```
pub fn mode_for(data: [byte]) -> Mode
```

The most compact mode every byte of `data` can be written in.

### `fits`

```
pub fn fits(data: [byte], mode: Mode) -> bool
```

Whether every byte of `data` can be written in `mode`.

### `capacity`

```
pub fn capacity(version: int, level: Level, mode: Mode) -> int
```

The most characters of `mode` that version `version` holds at `level`: digits, alphanumeric
characters or bytes. **The figures are the standard's capacity table**, computed rather than
copied: version 1 at `Low` holds 41 digits, 25 alphanumerics or 17 bytes, and version 40 at
`Low` 7089, 4296 or 2953.

### `data_codewords`

```
pub fn data_codewords(version: int, level: Level) -> int
```

How many of a symbol's codewords carry data, at a version and level; the rest are error
correction.

### `blocks`

```
pub fn blocks(version: int, level: Level) -> [int]
```

How many blocks the codewords are split into, and how many error-correction codewords each block
carries. Answered as `[blocks, per_block]`.

### `alignment_positions`

```
pub fn alignment_positions(version: int) -> [int]
```

The centres of the alignment patterns along either axis: none for version 1, `[6, 18]` for 2, up
to seven for version 40. The patterns sit at every pairing of these except the three corners a
finder already occupies.

## The codewords

### `codewords`

```
pub fn codewords(data: [byte], version: int, level: Level, mode: Mode) -> Result<[byte], string>
```

**Everything the symbol carries, in the order it is placed**: the bit stream (mode, count, data,
terminator, padding) cut into codewords, split into the version's blocks, each block given its
Reed-Solomon codewords, and the lot interleaved. For a one-block version this is the data
codewords followed by the error-correction ones, which is how the standard's worked examples print
them.

### `error_correction`

```
pub fn error_correction(data: [byte], count: int) -> [byte]
```

The `count` Reed-Solomon codewords for one block of `data`, over GF(256) with the standard's
polynomial `x^8 + x^4 + x^3 + x^2 + 1` and a generator whose roots are `a^0` to `a^(count-1)`.

## Format and version information

### `format_bits`

```
pub fn format_bits(level: Level, mask: int) -> int
```

The 15 format bits for a level and mask, BCH(15,5)-coded and XORed with `101010000010010`, as an
int whose bit 14 is written first. `format_bits(Level.Medium, 0)` is `0b101010000010010`.

### `version_bits`

```
pub fn version_bits(version: int) -> int
```

The 18 version bits for versions 7 and up, BCH(18,6)-coded: `version_bits(7)` is
`0b000111110010010100`. Versions below 7 carry none.

## Masks

### `mask_flips`

```
pub fn mask_flips(mask: int, x: int, y: int) -> bool
```

Whether mask `mask` flips the module at column `x`, row `y` -- the standard's eight conditions,
numbered as it numbers them.

### `penalty`

```
pub fn penalty(s: Symbol) -> int
```

The standard's penalty for a finished symbol; the encoder keeps the mask with the lowest. Four
rules, each a pattern a reader finds hard:

* **runs** of five or more same-coloured modules in a row or column: 3, plus 1 per module past 5;
* **blocks** of 2x2 one colour: 3 each;
* **finder look-alikes** -- dark, light, dark, light, dark runs at 1:1:3:1:1, at any module width
  `n`, with `4n` light modules before or after: 40 each, counted once however many sides
  qualify, and with the quiet zone beyond the edge counting as light;
* **balance**: 10 for every whole 5% the dark share sits away from half.

**Encoders disagree about the third rule**, so two correct encoders can pick different masks for
the same data -- and both symbols read, because a mask changes how easy a symbol is to read and
never what it says. ZXing ignores the quiet zone and scaled patterns, Nayuki's `qrcodegen` counts
a pattern twice when both sides are light; this follows the standard's "preceded or followed by"
and agrees with `libqrencode`, which is the reference the tests hold it to.

## Drawing

### `unit_path`

```
pub fn unit_path(s: Symbol, quiet: int) -> shape.Path
```

The dark modules as one path in a **unit box**, `(0,0)` to `(1,1)`, with `quiet` light modules of
margin on every side -- the standard asks for 4. This is the shape `widget.drawn_of` and
`widget.IconSource.Drawn` take, scaled to whatever square they are given.

**The path is the dark modules only, so it needs a light surface beneath it**: a QR code inked in
a dark theme's foreground colour, on that theme's dark background, is a negative that many readers
refuse. `ops` draws the light square as well, and is the one to use unless the surface is known.

Each row's dark runs are one rectangle, not one per module, which keeps the path a few hundred
segments for a typical symbol and puts no seam between neighbours on a row.

### `ops`

```
pub fn ops(s: Symbol, into: Rect, quiet: int, dark_ink: Color, light_ink: Color) -> [scene.Op]
```

The symbol drawn inside `into`: a light square with `quiet` modules of margin, and the dark
modules on it, **as the largest square centred in the box** -- a QR code stretched to a rectangle
does not read.

For crisp edges on a raster, give it a box whose side is a whole number of pixels per module:
`(size + 2 * quiet) * n`. `symbol_scene` does that arithmetic.

### `symbol_scene`

```
pub fn symbol_scene(s: Symbol, module: float, quiet: int) -> scene.Scene
```

A scene holding just the symbol, black on white, `module` units a module with `quiet` modules of
margin -- `(size + 2 * quiet) * module` square. With a whole-number `module`, `raster.render`
turns it into a PNG-ready image with no blurred edge, and `pdf` into a vector one.
