/* The codecs of `lib/graphics/image.zm`, in C.
 *
 * **Measured before it was moved, and the floor is the reason.** Decoding a 1600x1000 photograph
 * cost 8.2 s as a JPEG and 13.7 s as a PNG when both decoders were Ziman, and the profile was flat
 * -- the CRC, the unfilter, the transform, the bit reader, each a share and none a mistake. The
 * floor settles what flat means: a loop that does nothing but copy 4.8 million bytes one at a
 * time costs 590 ms in the interpreter (0.37 us a pixel), before any arithmetic. A decoder does
 * ten or more operations per byte, so no rewrite in Ziman could get a two-megapixel picture under
 * a second; the remaining cost was the interpreter itself, which is the case `native_raster.c`
 * and `native_json.c` already answer the same way.
 *
 * **What crosses the boundary is deliberately narrow.** `image.zm` still walks a PNG's chunks,
 * checks their CRCs (with `crc32_raw` below), inflates through `compress`, decides the output
 * format and builds the `Image`. What is here is only the per-byte work: the PNG row filters with
 * every colour type, bit depth and Adam7, the JPEG decoder from the first marker to the last
 * pixel, and the JPEG encoder.
 *
 * **The JPEG decoder reproduces the Ziman one exactly on everything that one read**, and that was
 * checked rather than assumed: the same Arai-Agui-Nakajima transform with libjpeg `jidctflt.c`'s
 * operations in the same order, the same scale folded into the quantisation table, the same
 * nearest-neighbour upsample and the same truncating conversion -- so every baseline file decodes
 * to the same bytes it did, and `tests/lang/graphics_jpeg.out`'s error figures did not move. What
 * is new is around that core: a coefficient buffer, which is what lets one decoder read a
 * progressive file's many scans; four-component files; and the Adobe marker that says what the
 * components are.
 *
 * Ziman's `float` is a C `double` (src/value.h), so `double` here is the same arithmetic. clang
 * would contract `a * b + c` into a fused multiply-add on arm64 without being asked, which rounds
 * once instead of twice; the pragma keeps macOS's bytes equal to Linux's. GCC in `-std=c11` mode
 * contracts nothing and does not know the pragma. */
#define _POSIX_C_SOURCE 200809L
#include "native_image.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "error.h"
#include "native.h"
#include "value.h"
#include "xalloc.h"

#ifdef __clang__
#pragma STDC FP_CONTRACT OFF
#endif

/* ---------------------------------------------------------------- values in and out */

static Value bytes_result_err(const char *message) {
    Type bt = type_array(type_scalar(TY_BYTE));
    return value_result(type_ref(type_result(bt, type_scalar(TY_STRING))),
                        result_obj_new(0, value_string(ziman_xstrdup(message))));
}

/* `buf` (from zalloc_atomic, `n` bytes) taken over as a [byte], with no copy. */
static Value bytes_value(uint8_t *buf, size_t n) {
    return value_array(type_scalar_array_ref(TY_BYTE), array_obj_new_bytes(buf, (int)n));
}

static Value bytes_result_ok(uint8_t *buf, size_t n) {
    Type bt = type_array(type_scalar(TY_BYTE));
    return value_result(type_ref(type_result(bt, type_scalar(TY_STRING))), result_obj_new(1, bytes_value(buf, n)));
}

/* A [byte] argument's bytes, without a copy when the array is packed (which every array built from
 * bytes is); an empty or boxed one is copied. */
static const uint8_t *bytes_of(Value v, size_t *n) {
    ArrayObj *a = v.as.arr;
    *n = (size_t)a->count;
    if (a->bytes != NULL) return a->bytes;
    return array_copy_bytes(a, NULL);
}

/* ---------------------------------------------------------------- CRC-32 */

static uint32_t crc_table[256];

static void crc_init(void) {
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
}

/* image.crc32_raw(data) -> int: the CRC PNG and zlib use, with a table. It is run over every
 * byte of every chunk, and the bit-at-a-time form was 39% of a PNG decode in Ziman. */
static Value native_image_crc32(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    size_t n = 0;
    const uint8_t *p = bytes_of(args[0], &n);
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = crc_table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return value_int((int64_t)(c ^ 0xFFFFFFFFu));
}

/* ---------------------------------------------------------------- PNG */

/* Samples per pixel as the file stores them, or 0 for a colour type PNG does not have. */
static int png_samples(int colour) {
    switch (colour) {
        case 0: return 1;
        case 2: return 3;
        case 3: return 1;
        case 4: return 2;
        case 6: return 4;
        default: return 0;
    }
}

/* Whether a colour type allows a bit depth, from the table in PNG's section 11.2.2. */
static int png_depth_allowed(int colour, int depth) {
    switch (colour) {
        case 0: return depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16;
        case 3: return depth == 1 || depth == 2 || depth == 4 || depth == 8;
        case 2: case 4: case 6: return depth == 8 || depth == 16;
        default: return 0;
    }
}

/* Adam7's seven passes: where each starts and how far it steps, in x and then y. */
static const int adam7[7][4] = {
    {0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4}, {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2},
};

static int64_t png_row_bytes(int64_t width, int bits_per_pixel) {
    return (width * bits_per_pixel + 7) / 8;
}

/* How many bytes the inflated data of a `width` x `height` image must be: every pass's rows, each
 * with its filter byte. An empty pass -- an image narrower than a pass's first column -- has no
 * rows at all, not a row of nothing. */
static int64_t png_inflated_size(int64_t width, int64_t height, int colour, int depth, int interlace) {
    int bpp = png_samples(colour) * depth;
    if (!interlace) return height * (1 + png_row_bytes(width, bpp));
    int64_t total = 0;
    for (int p = 0; p < 7; p++) {
        int64_t pw = width > adam7[p][0] ? (width - adam7[p][0] + adam7[p][2] - 1) / adam7[p][2] : 0;
        int64_t ph = height > adam7[p][1] ? (height - adam7[p][1] + adam7[p][3] - 1) / adam7[p][3] : 0;
        if (pw == 0 || ph == 0) continue;
        total += ph * (1 + png_row_bytes(pw, bpp));
    }
    return total;
}

/* image.png_inflated_size(width, height, colour, depth, interlace) -> int, so the Ziman side can
 * hand `compress.inflate` the exact limit without restating the pass arithmetic. */
static Value native_image_png_inflated_size(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    int colour = (int)args[2].as.i, depth = (int)args[3].as.i;
    if (!png_depth_allowed(colour, depth)) return value_int(0);
    return value_int(png_inflated_size(args[0].as.i, args[1].as.i, colour, depth, args[4].as.i != 0));
}

