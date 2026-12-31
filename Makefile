CC := cc
# -fwrapv: signed overflow in the C code itself is well defined (wraps) instead of
# undefined behaviour the optimiser may exploit. Ziman's own `int` arithmetic
# does not rely on it -- it traps on overflow explicitly (see interpreter.c).
ZIMAN_VERSION := $(shell git describe --tags --always --dirty 2>/dev/null || echo dev)

# Every allocation of the interpreter goes through the Boehm-Demers-Weiser
# collector (src/zgc.h is force-included into every source file and redirects
# malloc/calloc/realloc/strdup to it; `free` becomes a no-op), so a long-running
# program's memory is reclaimed instead of growing forever. The collector is
# vendored (vendor/bdwgc, MIT-style license) and built here with the options
# Ziman needs, so building needs no network and no other tools. `make nogc`
# builds ./ziman-nogc without it (nothing is ever freed) -- for measuring, or a
# platform the collector does not support. See docs/design/journal/, "Memory reclamation".
GC_DIR := vendor/bdwgc
GC_LIB := $(GC_DIR)/libgc.a
GC_FLAGS := -DZIMAN_GC -DGC_THREADS -include src/zgc.h -I$(GC_DIR)/include -D_GNU_SOURCE

# The options the collector itself is compiled with, named once because there is now more than one
# build of it (see GC_LIB_TSAN).
# `-fPIC` because the interpreter is linked as a position-independent executable wherever the
# toolchain defaults to one, and a static archive compiled without it cannot go into such a link:
# Ubuntu 24.04's ld refuses with "relocation R_X86_64_32S against symbol `GC_arrays' can not be
# used when making a PIE object". Fedora and Debian 13 happen to link it either way, which is why
# this went unnoticed -- those are the only two the gate builds on. It costs nothing measurable
# here and makes the collector linkable by any of them.
# `-DNO_EXECUTE_PERMISSION` because the collector maps its heap PROT_EXEC otherwise, and this
# interpreter never executes anything it allocates -- it walks a tree, it does not emit code. On
# Apple Silicon that default is fatal rather than untidy: the kernel refuses a W+X mapping without
# a JIT entitlement, so bdwgc aborts at the first allocation with "Cannot allocate executable
# pages" and every fixture dies at SIGABRT. Correct on every platform; required on that one.
GC_BUILD_FLAGS := -O2 -DNDEBUG -fPIC -DNO_EXECUTE_PERMISSION -I$(GC_DIR)/include -DGC_THREADS \
    -DGC_BUILTIN_ATOMIC -DTHREAD_LOCAL_ALLOC -DPARALLEL_MARK -DUSE_MMAP -DALL_INTERIOR_POINTERS \
    -D_GNU_SOURCE

# A second copy of the collector, instrumented, for `make tsan`'s `-gc` configuration.
#
# Why it cannot share $(GC_LIB): bdwgc has its own ThreadSanitizer adaptations (see
# include/private/gc_locks.h and gc_atomic_ops.h, guarded on `THREAD_SANITIZER`), and that macro is
# derived from `__SANITIZE_THREAD__`, which the compiler defines **per translation unit** -- only for
# code it is actually instrumenting. Linking the ordinary $(GC_LIB) into a `-fsanitize=thread`
# interpreter therefore compiled all of them out, so TSan's signal interception met Boehm's
# signal-based stop-the-world unprepared: `GC_stop_world` resends its suspend signals and aborts
# with "Signals delivery fails constantly at GC #N", which failed `spawn_defer_gc_stress` in roughly
# one `make tsan` run in three. See docs/design/journal/'s entry for the measurement.
GC_LIB_TSAN := $(GC_DIR)/libgc-tsan.a

