# make/c.mk -- building the interpreter, and everything that checks the C.
#
# Every target here is about src/*.c: the binary and its variants, the standalone C unit tests
# under tests/c/, the three sanitizers, Memcheck, the static analyzer, and the source-level checks
# that read the C looking for an unchecked allocation or a missing initialiser.
#
# Variables live in the top-level Makefile, never here, so nothing can be evaluated before the
# thing it reads is defined.

all: $(BIN)

# The standalone C unit tests -- each links a few src/*.c files with its own main() and runs in
# well under a second, so there is no reason to ever run them selectively. `lib-tests` is the same
# idea one level up, in Ziman rather than C.
unit-tests: test-bignum test-decimal test-handles test-arena test-coverage test-gc-object test-gc-copy \
            test-regex lib-tests \
            test-gc-lookup test-gc-scan test-gc-heap test-gc-mark test-gc-env-roots \
            test-gc-interp-roots test-gc-pending test-lsp test-maptable test-handleslot

GC_SRC := $(GC_DIR)/extra/gc.c $(wildcard $(GC_DIR)/*.c) $(wildcard $(GC_DIR)/include/*.h $(GC_DIR)/include/*/*.h)

$(GC_LIB): $(GC_SRC)
	$(CC) $(GC_BUILD_FLAGS) -pthread -c $(GC_DIR)/extra/gc.c -o $(GC_DIR)/gc.o
	rm -f $@
	ar rcs $@ $(GC_DIR)/gc.o

# The instrumented collector -- see the top-level Makefile's GC_LIB_TSAN for why this exists.
$(GC_LIB_TSAN): $(GC_SRC)
	$(CC) $(GC_BUILD_FLAGS) -fsanitize=thread -pthread -c $(GC_DIR)/extra/gc.c -o $(GC_DIR)/gc-tsan.o
	rm -f $@
	ar rcs $@ $(GC_DIR)/gc-tsan.o

$(BIN): $(OBJ) $(GC_LIB)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(GC_LIB) $(ZIMAN_LIBS)

nogc: ziman-nogc

# **A binary with the window backend compiled in, and a separate one on purpose.**
# docs/reviews/tasks/f269-f277.md F276: a command-line `ziman` should not need X11 installed to
# start, so src/native_window.c keeps its backend behind ZIMAN_X11 and its natives answer "this
# build has no window backend" without it.
#
# A separate name rather than a flag on the default build, which is what `ziman-nogc` above already
# decided and for a reason worth not rediscovering: a `-D` added to CFLAGS is invisible to make, so
# `make gui && make` leaves the X11 objects in place and the "default" binary still links libX11 --
# which is exactly how the first attempt at this reported a passing test for a build that could not
# have passed it. Compiled from $(SRC) in one step, as nogc is, so there are no shared objects to go
# stale.
gui: ziman-gui

ziman-gui: $(SRC) $(HDR) $(CORELIB_HEADERS)
	$(CC) $(CFLAGS) -DZIMAN_X11 -DZIMAN_ATSPI -DZIMAN_IBUS -DZIMAN_PORTAL $(GUI_CFLAGS) -o $@ $(SRC) $(GC_LIB) $(ZIMAN_LIBS) -lX11 -lXext $(GUI_LIBS)

$(OBJ): $(CORELIB_HEADERS)

ziman-nogc: $(SRC) $(HDR) $(CORELIB_HEADERS)
	$(CC) $(PLAIN_CFLAGS) -DZIMAN_VERSION='"$(ZIMAN_VERSION)-nogc"' -o $@ $(SRC) $(ZIMAN_LIBS)

