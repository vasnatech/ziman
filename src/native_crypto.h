#ifndef ZIMAN_NATIVE_CRYPTO_H
#define ZIMAN_NATIVE_CRYPTO_H

/* Registers the `crypto` core module's natives (OpenSSL-backed hashes, HMAC, PBKDF2,
 * constant-time compare, XOR, ECDSA, bcrypt). Called once from main() before
 * interpret() runs. See lib/core/crypto.zm.
 *
 * base64 and base64url are NOT here: they are the `encoding` module's, they need nothing from
 * OpenSSL, and they used to live in this file only because it was the first one to want them --
 * see src/native_encoding.c. */
void native_crypto_register(void);

#endif