static int paeth(int a, int b, int c) {
    int p = a + b - c;
    int pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

/* One sample of a row the filters have been undone on: `index` counts samples from the left. */
static int png_sample(const uint8_t *row, int64_t index, int depth) {
    if (depth == 8) return row[index];
    if (depth == 16) return (row[index * 2] << 8) | row[index * 2 + 1];
    int64_t bit = index * depth;
    int shift = 8 - depth - (int)(bit & 7);
    return (row[bit >> 3] >> shift) & ((1 << depth) - 1);
}

/* A sample of any depth as eight bits: the top byte of sixteen, and a low depth stretched so its
 * largest value is 255 (a 1-bit 1 is white, a 2-bit 3 is white), which is the spec's own scaling. */
static uint8_t png_to_8(int value, int depth) {
    switch (depth) {
        case 1: return (uint8_t)(value * 255);
        case 2: return (uint8_t)(value * 85);
        case 4: return (uint8_t)(value * 17);
        case 16: return (uint8_t)(value >> 8);
        default: return (uint8_t)value;
    }
}

/* image.png_pixels(raw, width, height, colour, depth, interlace, palette, transparency)
 *     -> Result<[byte], string>
 *
 * The inflated data as 8-bit pixels: the filters undone, every depth read, a palette looked up,
 * Adam7 put back together. **Its channel count is the answer's length over the pixel count**, and
 * the rule is: grey stays one channel, colour or a palette is three, and anything with alpha -- an
 * alpha channel or a `tRNS` chunk -- is four, grey included, since there is no grey-with-alpha
 * `Pixels`. */
static Value native_image_png_pixels(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    size_t raw_len = 0, palette_len = 0, trns_len = 0;
    const uint8_t *raw = bytes_of(args[0], &raw_len);
    int64_t width = args[1].as.i, height = args[2].as.i;
    int colour = (int)args[3].as.i, depth = (int)args[4].as.i, interlace = (int)args[5].as.i;
    const uint8_t *palette = bytes_of(args[6], &palette_len);
    const uint8_t *trns = bytes_of(args[7], &trns_len);
    char message[200];

    int samples = png_samples(colour);
    if (samples == 0) {
        snprintf(message, sizeof message, "image.decode_png: colour type %d is not one PNG defines", colour);
        return bytes_result_err(message);
    }
    if (!png_depth_allowed(colour, depth)) {
        snprintf(message, sizeof message, "image.decode_png: colour type %d cannot have %d bits per sample", colour,
                 depth);
        return bytes_result_err(message);
    }
    if (interlace != 0 && interlace != 1) {
        snprintf(message, sizeof message, "image.decode_png: interlace method %d is not one PNG defines", interlace);
        return bytes_result_err(message);
    }
    int entries = (int)(palette_len / 3);
    if (colour == 3 && (palette_len == 0 || palette_len % 3 != 0 || entries > 256)) {
        return bytes_result_err("image.decode_png: a palette image needs a PLTE chunk of 1 to 256 colours");
    }
    /* tRNS means a different thing per colour type, and nothing for the two that carry alpha. */
    int has_trns = 0;
    if (trns_len > 0) {
        if (colour == 0 && trns_len >= 2) has_trns = 1;
        else if (colour == 2 && trns_len >= 6) has_trns = 1;
        else if (colour == 3) has_trns = 1;
    }
    int out_channels = (colour == 4 || colour == 6 || has_trns) ? 4 : (colour == 0 ? 1 : 3);
    int bpp = samples * depth;
    int filter_unit = bpp >= 8 ? bpp / 8 : 1;

    if (width <= 0 || height <= 0 || width * height * out_channels > 2147483647) {
        return bytes_result_err("image.decode_png: the picture is larger than a [byte] can hold");
    }
    int64_t want = png_inflated_size(width, height, colour, depth, interlace);
    if ((int64_t)raw_len != want) {
        snprintf(message, sizeof message, "image.decode_png: the pixel data is %zu bytes, expected %lld", raw_len,
                 (long long)want);
        return bytes_result_err(message);
    }
    size_t out_len = (size_t)(width * height * out_channels);
    uint8_t *out = zalloc_atomic(out_len > 0 ? out_len : 1);
    int64_t widest = png_row_bytes(width, bpp);
    uint8_t *prev = zalloc_atomic((size_t)widest + 1);
    uint8_t *cur = zalloc_atomic((size_t)widest + 1);
    int trns_grey = has_trns && colour == 0 ? (trns[0] << 8) | trns[1] : -1;
    int trns_r = 0, trns_g = 0, trns_b = 0;
    if (has_trns && colour == 2) {
        trns_r = (trns[0] << 8) | trns[1];
        trns_g = (trns[2] << 8) | trns[3];
        trns_b = (trns[4] << 8) | trns[5];
    }

    size_t at = 0;
    int passes = interlace ? 7 : 1;
    for (int p = 0; p < passes; p++) {
        int64_t x0 = interlace ? adam7[p][0] : 0, y0 = interlace ? adam7[p][1] : 0;
        int64_t dx = interlace ? adam7[p][2] : 1, dy = interlace ? adam7[p][3] : 1;
        int64_t pw = width > x0 ? (width - x0 + dx - 1) / dx : 0;
        int64_t ph = height > y0 ? (height - y0 + dy - 1) / dy : 0;
        if (pw == 0 || ph == 0) continue;
        int64_t stride = png_row_bytes(pw, bpp);
        memset(prev, 0, (size_t)stride);
        for (int64_t y = 0; y < ph; y++) {
            int filter = raw[at++];
            /* Checked once per row: the filter byte is the one thing in here that can be out of
             * range, and a wrong one would otherwise come out as a plausible wrong picture. */
            if (filter > 4) {
                snprintf(message, sizeof message, "image.decode_png: row %lld uses unknown filter %d", (long long)y,
                         filter);
                return bytes_result_err(message);
            }
            const uint8_t *in = raw + at;
            for (int64_t x = 0; x < stride; x++) {
                int left = x >= filter_unit ? cur[x - filter_unit] : 0;
                int up = prev[x];
                int up_left = x >= filter_unit ? prev[x - filter_unit] : 0;
                int v = in[x];
                switch (filter) {
                    case 1: v += left; break;
                    case 2: v += up; break;
                    case 3: v += (left + up) / 2; break;
                    case 4: v += paeth(left, up, up_left); break;
                    default: break;
                }
                cur[x] = (uint8_t)v;
            }
            at += (size_t)stride;
            int64_t oy = y0 + y * dy;
            for (int64_t x = 0; x < pw; x++) {
                uint8_t *px = out + ((oy * width) + x0 + x * dx) * out_channels;
                switch (colour) {
                    case 0: {
                        int g = png_sample(cur, x, depth);
                        uint8_t v = png_to_8(g, depth);
                        if (out_channels == 1) {
                            px[0] = v;
                        } else {
                            px[0] = px[1] = px[2] = v;
                            px[3] = g == trns_grey ? 0 : 255;
                        }
                        break;
                    }
                    case 2: {
                        int r = png_sample(cur, x * 3, depth), g = png_sample(cur, x * 3 + 1, depth);
                        int b = png_sample(cur, x * 3 + 2, depth);
                        px[0] = png_to_8(r, depth);
                        px[1] = png_to_8(g, depth);
                        px[2] = png_to_8(b, depth);
                        if (out_channels == 4) px[3] = (r == trns_r && g == trns_g && b == trns_b) ? 0 : 255;
                        break;
                    }
                    case 3: {
                        int index = png_sample(cur, x, depth);
                        if (index >= entries) {
                            snprintf(message, sizeof message,
                                     "image.decode_png: a pixel names palette entry %d of a palette of %d", index,
                                     entries);
                            return bytes_result_err(message);
                        }
                        px[0] = palette[index * 3];
                        px[1] = palette[index * 3 + 1];
                        px[2] = palette[index * 3 + 2];
                        if (out_channels == 4) px[3] = (size_t)index < trns_len ? trns[index] : 255;
                        break;
                    }
                    case 4: {
                        uint8_t g = png_to_8(png_sample(cur, x * 2, depth), depth);
                        px[0] = px[1] = px[2] = g;
                        px[3] = png_to_8(png_sample(cur, x * 2 + 1, depth), depth);
                        break;
                    }
                    default: {
                        for (int c = 0; c < 4; c++) px[c] = png_to_8(png_sample(cur, x * 4 + c, depth), depth);
                        break;
                    }
                }
            }
            uint8_t *swap = prev;
            prev = cur;
            cur = swap;
        }
    }
    return bytes_result_ok(out, out_len);
}

/* image.png_filtered_rows(data, width, height, channels) -> [byte]: what `encode_png` deflates.
 * Filter 0 on the first row and 2 (Up) on the rest, exactly as the Ziman form it replaced did --
 * `image.zm` says why only those two. */
static Value native_image_png_filtered_rows(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    size_t n = 0;
    const uint8_t *data = bytes_of(args[0], &n);
    int64_t width = args[1].as.i, height = args[2].as.i, channels = args[3].as.i;
    int64_t stride = width * channels;
    if (width <= 0 || height <= 0 || (int64_t)n < stride * height) {
        ziman_error("runtime", line, col, "image.encode_png: the image's data is shorter than its size says");
    }
    size_t out_len = (size_t)((stride + 1) * height);
    uint8_t *out = zalloc_atomic(out_len);
    uint8_t *o = out;
    for (int64_t y = 0; y < height; y++) {
        const uint8_t *row = data + y * stride;
        if (y == 0) {
            *o++ = 0;
            memcpy(o, row, (size_t)stride);
        } else {
            *o++ = 2;
            for (int64_t x = 0; x < stride; x++) o[x] = (uint8_t)(row[x] - row[x - stride]);
        }
        o += stride;
    }
    return bytes_value(out, out_len);
}

/* ---------------------------------------------------------------- JPEG: tables */

/* Where the nth coefficient of a block belongs in the 8x8, as `image.zm`'s `zigzag` held it. */
static const int zigzag[64] = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

/* `cos(k pi/16) sqrt(2)`, written as `image.zm` wrote it, digits and all. */
static const double aan_scale[8] = {
    1.0, 1.387039845, 1.306562965, 1.175875602, 1.0, 0.785694958, 0.541196100, 0.275899379,
};

#define HUFF_FAST 9

/* A Huffman table as F.2.2.3 builds it, plus a lookup on the next nine bits: most codes in a real
 * file are that short, and reading them a bit at a time was a fifth of the Ziman decoder. */
typedef struct {
    int defined;
    int min_code[17], max_code[17], first[17];
    uint8_t symbols[256];
    int count;
    uint8_t fast_len[1 << HUFF_FAST];
    uint8_t fast_symbol[1 << HUFF_FAST];
} Huffman;

static void huffman_build(Huffman *t, const int counts[17], const uint8_t *symbols, int total) {
    memset(t, 0, sizeof *t);
    t->defined = 1;
    t->count = total;
    memcpy(t->symbols, symbols, (size_t)total);
    int code = 0, k = 0;
    for (int length = 1; length <= 16; length++) {
        t->first[length] = k;
        t->min_code[length] = code;
        t->max_code[length] = counts[length] > 0 ? code + counts[length] - 1 : -1;
        if (length <= HUFF_FAST) {
            for (int i = 0; i < counts[length]; i++) {
                int c = code + i;
                /* A malformed table can give a code too wide for its length; it is left to the
                 * slow path, which reports it, rather than written out of bounds here. */
                if (c >= (1 << length) || k + i >= total) continue;
                int from = c << (HUFF_FAST - length), span = 1 << (HUFF_FAST - length);
                for (int j = 0; j < span; j++) {
                    /* First come first kept, which is what the length-by-length search answers
                     * when a malformed table lets two codes overlap. */
                    if (t->fast_len[from + j] != 0) continue;
                    t->fast_len[from + j] = (uint8_t)length;
                    t->fast_symbol[from + j] = symbols[k + i];
                }
            }
        }
        code += counts[length];
        k += counts[length];
        code *= 2;
    }
}

typedef struct {
    int id, h, v, tq;
    int td, ta;
    /* The block grid the buffer holds (padded out to whole MCUs), and the part of it that covers
     * the component's own samples -- a single-component scan walks only the second. */
    int blocks_wide, blocks_high;
    int real_wide, real_high;
    int16_t *coef;
    int predictor;
    int quant_latched;
    double quant[64];
} Component;

typedef struct {
    const uint8_t *data;
    size_t len;
    size_t pos;
    uint64_t buf;
    int count;   /* bits held in `buf`, top-aligned */
    int padding; /* how many of the lowest of those are zeros made up past the end of the data */
    int stopped; /* 0 reading; 1 at the end of the data; 2 at a marker; 3 a lone 0xFF at the end */
    int marker;
} Bits;

typedef struct {
    int width, height, ncomp, max_h, max_v, mcus_wide, mcus_high;
    int frame_seen, progressive, restart;
    int jfif, adobe, adobe_transform;
    Component comp[4];
    double quant[4][64];
    int quant_defined[4];
    Huffman dc[4], ac[4];
    int eobrun;
    char message[240];
} Jpeg;

static int jpeg_fail(Jpeg *j, const char *text) {
    snprintf(j->message, sizeof j->message, "image.decode_jpeg: %s", text);
    return 0;
}

/* ---------------------------------------------------------------- JPEG: the bit reader
 *
 * **Byte stuffing and markers, exactly as the Ziman reader handled them**: a `0xFF 0x00` is a data
 * byte, and any other byte after a `0xFF` is a marker, which ends the entropy-coded data. The
 * reader looks ahead -- it holds up to eight bytes -- so running into a marker is not yet an error:
 * it fills with zeros, counts them as padding, and refuses only when a code actually *consumes*
 * one. That is what lets a progressive scan end where its data does, and it makes a truncated file
 * fail at the same block the one-bit-at-a-time reader did. */

static void bits_start(Bits *b, const uint8_t *data, size_t len, size_t pos) {
    b->data = data;
    b->len = len;
    b->pos = pos;
    b->buf = 0;
    b->count = 0;
    b->padding = 0;
    b->stopped = 0;
    b->marker = 0;
}

static void bits_fill(Bits *b) {
    while (b->count <= 56) {
        unsigned byte = 0;
        if (b->stopped) {
            b->padding += 8;
        } else if (b->pos >= b->len) {
            b->stopped = 1;
            b->padding += 8;
        } else if (b->data[b->pos] == 0xFF) {
            if (b->pos + 1 >= b->len) {
                b->stopped = 3;
                b->padding += 8;
            } else if (b->data[b->pos + 1] == 0) {
                byte = 0xFF;
                b->pos += 2;
            } else {
                b->stopped = 2;
                b->marker = b->data[b->pos + 1];
                b->padding += 8;
            }
        } else {
            byte = b->data[b->pos++];
        }
        b->buf |= (uint64_t)byte << (56 - b->count);
        b->count += 8;
    }
}

/* The message for wanting a bit that is not there, by what the reader ran into. */
static int bits_starved(Jpeg *j, Bits *b) {
    if (b->stopped == 2) {
        snprintf(j->message, sizeof j->message,
                 "image.decode_jpeg: a marker (0xFF %02x) appears inside the scan, which means the data is truncated "
                 "or not what its frame header says",
                 b->marker);
        return 0;
    }
    if (b->stopped == 3) return jpeg_fail(j, "a 0xFF ends the data with nothing after it");
    return jpeg_fail(j, "the entropy-coded data ends inside a block");
}

static int bits_real(const Bits *b) { return b->count - b->padding; }

/* `n` bits (0 to 16), most significant first: the standard's RECEIVE. */
static int bits_take(Jpeg *j, Bits *b, int n, int *out) {
    if (n == 0) {
        *out = 0;
        return 1;
    }
    if (b->count < n) bits_fill(b);
    if (bits_real(b) < n) return bits_starved(j, b);
    *out = (int)(b->buf >> (64 - n));
    b->buf <<= n;
    b->count -= n;
    return 1;
}

static int huffman_decode(Jpeg *j, Bits *b, const Huffman *t, int *symbol) {
    if (b->count < 16) bits_fill(b);
    int peek = (int)(b->buf >> (64 - HUFF_FAST));
    int length = t->fast_len[peek];
    if (length > 0) {
        if (bits_real(b) < length) return bits_starved(j, b);
        b->buf <<= length;
        b->count -= length;
        *symbol = t->fast_symbol[peek];
        return 1;
    }
    /* The standard's own decoder, against `max_code`, for the long codes and for anything odd. */
    int code = 0;
    for (length = 1; length <= 16; length++) {
        if (bits_real(b) < length) return bits_starved(j, b);
        code = (int)(b->buf >> (64 - length));
        if (t->max_code[length] >= 0 && code <= t->max_code[length]) {
            int at = t->first[length] + code - t->min_code[length];
            if (at < 0 || at >= t->count) return jpeg_fail(j, "a Huffman code points outside its table");
            b->buf <<= length;
            b->count -= length;
            *symbol = t->symbols[at];
            return 1;
        }
    }
    return jpeg_fail(j, "a Huffman code is longer than 16 bits");
}

/* The standard's EXTEND: an `n`-bit value whose top half is positive and whose bottom half is the
 * negative range. */
static int extend(int value, int n) {
    if (n == 0) return 0;
    if (value < (1 << (n - 1))) return value - (1 << n) + 1;
    return value;
}

/* ---------------------------------------------------------------- JPEG: markers */

static int read_quant_tables(Jpeg *j, const uint8_t *d, size_t at, size_t end) {
    size_t p = at;
    while (p < end) {
        int spec = d[p];
        int id = spec & 15, wide = (spec >> 4) != 0;
        if (id > 3) return jpeg_fail(j, "a quantisation table id above 3");
        size_t size = wide ? 128 : 64;
        if (p + 1 + size > end) return jpeg_fail(j, "a quantisation table is truncated");
        for (int i = 0; i < 64; i++) {
            int value = wide ? d[p + 1 + i * 2] * 256 + d[p + 2 + i * 2] : d[p + 1 + i];
            /* The transform's scale folded in once per table, in `image.zm`'s order of operations,
             * which is what keeps the decoded bytes equal to that decoder's. */
            int natural = zigzag[i];
            j->quant[id][i] = (double)value * aan_scale[natural / 8] * aan_scale[natural - (natural / 8) * 8] * 0.125;
        }
        j->quant_defined[id] = 1;
        p += 1 + size;
    }
    return 1;
}

static int read_huffman_tables(Jpeg *j, const uint8_t *d, size_t at, size_t end) {
    size_t p = at;
    while (p < end) {
        if (p + 17 > end) return jpeg_fail(j, "a Huffman table header is truncated");
        int spec = d[p];
        int id = spec & 15, is_ac = (spec >> 4) != 0;
        if (id > 3) return jpeg_fail(j, "a Huffman table id above 3");
        int counts[17] = {0};
        int total = 0;
        for (int length = 1; length <= 16; length++) {
            counts[length] = d[p + length];
            total += counts[length];
        }
        if (total > 256) return jpeg_fail(j, "a Huffman table holds more than 256 symbols");
        if (p + 17 + (size_t)total > end) return jpeg_fail(j, "a Huffman table's symbols are truncated");
        huffman_build(is_ac ? &j->ac[id] : &j->dc[id], counts, d + p + 17, total);
        p += 17 + (size_t)total;
    }
    return 1;
}

static int read_frame_header(Jpeg *j, const uint8_t *d, size_t at, size_t end, int64_t max_pixels) {
    if (j->frame_seen) return jpeg_fail(j, "a second frame header");
    if (at + 6 > end) return jpeg_fail(j, "the frame header is truncated");
    int precision = d[at];
    if (precision != 8) {
        snprintf(j->message, sizeof j->message, "image.decode_jpeg: %d-bit samples, and this reads 8-bit", precision);
        return 0;
    }
    j->height = d[at + 1] * 256 + d[at + 2];
    j->width = d[at + 3] * 256 + d[at + 4];
    if (j->width <= 0 || j->height <= 0) return jpeg_fail(j, "the frame header says the image has no pixels");
    if ((int64_t)j->width * j->height > max_pixels) {
        snprintf(j->message, sizeof j->message, "image.decode_jpeg: %dx%d is more than the %lld pixels allowed",
                 j->width, j->height, (long long)max_pixels);
        return 0;
    }
    if ((int64_t)j->width * j->height * 3 > 2147483647) {
        return jpeg_fail(j, "the picture is larger than a [byte] can hold");
    }
    int count = d[at + 5];
    if (count != 1 && count != 3 && count != 4) {
        snprintf(j->message, sizeof j->message,
                 "image.decode_jpeg: %d components -- this reads grey (1), YCbCr or RGB (3), and CMYK or YCCK (4)",
                 count);
        return 0;
    }
    if (at + 6 + (size_t)count * 3 > end) return jpeg_fail(j, "the frame header's component list is truncated");
    j->ncomp = count;
    j->max_h = 1;
    j->max_v = 1;
    for (int i = 0; i < count; i++) {
        size_t base = at + 6 + (size_t)i * 3;
        Component *c = &j->comp[i];
        memset(c, 0, sizeof *c);
        c->id = d[base];
        c->h = d[base + 1] >> 4;
        c->v = d[base + 1] & 15;
        c->tq = d[base + 2];
        if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4) {
            return jpeg_fail(j, "a component's sampling factors are out of range");
        }
        if (c->tq > 3) return jpeg_fail(j, "a component names a quantisation table id above 3");
        if (c->h > j->max_h) j->max_h = c->h;
        if (c->v > j->max_v) j->max_v = c->v;
    }
    j->mcus_wide = (j->width + j->max_h * 8 - 1) / (j->max_h * 8);
    j->mcus_high = (j->height + j->max_v * 8 - 1) / (j->max_v * 8);
    for (int i = 0; i < count; i++) {
        Component *c = &j->comp[i];
        c->blocks_wide = j->mcus_wide * c->h;
        c->blocks_high = j->mcus_high * c->v;
        int samples_wide = (j->width * c->h + j->max_h - 1) / j->max_h;
        int samples_high = (j->height * c->v + j->max_v - 1) / j->max_v;
        c->real_wide = (samples_wide + 7) / 8;
        c->real_high = (samples_high + 7) / 8;
        size_t n = (size_t)c->blocks_wide * c->blocks_high * 64;
        c->coef = zalloc_atomic(n * sizeof(int16_t));
        memset(c->coef, 0, n * sizeof(int16_t));
    }
    j->frame_seen = 1;
    return 1;
}

