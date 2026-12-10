/* tools/wasm/absent_natives.c -- the registrars the browser build has not got.
 *
 * `make wasm` leaves four files out of the link, because each is compiled against a library a
 * browser cannot be given: src/native_sqlite.c (SQLite), src/native_crypto.c (OpenSSL and
 * libxcrypt), src/native_net.c (OpenSSL, and sockets that do not exist in a page) and
 * src/native_compress.c (zlib). main.c still calls their registrars, so each needs a definition;
 * these are it, and they register nothing.
 *
 * **Why this is safe for what the browser build is for.** A native is looked up by name the first
 * time its declaration is reached (src/interpreter.c), not at startup, so a module whose natives
 * were never registered costs nothing until a program calls one -- and then it says so, by name:
 * "native function 'net::listen_raw' has no registered implementation". Type-checking never asks
 * at all, because it reads declarations and not implementations, so `--check` is unaffected by
 * every one of these.
 *
 * **It lives in tools/ and not in src/ on purpose.** The Makefile wildcards every .c file under
 * src/ into the ordinary build, so a stub there would be linked beside the real thing and collide.
 *
 * Measured: with these four out, 1,395 of the 1,560 cases in tests/lang pass under node against
 * the same expectations the native binary is held to. Of the 165 that do not, 94 are these four
 * modules, 45 want threads this build does not have, and the rest are a browser having no
 * fork/exec, no terminal, no locale data and a capped call stack. Nothing was miscompiled.
 */
void native_sqlite_register(void) {}
void native_crypto_register(void) {}
void native_net_register(void) {}
void native_compress_register(void) {}