# lib/core/<name>.zm -> build/<name>_source.h, a
# `#define <NAME>_SOURCE "..."` (module name uppercased). A #define, not
# a `static const char *`, so it's usable as a constant initializer in
# corelib.c's CORE_MODULES table -- a plain variable can't be (ISO C
# requires a static initializer to itself be a constant expression). One
# Every `?` is escaped as `\?` because trigraphs are active under `-std=c11`
# (they are not under `-std=gnu11`): without it the nine `??x` sequences are
# rewritten inside the embedded library before the compiler ever sees them, so
# a Ziman source containing `??!` would arrive as `|`. Verified: `"a??!b"`
# prints `a|b` under -std=c11 and `a??!b` under -std=gnu11. `\?` is a valid C
# escape for `?` and breaks the sequence, so nothing else changes (F131).
# quoted string literal per source line, backslash-newline-continued
# across physical lines (same shape prelude.c's hand-written
# PRELUDE_SOURCE uses) rather than one unreadable giant line -- adjacent
# string literals concatenate into a single one regardless of how many
# physical lines or trailing "" the macro's definition spans.
# One recipe, two rules: $(call embed_zm,MACRO_NAME). The prelude's parts go
# through the same escaping as every bundled module, they just get their own
# macro prefix so that lib/prelude/map.zm cannot collide with a future core
# module named map.
define embed_zm
	awk -v src="$<" -v macro="$(1)" \
	    'BEGIN { printf "/* Generated from %s -- do not edit directly. */\n#define %s \\\n", src, macro } \
	     { gsub(/\\/, "\\\\"); gsub(/"/, "\\\""); gsub(/\?/, "\\?"); printf "    \"%s\\n\" \\\n", $$0 } \
	     END { printf "    \"\"\n#define %s_PATH \"%s\"\n", macro, src }' $< > $@
endef

$(BUILD)/%_source.h: %.zm | $(BUILD)
	$(call embed_zm,$(shell echo $* | tr a-z A-Z)_SOURCE)

# lib/prelude/<part>.zm -> build/prelude_<part>_source.h. An explicit rule, not
# vpath: these are not modules, nothing may `use` them, and keeping them off the
# vpath search is what guarantees a part can never be found as one.
$(BUILD)/prelude_%_source.h: lib/prelude/%.zm | $(BUILD)
	$(call embed_zm,PRELUDE_$(shell echo $* | tr a-z A-Z)_SOURCE)

# The two multi-file bundled modules, each its own rule for the same reason the prelude has one:
# the macro is prefixed by the module, so `lib/http/server/read.zm` and `lib/http/client/read.zm`
# are SERVER_READ_SOURCE and CLIENT_READ_SOURCE rather than colliding on READ_SOURCE.
$(BUILD)/server_%_source.h: lib/http/server/%.zm | $(BUILD)
	$(call embed_zm,SERVER_$(shell echo $* | tr a-z A-Z)_SOURCE)

$(BUILD)/client_%_source.h: lib/http/client/%.zm | $(BUILD)
	$(call embed_zm,CLIENT_$(shell echo $* | tr a-z A-Z)_SOURCE)

$(BUILD)/rest_%_source.h: lib/http/rest/%.zm | $(BUILD)
	$(call embed_zm,REST_$(shell echo $* | tr a-z A-Z)_SOURCE)

$(BUILD)/charset_%_source.h: lib/core/charset/%.zm | $(BUILD)
	$(call embed_zm,CHARSET_$(shell echo $* | tr a-z A-Z)_SOURCE)

$(BUILD)/theme_%_source.h: lib/ui/theme/%.zm | $(BUILD)
	$(call embed_zm,THEME_$(shell echo $* | tr a-z A-Z)_SOURCE)

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD):
	@mkdir -p $(BUILD)

# The version is a `-D`, and a changed `-D` is invisible to make: `ziman --version` named whichever
# commit main.c was last compiled at, and so did every `--receipt`. This file holds the version and
# is written only when it changes, so the two objects that read it are rebuilt then and not
# otherwise. Asked for on every run (FORCE), because only git knows whether it has changed.
#
# `ziman-gui` and `ziman-nogc` do not depend on it. Each compiles every source in one step, and a
# commit is not worth that; their version is the one they were built at.
$(BUILD)/version: FORCE | $(BUILD)
	@echo '$(ZIMAN_VERSION)' | cmp -s - $@ || echo '$(ZIMAN_VERSION)' > $@

$(BUILD)/main.o $(BUILD)/receipt.o: $(BUILD)/version

FORCE:

version-check: $(BIN)
	@./$(BIN) --version | grep -qxF "ziman $$(cat $(BUILD)/version)" \
	    || { echo "version-check: ./$(BIN) does not say it was built from $$(cat $(BUILD)/version)"; exit 1; }
	@echo "version-check: the binary names the version it was built from"

