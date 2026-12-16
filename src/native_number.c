#define _POSIX_C_SOURCE 200809L
#include "native_number.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "error.h"
#include "native.h"
#include "xalloc.h"

/* The `number` core module's natives: the little-endian IEEE-754 floats MySQL's binary
 * protocol carries, and hex text for byte arrays. See lib/core/number.zm. */

/* **The range guards below subtract rather than add, and that is the whole of it.** Each was
 * `off + width > arr->count`, and `off` is an unconstrained Ziman `int`: at `INT64_MAX` the
 * addition wrapped to a large negative, the guard passed, `(int)(off + i)` truncated to an index
 * near -1, and `array_get` (value.c) bounds-checks nothing by design because every other caller has
 * already checked. `u32_from_bytes(b, 9223372036854775807)` on a four-byte array answered 66051
 * instead of refusing -- a read of live heap, before the buffer, returned as an ordinary `int`.
 *
 * `arr->count` is non-negative and `width` is at most 8, so `count - width` cannot overflow and the
 * comparison is exact. P0 of docs/reviews/c-implementation-review-2026-12-15.md.
 *
 * This is not about `-fwrapv`: that flag makes the old overflow defined-but-wrong rather than
 * undefined, and the review reproduced the same out-of-bounds read at -O2 without it and at -O3.
 * **Any future native taking a Ziman `int` as an offset has this shape**, because the argument is
 * whatever the program said and the check is the only thing between it and `array_get`. */

static Value native_f64_from_bytes(Value *args, int argc, int line, int col) {
    (void)argc;
    ArrayObj *arr = args[0].as.arr;
    int64_t off = args[1].as.i;
    if (off < 0 || off > (int64_t)arr->count - 8) ziman_error("runtime", line, col, "f64_from_bytes: offset %lld out of range", (long long)off);
    uint64_t bits = 0;
    for (int i = 7; i >= 0; i--) bits = (bits << 8) | array_get(arr, (int)(off + i)).as.by;
    double d;
    memcpy(&d, &bits, sizeof d);
    return value_float(d);
}

static Value native_f32_from_bytes(Value *args, int argc, int line, int col) {
    (void)argc;
    ArrayObj *arr = args[0].as.arr;
    int64_t off = args[1].as.i;
    if (off < 0 || off > (int64_t)arr->count - 4) ziman_error("runtime", line, col, "f32_from_bytes: offset %lld out of range", (long long)off);
    uint32_t bits = 0;
    for (int i = 3; i >= 0; i--) bits = (bits << 8) | array_get(arr, (int)(off + i)).as.by;
    float f;
    memcpy(&f, &bits, sizeof f);
    return value_float((double)f);
}

static Value native_f64_to_bytes(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    double d = args[0].as.f;
    uint64_t bits;
    memcpy(&bits, &d, sizeof bits);
    unsigned char out[8];
    for (int i = 0; i < 8; i++) out[i] = (unsigned char)(bits >> (8 * i));
    return value_byte_array(out, 8);
}