/* ---------------------------------------------------------------- JPEG: one block of one scan */

typedef struct {
    int ss, se, ah, al;
} ScanBand;

/* A sequential block: a DC difference, then the AC coefficients as runs of zeros and values -- the
 * Ziman decoder's `decode_block`, storing the quantised values rather than multiplying them out. */
static int decode_sequential(Jpeg *j, Bits *b, Component *c, int16_t *block) {
    int t;
    if (!huffman_decode(j, b, &j->dc[c->td], &t)) return 0;
    if (t > 15) return jpeg_fail(j, "a DC coefficient claims more than 15 bits");
    int bits;
    if (!bits_take(j, b, t, &bits)) return 0;
    c->predictor += extend(bits, t);
    block[0] = (int16_t)c->predictor;
    const Huffman *ac = &j->ac[c->ta];
    int k = 1;
    while (k < 64) {
        int rs;
        if (!huffman_decode(j, b, ac, &rs)) return 0;
        int run = rs >> 4, size = rs & 15;
        if (size == 0) {
            if (run != 15) break; /* end of block: everything above here is zero */
            k += 16;
        } else {
            k += run;
            if (k > 63) return jpeg_fail(j, "a block's coefficients run past its end");
            if (!bits_take(j, b, size, &bits)) return 0;
            block[k] = (int16_t)extend(bits, size);
            k++;
        }
    }
    return 1;
}