# -fwrapv: signed overflow in the C code itself is well defined (wraps) instead of
# undefined behaviour the optimiser may exploit. Ziman's own `int` arithmetic
# does not rely on it -- it traps on overflow explicitly (see interpreter.c).
# -Wvla and -Wshadow earn their place; the rest of a much higher warning level was triaged and
# rejected as noise (414 -Wswitch-enum by design, -Wlogical-op on the correct EAGAIN||EWOULDBLOCK
# idiom, and so on -- docs/reviews/tasks/ F14). -Wvla had exactly one hit in the tree and it was
# a real bug: the 96 KB variable-length array inside the regex matcher's recursion (A16).
# Objects, dependency files and the generated corelib headers all live under build/ rather than
# beside the sources. Before 2026-10-14 they sat in src/, so a built tree showed 322 entries there
# for 162 real files and `ls src/` stopped being a useful way to see what the interpreter is made
# of. Nothing outside this file ever referenced one, which is why the move cost nothing: no comment
# and no document cites a .o. `-I$(BUILD)` is in PLAIN_CFLAGS because corelib.c says
# `#include "json_source.h"`, which used to resolve beside the file and now needs the path.
BUILD := build
PLAIN_CFLAGS := -std=c11 -O2 -fwrapv -Wall -Wextra -Wpedantic -Wvla -Wshadow -g -pthread -I$(BUILD)
CFLAGS := $(PLAIN_CFLAGS) -DZIMAN_VERSION='"$(ZIMAN_VERSION)"' $(GC_FLAGS) -MMD -MP
# The flags `make gui` needs beyond the plain build, asked of pkg-config. Empty if the libraries
# are absent, in which case that build simply has no accessibility and no input method -- the
# natives answer the same error the non-gui build does.
#
# Named for the build rather than for AT-SPI, which it was until the input method arrived: `gio` is
# here for `src/native_ibus.c`, and it costs nothing, because at-spi2-atk already brought it. That
# is the whole reason ibus is a binding and not a second backend -- see native_ibus.c.
GUI_CFLAGS := $(shell pkg-config --cflags atk atk-bridge-2.0 glib-2.0 gobject-2.0 gio-2.0 2>/dev/null)
GUI_LIBS := $(shell pkg-config --libs atk atk-bridge-2.0 glib-2.0 gobject-2.0 gio-2.0 2>/dev/null)