# Unit tests for internal C modules that don't fit the language-level
# tests/lang harness (e.g. bignum.c's own arithmetic correctness,
# independent of any Ziman-level syntax). Each has its own main(), so it
# lives outside src/ (which this Makefile wildcards into the ziman
# binary) and is built/run standalone rather than joining $(OBJ).
test-bignum: src/xalloc.c src/bignum.c tests/c/bignum_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_bignum_test src/xalloc.c src/bignum.c tests/c/bignum_test.c
	/tmp/ziman_bignum_test

test-regex: src/regex.c tests/c/regex_test.c
	$(CC) $(PLAIN_CFLAGS) -Wl,--wrap=malloc -o /tmp/ziman_regex_test src/regex.c tests/c/regex_test.c
	/tmp/ziman_regex_test

test-handles: src/xalloc.c src/handles.c tests/c/handles_test.c
	$(CC) $(PLAIN_CFLAGS) -Wl,--wrap=malloc -Wl,--wrap=calloc -o /tmp/ziman_handles_test src/xalloc.c src/handles.c tests/c/handles_test.c
	/tmp/ziman_handles_test

test-decimal: src/xalloc.c src/bignum.c src/decimal.c tests/c/decimal_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_decimal_test src/xalloc.c src/bignum.c src/decimal.c tests/c/decimal_test.c
	/tmp/ziman_decimal_test

# src/arena.c doesn't need the GC/plain distinction (it's built on mmap/munmap directly, never
# malloc/free, precisely so it stays inert under either -- see its own header comment), but is
# tested the same standalone way as the other C modules above rather than through the interpreter.
# src/coverage.c alone: the lcov writer and, mainly, that writing into a file which already has
# records adds to them rather than replacing them. The AST is built by hand in the test, so nothing
# else links.
test-coverage: src/xalloc.c src/coverage.c tests/c/coverage_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_coverage_test src/xalloc.c src/coverage.c tests/c/coverage_test.c
	/tmp/ziman_coverage_test

test-arena: src/xalloc.c src/arena.c tests/c/arena_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_arena_test src/xalloc.c src/arena.c tests/c/arena_test.c
	/tmp/ziman_arena_test

# The flat table behind MutableMap/MutableSet. `value_hash`/`value_key_equals` live in
# interpreter.c, so the test supplies its own -- which is also what lets it force every key to
# collide and exercise the probe, the tombstones and the compaction deliberately.
# The index+generation handle table (F139's neighbour: handles.h's own "real answer"). Built
# without ZIMAN_GC, so the weak-slot half is not exercised here -- that needs a real collector.
test-handleslot: src/xalloc.c src/handleslot.c tests/c/handleslot_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_handleslot_test src/xalloc.c src/handleslot.c tests/c/handleslot_test.c
	/tmp/ziman_handleslot_test

test-maptable: src/xalloc.c src/maptable.c tests/c/maptable_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_maptable_test src/xalloc.c src/maptable.c tests/c/maptable_test.c
	/tmp/ziman_maptable_test

# src/gc_object.c sits on top of src/arena.c (Phase 3's object-header layer, docs/MEMORY.md) --
# same standalone-test convention as arena.c itself, ahead of any mark/copy logic built on it.
test-gc-object: src/xalloc.c src/arena.c src/gc_object.c tests/c/gc_object_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_gc_object_test src/xalloc.c src/arena.c src/gc_object.c tests/c/gc_object_test.c
	/tmp/ziman_gc_object_test