/* G.1.2.1: a progressive DC scan, first pass or refinement. */
static int decode_dc_progressive(Jpeg *j, Bits *b, Component *c, int16_t *block, const ScanBand *s) {
    int bits;
    if (s->ah == 0) {
        int t;
        if (!huffman_decode(j, b, &j->dc[c->td], &t)) return 0;
        if (t > 15) return jpeg_fail(j, "a DC coefficient claims more than 15 bits");
        if (!bits_take(j, b, t, &bits)) return 0;
        c->predictor += extend(bits, t);
        block[0] = (int16_t)(c->predictor * (1 << s->al));
    } else {
        if (!bits_take(j, b, 1, &bits)) return 0;
        if (bits) block[0] = (int16_t)(block[0] | (1 << s->al));
    }
    return 1;
}

/* G.1.2.2: the first pass over a band of AC coefficients, with end-of-band runs that can cover
 * many blocks at once. */
static int decode_ac_first(Jpeg *j, Bits *b, Component *c, int16_t *block, const ScanBand *s) {
    if (j->eobrun > 0) {
        j->eobrun--;
        return 1;
    }
    const Huffman *ac = &j->ac[c->ta];
    for (int k = s->ss; k <= s->se; k++) {
        int rs, bits;
        if (!huffman_decode(j, b, ac, &rs)) return 0;
        int run = rs >> 4, size = rs & 15;
        if (size == 0) {
            if (run < 15) {
                j->eobrun = (1 << run) - 1;
                if (run > 0) {
                    if (!bits_take(j, b, run, &bits)) return 0;
                    j->eobrun += bits;
                }
                break;
            }
            k += 15;
        } else {
            k += run;
            if (k > s->se) return jpeg_fail(j, "a block's coefficients run past the end of its band");
            if (!bits_take(j, b, size, &bits)) return 0;
            block[k] = (int16_t)(extend(bits, size) * (1 << s->al));
        }
    }
    return 1;
}

/* One correction bit for a coefficient an earlier pass already made non-zero. */
static int refine_one(Jpeg *j, Bits *b, int16_t *coef, int p1, int m1) {
    int bit;
    if (!bits_take(j, b, 1, &bit)) return 0;
    if (bit && (*coef & p1) == 0) *coef = (int16_t)(*coef + (*coef >= 0 ? p1 : m1));
    return 1;
}

/* G.1.2.3: an AC refinement pass -- the algorithm libjpeg's `decode_mcu_AC_refine` writes, which is
 * the one every decoder transcribes, because the standard describes it only by its encoder. */
static int decode_ac_refine(Jpeg *j, Bits *b, Component *c, int16_t *block, const ScanBand *s) {
    int p1 = 1 << s->al, m1 = -(1 << s->al);
    const Huffman *ac = &j->ac[c->ta];
    int k = s->ss;
    if (j->eobrun == 0) {
        for (; k <= s->se; k++) {
            int rs, value = 0, bits;
            if (!huffman_decode(j, b, ac, &rs)) return 0;
            int run = rs >> 4, size = rs & 15;
            if (size != 0) {
                if (size != 1) return jpeg_fail(j, "a refinement pass gives a coefficient more than one bit");
                if (!bits_take(j, b, 1, &bits)) return 0;
                value = bits ? p1 : m1;
            } else if (run != 15) {
                j->eobrun = 1 << run;
                if (run > 0) {
                    if (!bits_take(j, b, run, &bits)) return 0;
                    j->eobrun += bits;
                }
                break;
            }
            while (k <= s->se) {
                int16_t *coef = &block[k];
                if (*coef != 0) {
                    if (!refine_one(j, b, coef, p1, m1)) return 0;
                } else {
                    if (run == 0) break;
                    run--;
                }
                k++;
            }
            if (value != 0 && k <= s->se) block[k] = (int16_t)value;
        }
    }
    if (j->eobrun > 0) {
        for (; k <= s->se; k++) {
            if (block[k] != 0 && !refine_one(j, b, &block[k], p1, m1)) return 0;
        }
        j->eobrun--;
    }
    return 1;
}

