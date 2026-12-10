#ifndef ZIMAN_NATIVE_ENCODING_H
#define ZIMAN_NATIVE_ENCODING_H

/* Registers the `encoding` core module's natives -- base64 and base64url, encode and decode.
 * Called once from main() before interpret() runs. See lib/core/encoding.zm.
 *
 * These four are the whole of that module's native surface: base2, base8, base16 and base32 are
 * written in Ziman, because a fixed-width-per-byte rendering costs no more there than the call
 * would. */
void native_encoding_register(void);

#endif