# src/gc_copy.c is src/value_copy.c's logic generalised onto gc_object.c's headers, with a dedup
# map added for sharing preservation (docs/MEMORY.md, "Phase 3 design"). Needs value.c's own
# ArrayObj/StructObj/etc. constructors, and everything value.c itself needs (ast.c for Type, error.c
# and stack.c for the runtime-error/recursion-depth paths value.c can hit, bignum.c/decimal.c,
# mapobj.c) -- unlike arena.c/gc_object.c this can't stay dependency-free, since it exercises the
# real Value representation, not a synthetic stand-in. value_hash (normally in src/interpreter.c,
# not linked here) is stubbed inside the test itself; see its own header comment for why that's fine.
# value.c's own value_string_copy now allocates through src/gc_thread_heap.c/gc_heap.c (docs/design/journal/'s
# "narrowest possible slice"), which pulls in gc_lookup.c/gc_scan.c/gc_mark.c transitively too.
test-gc-copy: src/xalloc.c src/ast.c src/error.c src/stack.c src/bignum.c src/decimal.c src/mapobj.c src/value.c src/value_copy.c src/arena.c src/gc_object.c src/gc_lookup.c src/gc_scan.c src/gc_mark.c src/gc_heap.c src/profile.c src/gc_thread_heap.c src/gc_copy.c tests/c/gc_copy_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_gc_copy_test src/xalloc.c src/ast.c src/error.c src/stack.c src/bignum.c src/decimal.c src/mapobj.c src/value.c src/value_copy.c src/arena.c src/gc_object.c src/gc_lookup.c src/gc_scan.c src/gc_mark.c src/gc_heap.c src/profile.c src/gc_thread_heap.c src/gc_copy.c tests/c/gc_copy_test.c
	/tmp/ziman_gc_copy_test

# src/gc_lookup.c resolves a bare address (a future conservative stack scan's own candidate words,
# docs/MEMORY.md Phase 3) to the gc_alloc'd object it falls within or inside, by walking arena.c's
# own block layout via gc_object.c's gc_next_object -- no interpreter Value machinery needed, so
# this stays as dependency-free as arena.c/gc_object.c's own tests, unlike gc_copy.c's.
test-gc-lookup: src/xalloc.c src/arena.c src/gc_object.c src/gc_lookup.c tests/c/gc_lookup_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_gc_lookup_test src/xalloc.c src/arena.c src/gc_object.c src/gc_lookup.c tests/c/gc_lookup_test.c
	/tmp/ziman_gc_lookup_test

# src/gc_scan.c conservatively scans the calling thread's own C stack for roots into an arena, using
# src/stack.c's own stack-bounds computation (ziman_stack_bounds) and src/gc_lookup.c to resolve each
# candidate word -- see its own header comment on why this test cannot be fully valgrind-clean in the
# strict sense every earlier module here is: reading genuinely uninitialised stack memory and
# comparing it as a possible pointer is what conservative scanning *is*, not a bug (the same
# interaction Boehm's own collector has with valgrind).
#
# `valgrind --undef-value-errors=no` used to be the advice here, and it is no longer the best one:
# it switches off memcheck's uninitialised-value checking *process-wide*, which is the one check
# nothing else in this toolchain provides. `make valgrind` instead runs this test, its neighbours
# and three fixtures with `tools/valgrind.supp`, which suppresses exactly the conservative scan's
# own reads and leaves that checking on everywhere else -- 0 errors from 0 contexts, 215
# suppressed (docs/reviews/tasks/ F23).
test-gc-scan: src/xalloc.c src/arena.c src/gc_object.c src/gc_lookup.c src/gc_scan.c src/stack.c src/error.c tests/c/gc_scan_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_gc_scan_test src/xalloc.c src/arena.c src/gc_object.c src/gc_lookup.c src/gc_scan.c src/stack.c src/error.c tests/c/gc_scan_test.c
	/tmp/ziman_gc_scan_test

# src/gc_heap.c is Phase 3's actual collected heap -- a free-list-capable allocator on top of
# arena.c/gc_object.c, needed once Phase 3 switched from a copying design to mark-sweep (a
# conservative stack scan's own roots can never safely be relocated; see gc_heap.h's own header
# comment for why, and docs/MEMORY.md for the fuller story). gc_heap_collect wires gc_scan.c and
# gc_mark.c together with gc_heap.c's own alloc/sweep, so this now needs their full dependency
# chain too (real ArrayObj/StructObj/etc. construction for gc_mark.c, stack.c/error.c for
# gc_scan.c), not just arena.c/gc_object.c on their own.
test-gc-heap: src/xalloc.c src/ast.c src/error.c src/stack.c src/bignum.c src/decimal.c src/mapobj.c src/value.c src/value_copy.c src/env.c src/arena.c src/gc_object.c src/gc_lookup.c src/gc_scan.c src/gc_mark.c src/gc_env_roots.c src/gc_heap.c src/profile.c src/gc_thread_heap.c tests/c/gc_heap_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_gc_heap_test src/xalloc.c src/ast.c src/error.c src/stack.c src/bignum.c src/decimal.c src/mapobj.c src/value.c src/value_copy.c src/env.c src/arena.c src/gc_object.c src/gc_lookup.c src/gc_scan.c src/gc_mark.c src/gc_env_roots.c src/gc_heap.c src/profile.c src/gc_thread_heap.c tests/c/gc_heap_test.c
	/tmp/ziman_gc_heap_test