static int decode_one(Jpeg *j, Bits *b, Component *c, int bx, int by, const ScanBand *s) {
    int16_t *block = c->coef + ((size_t)by * c->blocks_wide + bx) * 64;
    if (!j->progressive) return decode_sequential(j, b, c, block);
    if (s->ss == 0) return decode_dc_progressive(j, b, c, block, s);
    if (s->ah == 0) return decode_ac_first(j, b, c, block, s);
    return decode_ac_refine(j, b, c, block, s);
}

/* **A restart marker is a resynchronisation point**: the reader drops what it holds, the DC
 * predictors and the end-of-band run go back to zero, and decoding carries on after the marker. */
static int take_restart(Jpeg *j, Bits *b, Component **in_scan, int ns) {
    size_t at = b->pos;
    while (at + 1 < b->len && b->data[at] == 0xFF && b->data[at + 1] == 0xFF) at++;
    if (at + 1 >= b->len) return jpeg_fail(j, "the data ends where a restart marker was expected");
    int marker = b->data[at + 1];
    if (b->data[at] != 0xFF || marker < 0xD0 || marker > 0xD7) {
        snprintf(j->message, sizeof j->message,
                 "image.decode_jpeg: expected a restart marker at %zu and found 0x%02x", at, marker);
        return 0;
    }
    bits_start(b, b->data, b->len, at + 2);
    for (int i = 0; i < ns; i++) in_scan[i]->predictor = 0;
    j->eobrun = 0;
    return 1;
}

/* One scan, from its header to the end of its entropy-coded data. Answers where reading stopped,
 * which is at or before the marker that follows -- or 0 for a failure, with `j->message` set. */
static size_t read_scan(Jpeg *j, const uint8_t *d, size_t len, size_t at, size_t end) {
    if (!j->frame_seen) {
        jpeg_fail(j, "a scan before any frame header");
        return 0;
    }
    if (at + 1 > end) {
        jpeg_fail(j, "the scan header is truncated");
        return 0;
    }
    int ns = d[at];
    if (ns < 1 || ns > 4 || at + 1 + (size_t)ns * 2 + 3 > end) {
        jpeg_fail(j, "the scan header's component list is truncated or empty");
        return 0;
    }
    Component *in_scan[4];
    for (int i = 0; i < ns; i++) {
        int id = d[at + 1 + i * 2], tables = d[at + 2 + i * 2];
        Component *found = NULL;
        for (int k = 0; k < j->ncomp; k++) {
            if (j->comp[k].id == id) found = &j->comp[k];
        }
        if (found == NULL) {
            snprintf(j->message, sizeof j->message,
                     "image.decode_jpeg: the scan names component %d, which the frame header does not", id);
            return 0;
        }
        found->td = tables >> 4;
        found->ta = tables & 15;
        if (found->td > 3 || found->ta > 3) {
            jpeg_fail(j, "a scan names a Huffman table id above 3");
            return 0;
        }
        /* The quantisation table is the one in force at the component's first scan -- libjpeg's
         * rule, since a progressive file may redefine a table between scans. */
        if (!found->quant_latched) {
            if (!j->quant_defined[found->tq]) {
                snprintf(j->message, sizeof j->message,
                         "image.decode_jpeg: component %d names a quantisation table that was never defined",
                         found->id);
                return 0;
            }
            memcpy(found->quant, j->quant[found->tq], sizeof found->quant);
            found->quant_latched = 1;
        }
        in_scan[i] = found;
    }
    size_t band_at = at + 1 + (size_t)ns * 2;
    ScanBand s = {d[band_at], d[band_at + 1], d[band_at + 2] >> 4, d[band_at + 2] & 15};
    if (j->progressive) {
        int bad = s.ss > s.se || s.se > 63 || s.al > 13 || (s.ss == 0 && s.se != 0) || (s.ss > 0 && ns != 1);
        if (bad) {
            jpeg_fail(j, "a progressive scan's band or bit position is not one the standard allows");
            return 0;
        }
    }
    for (int i = 0; i < ns; i++) {
        Component *c = in_scan[i];
        int dc_used = !j->progressive || (s.ss == 0 && s.ah == 0);
        int ac_used = !j->progressive || s.ss > 0;
        if ((dc_used && !j->dc[c->td].defined) || (ac_used && !j->ac[c->ta].defined)) {
            jpeg_fail(j, "a scan names a Huffman table that was never defined");
            return 0;
        }
        c->predictor = 0;
    }
    j->eobrun = 0;

    Bits b;
    bits_start(&b, d, len, end);
    if (ns == 1) {
        /* **A one-component scan is not interleaved**, so its unit is a single block in raster
         * order over the component's own grid, whatever its sampling factors say. */
        Component *c = in_scan[0];
        int64_t total = (int64_t)c->real_wide * c->real_high;
        for (int64_t n = 0; n < total; n++) {
            if (j->restart > 0 && n > 0 && n % j->restart == 0 && !take_restart(j, &b, in_scan, ns)) return 0;
            if (!decode_one(j, &b, c, (int)(n % c->real_wide), (int)(n / c->real_wide), &s)) return 0;
        }
    } else {
        int64_t total = (int64_t)j->mcus_wide * j->mcus_high;
        for (int64_t n = 0; n < total; n++) {
            if (j->restart > 0 && n > 0 && n % j->restart == 0 && !take_restart(j, &b, in_scan, ns)) return 0;
            int mx = (int)(n % j->mcus_wide), my = (int)(n / j->mcus_wide);
            for (int i = 0; i < ns; i++) {
                Component *c = in_scan[i];
                for (int by = 0; by < c->v; by++) {
                    for (int bx = 0; bx < c->h; bx++) {
                        if (!decode_one(j, &b, c, mx * c->h + bx, my * c->v + by, &s)) return 0;
                    }
                }
            }
        }
    }
    return b.pos > end ? b.pos : end;
}

/* ---------------------------------------------------------------- JPEG: samples and pixels */

static uint8_t clamp_sample(double value) {
    if (value <= 0.0) return 0;
    if (value >= 255.0) return 255;
    return (uint8_t)(int)value;
}

/* `image.zm`'s `idct_block`, statement for statement: AAN's transform as `jidctflt.c` writes it,
 * columns then rows, with both cheap exits -- a flat block, and a column whose AC terms are all
 * zero. The two forms agreeing to the byte is what this file's opening comment claims. */
static void idct_block(const double *coefficients, uint8_t *out, int stride) {
    int flat = 1;
    for (int i = 1; i < 64; i++) {
        if (coefficients[i] != 0.0) {
            flat = 0;
            break;
        }
    }
    if (flat) {
        uint8_t value = clamp_sample(coefficients[0] + 128.5);
        for (int y = 0; y < 8; y++) memset(out + y * stride, value, 8);
        return;
    }
    double work[64];
    for (int col = 0; col < 8; col++) {
        const double *c = coefficients;
        if (c[8 + col] == 0.0 && c[16 + col] == 0.0 && c[24 + col] == 0.0 && c[32 + col] == 0.0 &&
            c[40 + col] == 0.0 && c[48 + col] == 0.0 && c[56 + col] == 0.0) {
            for (int row = 0; row < 8; row++) work[row * 8 + col] = c[col];
            continue;
        }
        double tmp0 = c[col], tmp1 = c[16 + col], tmp2 = c[32 + col], tmp3 = c[48 + col];
        double tmp10 = tmp0 + tmp2;
        double tmp11 = tmp0 - tmp2;
        double tmp13 = tmp1 + tmp3;
        double tmp12 = (tmp1 - tmp3) * 1.414213562 - tmp13;
        double even0 = tmp10 + tmp13, even3 = tmp10 - tmp13;
        double even1 = tmp11 + tmp12, even2 = tmp11 - tmp12;
        double odd4 = c[8 + col], odd5 = c[24 + col], odd6 = c[40 + col], odd7 = c[56 + col];
        double z13 = odd6 + odd5, z10 = odd6 - odd5, z11 = odd4 + odd7, z12 = odd4 - odd7;
        double out7 = z11 + z13;
        double out11 = (z11 - z13) * 1.414213562;
        double z5 = (z10 + z12) * 1.847759065;
        double out10 = 1.082392200 * z12 - z5;
        double out12 = 0.0 - 2.613125930 * z10 + z5;
        double out6 = out12 - out7;
        double out5 = out11 - out6;
        double out4 = out10 + out5;
        work[col] = even0 + out7;
        work[56 + col] = even0 - out7;
        work[8 + col] = even1 + out6;
        work[48 + col] = even1 - out6;
        work[16 + col] = even2 + out5;
        work[40 + col] = even2 - out5;
        work[32 + col] = even3 + out4;
        work[24 + col] = even3 - out4;
    }
    for (int row = 0; row < 8; row++) {
        const double *w = work + row * 8;
        double tmp0 = w[0], tmp1 = w[2], tmp2 = w[4], tmp3 = w[6];
        double tmp10 = tmp0 + tmp2;
        double tmp11 = tmp0 - tmp2;
        double tmp13 = tmp1 + tmp3;
        double tmp12 = (tmp1 - tmp3) * 1.414213562 - tmp13;
        double even0 = tmp10 + tmp13, even3 = tmp10 - tmp13;
        double even1 = tmp11 + tmp12, even2 = tmp11 - tmp12;
        double odd4 = w[1], odd5 = w[3], odd6 = w[5], odd7 = w[7];
        double z13 = odd6 + odd5, z10 = odd6 - odd5, z11 = odd4 + odd7, z12 = odd4 - odd7;
        double out7 = z11 + z13;
        double out11 = (z11 - z13) * 1.414213562;
        double z5 = (z10 + z12) * 1.847759065;
        double out10 = 1.082392200 * z12 - z5;
        double out12 = 0.0 - 2.613125930 * z10 + z5;
        double out6 = out12 - out7;
        double out5 = out11 - out6;
        double out4 = out10 + out5;
        uint8_t *o = out + row * stride;
        o[0] = clamp_sample(even0 + out7 + 128.5);
        o[7] = clamp_sample(even0 - out7 + 128.5);
        o[1] = clamp_sample(even1 + out6 + 128.5);
        o[6] = clamp_sample(even1 - out6 + 128.5);
        o[2] = clamp_sample(even2 + out5 + 128.5);
        o[5] = clamp_sample(even2 - out5 + 128.5);
        o[4] = clamp_sample(even3 + out4 + 128.5);
        o[3] = clamp_sample(even3 - out4 + 128.5);
    }
}