static Value native_bytes_to_hex(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    int n = 0;
    uint8_t *in = array_copy_bytes(args[0].as.arr, &n);
    static const char digits[] = "0123456789abcdef";
    char *out = ziman_xmalloc((size_t)n * 2 + 1);
    for (int i = 0; i < n; i++) {
        out[2 * i] = digits[in[i] >> 4];
        out[2 * i + 1] = digits[in[i] & 15];
    }
    out[2 * n] = '\0';
    free(in);
    return value_string(out);
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static Value native_bytes_from_hex(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    Type result_type = type_result(type_array(type_scalar(TY_BYTE)), type_scalar(TY_STRING));
    const char *s = args[0].as.str.ptr;
    size_t n = args[0].as.str.len;
    if (n % 2 != 0) return value_result(type_ref(result_type), result_obj_new(0, value_string(ziman_xstrdup("invalid hex: odd number of digits"))));
    unsigned char *out = ziman_xmalloc(n / 2 + 1);
    for (size_t i = 0; i < n; i += 2) {
        int hi = hex_nibble(s[i]), lo = hex_nibble(s[i + 1]);
        if (hi < 0 || lo < 0) {
            free(out);
            return value_result(type_ref(result_type), result_obj_new(0, value_string(ziman_xstrdup("invalid hex: bad digit"))));
        }
        out[i / 2] = (unsigned char)(hi * 16 + lo);
    }
    Value bytes = value_byte_array(out, n / 2);
    free(out);
    return value_result(type_ref(result_type), result_obj_new(1, bytes));
}

/* ---- float text, hex of ints and bytes, big-endian integers -------------------------- */
static Value err_result_of(Type ok_type, const char *message) {
    return value_result(type_ref(type_result(ok_type, type_scalar(TY_STRING))), result_obj_new(0, value_string(ziman_xstrdup(message))));
}

/* The shortest decimal text that reads back as the same double -- see value.c's
 * float_shortest_text, which value_display (str/print/format) shares this with, so the
 * same float never has two different textual forms in one program. */
static Value native_float_to_text(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    return value_string(float_shortest_text(args[0].as.f));
}

static int hex_digit_at(char c) { return hex_nibble(c); }

/* int_to_hex(x): lowercase hex; a negative int is its 64-bit two's complement (16 digits). */
static Value native_int_to_hex(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    char buf[24];
    snprintf(buf, sizeof buf, "%llx", (unsigned long long)args[0].as.i);
    return value_string(ziman_xstrdup(buf));
}

static Value native_int_from_hex(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    Type it = type_scalar(TY_INT);
    const char *s = args[0].as.str.ptr;
    size_t n = args[0].as.str.len;
    if (n == 0) return err_result_of(it, "invalid int hex: empty string");
    if (n > 16) {
        char msg[200];
        snprintf(msg, sizeof msg, "invalid int hex '%.*s': more than 16 hex digits (64 bits)", (int)n, s);
        return err_result_of(it, msg);
    }
    uint64_t v = 0;
    for (size_t i = 0; i < n; i++) {
        int d = hex_digit_at(s[i]);
        if (d < 0) {
            char msg[64];
            snprintf(msg, sizeof msg, "invalid hex digit '%c'", s[i]);
            return err_result_of(it, msg);
        }
        v = v * 16 + (uint64_t)d;
    }
    return value_result(type_ref(type_result(it, type_scalar(TY_STRING))), result_obj_new(1, value_int((int64_t)v)));
}

static Value native_byte_to_hex(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    char buf[3];
    snprintf(buf, sizeof buf, "%02x", args[0].as.by);
    return value_string(ziman_xstrdup(buf));
}

static Value native_byte_from_hex(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    Type bt = type_scalar(TY_BYTE);
    const char *s = args[0].as.str.ptr;
    if (args[0].as.str.len != 2) {
        char msg[200];
        snprintf(msg, sizeof msg, "invalid byte hex '%.*s': expected exactly 2 hex digits", (int)args[0].as.str.len, s);
        return err_result_of(bt, msg);
    }
    int hi = hex_digit_at(s[0]), lo = hex_digit_at(s[1]);
    if (hi < 0 || lo < 0) {
        char msg[64];
        snprintf(msg, sizeof msg, "invalid hex digit '%c'", hi < 0 ? s[0] : s[1]);
        return err_result_of(bt, msg);
    }
    return value_result(type_ref(type_result(bt, type_scalar(TY_STRING))), result_obj_new(1, value_byte(hi * 16 + lo)));
}

static Value be_to_bytes(Value n, int width, const char *name, int line, int col) {
    int64_t v = n.as.i;
    int64_t max = width == 2 ? 65535 : 4294967295LL;
    if (v < 0 || v > max) ziman_error("runtime", line, col, "%s: %lld is out of range (0 to %lld)", name, (long long)v, (long long)max);
    unsigned char out[4];
    for (int i = 0; i < width; i++) out[i] = (unsigned char)(v >> (8 * (width - 1 - i)));
    return value_byte_array(out, (size_t)width);
}

static Value be_from_bytes(Value *args, int width, const char *name, int line, int col) {
    ArrayObj *arr = args[0].as.arr;
    int64_t off = args[1].as.i;
    if (off < 0 || off > (int64_t)arr->count - width) ziman_error("runtime", line, col, "%s: offset %lld out of range for an array of length %d", name, (long long)off, arr->count);
    int64_t v = 0;
    for (int i = 0; i < width; i++) v = (v << 8) | array_get(arr, (int)(off + i)).as.by;
    return value_int(v);
}

static Value be_signed_from_bytes(Value *args, int width, const char *name, int line, int col) {
    ArrayObj *arr = args[0].as.arr;
    int64_t off = args[1].as.i;
    if (off < 0 || off > (int64_t)arr->count - width) ziman_error("runtime", line, col, "%s: offset %lld out of range for an array of length %d", name, (long long)off, arr->count);
    uint64_t v = 0;
    for (int i = 0; i < width; i++) v = (v << 8) | array_get(arr, (int)(off + i)).as.by;
    if (width == 4) return value_int((int32_t)(uint32_t)v);
    return value_int((int64_t)v);
}

static Value native_i32_from_bytes(Value *args, int argc, int line, int col) { (void)argc; return be_signed_from_bytes(args, 4, "i32_from_bytes", line, col); }
static Value native_i64_from_bytes(Value *args, int argc, int line, int col) { (void)argc; return be_signed_from_bytes(args, 8, "i64_from_bytes", line, col); }

static Value native_u16_to_bytes(Value *args, int argc, int line, int col) { (void)argc; return be_to_bytes(args[0], 2, "u16_to_bytes", line, col); }
static Value native_u32_to_bytes(Value *args, int argc, int line, int col) { (void)argc; return be_to_bytes(args[0], 4, "u32_to_bytes", line, col); }
static Value native_u16_from_bytes(Value *args, int argc, int line, int col) { (void)argc; return be_from_bytes(args, 2, "u16_from_bytes", line, col); }
static Value native_u32_from_bytes(Value *args, int argc, int line, int col) { (void)argc; return be_from_bytes(args, 4, "u32_from_bytes", line, col); }

void native_number_register(void) {
    native_register("number::f64_from_bytes", native_f64_from_bytes);
    native_register("number::f32_from_bytes", native_f32_from_bytes);
    native_register("number::f64_to_bytes", native_f64_to_bytes);
    native_register("number::bytes_to_hex", native_bytes_to_hex);
    native_register("number::bytes_from_hex", native_bytes_from_hex);
    native_register("number::float_to_text", native_float_to_text);
    native_register("number::int_to_hex", native_int_to_hex);
    native_register("number::int_from_hex", native_int_from_hex);
    native_register("number::byte_to_hex", native_byte_to_hex);
    native_register("number::byte_from_hex", native_byte_from_hex);
    native_register("number::u16_to_bytes", native_u16_to_bytes);
    native_register("number::u32_to_bytes", native_u32_to_bytes);
    native_register("number::u16_from_bytes", native_u16_from_bytes);
    native_register("number::u32_from_bytes", native_u32_from_bytes);
    native_register("number::i32_from_bytes", native_i32_from_bytes);
    native_register("number::i64_from_bytes", native_i64_from_bytes);
}