# src/gc_mark.c is the mark phase mark-sweep needs: walks a real Value graph by type.kind (mirroring
# gc_copy.c's own per-kind structure) and calls gc_set_marked instead of copying. Needs the same
# dependency chain as gc_copy_test.c's own (real ArrayObj/StructObj/etc. construction), plus
# gc_lookup.c (interior-pointer resolution for string views and array slices during marking).
# value.c's own value_string_copy now allocates through gc_thread_heap.c/gc_heap.c, which pulls in
# gc_scan.c transitively too.
test-gc-mark: src/xalloc.c src/ast.c src/error.c src/stack.c src/bignum.c src/decimal.c src/mapobj.c src/value.c src/value_copy.c src/arena.c src/gc_object.c src/gc_lookup.c src/gc_scan.c src/gc_mark.c src/gc_heap.c src/profile.c src/gc_thread_heap.c tests/c/gc_mark_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_gc_mark_test src/xalloc.c src/ast.c src/error.c src/stack.c src/bignum.c src/decimal.c src/mapobj.c src/value.c src/value_copy.c src/arena.c src/gc_object.c src/gc_lookup.c src/gc_scan.c src/gc_mark.c src/gc_heap.c src/profile.c src/gc_thread_heap.c tests/c/gc_mark_test.c
	/tmp/ziman_gc_mark_test

# src/gc_env_roots.c is the second root source a real collection cycle needs besides the
# conservative stack scan: an Env (env.h) lives in the ordinary allocator's own heap, never a
# thread's GcHeap arena, so once a Value is stored into a binding its own pointer fields move off
# the C stack (where gc_scan_stack_roots could see them) into Env.items' own heap storage --
# invisible to a scan that only reads raw stack bytes and never dereferences what it finds. Every
# ordinary variable is affected, not just interpreter.c's t_defer_envs/t_env_pool, which is where
# this gap was originally (too narrowly) expected to live -- see gc_env_roots.h's own header
# comment and docs/MEMORY.md for the fuller story.
test-gc-env-roots: src/xalloc.c src/ast.c src/error.c src/stack.c src/bignum.c src/decimal.c src/mapobj.c src/value.c src/value_copy.c src/env.c src/arena.c src/gc_object.c src/gc_lookup.c src/gc_scan.c src/gc_mark.c src/gc_heap.c src/profile.c src/gc_thread_heap.c src/gc_env_roots.c tests/c/gc_env_roots_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_gc_env_roots_test src/xalloc.c src/ast.c src/error.c src/stack.c src/bignum.c src/decimal.c src/mapobj.c src/value.c src/value_copy.c src/env.c src/arena.c src/gc_object.c src/gc_lookup.c src/gc_scan.c src/gc_mark.c src/gc_heap.c src/profile.c src/gc_thread_heap.c src/gc_env_roots.c tests/c/gc_env_roots_test.c
	/tmp/ziman_gc_env_roots_test

# src/gc_interp_roots.c aggregates every root source a real collection cycle needs beyond the
# conservative stack scan: the global scope, every active call's own frame (via error.c's frame
# tracking), and interpreter.c's own t_defer_envs/t_env_pool -- taken as explicit parameters rather
# than read from interpreter.c's private state directly, since interpreter.c is too large to link
# into a standalone test the way every other module here has been. This test builds synthetic
# stand-ins for that state, exercising the identical code path a real interpreter would.
test-gc-interp-roots: src/xalloc.c src/ast.c src/error.c src/stack.c src/bignum.c src/decimal.c src/mapobj.c src/value.c src/value_copy.c src/env.c src/arena.c src/gc_object.c src/gc_lookup.c src/gc_scan.c src/gc_mark.c src/gc_heap.c src/profile.c src/gc_thread_heap.c src/gc_env_roots.c src/gc_interp_roots.c tests/c/gc_interp_roots_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_gc_interp_roots_test src/xalloc.c src/ast.c src/error.c src/stack.c src/bignum.c src/decimal.c src/mapobj.c src/value.c src/value_copy.c src/env.c src/arena.c src/gc_object.c src/gc_lookup.c src/gc_scan.c src/gc_mark.c src/gc_heap.c src/profile.c src/gc_thread_heap.c src/gc_env_roots.c src/gc_interp_roots.c tests/c/gc_interp_roots_test.c
	/tmp/ziman_gc_interp_roots_test