/* One component's samples at the resolution it was written at: every block dequantised and
 * transformed. */
static uint8_t *component_plane(const Component *c) {
    int stride = c->blocks_wide * 8;
    uint8_t *plane = zalloc_atomic((size_t)stride * c->blocks_high * 8);
    double coefficients[64];
    for (int by = 0; by < c->blocks_high; by++) {
        for (int bx = 0; bx < c->blocks_wide; bx++) {
            const int16_t *block = c->coef + ((size_t)by * c->blocks_wide + bx) * 64;
            memset(coefficients, 0, sizeof coefficients);
            coefficients[0] = (double)block[0] * c->quant[0];
            for (int k = 1; k < 64; k++) {
                if (block[k] != 0) coefficients[zigzag[k]] = (double)block[k] * c->quant[k];
            }
            idct_block(coefficients, plane + (size_t)by * 8 * stride + (size_t)bx * 8, stride);
        }
    }
    return plane;
}

/* What the components are, decided in libjpeg's order: a JFIF marker means YCbCr (JFIF allows
 * nothing else), then the Adobe marker's transform flag, then the component ids for three (`R`,
 * `G`, `B` is RGB) -- else YCbCr for three and CMYK for four. */
enum { MODEL_GREY, MODEL_YCBCR, MODEL_RGB, MODEL_CMYK, MODEL_YCCK };

static int colour_model(const Jpeg *j) {
    if (j->ncomp == 1) return MODEL_GREY;
    if (j->ncomp == 3) {
        if (j->jfif) return MODEL_YCBCR;
        if (j->adobe) return j->adobe_transform == 0 ? MODEL_RGB : MODEL_YCBCR;
        if (j->comp[0].id == 'R' && j->comp[1].id == 'G' && j->comp[2].id == 'B') return MODEL_RGB;
        return MODEL_YCBCR;
    }
    return j->adobe && j->adobe_transform == 2 ? MODEL_YCCK : MODEL_CMYK;
}

/* An ink and the black over it, as the light left: `(255 - ink)(255 - black) / 255`, rounded. */
static uint8_t under_ink(int ink, int black) {
    return (uint8_t)(((255 - ink) * (255 - black) + 127) / 255);
}

/* The planes as pixels: each component upsampled to the image's size -- nearest-neighbour, the
 * standard's own informative choice and the Ziman decoder's -- and converted.
 *
 * **CMYK is the one place a convention decides the answer.** Photoshop writes an Adobe marker and
 * stores every ink *inverted* (255 is no ink), and since it is the program that writes almost
 * every CMYK JPEG there is, a file with that marker is read that way; one without is read as plain
 * ink. YCCK is the same inks with the first three run through YCbCr, which only Adobe writes. */
static uint8_t *assemble(const Jpeg *j, uint8_t **planes, int *channels_out) {
    int model = colour_model(j);
    int channels = model == MODEL_GREY ? 1 : 3;
    *channels_out = channels;
    uint8_t *out = zalloc_atomic((size_t)j->width * j->height * channels);
    int stride[4], row_of[4];
    for (int y = 0; y < j->height; y++) {
        for (int i = 0; i < j->ncomp; i++) {
            stride[i] = j->comp[i].blocks_wide * 8;
            row_of[i] = (y * j->comp[i].v / j->max_v) * stride[i];
        }
        uint8_t *o = out + (size_t)y * j->width * channels;
        for (int x = 0; x < j->width; x++) {
            int s[4];
            for (int i = 0; i < j->ncomp; i++) s[i] = planes[i][row_of[i] + x * j->comp[i].h / j->max_h];
            switch (model) {
                case MODEL_GREY:
                    o[x] = (uint8_t)s[0];
                    break;
                case MODEL_RGB:
                    o[x * 3] = (uint8_t)s[0];
                    o[x * 3 + 1] = (uint8_t)s[1];
                    o[x * 3 + 2] = (uint8_t)s[2];
                    break;
                case MODEL_YCBCR:
                case MODEL_YCCK: {
                    /* JFIF's conversion, BT.601 with full-range luma, truncating as `image.zm` did. */
                    double luma = (double)s[0];
                    double cb = (double)(s[1] - 128);
                    double cr = (double)(s[2] - 128);
                    uint8_t r = clamp_sample(luma + 1.402 * cr);
                    uint8_t g = clamp_sample(luma - 0.344136 * cb - 0.714136 * cr);
                    uint8_t b = clamp_sample(luma + 1.772 * cb);
                    if (model == MODEL_YCBCR) {
                        o[x * 3] = r;
                        o[x * 3 + 1] = g;
                        o[x * 3 + 2] = b;
                    } else {
                        /* The YCC planes decode to the inverted inks' complement, and black is
                         * stored inverted as Adobe stores it: libjpeg's ycck_cmyk_convert then
                         * the Adobe inversion, in one step. */
                        o[x * 3] = under_ink(r, 255 - s[3]);
                        o[x * 3 + 1] = under_ink(g, 255 - s[3]);
                        o[x * 3 + 2] = under_ink(b, 255 - s[3]);
                    }
                    break;
                }
                default: {
                    int inverted = j->adobe;
                    int k = inverted ? 255 - s[3] : s[3];
                    for (int c = 0; c < 3; c++) o[x * 3 + c] = under_ink(inverted ? 255 - s[c] : s[c], k);
                    break;
                }
            }
        }
    }
    return out;
}

/* image.jpeg_decode_raw(data, max_pixels) -> Result<[byte], string>: the pixels, one channel for a
 * grey file and three for anything else. `image.zm` reads the size from the frame header. */
