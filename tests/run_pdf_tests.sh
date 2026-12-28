#!/usr/bin/env bash
# Checks `lib/graphics`'s output against **independent** implementations -- python3's `zlib` for
# PNG, Poppler's `pdfinfo`/`pdftotext`/`pdfimages` for PDF. Not part of `make test`, because it
# needs those; run by `make pdf-if-available`, which says so and passes when they are missing.
#
# Each section guards on its own tools, so a machine with python3 and no Poppler still runs the PNG
# half and the other way round.
#
# Why this exists separately from tests/lang/graphics_pdf.zm: that fixture checks the structure with
# `pdfobj.check`, which is this project's own reader agreeing with this project's own writer. A
# malformed file can be perfectly self-consistent. Poppler has no such sympathy, and it is what
# catches the class of defect where one reader opens a file and another rejects it.
#
# Usage: tests/run_pdf_tests.sh [ziman-binary]
set -uo pipefail
cd "$(dirname "$0")/.."

BIN=$(cd "$(dirname "${1:-./ziman}")" && pwd)/$(basename "${1:-./ziman}")

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
fails=0

pass() { echo "PASS $1"; }
fail() { echo "FAIL $1 -- $2"; fails=$((fails + 1)); }

# ---- PNG row filters, against an encoder this project did not write
#
# `encode_png` only ever writes filter 0 (None) and filter 2 (Up), so no fixture produced by this
# library can exercise Sub, Average or Paeth -- and a decoder tested only against its own encoder
# passes with a wrong predictor, because the same error cancels in both directions.
#
# So python3's `zlib` writes the same pixels five times, once per filter type, and the raw bytes
# once. All five have to decode to those bytes.
if ! command -v python3 >/dev/null; then
    echo "SKIP: no python3 (PNG filter cross-check)"
else
    python3 - "$WORK" <<'PYEOF'
import struct
import sys
import zlib
from pathlib import Path

work = Path(sys.argv[1])
W, H = 7, 5
# A pattern with gradients along both axes and a discontinuity, so a predictor that is off by a
# pixel or a row produces different bytes rather than the same smooth ramp.
rows = [
    bytes(
        v & 0xFF
        for x in range(W)
        for v in (13 * x + 31 * y, 200 - 17 * x + 5 * y, (x * y * 29) ^ 0x5A)
    )
    for y in range(H)
]
(work / "ref_rgb.bin").write_bytes(b"".join(rows))


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else (b if pb <= pc else c)