# src/gc_pending.c: the part-built buffers of `Value`s that only C is holding, which the precise
# mark phase has to be told about -- see src/gc_pending.h, and F267 for what forbidding a collection
# instead of marking them cost. Links the same set gc_interp_roots does, plus gc_pending itself.
test-gc-pending: src/xalloc.c src/ast.c src/error.c src/stack.c src/bignum.c src/decimal.c src/mapobj.c src/value.c src/value_copy.c src/env.c src/arena.c src/gc_object.c src/gc_lookup.c src/gc_scan.c src/gc_mark.c src/gc_heap.c src/profile.c src/gc_thread_heap.c src/gc_pending.c tests/c/gc_pending_test.c
	$(CC) $(PLAIN_CFLAGS) -o /tmp/ziman_gc_pending_test src/xalloc.c src/ast.c src/error.c src/stack.c src/bignum.c src/decimal.c src/mapobj.c src/value.c src/value_copy.c src/env.c src/arena.c src/gc_object.c src/gc_lookup.c src/gc_scan.c src/gc_mark.c src/gc_heap.c src/profile.c src/gc_thread_heap.c src/gc_pending.c tests/c/gc_pending_test.c
	/tmp/ziman_gc_pending_test

# ./ziman-allocprofile: the collector build plus a count of every allocation against its source
# site, dumped to stderr at exit, hottest first. Not a normal build and not fast -- it takes a mutex
# per allocation -- but it answers "what actually allocates" exactly rather than by sampling, which is
# how F7's three hottest sites were found (the review had named two different ones). See
# src/allocsites.c. Run as: ./ziman-allocprofile <program.zm> 2>&1 | sed -n '/allocations by site/,$p'
ziman-allocprofile: $(SRC) $(HDR) $(CORELIB_HEADERS) $(GC_LIB)
	$(CC) $(PLAIN_CFLAGS) -DZIMAN_VERSION='"$(ZIMAN_VERSION)-allocprofile"' $(GC_FLAGS) 	    -DZIMAN_ALLOC_PROFILE -o $@ $(SRC) $(GC_LIB) $(ZIMAN_LIBS)

asan: $(SRC) $(CORELIB_HEADERS) $(GC_LIB)
	$(call san_link,asan,,-fwrapv -fsanitize=address,libasan,,)
	$(call san_link,asan,-gc,-fwrapv -fsanitize=address,libasan,$(GC_FLAGS),$(GC_LIB))
	@for bin in ziman-asan ziman-asan-gc; do \
	    echo "=== $$bin ==="; \
	    ASAN_OPTIONS=$(ASAN_OPTS) BIN=./$$bin SKIP=stack_depth_deep_recursion_works TIMEOUT=$(SAN_TIMEOUT) \
	        ./tests/run_tests.sh || exit 1; \
	    if command -v openssl >/dev/null 2>&1; then \
	        ASAN_OPTIONS=$(ASAN_OPTS) BIN=./$$bin ./tests/run_tls_tests.sh || exit 1; \
	    else echo "make asan: TLS suite skipped -- openssl is not on PATH"; fi; \
	done

ubsan: $(SRC) $(CORELIB_HEADERS) $(GC_LIB)
	$(call san_link,ubsan,,$(UBSAN_CHECKS),libubsan,,)
	$(call san_link,ubsan,-gc,$(UBSAN_CHECKS),libubsan,$(GC_FLAGS),$(GC_LIB))
	@for bin in ziman-ubsan ziman-ubsan-gc; do \
	    echo "=== $$bin ==="; \
	    UBSAN_OPTIONS=$(UBSAN_OPTS) BIN=./$$bin TIMEOUT=$(SAN_TIMEOUT) ./tests/run_tests.sh || exit 1; \
	    if command -v openssl >/dev/null 2>&1; then \
	        UBSAN_OPTIONS=$(UBSAN_OPTS) BIN=./$$bin ./tests/run_tls_tests.sh || exit 1; \
	    else echo "make ubsan: TLS suite skipped -- openssl is not on PATH"; fi; \
	done