static Value native_image_jpeg_decode(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    size_t len = 0;
    const uint8_t *d = bytes_of(args[0], &len);
    int64_t max_pixels = args[1].as.i;
    /* **Not atomic**: the component buffers are reached only through this struct, so the
     * collector has to scan it to keep them. */
    Jpeg *j = ziman_xmalloc(sizeof *j);
    memset(j, 0, sizeof *j);
    if (len < 4 || d[0] != 0xFF || d[1] != 0xD8) return bytes_result_err("image.decode_jpeg: not a JPEG (no SOI marker)");
    size_t at = 2;
    int scans = 0, ended = 0;
    while (!ended && at + 4 <= len) {
        if (d[at] != 0xFF) {
            /* Between scans a writer may leave stray bytes; a scan's end is wherever its data
             * stopped, so the next marker is searched for rather than expected. Before the first
             * scan there is no excuse, and it is the Ziman decoder's error. */
            if (scans == 0) {
                snprintf(j->message, sizeof j->message, "image.decode_jpeg: expected a marker at %zu", at);
                return bytes_result_err(j->message);
            }
            at++;
            continue;
        }
        int marker = d[at + 1];
        if (marker == 0xFF) {
            at++;
            continue;
        }
        if (marker == 0xD9) {
            ended = 1;
            break;
        }
        if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7) || marker == 0x00) {
            at += 2;
            continue;
        }
        size_t length = (size_t)d[at + 2] * 256 + d[at + 3];
        size_t body = at + 4, end = at + 2 + length;
        if (length < 2 || end > len) {
            snprintf(j->message, sizeof j->message, "image.decode_jpeg: the segment at %zu is truncated", at);
            return bytes_result_err(j->message);
        }
        int ok = 1;
        if (marker == 0xC0 || marker == 0xC1 || marker == 0xC2) {
            /* SOF0, SOF1 and SOF2: baseline, extended sequential and progressive, Huffman-coded. */
            j->progressive = marker == 0xC2;
            ok = read_frame_header(j, d, body, end, max_pixels);
        } else if (marker == 0xC9 || marker == 0xCA || marker == 0xCD || marker == 0xCE) {
            return bytes_result_err("image.decode_jpeg: this JPEG is arithmetic-coded, and this reads Huffman");
        } else if (marker >= 0xC3 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
            snprintf(j->message, sizeof j->message,
                     "image.decode_jpeg: SOF marker 0x%02x is a mode this does not read (baseline, extended and "
                     "progressive Huffman are)",
                     marker);
            return bytes_result_err(j->message);
        } else if (marker == 0xDB) {
            ok = read_quant_tables(j, d, body, end);
        } else if (marker == 0xC4) {
            ok = read_huffman_tables(j, d, body, end);
        } else if (marker == 0xDD) {
            if (body + 2 > end) return bytes_result_err("image.decode_jpeg: the restart-interval segment is truncated");
            j->restart = d[body] * 256 + d[body + 1];
        } else if (marker == 0xE0) {
            if (end - body >= 5 && memcmp(d + body, "JFIF", 5) == 0) j->jfif = 1;
        } else if (marker == 0xEE) {
            /* APP14 "Adobe": the last byte says what the components are. */
            if (end - body >= 12 && memcmp(d + body, "Adobe", 5) == 0) {
                j->adobe = 1;
                j->adobe_transform = d[body + 11];
            }
        } else if (marker == 0xDA) {
            size_t stopped = read_scan(j, d, len, body, end);
            if (stopped == 0) return bytes_result_err(j->message);
            scans++;
            at = stopped;
            /* A sequential file is one pass over every component, so it is finished once each has
             * been in a scan; anything after that is not needed to draw it. */
            continue;
        }
        if (!ok) return bytes_result_err(j->message);
        at = end;
    }
    if (scans == 0) return bytes_result_err("image.decode_jpeg: no scan found");
    uint8_t *planes[4];
    for (int i = 0; i < j->ncomp; i++) {
        if (!j->comp[i].quant_latched) {
            snprintf(j->message, sizeof j->message, "image.decode_jpeg: component %d is in no scan", j->comp[i].id);
            return bytes_result_err(j->message);
        }
        planes[i] = component_plane(&j->comp[i]);
    }
    int channels = 0;
    uint8_t *out = assemble(j, planes, &channels);
    return bytes_result_ok(out, (size_t)j->width * j->height * channels);
}

/* ---------------------------------------------------------------- JPEG: the encoder
 *
 * Baseline, as every reader reads: JFIF, 8-bit, Huffman with the standard's own example tables
 * (Annex K.3, which libjpeg also writes by default), the quality scale libjpeg made the convention
 * -- 50 is the Annex K tables as printed, 100 is all ones -- and 4:2:0 chroma for a colour
 * picture, which is what a camera writes and what makes a photograph half the size of 4:4:4. */

static const uint8_t luma_quant[64] = {
    16, 11, 10, 16, 24,  40,  51,  61,  12, 12, 14, 19, 26,  58,  60,  55,
    14, 13, 16, 24, 40,  57,  69,  56,  14, 17, 22, 29, 51,  87,  80,  62,
    18, 22, 37, 56, 68,  109, 103, 77,  24, 35, 55, 64, 81,  104, 113, 92,
    49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99,
};

static const uint8_t chroma_quant[64] = {
    17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99, 24, 26, 56, 99, 99, 99,
    99, 99, 47, 66, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
};