SRC := $(wildcard src/*.c)
# Every header, as a blunt prerequisite for the targets that compile all of $(SRC) in one `cc`
# invocation (ziman-nogc, ziman-allocprofile, ziman-vg -- see make/c.mk). Those have no depfile to
# track includes with, unlike $(OBJ)'s own -MMD -MP, so listing only $(SRC) left them never
# rebuilding on a header change: `touch src/value.h && make ziman-nogc` answered "up to date",
# which meant `make test-nogc` -- and so `make check-fast` -- could validate a stale binary after a
# change to a struct layout, an inline function or a macro. `struct Value` itself lives in a header.
# Blunt rather than precise on purpose: those recipes recompile every file anyway, so per-file
# accuracy would buy nothing.
HDR := $(wildcard src/*.h)
OBJ := $(patsubst src/%.c,$(BUILD)/%.o,$(SRC))
DEP := $(OBJ:.o=.d)
BIN := ziman

# Stated rather than left to target order. `all` lives in make/c.mk, which is included at the foot
# of this file, so the first target make sees here would otherwise be `check-fast` -- and a bare
# `make` would run the gate instead of building the compiler. Caught by comparing .DEFAULT_GOAL
# against the pre-split Makefile; nothing else would have noticed until someone typed `make`.
.DEFAULT_GOAL := all

.PHONY: all gui wasm wasm-if-available check check-fast gc-stress-sweep lint lib-tests lib-coverage install-hooks unit-tests clean fmt-check fmt-check-backend docs-check agents-check release-link-check site-claims-check skip-names-check needs-check og-image-check experimental-check doc-module-check test test-nogc nogc test-pg test-mysql test-tls test-lsp test-bignum test-decimal test-handles test-arena test-coverage test-gc-object test-gc-copy test-gc-lookup test-gc-scan test-gc-heap test-gc-mark test-gc-env-roots test-gc-interp-roots test-maptable test-handleslot corelib-reference corelib-reference-check charsets charsets-check lib-manual-check not-yet-check syntax-check grammar-check benchmark-check design-index design-index-check design-status-check lint-check lib-map-check highlight-check format-cap-check feature-claims-check site-check template-example-check vscode-grammar vscode-grammar-check corelib-sources-check libc-free-check xalloc-check tls-if-available pdf-if-available json-schema-if-available valgrind test-regex asan ubsan tsan sanitizers analyze handleset-check overload-sets-check lint-lib-check also-called-check gallery-check gallery design-if-available northstar-if-available module-path-check private-file-check capability-check receipt-check perf-guards api-check version-check

# Every gate that needs nothing but this repo and a C toolchain: the fixture suite on both builds,
# the standalone unit tests, formatting, and the documentation guards. One command for "is this
# repo healthy", because the alternative is what actually happened -- `lib-manual-check` sat broken
# on main for a while, since `make test` does not run it and nothing else did either.
#
# Deliberately excluded, since each needs something the repo cannot provide: `test-pg` and
# `test-mysql` (a container runtime and a database image), `test-tls` (the `openssl` binary), and
# the benchmarks under tests/bench (`ab`, and a checkout of the sample backend next door).
# Everything `check` runs except the North Star application suite. 3.5 minutes measured
# (2026-12-30, 16 cores), against another six for that one target alone (66 suites, most starting
# a real server), which is what makes this usable as a pre-push hook -- and `api-check`, the 0.08s target that would have
# caught the red HEAD of A46, is in here.
check-fast: test test-nogc unit-tests api-check version-check module-path-check private-file-check capability-check receipt-check perf-guards test-lsp tls-if-available pdf-if-available json-schema-if-available fmt-check docs-check grammar-check benchmark-check corelib-sources-check libc-free-check xalloc-check handleset-check overload-sets-check lint-lib-check also-called-check gallery-check design-if-available

check: check-fast northstar-if-available

# Points git at tools/hooks, so the hooks are version-controlled instead of living in an
# uncommitted .git/hooks that a fresh clone does not have (A46).
install-hooks:
	git config core.hooksPath tools/hooks
	@echo "install-hooks: core.hooksPath = tools/hooks (pre-push runs check-fast; --no-verify bypasses it)"

# Bundled core modules (see src/corelib.c): each lib/<folder>/<name>.zm file
# is embedded as a C string constant, generated fresh from its .zm
# source every build so the two never drift. Declared as a prerequisite
# of every object file (not just corelib.o) so a from-clean build always
# generates it before anything tries to #include it -- the normal
# -MMD/-MP header tracking only kicks in from the second build onward,
# once a .d file already mentions it. Add a new core module by adding
# its name here and one line to corelib.c's CORE_MODULES table.
CORELIB_MODULES := meta template batch derive_ord derive_row derive_properties derive_json derive_reflect derive_entity derive_repository derive_validate derive_xml expr validate process url fs log metrics regex random uuid clock time schedule json codec paging number math bits encoding thread datasource sqlite mysql memdb sql eql db net crypto pg http derive_routes os properties io terminal window ndjson csv toml yaml xml ini markdown compress zone mime jwt migrate otp locale test geom shape svg paint scene chart qr pdfobj pdf truetype font image stroker raster layout widget focus edit a11y controls navigate icons chooser desktop chrome atspi ibus

# The prelude is not a module and is deliberately NOT in CORELIB_MODULES: it has
# no line in corelib.c's CORE_MODULES table, nothing can `use` it, and
# loader.c's load_module_graph merges every part of it bare into every program
# (see lib/prelude/prelude.zm's own header comment). It is several files rather
# than one so that each is about one type, and a declaration lives in the part
# for the type its first argument has -- so an overload set *is* split when its
# members' types are, and `--api builtins` groups it back together by name.
# Add a part by adding a file in lib/prelude/, its name here, and one line in
# src/prelude.c's PARTS table; removing one is the same three edits, which is
# what retired `collections` on 2026-10-22 once the last of its names had been
# filed by type.
PRELUDE_PARTS := prelude array channel iter map mutable option result set string

# **Five bundled modules are several files each**, which is what a module too big to read in one
# sitting does; see src/corelib.c's MODULE_PARTS and loader.c's merge. Three are folders under
# lib/http/, the fourth is lib/core/charset/ and the fifth is lib/ui/theme/; in each the first
# part carries the module comment, the imports and the types. Adding a part
# means a file in the folder, its name here, and *two* lines in corelib.c -- the #include and the
# row -- the same three edits a prelude part takes, and the same cheap check: as many #includes as
# rows as names here.
SERVER_PARTS := server read respond multipart ratelimit metrics cors serve
CLIENT_PARTS := client read proxy send cookie request stream
# `rest` is the third, split out of `server` on 2026-11-01: the REST framework that sat inside
# it. A sibling of `server` and `client` in the same folder, which is what it is -- see
# lib/http/rest/rest.zm for the two misplaced functions that made the case.
REST_PARTS := rest handler route table dispatch
# **The fourth, and the first outside lib/http**: `charset`'s single-byte sets are a 128-entry
# table each and are *generated* (`make charsets`, tools/gen_charsets.py) from Python's codec
# data, so they are a part of their own rather than a thousand lines in the middle of the module a
# reader came to read. `charset.zm` is the module; `tables.zm` is data nobody should edit.
CHARSET_PARTS := charset tables
# **The fifth**: one file per look and feel, each holding every variation of its own look --
# `plain.zm` has the light and the dark, `modern.zm` has its two. Split out of `controls.zm` on
# 2026-11-17, where `default_style` and `modern_style` sat at the foot of a 5,000-line file and
# made the control set the home of both the vocabulary and every word spoken in it. See
# lib/ui/theme/theme.zm, which is the part carrying the register.
#
# **Not in CORELIB_MODULES**, like `server`, `client`, `rest` and `charset`: the name has no
# `lib/<name>.zm` for the generic `%_source.h` rule to find, so listing it there would ask make for
# a file that does not exist.
#
# **`charset` was listed there and it broke the clean build**, which nobody saw because the header
# from before it was split into parts was still sitting in `build/`: make had nothing to do, so it
# did nothing and said nothing. Removing that file is all it took --
# `No rule to make target 'build/charset_source.h'`. The comment above this one had even named
# `charset` as the exception that proved the rule, which is how long a thing can be written down
# and not fixed.
THEME_PARTS := theme plain modern
# Bundled modules live in lib/core (general-purpose), lib/db (SQL drivers, and the three
# generators that write SQL: derive_row, derive_entity, derive_repository), lib/http (http,
# server, client), lib/time (time, zone, schedule) and lib/graphics (the 2D model and its
# backends), and lib/ui with a folder per backend under it -- lib/ui itself holds what every
# backend shares (the widget tree, focus, text editing, accessibility and the control set) and
# lib/ui/desktop, lib/ui/terminal and in time lib/ui/browser hold what only one of them does.
# `use` names are flat either way, which is what `vpath` below is for -- so a module moving between
# these folders changes no import anywhere.
vpath %.zm lib lib/core lib/db lib/graphics lib/http lib/time lib/ui lib/ui/desktop lib/ui/terminal

CORELIB_HEADERS := $(CORELIB_MODULES:%=$(BUILD)/%_source.h) $(PRELUDE_PARTS:%=$(BUILD)/prelude_%_source.h) \
                   $(SERVER_PARTS:%=$(BUILD)/server_%_source.h) $(CLIENT_PARTS:%=$(BUILD)/client_%_source.h) \
                   $(REST_PARTS:%=$(BUILD)/rest_%_source.h) \
                   $(CHARSET_PARTS:%=$(BUILD)/charset_%_source.h) \
                   $(THEME_PARTS:%=$(BUILD)/theme_%_source.h)

-include $(DEP)

# The sample backend (health-record-backend-ziman), which is kept formatted the same way but lives
# next door, so this is separate from `fmt-check` and skips cleanly when it is not checked out.
BACKEND_DIR := ../health-record/health-record-backend-ziman

# The North Star's behavioural suite against BOTH database engines, which `check` deliberately does
# not do: Postgres needs a container runtime, and the first run pulls an image.
#
# Nothing runs this automatically, and there is no CI in this repository or in the backend's -- so
# this target is a named command, not a guard. Said plainly because the gap it covers is real and
# still open: the suite's own header records a schema divergence (TEXT foreign keys onto columns a
# migration had made uuid) that survived two commits, failing 17 of 19 suites on Postgres while
# every SQLite run stayed green. `check` would not have caught it then and will not now.
# Everything worth running before a release that `check` leaves out: the three sanitizers,
# memcheck, the static analyzer, the two-engine behavioural suite and the two database suites. It
# probes for each prerequisite and says what it skipped and why, so "I ran preflight" is checkable
# rather than "I ran the parts that happened to work" -- see tools/preflight.sh's own header for why
# this exists at all. Still a command a person runs: there is no CI here.
preflight: $(BIN)
	@./tools/preflight.sh

# Every guard that keeps the documentation from drifting from the sources it describes, in one
# target, because each of these is only useful if something actually runs it: `lib-manual-check`
# was failing on main for a while precisely because nothing did.
# ---------------------------------------------------------------- sanitizers
#
# One target per sanitizer. Each builds **both** configurations -- the plain one and the collector
# one -- and runs the whole fixture suite against each, because a sanitizer only sees the code the
# preprocessor left in the translation unit it compiled.
#
# Until 2026-10-14 all three built the plain configuration only, and the comment here told you to
# add $(GC_FLAGS) and $(GC_LIB) by hand for the other one. Nobody did. That is the whole of
# docs/reviews/tasks/ F123, and the size of the hole is measurable: 218 non-blank lines across 17
# files sit inside `#ifdef ZIMAN_GC` and were never once compiled by these targets, the largest
# being gc_boehm_roots.c (47), arena.c (32) and native_sqlite.c (29). Both of the concurrency bugs
# the last review raised are in there -- A41 in native_net.c and A42's finalizer deadlock in
# native_sqlite.c -- so "clean under the sanitizers" described a configuration nobody ships and said
# nothing about the one everybody runs. Beyond the #ifdefs, src/zgc.h redirects malloc/calloc/
# realloc/strdup to the collector and makes `free` a no-op program-wide, so ASan's allocator
# interceptors see a different program in the two builds even where the source is identical.
#
# The two builds are now one `$(call san_link,...)` apart in the same recipe, so the next person to
# change one cannot leave the other behind -- exactly the failure mode I2 found three times over
# (A43, F130, F131: each the untouched sibling of a fix).
#
# There was no such target until 2026-10-08, so every review built its own -- and a standing one
# would have caught A19's data race and A22's undefined memcpy without a review at all
# (docs/reviews/tasks/ F14). Three things these targets know that a fresh attempt would have to
# rediscover:
#
#   * halt_on_error=1 everywhere. A sanitizer report goes to stderr, and a fixture checked against a
#     .out file passes regardless of what lands on stderr -- so without halting, the suite reports
#     "888 passed" while printing undefined behaviour.
#   * detect_stack_use_after_return=0 for ASan -- and the reason is the collector, not the depth
#     guard, which is what this comment used to say (docs/reviews/tasks/ F22). The guard does
#     break: its probe is a local's address, and the fake stack moves locals, so with the option on
#     nothing runs. But that part is fixable -- taking the probe from __builtin_frame_address(0)
#     under __SANITIZE_ADDRESS__ works, because the fake stack moves locals and not the frame
#     pointer. What is not fixable is that the interpreter's locals then live in ASan's
#     heap-allocated fake frames, outside the range gc_scan.c walks: measured here over 60 fixtures,
#     the conservative scan finds **45 roots with the option on against 92 with it off**, a 51%
#     loss, and the suite passes either way -- so no test can tell you the collector has gone
#     unsound. bdwgc hard-codes the same option off (vendor/bdwgc/os_dep.c:560-590) with the comment
#     "TODO: support ASan fake stacks properly". Closing it for real means teaching gc_scan.c about
#     __asan_get_current_fake_stack.
#   * SKIP, for one fixture each, and for different reasons. Under ASan,
#     stack_depth_deep_recursion_works no longer fits: instrumented frames are several times larger,
#     so 20,000 calls deep passes the 256 MB its own .args asks for. Under TSan,
#     stack_depth_trace_bounded dies in TSan's own reporting -- a SEGV inside std::ostream::flush,
#     because the fixture deliberately exhausts the stack and the reporter needs stack of its own.
#     Every other stack-depth fixture reports its error normally under both. Neither is a bug in
#     anything, and both were found by running these targets rather than reasoned about.
#
# On its first run `make tsan` found two real races -- one on a socket handle's descriptor and one
# TSan was right to flag and wrong about (a signal handler writing a `volatile sig_atomic_t`, which
# the standard permits and a sanitizer cannot see). Both are fixed, A24 in docs/reviews/tasks/, and
# all six builds are green on this tree. That is the argument for having them: nothing else here
# could have found either.
#
# The runtime libraries are packaged separately on some distributions (libasan, libubsan, libtsan on
# Fedora) and were not installed on the machine these targets were written on, so each recipe passes
# $(LDFLAGS) through: a runtime unpacked elsewhere can be used without editing this file, and a link
# that fails for that reason says so instead of printing a wall of ld output. That path is not
# hypothetical -- it is how all six builds below were first run here, from an `rpm2cpio` of the
# Fedora packages into a scratch directory with `libasan.so` symlinked to `libasan.so.8.0.0`:
#
#     make asan LDFLAGS="-L/path/to/lib -Wl,-rpath,/path/to/lib"
#
# gcc's own libasan_preinit.o ships with the compiler, so the shared objects are the only part
# `dnf download libasan libubsan libtsan` has to supply, and no root is needed.
SAN_CFLAGS := -std=c11 -O1 -g -Wall -Wextra -Wpedantic -fno-omit-frame-pointer -pthread -I$(BUILD)
# **The libraries every build links, named once.** `-lcrypt` is libxcrypt, which glibc systems
# package separately and musl does not have at all -- it keeps `crypt_r` in libc. A build for a
# musl target therefore passes `CRYPT_LIB=` and gets a link line that works, rather than needing
# this list edited in six places. See .github/workflows/release.yml, which is the one build that
# does it.
CRYPT_LIB := -lcrypt
ZIMAN_LIBS := -lm -lsqlite3 -lssl -lcrypto $(CRYPT_LIB) -lz -pthread

SAN_LIBS := $(ZIMAN_LIBS)
# Deliberately without -fwrapv, which the ordinary build carries: with it, signed overflow is
# defined and UBSan's integer checks have nothing to say. This is the build that found A21.
UBSAN_CHECKS := -fsanitize=undefined,signed-integer-overflow,float-divide-by-zero,float-cast-overflow,bounds-strict,pointer-overflow,unreachable

# $(call san_link,<target>,<variant suffix>,<-fsanitize flags>,<runtime package>,<extra cflags>,<extra link inputs>)
# Links ziman-<target><suffix>. The suffix is empty for the plain configuration and `-gc` for the
# collector one; everything else about the two builds is identical, which is the point.
define san_link
@$(CC) $(SAN_CFLAGS) $(5) $(3) -DZIMAN_VERSION='"$(ZIMAN_VERSION)-$(1)$(2)"' \
    -o ziman-$(1)$(2) $(SRC) $(LDFLAGS) $(6) $(SAN_LIBS) 2> .$(1)$(2)-link.log \
    || { cat .$(1)$(2)-link.log; rm -f .$(1)$(2)-link.log; \
         echo "make $(1): that link needs the $(4) runtime, which this machine may not have"; \
         echo "  install it (Fedora: dnf install $(4)), or point at an unpacked copy:"; \
         echo "  make $(1) LDFLAGS=\"-L/path/to/lib -Wl,-rpath,/path/to/lib\""; exit 1; }
@rm -f .$(1)$(2)-link.log
endef

ASAN_OPTS := detect_leaks=0:detect_stack_use_after_return=0:halt_on_error=1
UBSAN_OPTS := print_stacktrace=1:halt_on_error=1
# `suppressions` covers one known-safe pattern Boehm's stop-the-world marking creates and TSan
# cannot see as synchronisation -- tools/tsan.supp says which and why. Without it, every run
# with the collector reports the same race on `spawn_defer_gc_stress`.
# What a fixture gets under a sanitizer before the harness calls it a deadlock. The suite's own
# default is five seconds, which is right for an ordinary build and too tight for an
# instrumented one -- see tests/run_tests.sh's own comment on TIMEOUT.
SAN_TIMEOUT := 30

TSAN_OPTS := halt_on_error=1:history_size=4:suppressions=tools/tsan.supp

# ---------------------------------------------------------------- the browser build
#
# `make wasm` compiles the interpreter to WebAssembly for ziman.dev's playground. See make/wasm.mk
# for the target and tools/wasm/absent_natives.c for what is left out.
EMCC := emcc

# The four native modules a page cannot have, each because of the library it is compiled against:
# SQLite, OpenSSL + libxcrypt, OpenSSL + real sockets, and zlib. They are the only files in src/
# that reach for any of them -- nothing else in the tree does, which is what makes this a list and
# not an untangling. Their registrars come from tools/wasm/absent_natives.c instead.
WASM_ABSENT := native_sqlite.c native_crypto.c native_net.c native_compress.c
WASM_SRC := $(filter-out $(WASM_ABSENT:%=src/%),$(SRC)) tools/wasm/absent_natives.c
WASM_BUILD := $(BUILD)/wasm

# No $(GC_FLAGS): the collector is not built for wasm32 and a page does not need it, so this is the
# `nogc` configuration -- nothing is ever freed, which is right for a snippet and wrong for a
# server. Not $(PLAIN_CFLAGS) either, because that carries `-pthread`: see make/wasm.mk.
#
# **`-Werror`, and it is the whole point of this build.** This is the only 32-bit target in the
# repository and the only one compiled by clang, so it is the only place several kinds of mistake
# are visible at all -- and each of the three found so far was invisible on x86-64 and shipped:
# a 64-bit shift of a `size_t` that made every `handleset_add` trap (d4f57ed2), an FNV-1a whose
# constants both lost their top halves (8573b910), and five expressions reading a `volatile` twice
# without a sequence point, which is undefined and which gcc never mentions.
#
# It began as one `-Werror=` flag per mistake, each added after that mistake had already shipped.
# That only ever guards what has already gone wrong, so once the tree was clean the whole set
# became an error: a warning here is a 32-bit or clang-only diagnostic that nothing else in the
# gate can produce, and the next one deserves to stop a build rather than scroll past.
WASM_CFLAGS := -std=c11 -O2 -fwrapv -Wall -Wextra -Wpedantic -Wvla -Wshadow -Werror \
    -I$(BUILD) -Isrc -DZIMAN_VERSION='"$(ZIMAN_VERSION)-wasm"'

# `--check` and running both work in a page; threads do not, and asking for them is not free:
# -pthread needs SharedArrayBuffer, which needs the site to send Cross-Origin-Opener-Policy and
# Cross-Origin-Embedder-Policy on every response, which breaks third-party embedding. Measured
# cost of going without: 45 of 1,560 fixtures, all of them `spawn`, Channel or schedule.
#
# INITIAL_MEMORY is stated rather than left to grow into: the bundled standard library is about
# 23 MB of static data once the corelib headers are in, and the default 16 MB cannot hold it.
# **-sSTACK_SIZE=1MB, and it is the small number that is deliberate.** A wasm program has two
# stacks: this one, in linear memory, which src/stack.c can measure and guard; and the host
# engine's own call stack, which V8 caps near a megabyte and nothing here can see or raise. Only
# whichever is smaller ever gets to report. Measured over tests/lang with the guard taught to read
# `emscripten_stack_get_*`: at 16 MB and at 4 MB the engine's stack ran out first and deep
# recursion arrived as an untranslatable RangeError; at 1 MB all three stack-depth fixtures report
# Ziman's own "stack depth exceeded" instead. The whole suite is 1,399 passing at 1 MB against
# 1,395 at 16 MB -- the one it costs is `yaml_flow_nesting_cap`, which recurses 500 deep in Ziman
# to prove YAML's own 512 cap and now meets this guard first.
WASM_LDFLAGS := -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=32MB -sSTACK_SIZE=1MB \
    -sINVOKE_RUN=0 -sEXIT_RUNTIME=1 -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createZiman \
    -sEXPORTED_RUNTIME_METHODS=callMain,FS -sFORCE_FILESYSTEM=1

# **The same compilation, linked to be a command instead of a page.** The flags above make a module
# a browser imports; these make a program node runs, which is what lets `tests/run_tests.sh` point
# `BIN` at wasm32 and ask the whole suite what a 32-bit clang build actually does rather than only
# whether it compiles.
#
# Three differences and each is load-bearing. `-sNODERAWFS=1` replaces Emscripten's virtual
# filesystem with node's real one, so a fixture's path means what it means everywhere else -- the
# browser build must NOT have this, which is why these are separate flags and not an addition.
# No `MODULARIZE`/`EXPORT_ES6`, so emcc emits a script that runs `main` with `process.argv` instead
# of a module something has to import and call. And `INVOKE_RUN` is left at its default of 1 for
# the same reason, with `EXIT_RUNTIME=1` kept so the process exit status is the program's -- which
# the suite reads for every `.err` and `.diag` fixture.
WASM_CLI_LDFLAGS := -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=32MB -sSTACK_SIZE=1MB \
    -sNODERAWFS=1 -sEXIT_RUNTIME=1

clean:
	rm -f $(BIN) ziman-nogc ziman-allocprofile ziman-asan ziman-ubsan ziman-tsan ziman-vg \
	    ziman-asan-gc ziman-ubsan-gc ziman-tsan-gc $(GC_DIR)/gc.o $(GC_LIB) \
	    $(GC_DIR)/gc-tsan.o $(GC_LIB_TSAN)
	rm -rf $(BUILD)
# Generated headers from before they moved into build/. Harmless to remove when absent, and
# actively worth removing when present: a quoted #include finds the stale one beside corelib.c
# first, so a tree that still has them builds the old standard library without saying so.
	rm -f src/*_source.h src/*.o src/*.d

# ---------------------------------------------------------------- the three worlds
#
# Split out of this file on 2026-10-14. It had 61 targets in one place and no signal about which
# of them built C, which ran Ziman and which wrote documentation. The variables all stay above, so
# an included file can never be parsed before the thing it reads exists.
include make/c.mk
include make/ziman.mk
include make/docs.mk
include make/wasm.mk