def filtered(f):
    out = bytearray()
    prev = bytes(len(rows[0]))
    for row in rows:
        out.append(f)
        for i, cur in enumerate(row):
            a = row[i - 3] if i >= 3 else 0
            b = prev[i]
            c = prev[i - 3] if i >= 3 else 0
            if f == 0:
                out.append(cur)
            elif f == 1:
                out.append((cur - a) & 0xFF)
            elif f == 2:
                out.append((cur - b) & 0xFF)
            elif f == 3:
                out.append((cur - (a + b) // 2) & 0xFF)
            else:
                out.append((cur - paeth(a, b, c)) & 0xFF)
        prev = row
    return bytes(out)


def chunk(name, body):
    return struct.pack(">I", len(body)) + name + body + struct.pack(">I", zlib.crc32(name + body))


for f in range(5):
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(filtered(f), 6))
    png += chunk(b"IEND", b"")
    (work / f"filt{f}.png").write_bytes(png)

# The same pixels with the compressed stream **split across many IDAT chunks**, which is what real
# encoders do (libpng splits at 8 KiB) and which no fixture here produced: every PNG this project
# writes has exactly one, so the chunk-joining path was never exercised with more than one piece.
body = zlib.compress(filtered(0), 6)
split_png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
for i in range(0, len(body), 7):
    split_png += chunk(b"IDAT", body[i : i + 7])
split_png += chunk(b"IEND", b"")
(work / "split.png").write_bytes(split_png)
PYEOF

    cat > "$WORK/filters.zm" <<'ZM'
use fs
use image
use os
fn main() {
    val want = unwrap(fs.read_bytes(concat(os.args()[0], "/ref_rgb.bin")))
    var f = 0
    while f < 5 {
        val got = unwrap(image.decode_png(
            unwrap(fs.read_bytes(concat(os.args()[0], "/filt", str(f), ".png"))),
            1000000
        ))
        val same = len(got.data) == len(want) && image.crc32(got.data) == image.crc32(want)
        print(concat("filter ", str(f), ": ", str(got.width), "x", str(got.height), " ", str(same)))
        f = f + 1
    }
    // The same pixels arriving as many small IDAT chunks rather than one.
    val split = unwrap(image.decode_png(
        unwrap(fs.read_bytes(concat(os.args()[0], "/split.png"))),
        1000000
    ))
    print(concat(
        "split idat: ",
        str(len(split.data) == len(want) && image.crc32(split.data) == image.crc32(want))
    ))
}
ZM

    if ! out=$("$BIN" "$WORK/filters.zm" -- "$WORK" 2>&1); then
        fail "the five filtered PNGs decode" "$out"
    else
        split_line=$(sed -n '6p' <<<"$out")
        if [ "$split_line" = "split idat: true" ]; then
            pass "a PNG split across many IDAT chunks decodes the same"
        else
            fail "a PNG split across many IDAT chunks decodes the same" "$split_line"
        fi
        for f in 0 1 2 3 4; do
            name=$(sed -n "$((f + 1))p" <<<"$out")
            if [ "$name" = "filter $f: 7x5 true" ]; then
                pass "PNG filter $f decodes to the reference bytes"
            else
                fail "PNG filter $f decodes to the reference bytes" "$name"
            fi
        done
    fi
fi

if ! command -v pdfinfo >/dev/null || ! command -v pdftotext >/dev/null; then
    echo "SKIP: no pdfinfo/pdftotext (poppler-utils)"
    echo "$fails failure(s)"
    [ "$fails" -eq 0 ]
    exit $?
fi

# A document whose text is axis-aligned, so extraction is comparable.
#
# **Rotated text is deliberately not asserted on**: `pdftotext` splits a rotated baseline into
# fragments on separate lines ("rotated text" comes back as "rota / ted t / e / xt"), which is its
# layout analysis working and not a defect in the file. Checking it would be testing `pdftotext`.
cat > "$WORK/make.zm" <<'ZM'
use font
use fs
use geom
use paint
use pdf
use scene
use shape
fn main() {
    val black = paint.solid(paint.black())
    val target = os.args()[0]
    val pages = [
        scene.with_ops(scene.scene_of(200.0, 100.0), [
            scene.fill(shape.rect_path(geom.rect_of(10.0, 60.0, 50.0, 30.0)), black),
            scene.text_of("first page text", geom.point_of(10.0, 20.0), 12.0, 0, black)
        ]),
        scene.with_ops(scene.scene_of(300.0, 150.0), [
            scene.text_of("second page — em dash and “quotes”", geom.point_of(10.0, 20.0), 11.0, 1, black)
        ])
    ]
    val o = with pdf.options() {
        fonts: [font.standard(font.StandardFont.Helvetica), font.standard(font.StandardFont.TimesBold)],
        title: "Poppler check",
        author: "lib/graphics"
    }
    val _n = unwrap(fs.write_bytes(target, unwrap(pdf.render_pages(pages, o))))
}
use os
ZM

if ! "$BIN" "$WORK/make.zm" -- "$WORK/doc.pdf" 2>"$WORK/err"; then
    fail "the document is produced" "$(head -3 "$WORK/err")"
    echo "$fails failure(s)"
    exit 1
fi
pass "the document is produced"

info=$(pdfinfo "$WORK/doc.pdf" 2>&1)
# Per-page sizes need -l; without it pdfinfo reports only the first page's.
sizes=$(pdfinfo -l 2 "$WORK/doc.pdf" 2>&1)
if grep -q "^Pages: *2" <<< "$info"; then pass "pdfinfo reads two pages"; else fail "pdfinfo reads two pages" "$info"; fi
if grep -q "Poppler check" <<< "$info"; then pass "the title reaches the info dictionary"; else fail "the title reaches the info dictionary" "$info"; fi
# Page 1 is 200x100 and page 2 is 300x150, so a per-page MediaBox is being written rather than one
# size for the document.
if grep -qE "Page +1 size: *200 x 100" <<< "$sizes"; then pass "page 1 is 200x100"; else fail "page 1 is 200x100" "$sizes"; fi
if grep -qE "Page +2 size: *300 x 150" <<< "$sizes"; then pass "page 2 is 300x150"; else fail "page 2 is 300x150" "$sizes"; fi

text=$(pdftotext "$WORK/doc.pdf" - 2>&1)
# Extractable text at all is the point: it proves the run went out as text and not as paths.
if grep -q "first page text" <<< "$text"; then pass "page 1 text extracts"; else fail "page 1 text extracts" "$text"; fi
if grep -q "second page" <<< "$text"; then pass "page 2 text extracts"; else fail "page 2 text extracts" "$text"; fi
# The CP1252 block above Latin-1, which is where WinAnsi differs from ISO-8859-1.
if grep -q "em dash" <<< "$text"; then pass "the em dash survives WinAnsi"; else fail "the em dash survives WinAnsi" "$text"; fi
if grep -q "quotes" <<< "$text"; then pass "curly quotes survive WinAnsi"; else fail "curly quotes survive WinAnsi" "$text"; fi

# ---- an embedded TrueType face, which is phase 3's whole point
#
# The font comes from the system via fc-match rather than from the repository: Liberation Sans is
# 400 KB of binary, and checking it in to test a parser is a cost every clone pays forever. If
# fontconfig finds nothing, this part skips.
FONT=$(fc-match -f '%{file}' 'Liberation Sans' 2>/dev/null || true)
if [ -z "$FONT" ] || [ ! -r "$FONT" ] || ! command -v pdffonts >/dev/null; then
    echo "SKIP: no system TrueType font via fc-match, or no pdffonts"
    echo "$fails failure(s)"
    [ "$fails" -eq 0 ]
    exit $?
fi

cat > "$WORK/embed.zm" <<'ZM'
use font
use fs
use geom
use os
use paint
use pdf
use scene
fn main() {
    val face = unwrap(font.load(unwrap(fs.read_bytes(os.args()[0]))))
    val s = scene.with_ops(scene.scene_of(300.0, 100.0), [
        scene.text_of("şeker İstanbul — Привет", geom.point_of(15.0, 50.0), 14.0, 0, paint.solid(paint.black()))
    ])
    val _n = unwrap(fs.write_bytes(os.args()[1], unwrap(pdf.render(s, with pdf.options() { fonts: [face] }))))
}
ZM

if ! "$BIN" "$WORK/embed.zm" -- "$FONT" "$WORK/embed.pdf" 2>"$WORK/err2"; then
    fail "the embedded-font document is produced" "$(head -3 "$WORK/err2")"
else
    pass "the embedded-font document is produced"
    fonts=$(pdffonts "$WORK/embed.pdf" 2>&1)
    # The three columns that matter: it is a CID font, Identity-H, and actually embedded.
    if grep -q "CID TrueType" <<< "$fonts"; then pass "the face is a CID TrueType"; else fail "the face is a CID TrueType" "$fonts"; fi
    if grep -q "Identity-H" <<< "$fonts"; then pass "the encoding is Identity-H"; else fail "the encoding is Identity-H" "$fonts"; fi
    # The `emb` column sits immediately after the encoding, so match on that rather than counting
    # fields from the end -- a font name containing a space shifts every column.
    if grep -qE "Identity-H +yes" <<< "$fonts"; then pass "the font file is embedded"; else fail "the font file is embedded" "$fonts"; fi
    # `sub no` is the design's decision made visible: the whole face goes in, unsubsetted.
    if grep -qE "Identity-H +yes +no" <<< "$fonts"; then pass "the face is not subsetted, as designed"; else fail "the face is not subsetted, as designed" "$fonts"; fi

    # **The check that proves the whole chain.** Encoding, CIDToGIDMap and /ToUnicode all have to
    # agree for this to come back: Turkish ş and İ, an em dash, and Cyrillic.
    got=$(pdftotext "$WORK/embed.pdf" - 2>&1 | tr -d '\n\f')
    want="şeker İstanbul — Привет"
    if [ "$got" = "$want" ]; then
        pass "Unicode text round-trips through /ToUnicode"
    else
        fail "Unicode text round-trips through /ToUnicode" "wanted '$want', got '$got'"
    fi
fi

# ---- an image with alpha, which is phase 4's whole point
#
# `tests/lang/graphics_image.zm` already asserts that the file *contains* an `/SMask`. That is this
# project's reader agreeing with its writer: the key could be present and the mask unusable. These
# two checks are the independent half -- `pdfimages -list` reports the colour image and its soft
# mask as separate rows with their own dimensions, and `pdftoppm` rasterises the page so the
# transparent squares can be confirmed to be transparent rather than black.
if ! command -v pdfimages >/dev/null || ! command -v pdftoppm >/dev/null; then
    echo "SKIP: no pdfimages/pdftoppm for the alpha check"
    echo "$fails failure(s)"
    [ "$fails" -eq 0 ]
    exit $?
fi

# A red-and-transparent checkerboard on a light grey page. Red where it is opaque, the page's grey
# where it is not: if alpha were dropped the whole square would be red, and if the mask were
# inverted the colours would swap.
cat > "$WORK/alpha.zm" <<'ZM'
use fs
use geom
use image
use os
use paint
use pdf
use scene
fn main() {
    val c = unwrap(image.canvas(8, 8, image.Pixels.Rgba8))
    var y = 0
    while y < 8 {
        var x = 0
        while x < 8 {
            val on = (x + y) % 2 == 0
            val _ = unwrap(image.set(c, x, y, paint.rgba(1.0, 0.0, 0.0, if on { 1.0 } else { 0.0 })))
            x = x + 1
        }
        y = y + 1
    }
    val s = scene.with_ops(scene.scene_of(80.0, 80.0), [
        scene.fill(shape.rect_path(geom.rect_of(0.0, 0.0, 80.0, 80.0)), paint.solid(paint.gray(0.9))),
        scene.image(0, geom.rect_of(10.0, 10.0, 60.0, 60.0))
    ])
    val o = with pdf.options() {
        size: pdf.page_size_of(80.0, 80.0),
        images: [image.snapshot_image(c)]
    }
    val _n = unwrap(fs.write_bytes(os.args()[0], unwrap(pdf.render(s, o))))
}
use shape
ZM

if ! "$BIN" "$WORK/alpha.zm" -- "$WORK/alpha.pdf" 2>"$WORK/err3"; then
    fail "the image document is produced" "$(head -3 "$WORK/err3")"
else
    pass "the image document is produced"
    list=$(pdfimages -list "$WORK/alpha.pdf" 2>&1)
    # Two rows: an 8x8 RGB image and an 8x8 greyscale soft mask. `smask` in the type column is
    # Poppler saying it resolved the `/SMask` reference, not merely that a key was present.
    if grep -qE "^ *1 +[0-9]+ +image +8 +8 +rgb" <<<"$list"; then
        pass "pdfimages sees an 8x8 RGB image"
    else
        fail "pdfimages sees an 8x8 RGB image" "$list"
    fi
    if grep -qE "^ *1 +[0-9]+ +smask +8 +8 +gray" <<<"$list"; then
        pass "the /SMask is an 8x8 greyscale soft mask"
    else
        fail "the /SMask is an 8x8 greyscale soft mask" "$list"
    fi

    pdftoppm -r 72 -png -f 1 -l 1 "$WORK/alpha.pdf" "$WORK/page" 2>/dev/null
    shot=$(ls "$WORK"/page*.png 2>/dev/null | head -1)
    if [ -z "$shot" ]; then
        fail "the page rasterises" "pdftoppm produced nothing"
    elif ! command -v python3 >/dev/null; then
        echo "SKIP: no python3 to sample the rendering"
    else
        # Sampled with python3's own zlib rather than PIL, so the check does not need a third-party
        # module: the squares are 7.5pt across at 72dpi, so a coarse grid hits both colours.
        got=$(python3 - "$shot" <<'PYEOF'
import struct
import sys
import zlib

data = open(sys.argv[1], "rb").read()
at, idat, w, h, colour = 8, bytearray(), 0, 0, 0
while at + 8 <= len(data):
    n = struct.unpack(">I", data[at : at + 4])[0]
    name = data[at + 4 : at + 8]
    body = data[at + 8 : at + 8 + n]
    if name == b"IHDR":
        w, h, _, colour = struct.unpack(">IIBB", body[:10])
    elif name == b"IDAT":
        idat += body
    at += n + 12
chan = {0: 1, 2: 3, 4: 2, 6: 4}[colour]
raw = zlib.decompress(bytes(idat))
stride = w * chan
rows, prev = [], bytes(stride)
for y in range(h):
    f = raw[y * (stride + 1)]
    line = bytearray(raw[y * (stride + 1) + 1 : (y + 1) * (stride + 1)])
    for i in range(stride):
        a = line[i - chan] if i >= chan else 0
        b = prev[i]
        c = prev[i - chan] if i >= chan else 0
        if f == 1:
            line[i] = (line[i] + a) & 0xFF
        elif f == 2:
            line[i] = (line[i] + b) & 0xFF
        elif f == 3:
            line[i] = (line[i] + (a + b) // 2) & 0xFF
        elif f == 4:
            p = a + b - c
            pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
            line[i] = (line[i] + (a if pa <= pb and pa <= pc else (b if pb <= pc else c))) & 0xFF
    rows.append(bytes(line))
    prev = bytes(line)
red = grey = 0
for y in range(12, 68, 3):
    for x in range(12, 68, 3):
        px = rows[y][x * chan : x * chan + chan]
        r, g, b = (px[0], px[0], px[0]) if chan == 1 else (px[0], px[1], px[2])
        if r > 200 and g < 80 and b < 80:
            red += 1
        elif r > 200 and abs(r - g) < 12 and abs(g - b) < 12:
            grey += 1
print("both" if red > 50 and grey > 50 else f"red={red} grey={grey}")
PYEOF
)
        if [ "$got" = "both" ]; then
            pass "the transparent squares let the page through"
        else
            fail "the transparent squares let the page through" "$got"
        fi
    fi
fi

# ---- a hatch, drawn by Poppler and by the raster backend
#
# The two backends draw a hatch differently -- the raster one computes each pixel's coverage, the
# PDF one writes the lines as paths and leaves the drawing to the reader -- so this is the check
# that they mean the same lines: the same scene both ways, compared pixel by pixel. A line put at
# the wrong angle, the wrong phase or the wrong side of the origin moves ink by whole lines and
# shows as a large difference; two anti-aliasers disagreeing about edges shows as a small one.
cat > "$WORK/hatch.zm" <<'ZM'
use fs
use geom
use image
use os
use paint
use pdf
use raster
use scene
use shape
fn main() {
    val bar = shape.rect_path(geom.rect_of(8.0, 10.0, 70.0, 24.0))
    val s = scene.with_ops(scene.scene_of(120.0, 90.0), [
        scene.fill(shape.rect_path(geom.rect_of(0.0, 0.0, 120.0, 90.0)), paint.solid(paint.gray(0.95))),
        scene.fill(bar, paint.hatched(with paint.hatch_of(-45.0, 6.0, paint.rgb(0.1, 0.2, 0.6)) { width: 2.0 })),
        scene.group(geom.matrix_concat(geom.translation(60.0, 40.0), geom.rotation(0.3)), [
            scene.fill(shape.rect_path(geom.rect_of(0.0, 0.0, 50.0, 40.0)), paint.hatched(with paint.hatch_of(
                20.0,
                5.0,
                paint.rgba(0.7, 0.1, 0.1, 0.8)
            ) {
                width: 1.5,
                background: paint.rgba(1.0, 0.9, 0.3, 0.6),
                crossed: true
            }))
        ])
    ])
    val _p = unwrap(fs.write_bytes(os.args()[0], unwrap(pdf.render(s, with pdf.options() {
        size: pdf.page_size_of(120.0, 90.0)
    }))))
    val mine = unwrap(raster.render(s, with raster.options() { samples: 16, format: image.Pixels.Rgb8 }))
    val theirs = unwrap(image.decode_png(unwrap(fs.read_bytes(os.args()[1])), 1000000))
    // Poppler drew at four times the size; each of our pixels is the mean of its 4x4 block, which
    // takes Poppler's own anti-aliasing -- coarser than this backend's exact coverage, and darker
    // on thin lines -- mostly out of the comparison.
    if theirs.width != mine.width * 4 || theirs.height != mine.height * 4 {
        print(concat("sizes differ: ", str(theirs.width), "x", str(theirs.height)))
        return
    }
    val step = image.channels_of(theirs.format)
    var total = 0.0
    var y = 0
    while y < mine.height {
        var x = 0
        while x < mine.width {
            var c = 0
            while c < 3 {
                var sum = 0
                var dy = 0
                while dy < 4 {
                    var dx = 0
                    while dx < 4 {
                        sum = sum + (theirs.data[((y * 4 + dy) * theirs.width + x * 4 + dx) * step + c] as int)
                        dx = dx + 1
                    }
                    dy = dy + 1
                }
                val d = ((mine.data[(y * mine.width + x) * 3 + c] as int) as float) - (sum as float) / 16.0
                total = total + (if d < 0.0 { 0.0 - d } else { d })
                c = c + 1
            }
            x = x + 1
        }
        y = y + 1
    }
    print(concat("mean difference ", format("{:.2}", total / (len(mine.data) as float))))
}
ZM

# Poppler first, then the comparison reads its picture -- so the PDF is written by a first run that
# has no picture to read yet and stops there.
"$BIN" "$WORK/hatch.zm" -- "$WORK/hatch.pdf" "$WORK/none.png" >/dev/null 2>&1
if [ ! -s "$WORK/hatch.pdf" ]; then
    fail "a hatched scene renders to PDF" "$("$BIN" "$WORK/hatch.zm" -- "$WORK/hatch.pdf" "$WORK/none.png" 2>&1 | head -3)"
else
    pdftoppm -r 288 -png -singlefile "$WORK/hatch.pdf" "$WORK/hatch" 2>/dev/null
    got=$("$BIN" "$WORK/hatch.zm" -- "$WORK/hatch.pdf" "$WORK/hatch.png" 2>&1)
    diff=$(grep -o 'mean difference [0-9.]*' <<<"$got" | cut -d' ' -f3)
    # Measured at 0.68 levels when this was written. The cross-hatch's second set of lines wound
    # the wrong way, so that non-zero filling cut a hole at every crossing, measured 2.18; a whole
    # set of lines moved by half a spacing is far more.
    if [ -n "$diff" ] && awk "BEGIN{exit !($diff < 1.2)}"; then
        pass "Poppler draws a hatch where the raster backend does (mean difference $diff of 255)"
    else
        fail "Poppler draws a hatch where the raster backend does" "$got"
    fi
fi

# ---- the raster backend's text, and the round trip between the two backends
#
# This is the check phase 5's design names: render **one scene** to PDF and to an image, and assert
# the text comes back out of the PDF. The two outputs cannot be compared to each other -- one is
# glyph ids in a content stream and the other is pixels -- but both coming from a single `Scene` is
# the property the whole library is built around, and it is the only check that exercises both
# backends against the same input.
cat > "$WORK/both.zm" <<'ZM'
use font
use fs
use geom
use image
use os
use paint
use pdf
use raster
use scene
fn ink(img: image.Image) -> float {
    var t = 0.0
    var y = 0
    while y < img.height {
        var x = 0
        while x < img.width {
            t = t + unwrap(image.pixel_at(img, x, y)).alpha
            x = x + 1
        }
        y = y + 1
    }
    return t
}
fn text_scene(s: string, size: float, at: geom.Point) -> scene.Scene {
    return scene.with_ops(scene.scene_of(320.0, 80.0), [
        scene.text_of(s, at, size, 0, paint.solid(paint.black()))
    ])
}
fn main() {
    val face = unwrap(font.load(unwrap(fs.read_bytes(os.args()[0]))))
    val one = text_scene("Round trip 123", 18.0, geom.point_of(10.0, 50.0))

    // The same scene, both ways.
    val _n = unwrap(fs.write_bytes(os.args()[1], unwrap(pdf.render(one, with pdf.options() {
        size: pdf.page_size_of(320.0, 80.0),
        fonts: [face]
    }))))
    val ro = with raster.options() { samples: 16, fonts: [face] }
    val img = unwrap(raster.render(one, ro))
    val _m = unwrap(fs.write_bytes(os.args()[2], image.encode_png(img)))
    print(concat("raster ink: ", format("{:.1}", ink(img))))

    // Area scales with the square of the size: 36pt covers about 4x what 18pt does. This is what
    // catches a glyph scaled by the wrong factor, which a visual check would call "looks about
    // right" at any size.
    val big = ink(unwrap(raster.render(text_scene("Round trip 123", 36.0, geom.point_of(10.0, 70.0)), ro)))
    val small = ink(unwrap(raster.render(text_scene("Round trip 123", 18.0, geom.point_of(10.0, 50.0)), ro)))
    print(concat("double size ink ratio: ", format("{:.3}", big / small)))

    // **Which way is up.** A descender drops below the baseline and a round letter does not, so
    // the lowest inked row of "g" sits below that of "o". A flipped Y axis passes every area check
    // ever written and fails this one.
    print(concat("g descends below o: ", str(lowest_row(ro, "g") > lowest_row(ro, "o"))))

    // Cache faithfulness: ten of one glyph lay down ten times the ink of one. The first is a miss
    // and the other nine are hits, so a hit returning the wrong tile shows up here.
    val once = ink(unwrap(raster.render(text_scene("o", 24.0, geom.point_of(10.0, 50.0)), ro)))
    val ten = ink(unwrap(raster.render(text_scene("oooooooooo", 24.0, geom.point_of(10.0, 50.0)), ro)))
    print(concat("ten glyphs / one: ", format("{:.3}", ten / once)))

    // **What pins the cache key**, and it took a second attempt to do so. The obvious fixture --
    // "oi" against "o" plus "i" -- passes even with the glyph id removed from the key, because the
    // two letters land on *different* subpixel quanta and so get different entries anyway. A
    // collision needs two different glyphs at the same quarter-pixel offset, which one pair cannot
    // be relied on to produce.
    //
    // Eighteen alternating letters can: their offsets walk through all four quanta, so some "i"
    // lands where an "o" already sits. The total ink of a glyph does not depend on where in a pixel
    // it falls -- anti-aliasing moves coverage between pixels but conserves it -- so the sum of the
    // parts is the right comparison, and a shared entry draws nine "o" too many.
    val dot_i = ink(unwrap(raster.render(text_scene("i", 24.0, geom.point_of(10.0, 50.0)), ro)))
    val mixed = ink(unwrap(raster.render(
        text_scene("oioioioioioioioioi", 24.0, geom.point_of(10.0, 50.0)),
        ro
    )))
    print(concat("mixed run vs its parts: ", format("{:.4}", mixed / (9.0 * once + 9.0 * dot_i))))
}
fn lowest_row(ro: raster.Options, s: string) -> int {
    val img = unwrap(raster.render(text_scene(s, 40.0, geom.point_of(10.0, 50.0)), ro))
    var lowest = 0
    var y = 0
    while y < img.height {
        var x = 0
        while x < img.width {
            if unwrap(image.pixel_at(img, x, y)).alpha > 0.5 {
                lowest = y
            }
            x = x + 1
        }
        y = y + 1
    }
    return lowest
}
ZM

if ! out=$("$BIN" "$WORK/both.zm" -- "$FONT" "$WORK/both.pdf" "$WORK/both.png" 2>&1); then
    fail "one scene renders to both backends" "$(head -3 <<<"$out")"
else
    pass "one scene renders to both backends"
    # The design's round trip: the text survives the PDF path.
    got=$(pdftotext "$WORK/both.pdf" - 2>&1 | tr -d '\n\f')
    if [ "$got" = "Round trip 123" ]; then
        pass "the PDF half round-trips its text"
    else
        fail "the PDF half round-trips its text" "wanted 'Round trip 123', got '$got'"
    fi
    # And the raster half put ink on the page rather than producing an empty image.
    inked=$(grep -o 'raster ink: [0-9.]*' <<<"$out" | cut -d' ' -f3)
    if [ -n "$inked" ] && awk "BEGIN{exit !($inked > 200)}"; then
        pass "the raster half drew the glyphs ($inked square units)"
    else
        fail "the raster half drew the glyphs" "$out"
    fi
    # Area goes as the square of the size, so doubling it is about 4x. Loose bounds, because the
    # hinting-free outline at 18pt is not exactly a quarter of the one at 36pt.
    ratio=$(grep -o 'double size ink ratio: [0-9.]*' <<<"$out" | cut -d' ' -f5)
    if [ -n "$ratio" ] && awk "BEGIN{exit !($ratio > 3.5 && $ratio < 4.5)}"; then
        pass "doubling the size quadruples the ink ($ratio)"
    else
        fail "doubling the size quadruples the ink" "got $ratio, wanted 3.5-4.5"
    fi
    if grep -q "g descends below o: true" <<<"$out"; then
        pass "the glyph Y axis points the right way"
    else
        fail "the glyph Y axis points the right way" "$out"
    fi
    # Ten cache hits of one glyph are ten times one glyph, within anti-aliasing.
    tenth=$(grep -o 'ten glyphs / one: [0-9.]*' <<<"$out" | cut -d' ' -f5)
    if [ -n "$tenth" ] && awk "BEGIN{exit !($tenth > 9.8 && $tenth < 10.2)}"; then
        pass "cached glyphs are faithful ($tenth x one glyph)"
    else
        fail "cached glyphs are faithful" "got $tenth, wanted 9.8-10.2"
    fi
    mixed=$(grep -o 'mixed run vs its parts: [0-9.]*' <<<"$out" | cut -d' ' -f6)
    if [ -n "$mixed" ] && awk "BEGIN{exit !($mixed > 0.99 && $mixed < 1.01)}"; then
        pass "two glyphs do not share a cache entry ($mixed)"
    else
        fail "two glyphs do not share a cache entry" "got $mixed, wanted ~1.0"
    fi
fi

# ---- measuring text: the face's own advance table against the walk it caches
#
# `truetype.latin_advance` holds the advance of every code point below 256, worked out once at
# parse time, because `font.advance` walked the cmap segments and read `hmtx` for every character
# of every string -- and a window measures the same words on every frame. Two things have to hold
# and only one of them is obvious:
#
#   * the table must say what the walk says, for every code point it claims and a stretch above it;
#   * the table must BE THERE. A run with it deleted would agree with the walk perfectly, which is
#     why its length is asserted too: without that, breaking the fix leaves this green.
cat > "$WORK/advances.zm" <<'ZM'
use charset
use fs
use os
use truetype
fn main() {
    val face = unwrap(truetype.parse(unwrap(fs.read_bytes(os.args()[0]))))
    print(concat("table ", str(len(face.latin_advance))))
    // The reference: `glyph_for` and `advance_of` by hand, which is the pair the table caches.
    var wrong = 0
    var cp = 0
    while cp < 400 {
        val walked = switch unwrap(truetype.glyph_for(face, cp)) {
            Some(g) { unwrap(truetype.advance_of(face, g)) }
            None { unwrap(truetype.advance_of(face, 0)) }
        }
        switch charset.utf8_text(cp) {
            Ok(ch) {
                if unwrap(truetype.text_advance(face, ch)) != walked {
                    wrong = wrong + 1
                }
            }
            Err(_) { unit }
        }
        cp = cp + 1
    }
    print(concat("disagreements ", str(wrong)))
    // A string that crosses the table's edge, whole against the sum of its characters: the one
    // assertion that an off-by-one in the indexing cannot survive.
    val mixed = "Blood pressure 142/91 — Привет şeker"
    var summed = 0
    for ch in chars(mixed) {
        summed = summed + unwrap(truetype.text_advance(face, ch))
    }
    print(concat("whole minus parts ", str(unwrap(truetype.text_advance(face, mixed)) - summed)))
}
ZM

if ! out=$("$BIN" "$WORK/advances.zm" -- "$FONT" 2>&1); then
    fail "the advance table is read" "$(head -3 <<<"$out")"
else
    if grep -q '^table 256$' <<<"$out"; then
        pass "the face carries an advance table for the Latin range"
    else
        fail "the face carries an advance table for the Latin range" "$(grep '^table' <<<"$out")"
    fi
    if grep -q '^disagreements 0$' <<<"$out"; then
        pass "the table agrees with the cmap-and-hmtx walk"
    else
        fail "the table agrees with the cmap-and-hmtx walk" "$(grep '^disagreements' <<<"$out")"
    fi
    if grep -q '^whole minus parts 0$' <<<"$out"; then
        pass "a string measures as the sum of its characters across the table's edge"
    else
        fail "a string measures as the sum of its characters" "$(grep '^whole minus' <<<"$out")"
    fi
fi

# ---- layout (phase 6): the property the module exists for
#
# `tests/lang/graphics_layout.zm` checks the arithmetic with Courier, which needs no font file.
# What it cannot check is the thing that motivated the module: a hand-written export silently
# printed **17pt past its own bottom margin** on three of five pages, because its page-break
# condition had to guess the height of the next row. So this renders a real document -- a table of
# forty medications with notes that wrap to five lines -- through `layout`, and asserts with
# Poppler's own geometry that **no content lands below the frame**.
cat > "$WORK/laid_out.zm" <<'ZM'
use font
use fs
use geom
use layout
use os
use paint
use pdf
use scene
fn main() {
    val face = unwrap(font.load(unwrap(fs.read_bytes(os.args()[0]))))
    val ink = paint.solid(paint.black())
    val note = concat(
        "Rinse the mouth after each use and carry the inhaler at all times. Check the dose counter ",
        "weekly and replace the canister when it reads under twenty doses remaining. Bring the ",
        "spent canister to the next review appointment so the record can be reconciled against the ",
        "dispensing history held by the pharmacy."
    )
    val tight = with layout.para_style() { orphans: 0, widows: 0 }
    val rows = mutable_array_new<layout.Row>()
    var i = 0
    while i < 40 {
        val first = mutable_array_new<layout.Block>()
        push(first, layout.text_block(concat("Drug ", str(i)), 0, 10.0, ink, tight))
        if i % 2 == 0 {
            push(first, layout.text_block(note, 0, 8.0, ink, tight))
        }
        push(rows, layout.row([
            layout.cell(snapshot(first)),
            layout.cell([layout.text_block("10 mg", 0, 10.0, ink, tight)])
        ]))
        i = i + 1
    }
    val grid = layout.table(
        [
            layout.column(layout.ColumnWidth.Proportional(4.0), layout.Align.Left),
            layout.column(layout.ColumnWidth.Auto, layout.Align.Left)
        ],
        [layout.row([
            layout.cell([layout.text_block("Name", 0, 9.0, ink, tight)]),
            layout.cell([layout.text_block("Dose", 0, 9.0, ink, tight)])
        ])],
        snapshot(rows),
        layout.table_style(2.0, 2.0, 0.5, ink)
    )
    val doc = layout.document([layout.text_block("Health Record", 0, 18.0, ink, tight), grid], [face])
    val pages = unwrap(layout.paginate(doc, layout.page_template(612.0, 792.0, 40.0)))
    print(concat("pages ", str(len(pages))))
    val _ = unwrap(fs.write_bytes(os.args()[1], unwrap(pdf.render_pages(pages, with pdf.options() {
        size: pdf.page_size_of(612.0, 792.0),
        fonts: [face]
    }))))
}
ZM

if ! out=$("$BIN" "$WORK/laid_out.zm" -- "$FONT" "$WORK/layout.pdf" 2>&1); then
    fail "a laid-out document is produced" "$(head -3 <<<"$out")"
else
    pass "a laid-out document is produced ($(grep -o 'pages [0-9]*' <<<"$out"))"
    # The frame bottom is 792 - 40 = 752. Poppler reports each word's box, so this is its
    # geometry and not ours agreeing with itself.
    over=$(pdftotext -bbox "$WORK/layout.pdf" - 2>/dev/null |
        grep -o 'yMax="[0-9.]*"' | cut -d'"' -f2 |
        awk '$1 > 752.5 { n++ } END { print n + 0 }')
    if [ "$over" = "0" ]; then
        pass "no content falls below the frame"
    else
        fail "no content falls below the frame" "$over words past 752pt"
    fi
    # Every page the table continues onto repeats its header, which is what stops a continuation
    # page being a wall of unlabelled numbers.
    npages=$(pdfinfo "$WORK/layout.pdf" | awk '/^Pages:/ { print $2 }')
    # The form feed that starts each page after the first lands on the same line as its first
    # word, so page 2's header reads as "\fName" and an anchored match misses it.
    heads=$(pdftotext "$WORK/layout.pdf" - 2>/dev/null | tr -d '\f' | grep -c '^Name$')
    if [ "$npages" -gt 1 ] && [ "$heads" = "$npages" ]; then
        pass "the table header repeats on all $npages pages"
    else
        fail "the table header repeats on every page" "$heads headers across $npages pages"
    fi
fi

echo "$fails failure(s)"
[ "$fails" -eq 0 ]
