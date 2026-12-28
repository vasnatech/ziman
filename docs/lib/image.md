# `image`

A pixel buffer, PNG and JPEG in and out.

The buffer and the codec live together because PNG's row filtering is defined in terms of the
buffer's layout, and splitting them would mean making that layout public just so the codec could
see it.

`use image` -- or `use image.Name` to bring one item in bare.

## Example

```
use image
use paint

// Pixels: a width, a height, a format and the bytes. An `Image` is the raster backend's output
// and the pattern paint's input, and it is a plain value -- so it can be built by hand, read back
// a pixel at a time, and asserted on.
fn demo() -> Result<unit, string> {
    // A canvas is the mutable way in; an Image is the immutable snapshot of one.
    val c = try image.canvas(4, 3, image.Pixels.Rgba8)
    try image.set(c, 0, 0, paint.rgb(1.0, 0.0, 0.0))
    try image.set(c, 3, 2, paint.rgba(0.0, 0.0, 1.0, 0.5))
    val img = image.snapshot_image(c)
    printf("{} {} {}\n", img.width, img.height, image.channels_of(img.format))

    // Four bytes a pixel, twelve pixels.
    print(len(img.data))

    val corner = try image.pixel_at(img, 0, 0)
    printf("{} {} {} {}\n", corner.red, corner.green, corner.blue, corner.alpha)
    print((try image.pixel_at(img, 3, 2)).alpha)

    // A pixel outside the image is an Err rather than a wrap-around or a zero, because reading
    // past an edge is a bug in the caller and should say so.
    print(is_ok(image.pixel_at(img, 4, 0)))

    // Alpha can be split off or dropped -- the two things a backend that has no alpha needs.
    print(Option.is_Some(image.alpha_channel(img)))
    val flat = image.without_alpha(img)
    print(image.channels_of(flat.format))
    print(Option.is_None(image.alpha_channel(flat)))

    // Building an Image from bytes checks that the bytes match the size, so a truncated buffer is
    // refused here rather than read past later.
    print(is_ok(image.image_of(2, 2, image.Pixels.Gray8, [0b, 1b, 2b, 3b])))
    print(is_ok(image.image_of(2, 2, image.Pixels.Gray8, [0b, 1b, 2b])))
    return unit
}

fn main() {
    if Err(e) = demo() {
        printf("image example failed: {}\n", e)
    }
}
```

Output:

```
4 3 4
48
1.0 0.0 0.0 1.0
0.5019607843137255
false
true
3
true
true
false
```

### `Pixels`

```
pub enum Pixels {
    Gray8
    Rgb8
    Rgba8
}
```

Three formats, not a colour-model system. Gray8 for masks and single-channel data, Rgb8 for
photographs, Rgba8 for anything composited. CMYK, 16-bit channels and ICC profiles are real
things PDF supports and nothing here needs; each would be additive.

### `channels_of`

```
pub fn channels_of(f: Pixels) -> int
```

### `Image`

```
pub struct Image {
    width: int
    height: int
    format: Pixels
    data: [byte]
}
```

Row-major, no padding: `width * channels` bytes per row. `data` is a packed `[byte]`, which in
Ziman is a real byte buffer rather than boxed values, so a 1024x1024 RGBA image is 4 MB and not
eighty bytes a pixel.

### `image_of`

```
pub fn image_of(width: int, height: int, format: Pixels, data: [byte]) -> Result<Image, string>
```

### `pixel_at`

```
pub fn pixel_at(i: Image, x: int, y: int) -> Result<Color, string>
```

### `Canvas`

```
pub struct Canvas {
    width: int
    height: int
    format: Pixels
    data: MutableArray<byte>
}
```

A mutable buffer to draw into.

**Both this and the immutable `Image` exist on purpose.** Writing a pixel into a value copies the
whole buffer, which is right for the odd pixel and catastrophic for a rasteriser writing a
million of them; phase 5 uses this, and callers passing images around use the value. It is the
same split the language already makes between `[T]` and `MutableArray<T>`, so it needs no new
idea.

### `canvas`

```
pub fn canvas(width: int, height: int, format: Pixels) -> Result<Canvas, string>
```

### `set`

```
pub fn set(c: Canvas, x: int, y: int, colour: Color) -> Result<unit, string>
```

### `snapshot_image`

```
pub fn snapshot_image(c: Canvas) -> Image
```

### `alpha_channel`

```
pub fn alpha_channel(i: Image) -> Option<Image>
```

The alpha channel on its own, as a Gray8 image -- what PDF needs for an `/SMask`, since it has no
RGBA image type. An image without alpha has none.

### `without_alpha`

```
pub fn without_alpha(i: Image) -> Image
```

The colour channels without alpha, which is the other half of an `/SMask` pair.

## PNG