tsan: $(SRC) $(CORELIB_HEADERS) $(GC_LIB_TSAN)
	$(call san_link,tsan,,-fwrapv -fsanitize=thread,libtsan,,)
	$(call san_link,tsan,-gc,-fwrapv -fsanitize=thread,libtsan,$(GC_FLAGS),$(GC_LIB_TSAN))
	@for bin in ziman-tsan ziman-tsan-gc; do \
	    echo "=== $$bin ==="; \
	    TSAN_OPTIONS=$(TSAN_OPTS) BIN=./$$bin SKIP=stack_depth_trace_bounded TIMEOUT=$(SAN_TIMEOUT) \
	        ./tests/run_tests.sh || exit 1; \
	    if command -v openssl >/dev/null 2>&1; then \
	        TSAN_OPTIONS=$(TSAN_OPTS) BIN=./$$bin ./tests/run_tls_tests.sh || exit 1; \
	    else echo "make tsan: TLS suite skipped -- openssl is not on PATH"; fi; \
	done

sanitizers: asan ubsan tsan

# memcheck, narrowly -- see tests/run_valgrind.sh for what it covers and why it is not a whole-suite
# sweep, and tools/valgrind.supp for the conservative-scanner suppressions it needs. Built with
# -fno-omit-frame-pointer, without which those suppressions do not match (several contexts unwind
# as `???` and the frame they key on never appears). Not in `make check`: valgrind is about 100x
# slower than ASan. What it buys that the sanitizer targets cannot is uninitialised-value checking,
# which ASan does not do and MSan is not here to do, plus the leak checker that found A26.
ziman-vg: $(SRC) $(HDR) $(CORELIB_HEADERS)
	$(CC) $(PLAIN_CFLAGS) -fno-omit-frame-pointer -DZIMAN_VERSION='"$(ZIMAN_VERSION)-vg"' \
	    -o ziman-vg $(SRC) $(ZIMAN_LIBS)

valgrind: ziman-vg test-gc-scan test-gc-lookup test-arena test-gc-object test-gc-interp-roots test-handles test-coverage test-regex
	./tests/run_valgrind.sh ./ziman-vg

# GCC's static analyzer over both configurations. Clean as of 2026-10-08 and deliberately not part of
# `make check`: it takes minutes per configuration, where every other check here takes seconds.
analyze:
	$(CC) -std=c11 -O1 -fwrapv -pthread -I$(BUILD) -fanalyzer -fsyntax-only $(GC_FLAGS) $(SRC)
	# **`-I$(BUILD)` on this line too.** It was missing, so the plain configuration could not find
	# `meta_source.h` -- the generated corelib headers moved into `build/` and this second
	# invocation was not moved with them. The target has been failing at `corelib.c:11` ever since,
	# which is to say this gate stopped gating and nothing said so, because nothing runs it: it is
	# deliberately outside `make check` (minutes per configuration). P1 of
	# docs/reviews/c-implementation-review-2026-12-15.md, which found it by trying to use it.
	$(CC) -std=c11 -O1 -fwrapv -pthread -I$(BUILD) -fanalyzer -fsyntax-only $(SRC)
	@echo "analyze: -fanalyzer clean on both configurations"

# A module listed in CORELIB_MODULES with no source on the vpath asks make for a file that does not
# exist -- and says so only on a clean build, which is how `charset` stayed broken for four days on
# a public repository while every build here succeeded against a stale header.
corelib-sources-check:
	python3 tools/check_corelib_sources.py

libc-free-check:
	python3 tools/check_libc_free.py

xalloc-check:
	python3 tools/check_xalloc.py

# A HandleSet without HANDLE_SET_INIT cannot fail a test on a machine whose libc zero-fills
# PTHREAD_MUTEX_INITIALIZER, which is every glibc machine -- so only a check catches it (A45).
handleset-check:
	python3 tools/check_handle_sets.py
