# make/wasm.mk -- the interpreter as WebAssembly, for ziman.dev's playground.
#
# One target and one guard. Variables live in the top-level Makefile, never here.
#
# **Deliberately not in `check-fast`.** Every other optional gate here is an `-if-available`
# target that costs a second or two when its tool is present; this one is a whole second
# compilation of the interpreter, and `check-fast` is kept to a few minutes so it can be a
# pre-push hook. `wasm-if-available` exists for a developer who wants it and for the gate
# workflow's own job, which runs it on a runner that has Emscripten and nothing else to do.
#
# What this catches that nothing else can: wasm32 is a 32-bit target, and this is the only build
# in the repository that is one. src/handles.c returned a 64-bit hash as `size_t` and then shifted
# it by 57, which is well defined on x86-64 and undefined on any 32-bit machine -- clang folds it
# to a trap. Every `handleset_add` crashed in the browser while `make check` was green here. See
# the commit that fixed it, and tools/wasm/absent_natives.c for what the browser build leaves out.

.PHONY: wasm wasm-cli wasm-if-available

wasm: $(WASM_BUILD)/ziman-check.mjs

# `$(CORELIB_HEADERS)` rather than only the sources, because the bundled standard library is
# generated into $(BUILD) and is most of this binary's static data -- the same prerequisite
# `$(OBJ)` has, for the same reason.
#
# Compiled in one `emcc` invocation rather than per-file, as `ziman-nogc` and `ziman-gui` are: this
# has no depfiles to track includes with, so $(HDR) is a blunt prerequisite and the whole thing
# recompiles on any header change.
$(WASM_BUILD)/ziman-check.mjs: $(WASM_SRC) $(HDR) $(CORELIB_HEADERS) | $(WASM_BUILD)
	$(EMCC) $(WASM_CFLAGS) $(WASM_LDFLAGS) -o $@ $(WASM_SRC) -lm
	@echo "wasm: $@ and $(@:.mjs=.wasm) ($$(du -h $(@:.mjs=.wasm) | cut -f1) raw; about 1.4 MB as a CDN sends it -- 'brotli -q 11' gives 1.09 MB here and Cloudflare, compressing on the fly at a lower quality, sent 1,450,978 bytes when this was measured on the live site)"

# The same sources linked as a command node can run, so the suite can be pointed at wasm32. See
# WASM_CLI_LDFLAGS in the top-level Makefile for why that needs different link flags rather than
# extra ones, and the gate's wasm32 job, which runs the suite against it.
wasm-cli: $(WASM_BUILD)/ziman-cli.js

$(WASM_BUILD)/ziman-cli.js: $(WASM_SRC) $(HDR) $(CORELIB_HEADERS) | $(WASM_BUILD)
	$(EMCC) $(WASM_CFLAGS) $(WASM_CLI_LDFLAGS) -o $@ $(WASM_SRC) -lm
	@echo "wasm-cli: $@ -- run it with tools/wasm/ziman-wasm, or BIN=tools/wasm/ziman-wasm ./tests/run_tests.sh"

$(WASM_BUILD):
	@mkdir -p $(WASM_BUILD)

wasm-if-available:
	@if command -v $(EMCC) >/dev/null 2>&1; then \
	    $(MAKE) wasm; \
	else \
	    echo "wasm-if-available: skipped -- $(EMCC) is not on PATH, so the browser build cannot be made"; \
	fi