### `encode_png`

```
pub fn encode_png(i: Image) -> [byte]
```

### `decode_png`

```
pub fn decode_png(data: [byte], max_pixels: int) -> Result<Image, string>
```

A PNG, decoded. **Every image PNG can hold is read**: greyscale at 1, 2, 4, 8 and 16 bits,
truecolour and truecolour with alpha at 8 and 16, a palette at 1 to 8 bits, grey with alpha,
transparency given by a `tRNS` chunk, and Adam7 interlacing.

**What comes back is one of the three `Pixels`, by a fixed rule**: greyscale is `Gray8`;
truecolour and a palette are `Rgb8`; anything with alpha -- an alpha channel, or a `tRNS` chunk
on any colour type -- is `Rgba8`, grey with alpha included, there being no grey-with-alpha
format. Sixteen bits keep their top eight, and a low depth is stretched so its largest value is
255. Gamma, colour-space and text chunks are skipped: the pixels are the file's own.

`max_pixels` is mandatory for the same reason `compress.inflate`'s `max_size` is: a width and a
height are four bytes each and can ask for more memory than exists, so a decoder that does not
check has a denial of service in it.

### `crc32`

```
pub fn crc32(data: [byte]) -> int
```

The standard CRC-32 (ISO 3309, the one PNG and zlib use) of `data`, as a non-negative int.

## JPEG, dimensions only

### `jpeg_dimensions`

```
pub fn jpeg_dimensions(data: [byte]) -> Result<[int], string>
```

`[width, height, components]` read from the frame header.

**This is what a PDF needs, and it is not the decoder below.** PDF's `DCTDecode` filter takes a
JPEG's compressed bytes *unchanged* and the reader decodes them, so embedding a photograph needs
only its shape -- forty lines, and smaller PDFs than re-encoding would give. `decode_jpeg` is for
the other case: a picture this library has to draw itself.

## JPEG, decoded

### `decode_jpeg`

```
pub fn decode_jpeg(data: [byte], max_pixels: int) -> Result<Image, string>
```

A JPEG, decoded. `Gray8` for a one-component file and `Rgb8` for everything else.

**What it reads**: baseline and extended sequential (SOF0, SOF1) and progressive (SOF2), all
Huffman-coded, at 8 bits; any chroma subsampling; restart markers; components spread over
several scans; and every colour model a JPEG carries -- grey, YCbCr, RGB (an Adobe marker that
says so, or components named `R`, `G`, `B`), CMYK and YCCK. **What it refuses, by name**:
arithmetic coding (SOF9 and the rest), lossless and hierarchical modes, and 12-bit samples.

**CMYK follows Photoshop's convention, because Photoshop writes nearly every CMYK JPEG there
is**: with an Adobe marker the inks are stored inverted, without one they are not, and either
way they become RGB as `(255 - ink) (255 - black) / 255` -- what a viewer without a colour
profile shows, and no more than that, since an ICC profile is not read.

**Exact against the decoder it replaced.** This was a Ziman decoder until 2026-12; the native
one keeps its transform (Arai-Agui-Nakajima, in libjpeg `jidctflt.c`'s order of operations), its
nearest-neighbour upsample and its truncating conversion, and every baseline fixture decodes to
the same bytes it did. `src/native_image.c` says what moved and why.

**What it costs, measured on the machine it was written on**, a noisy 1600x1000 photograph at
quality 85: 8.2 s as Ziman, 23 ms native (14 ns a pixel), and 30 ms progressive. The
two-megapixel cap a caller kept to stay inside a frame has nothing left to protect;
`max_pixels` is now only the guard it was always also for.

`max_pixels` is mandatory for `decode_png`'s reason: a width and a height are two bytes each and
their product is what gets allocated, so a decoder that does not check has a denial of service
in it.

## JPEG, encoded

### `encode_jpeg`

```
pub fn encode_jpeg(i: Image, quality: int) -> Result<[byte], string>
```

`i` as a baseline JPEG -- the kind every reader reads -- at `quality` 1 to 100.

**The quality scale is libjpeg's**, which every tool from `cjpeg` to Pillow to a browser's
`toBlob` shares: 50 is the example tables of the standard's Annex K as printed, 100 divides by
one, and below 50 the tables grow fast. 75 to 90 is where photographs are usually kept; 95 and
up costs size for differences few can see.

A colour picture is written YCbCr with its chroma at half resolution in both axes (4:2:0, what
a camera writes); a `Gray8` one is written as one component. **Alpha is dropped**, because JPEG
has none -- what gdk-pixbuf and Qt do too. A transparent area comes out as whatever colour its
pixels hold, so composite onto a background first where that matters.

An Err for a quality outside 1 to 100, and for a side longer than 65,535, which is as far as a
JPEG's frame header can count.
