#define _POSIX_C_SOURCE 200809L
#include "native_encoding.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "native.h"
#include "xalloc.h"

/* The `encoding` core module's natives: base64 and base64url, encode and decode. See
 * lib/core/encoding.zm, which holds base2, base8, base16 and base32 in Ziman and declares only
 * these four as native.
 *
 * **They are native for packing, not for speed.** The fixed-width bases render each byte
 * independently and cost nothing in Ziman; base64 packs three bytes into four characters across
 * byte boundaries, with padding and alignment rules, and the decoder has to reject what those
 * rules forbid.
 *
 * This file exists because of where they used to live: src/native_crypto.c, which is compiled
 * against OpenSSL and libxcrypt. Nothing here needs either, and a build that cannot have them --
 * wasm32 for the browser, say -- lost base64 along with the hashes for no reason but that one
 * `native_register` call sat next to the others. */

static Type byte_array_type(void) { return type_array(type_scalar(TY_BYTE)); }

static const char B64_STANDARD[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static const char B64_URL[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

static Value base64_encode_with(Value data, const char *alphabet, int pad) {
    int n = 0;
    uint8_t *in = array_copy_bytes(data.as.arr, &n);
    char *out = ziman_xmalloc(((size_t)(n + 2) / 3) * 4 + 1);
    size_t o = 0;
    for (int i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i + 1 < n) v |= (uint32_t)in[i + 1] << 8;
        if (i + 2 < n) v |= in[i + 2];
        out[o++] = alphabet[(v >> 18) & 63];
        out[o++] = alphabet[(v >> 12) & 63];
        if (i + 1 < n) out[o++] = alphabet[(v >> 6) & 63];
        else if (pad) out[o++] = '=';
        if (i + 2 < n) out[o++] = alphabet[v & 63];
        else if (pad) out[o++] = '=';
    }
    out[o] = '\0';
    free(in);
    return value_string(out);
}

static Value native_base64_encode(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    return base64_encode_with(args[0], B64_STANDARD, 1);
}

static Value native_base64url_encode(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    return base64_encode_with(args[0], B64_URL, 0);
}

static int alphabet_value(const char *alphabet, char c) {
    const char *p = c != '\0' ? strchr(alphabet, c) : NULL;
    return p != NULL ? (int)(p - alphabet) : -1;
}

static Value base64_error(Type result_type, const char *message) {
    return value_result(type_ref(result_type), result_obj_new(0, value_string(ziman_xstrdup(message))));
}

/* Strict: no whitespace, no characters outside the alphabet, padding only at the very end.
 * `padded` requires a length that is a multiple of 4 and `=` padding; otherwise (base64url)
 * padding is not allowed and a final group of 2 or 3 characters is accepted. */
static Value base64_decode_with(Value text, const char *alphabet, int padded) {
    Type result_type = type_result(byte_array_type(), type_scalar(TY_STRING));
    const char *s = text.as.str.ptr;
    size_t n = text.as.str.len;
    if (padded && n % 4 != 0) return base64_error(result_type, "invalid base64: length is not a multiple of 4");
    if (!padded && n % 4 == 1) return base64_error(result_type, "invalid base64url: length is not valid");
    unsigned char *out = ziman_xmalloc(n / 4 * 3 + 3);
    size_t o = 0;
    for (size_t i = 0; i < n; i += 4) {
        size_t group = n - i < 4 ? n - i : 4;
        int v[4] = {0, 0, 0, 0};
        int pad = 0;
        for (size_t k = 0; k < group; k++) {
            if (padded && s[i + k] == '=' && i + 4 == n && k >= 2) { pad++; continue; }
            v[k] = alphabet_value(alphabet, s[i + k]);
            if (v[k] < 0 || pad > 0) {
                free(out);
                return base64_error(result_type, "invalid base64: bad character");
            }
        }
        size_t chars = group - (size_t)pad;
        uint32_t x = ((uint32_t)v[0] << 18) | ((uint32_t)v[1] << 12) | ((uint32_t)v[2] << 6) | (uint32_t)v[3];
        out[o++] = (unsigned char)(x >> 16);
        if (chars > 2) out[o++] = (unsigned char)(x >> 8);
        if (chars > 3) out[o++] = (unsigned char)x;
    }
    Value bytes = value_byte_array(out, o);
    free(out);
    return value_result(type_ref(result_type), result_obj_new(1, bytes));
}

static Value native_base64_decode(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    return base64_decode_with(args[0], B64_STANDARD, 1);
}

static Value native_base64url_decode(Value *args, int argc, int line, int col) {
    (void)argc; (void)line; (void)col;
    return base64_decode_with(args[0], B64_URL, 0);
}

void native_encoding_register(void) {
    native_register("encoding::base64_encode", native_base64_encode);
    native_register("encoding::base64_decode", native_base64_decode);
    native_register("encoding::base64url_encode", native_base64url_encode);
    native_register("encoding::base64url_decode", native_base64url_decode);
}
