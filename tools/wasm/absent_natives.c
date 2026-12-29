/* tools/wasm/absent_natives.c -- the registrars the browser build has not got.
 *
 * `make wasm` leaves four files out of the link, because each is compiled against a library a
 * browser cannot be given: src/native_sqlite.c (SQLite), src/native_crypto.c (OpenSSL and
 * libxcrypt), src/native_net.c (OpenSSL, and sockets that do not exist in a page) and
 * src/native_compress.c (zlib). main.c still calls their registrars, so each needs a definition;
 * these are it, and they register nothing.
 *
 * **Why this is safe for what the browser build is for.** A module whose natives were never
 * registered can still be imported, and its other parts used: the checker refuses only a call in
 * the program that can *reach* one of these natives, naming the way there ("calling
 * 'compress.gzip' reaches a native function this build has no implementation of: compress.gzip
 * -> compress.compress_raw" -- src/capcheck.c), and the interpreter still says so by name if
 * anything gets past that. Until 2026-12-29 the checker also refused the library's own calls to
 * them, which made importing `net`, `compress`, `crypto` or `sqlite` at any depth an error -- 115
 * of the suite's fixtures on this build, everything that used `time` among them.
 * `ZIMAN_TEST_ABSENT_NATIVES` (src/native.c) withholds a module's natives on any build, so that
 * stays tested where people actually run the suite.
 *
 * **It lives in tools/ and not in src/ on purpose.** The Makefile wildcards every .c file under
 * src/ into the ordinary build, so a stub there would be linked beside the real thing and collide.
 *
 * Measured: with these four out, 1,399 of the 1,560 cases in tests/lang pass under node against
 * the same expectations the native binary is held to. Of the 160 that do not, 97 are these four
 * modules, 45 want threads this build does not have, and the remaining 18 are a browser having no
 * fork/exec, no terminal, no locale data, a coarser clock, and this build's smaller stack (see
 * -sSTACK_SIZE in the Makefile). Nothing is miscompiled, and nothing fails in a way the compiler
 * cannot explain: the host engine's own "Maximum call stack size exceeded", which used to account
 * for six of these, is gone.
 */
void native_sqlite_register(void) {}
void native_crypto_register(void) {}
void native_net_register(void) {}
void native_compress_register(void) {}