static const uint8_t dc_luma_counts[16] = {0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0};
static const uint8_t dc_luma_symbols[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
static const uint8_t dc_chroma_counts[16] = {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0};
static const uint8_t dc_chroma_symbols[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
static const uint8_t ac_luma_counts[16] = {0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d};
static const uint8_t ac_luma_symbols[162] = {
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71,
    0x14, 0x32, 0x81, 0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72,
    0x82, 0x09, 0x0a, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37,
    0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59,
    0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x83,
    0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3,
    0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
    0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
    0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa,
};
static const uint8_t ac_chroma_counts[16] = {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77};
static const uint8_t ac_chroma_symbols[162] = {
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22,
    0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1,
    0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36,
    0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58,
    0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a,
    0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9a,
    0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba,
    0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
    0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa,
};

typedef struct {
    uint16_t code[256];
    uint8_t size[256];
} Encoding;

static void encoding_build(Encoding *e, const uint8_t counts[16], const uint8_t *symbols) {
    memset(e, 0, sizeof *e);
    int code = 0, k = 0;
    for (int length = 1; length <= 16; length++) {
        for (int i = 0; i < counts[length - 1]; i++) {
            e->code[symbols[k]] = (uint16_t)code;
            e->size[symbols[k]] = (uint8_t)length;
            code++;
            k++;
        }
        code <<= 1;
    }
}

typedef struct {
    uint8_t *data;
    size_t len, cap;
    uint32_t acc;
    int bits;
} Writer;

static void put_byte(Writer *w, uint8_t byte) {
    if (w->len == w->cap) {
        size_t cap = w->cap * 2;
        uint8_t *bigger = zalloc_atomic(cap);
        memcpy(bigger, w->data, w->len);
        w->data = bigger;
        w->cap = cap;
    }
    w->data[w->len++] = byte;
}

static void put_u16(Writer *w, int v) {
    put_byte(w, (uint8_t)(v >> 8));
    put_byte(w, (uint8_t)v);
}

/* Entropy-coded bits, most significant first, with a zero stuffed after every 0xFF. */
static void put_bits(Writer *w, uint32_t value, int count) {
    for (int i = count - 1; i >= 0; i--) {
        w->acc = (w->acc << 1) | ((value >> i) & 1);
        if (++w->bits == 8) {
            put_byte(w, (uint8_t)w->acc);
            if ((w->acc & 0xFF) == 0xFF) put_byte(w, 0);
            w->acc = 0;
            w->bits = 0;
        }
    }
}

/* The last byte filled with one-bits, as the standard asks, so a reader never mistakes the fill
 * for a code. */
static void flush_bits(Writer *w) {
    while (w->bits != 0) put_bits(w, 1, 1);
}

static void put_huffman_table(Writer *w, int class_and_id, const uint8_t counts[16], const uint8_t *symbols) {
    int total = 0;
    for (int i = 0; i < 16; i++) total += counts[i];
    put_byte(w, 0xFF);
    put_byte(w, 0xC4);
    put_u16(w, 2 + 1 + 16 + total);
    put_byte(w, (uint8_t)class_and_id);
    for (int i = 0; i < 16; i++) put_byte(w, counts[i]);
    for (int i = 0; i < total; i++) put_byte(w, symbols[i]);
}

static int magnitude_bits(int v) {
    int a = v < 0 ? -v : v, n = 0;
    while (a > 0) {
        n++;
        a >>= 1;
    }
    return n;
}

/* cos((2x + 1) u pi / 16), with the 1/sqrt(2) of u == 0 folded in. */
static double dct_basis[8][8];

static void dct_init(void) {
    for (int u = 0; u < 8; u++) {
        for (int x = 0; x < 8; x++) {
            double c = cos((2.0 * x + 1.0) * u * 3.14159265358979323846 / 16.0);
            dct_basis[u][x] = u == 0 ? c / sqrt(2.0) : c;
        }
    }
}

/* One block: the forward DCT by its definition (separable, so 1,024 multiplies -- nothing, in C),
 * quantised with rounding to nearest, then Huffman-coded against the running DC predictor. */
static void encode_block(Writer *w, const double samples[64], const int quant[64], int *predictor,
                         const Encoding *dc, const Encoding *ac) {
    double rows[64], coefficient[64];
    for (int y = 0; y < 8; y++) {
        for (int u = 0; u < 8; u++) {
            double sum = 0.0;
            for (int x = 0; x < 8; x++) sum += samples[y * 8 + x] * dct_basis[u][x];
            rows[y * 8 + u] = sum;
        }
    }
    for (int u = 0; u < 8; u++) {
        for (int v = 0; v < 8; v++) {
            double sum = 0.0;
            for (int y = 0; y < 8; y++) sum += rows[y * 8 + u] * dct_basis[v][y];
            coefficient[v * 8 + u] = sum / 4.0;
        }
    }
    int q[64];
    for (int k = 0; k < 64; k++) {
        double scaled = coefficient[zigzag[k]] / quant[k];
        q[k] = (int)(scaled < 0 ? scaled - 0.5 : scaled + 0.5);
    }
    int diff = q[0] - *predictor;
    *predictor = q[0];
    int size = magnitude_bits(diff);
    put_bits(w, dc->code[size], dc->size[size]);
    if (size > 0) put_bits(w, (uint32_t)(diff < 0 ? diff - 1 : diff) & ((1u << size) - 1), size);
    int run = 0;
    for (int k = 1; k < 64; k++) {
        if (q[k] == 0) {
            run++;
            continue;
        }
        while (run > 15) {
            put_bits(w, ac->code[0xF0], ac->size[0xF0]);
            run -= 16;
        }
        size = magnitude_bits(q[k]);
        int symbol = (run << 4) | size;
        put_bits(w, ac->code[symbol], ac->size[symbol]);
        put_bits(w, (uint32_t)(q[k] < 0 ? q[k] - 1 : q[k]) & ((1u << size) - 1), size);
        run = 0;
    }
    if (run > 0) put_bits(w, ac->code[0x00], ac->size[0x00]);
}

static void scaled_table(int out[64], const uint8_t base[64], int quality) {
    int scale = quality < 50 ? 5000 / quality : 200 - quality * 2;
    for (int k = 0; k < 64; k++) {
        int v = (base[zigzag[k]] * scale + 50) / 100;
        out[k] = v < 1 ? 1 : (v > 255 ? 255 : v);
    }
}

/* image.jpeg_encode_raw(data, width, height, channels, quality) -> [byte]. `image.zm` has checked
 * the arguments; a fourth channel (alpha) is skipped. */
static Value native_image_jpeg_encode(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    size_t n = 0;
    const uint8_t *pixels = bytes_of(args[0], &n);
    int width = (int)args[1].as.i, height = (int)args[2].as.i, channels = (int)args[3].as.i;
    int quality = (int)args[4].as.i;
    int grey = channels == 1;
    int luma[64], chroma[64];
    scaled_table(luma, luma_quant, quality);
    scaled_table(chroma, chroma_quant, quality);
    Encoding dc_l, ac_l, dc_c, ac_c;
    encoding_build(&dc_l, dc_luma_counts, dc_luma_symbols);
    encoding_build(&ac_l, ac_luma_counts, ac_luma_symbols);
    encoding_build(&dc_c, dc_chroma_counts, dc_chroma_symbols);
    encoding_build(&ac_c, ac_chroma_counts, ac_chroma_symbols);

    Writer w = {zalloc_atomic(65536), 0, 65536, 0, 0};
    put_byte(&w, 0xFF);
    put_byte(&w, 0xD8);
    /* APP0 JFIF 1.01, square pixels, no thumbnail. */
    static const uint8_t jfif[] = {0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0};
    for (size_t i = 0; i < sizeof jfif; i++) put_byte(&w, jfif[i]);
    for (int t = 0; t < (grey ? 1 : 2); t++) {
        const int *table = t == 0 ? luma : chroma;
        put_byte(&w, 0xFF);
        put_byte(&w, 0xDB);
        put_u16(&w, 2 + 1 + 64);
        put_byte(&w, (uint8_t)t);
        for (int k = 0; k < 64; k++) put_byte(&w, (uint8_t)table[k]);
    }
    int ncomp = grey ? 1 : 3;
    put_byte(&w, 0xFF);
    put_byte(&w, 0xC0);
    put_u16(&w, 8 + ncomp * 3);
    put_byte(&w, 8);
    put_u16(&w, height);
    put_u16(&w, width);
    put_byte(&w, (uint8_t)ncomp);
    for (int c = 0; c < ncomp; c++) {
        put_byte(&w, (uint8_t)(c + 1));
        put_byte(&w, (uint8_t)(grey ? 0x11 : (c == 0 ? 0x22 : 0x11)));
        put_byte(&w, (uint8_t)(c == 0 ? 0 : 1));
    }
    put_huffman_table(&w, 0x00, dc_luma_counts, dc_luma_symbols);
    put_huffman_table(&w, 0x10, ac_luma_counts, ac_luma_symbols);
    if (!grey) {
        put_huffman_table(&w, 0x01, dc_chroma_counts, dc_chroma_symbols);
        put_huffman_table(&w, 0x11, ac_chroma_counts, ac_chroma_symbols);
    }
    put_byte(&w, 0xFF);
    put_byte(&w, 0xDA);
    put_u16(&w, 6 + ncomp * 2);
    put_byte(&w, (uint8_t)ncomp);
    for (int c = 0; c < ncomp; c++) {
        put_byte(&w, (uint8_t)(c + 1));
        put_byte(&w, (uint8_t)(c == 0 ? 0x00 : 0x11));
    }
    put_byte(&w, 0);
    put_byte(&w, 63);
    put_byte(&w, 0);

    /* The colour planes, level-shifted by 128 and padded out to whole MCUs by repeating the last
     * row and column -- a padding of black would ring into the edge pixels. */
    int mcu = grey ? 8 : 16;
    int pw = (width + mcu - 1) / mcu * mcu, ph = (height + mcu - 1) / mcu * mcu;
    size_t area = (size_t)pw * ph;
    double *plane_y = zalloc_atomic(area * sizeof(double));
    double *plane_cb = grey ? NULL : zalloc_atomic(area * sizeof(double));
    double *plane_cr = grey ? NULL : zalloc_atomic(area * sizeof(double));
    for (int y = 0; y < ph; y++) {
        int sy = y < height ? y : height - 1;
        for (int x = 0; x < pw; x++) {
            int sx = x < width ? x : width - 1;
            const uint8_t *p = pixels + ((size_t)sy * width + sx) * channels;
            size_t at = (size_t)y * pw + x;
            if (grey) {
                plane_y[at] = p[0] - 128.0;
            } else {
                double r = p[0], g = p[1], b = p[2];
                plane_y[at] = 0.299 * r + 0.587 * g + 0.114 * b - 128.0;
                plane_cb[at] = -0.168736 * r - 0.331264 * g + 0.5 * b;
                plane_cr[at] = 0.5 * r - 0.418688 * g - 0.081312 * b;
            }
        }
    }
    double block[64];
    int pred_y = 0, pred_cb = 0, pred_cr = 0;
    for (int my = 0; my < ph; my += mcu) {
        for (int mx = 0; mx < pw; mx += mcu) {
            for (int by = 0; by < mcu; by += 8) {
                for (int bx = 0; bx < mcu; bx += 8) {
                    for (int y = 0; y < 8; y++) {
                        for (int x = 0; x < 8; x++) block[y * 8 + x] = plane_y[(size_t)(my + by + y) * pw + mx + bx + x];
                    }
                    encode_block(&w, block, luma, &pred_y, &dc_l, &ac_l);
                }
            }
            if (grey) continue;
            /* Chroma at half resolution in both axes: the mean of each 2x2. */
            for (int plane = 0; plane < 2; plane++) {
                const double *src = plane == 0 ? plane_cb : plane_cr;
                for (int y = 0; y < 8; y++) {
                    for (int x = 0; x < 8; x++) {
                        size_t at = (size_t)(my + y * 2) * pw + mx + x * 2;
                        block[y * 8 + x] = (src[at] + src[at + 1] + src[at + pw] + src[at + pw + 1]) / 4.0;
                    }
                }
                encode_block(&w, block, chroma, plane == 0 ? &pred_cb : &pred_cr, &dc_c, &ac_c);
            }
        }
    }
    flush_bits(&w);
    put_byte(&w, 0xFF);
    put_byte(&w, 0xD9);
    return bytes_value(w.data, w.len);
}

void native_image_register(void) {
    crc_init();
    dct_init();
    native_register("image::crc32_raw", native_image_crc32);
    native_register("image::png_inflated_size", native_image_png_inflated_size);
    native_register("image::png_pixels", native_image_png_pixels);
    native_register("image::png_filtered_rows", native_image_png_filtered_rows);
    native_register("image::jpeg_decode_raw", native_image_jpeg_decode);
    native_register("image::jpeg_encode_raw", native_image_jpeg_encode);
}
