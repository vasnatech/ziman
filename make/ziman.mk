# make/ziman.mk -- running Ziman: the language suites, the standard library, and its tools.
#
# Every target here runs the built binary over Ziman source: the language fixtures under
# tests/lang/, the stdlib #[test] units under tests/stdlib/, the integration suites that need a
# database or OpenSSL, the linter, the coverage report and the formatter.
#
# Variables live in the top-level Makefile, never here.

# The `#[test]` units for the bundled modules, under tests/stdlib/. There were **zero** `#[test]`
# functions in 50,000 lines of Ziman until F134, in a language that ships the attribute, the runner
# and an assertion module -- C13 removed the stated reason (an unreachable sibling test directory)
# and nothing followed. The argument for them is not principle but two defects: B12 (a missing
# `ORDER BY`) and E25 (an unpadded fraction in a sort key) both live below the level any end-to-end
# check can see, and both would have been one assertion here.
#
# They live outside lib/ on purpose. Bundling is driven by the explicit CORELIB_MODULES list, so a
# test file in lib/ would not be embedded -- but docs/lib generation, `make lint` and
# `make lib-coverage` all glob lib/**/*.zm and would each need an exception.
lib-tests: $(BIN)
	@./$(BIN) test tests/stdlib/*.zm

# How many fixtures `test` and `test-nogc` run at once; FIXTURE_JOBS=1 for one after another. The
# two targets themselves must not overlap: a fixture's temporary files are named for the fixture.
FIXTURE_JOBS ?= $(shell getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)

test-nogc: ziman-nogc
	JOBS=$(FIXTURE_JOBS) BIN=./ziman-nogc ./tests/run_tests.sh

test: $(BIN)
	JOBS=$(FIXTURE_JOBS) ./tests/run_tests.sh

# Every tests/lang fixture again with the GcHeap collecting at every 64th safe point, the fixtures
# spread over the cores. Not part of check-fast, which it would roughly double; the Gate workflow
# runs it as a job of its own. GC_STRESS=1 for the exhaustive version (see the script).
gc-stress-sweep: $(BIN)
	./tests/run_gc_stress_sweep.sh

# The Postgres driver tests: need docker/podman and a postgres:17 image
# (see tests/run_pg_tests.sh), so they are not part of `make test`.
test-pg: $(BIN)
	./tests/run_pg_tests.sh

# The MySQL driver tests: need docker/podman and a mysql:8.0 image
# (see tests/run_mysql_tests.sh).
test-mysql: $(BIN)
	./tests/run_mysql_tests.sh

# The TLS client tests: need the openssl binary (see tests/run_tls_tests.sh).
# The bundled library and the extra test programs are kept formatted by `ziman --fmt`
# (tests/lang is not: fixtures that test error positions depend on their exact layout).
#
# This repo only. The sample backend lives in a sibling checkout and has its own target below --
# it used to be in this one, which made a gate on *this* repo fail for a file in another, and meant
# anyone without that checkout could not run `make fmt-check` at all. Found when `make check` first
# ran the whole set together: it had been failing on three of the backend's files.
# `--canonical` as well as plain `--fmt`, added 2026-10-12 (docs/reviews/tasks/ F80). Both corpora
# already passed it, so this changed no file -- what it changes is that they are now *held* to it
# rather than happening to agree, and that the flag is exercised by something. The consequence worth
# naming: `--canonical` settles brace placement, so this repo now requires K&R braces where plain
# `--fmt` would also accept Allman.
# **The gallery is in the gate because it is the only program that uses all of `lib/ui`.**
# Type-checking it is what notices an API break the moment it is made, rather than the next
# time someone opens a window -- and it costs a load, not a run. It cannot be *run* here: a
# window needs `make gui`, which is a separate binary, and a headless gate has no display to
# open one on.
gallery-check: $(BIN)
	ZIMAN_MODULE_PATH=gallery/ui/desktop ./$(BIN) --check gallery/ui/desktop/gallery.zm
	ZIMAN_MODULE_PATH=gallery/ui/desktop ./$(BIN) --lint --check gallery/ui/desktop/gallery.zm
	ZIMAN_MODULE_PATH=gallery/ui/desktop ./$(BIN) test gallery/ui/desktop/highlight_test.zm gallery/ui/desktop/state_test.zm
	@python3 tools/check_gallery_keywords.py
	@python3 tools/check_gallery_covers_controls.py ./$(BIN)

# Open the gallery. **A separate binary and a module path**, which is the whole reason this target
# exists: `ziman-gui` is built by `make gui` and goes stale the moment `lib/ui` changes, and the
# gallery reads its own source off the disk, so it has to be run from the repository root. Three
# facts nobody should have to remember to look at a window.
gallery: gui
	ZIMAN_MODULE_PATH=gallery/ui/desktop ./ziman-gui gallery/ui/desktop/gallery.zm

fmt-check: $(BIN)
	./$(BIN) --fmt --check $$(find lib gallery docs/lib/examples docs/reviews/benchmark/reference tests/integration/pg tests/integration/mysql tests/integration/tls tests/integration/shutdown tests/integration/keepalive tests/integration/json_schema tests/bench -name '*.zm')
	./$(BIN) --fmt --canonical --check $$(find lib gallery docs/lib/examples docs/reviews/benchmark/reference tests/integration/pg tests/integration/mysql tests/integration/tls tests/integration/shutdown tests/integration/keepalive tests/integration/json_schema tests/bench -name '*.zm')
fmt-check-backend: $(BIN)
	@if [ -d "$(BACKEND_DIR)/src" ]; then \
	    ./$(BIN) --fmt --check $$(find $(BACKEND_DIR)/src -name '*.zm') && \
	    ./$(BIN) --fmt --canonical --check $$(find $(BACKEND_DIR)/src -name '*.zm'); \
	else \
	    echo "SKIP fmt-check-backend: $(BACKEND_DIR)/src is not checked out"; \
	fi

# In `make check` since 2026-10-12. It was not, which is how a `len(result) >= 5` assertion on
# document highlight survived while the handler answered with every word that matched the text:
# nothing in the gate ran the file that would have been strengthened (docs/reviews/tasks/ F77).
test-lsp: $(BIN)
	python3 tests/integration/lsp/lsp_test.py ./$(BIN)

test-tls: $(BIN)
	./tests/run_tls_tests.sh

# The TLS suite as part of `make check`, when it can run. It needs `openssl` on PATH -- the harness
# generates certificates with it and starts two `openssl s_server` processes -- which is why it was
# left out of `check` in the first place. Leaving it out had a cost: **no TLS code path in this
# project had ever run under a sanitizer**, and that is how a use-after-free on an `SSL` object
# survived A24, a review specifically about races in that file (docs/reviews/tasks/ A36, and A32
# for the bug). Skipped with a word rather than silently, so a machine without openssl still gets a
# green `check` and knows what it did not run.
# Type-checks and runs the North Star application -- the slice of the health-record backend
# docs/roadmap/'s first section names as the target this language exists to reach. It lives in a
# sibling checkout, so this follows tls-if-available: run it when it is there, say so when it is
# not, never fail for its absence. It had been broken for some time before this existed
# (docs/reviews/tasks/ F25), which is the argument for having it: nothing here was watching the
# one application that defines "capable enough".
# How `use` finds a module that is not beside the importing file: ZIMAN_MODULE_PATH, and a
# `ziman.toml` marking the project root. A script rather than a fixture because the entry file has
# to sit *below* the root, which tests/run_tests.sh's `name/main.zm` layout cannot express -- see
# the script's own header.
# `ziman --api`, which answers "what does this module offer" -- the question the 2026-10-09
# generation benchmark measured as its largest cost. A script, not a fixture: it is a command that
# takes no program.
# **`./$(BIN)`, not `$(BIN)`.** A target that hands a script or a tool the bare word `ziman` asks
# the shell's PATH for a binary rather than the one just built: on a machine with an installed
# ziman the gate checks that stale copy, and on a clean clone it finds nothing -- `api-check`
# reported 32 failures and `vscode-grammar-check` a FileNotFoundError. Every call site in both
# .mk files now writes `./$(BIN)`; the scripts' own defaults always had the `./`.
api-check: $(BIN)
	@./tests/run_api.sh ./$(BIN)
	python3 tools/check_builtins.py

module-path-check: $(BIN)
	@./tests/run_module_path.sh ./$(BIN)

private-file-check: $(BIN)
	@./tests/run_private_file_test.sh ./$(BIN)

# **`--deny` fails closed, and this is what keeps it so.** `--capabilities` exits 1 while any
# registered native has no class in src/capability.c's table, so a new native cannot reach a
# release unclassified -- where every policy would refuse it, but nobody would have decided whether
# it should be. Then every way a path can leave an --allow-write/--allow-read root, tried against
# the file system (tests/run_capability_test.sh says why that is a script).
capability-check: $(BIN)
	@./$(BIN) --capabilities >/dev/null
	@./tests/run_capability_test.sh ./$(BIN)

# **`--receipt` writes what the run touched, on every way out.** Each kind of crossing with its
# count, 10,000 writes as one entry, a refusal recorded, an environment value nowhere in the file,
# the error, exit and signal paths, the rename into place -- and every receipt it writes held to
# docs/syntax/receipt.schema.json, which must still be what tests/receipt/receipt.zm generates.
receipt-check: $(BIN)
	@./tests/run_receipt_test.sh ./$(BIN)

# Two compile-time blowups that `make check` would otherwise never notice, because every fixture it
# runs is small: the loader was cubic in a dotted chain and the formatter quadratic in commas on one
# line, and both were found by a fuzzer rather than by the suite. The bounds are 100x the healthy
# time, so this separates linear from not, rather than fast from slow.
perf-guards: $(BIN)
	@./tests/run_perf_guards.sh ./$(BIN)

# The shadow gate stood here from F176 to F180. It ran the new resolver beside the hand-written
# dispatch arms and failed if they ever chose differently -- 1372 files, 661 calls, zero
# disagreements, falling to 393 and then to none as the arms were deleted one group at a time. It
# is removed rather than kept green: with the last arm gone it has no second opinion to compare
# against, and a gate that can only pass is worse than no gate. What replaces it is the ordinary
# suite, which the resolver now answers every one of those 1085 fixtures through.

# Stage 2 of docs/design/full-overloading.md: the declaration-site check, held as a prediction.
# The design says exactly `concat` and `mutable` are unresolvable; a third name means the design
# is wrong rather than the declaration, and that has to be noticed before a later stage leans on
# it. Cheap -- one --check of one fixture, since the sets live in the prelude that every program
# merges.
# A library function's `// Also called: a, b.` line is read by the compiler as text, so one in the
# wrong place or shape is silently never consulted. tools/check_also_called.py says why each rule.
also-called-check:
	@python3 tools/check_also_called.py lib

overload-sets-check: $(BIN)
	@./tools/overload_sets.sh ./$(BIN)
	@python3 tools/check_set_adjacency.py

# The gallery's design files, against the dialect curly's tools define. Skips when curly is not
# checked out beside this repository, which is the `northstar-if-available` pattern and the same
# argument: a gate that depends on another checkout should say so and step aside, not fail.
design-if-available: $(BIN)
	@./tests/run_design_check.sh ./$(BIN)

northstar-if-available: $(BIN)
	@./tests/run_northstar.sh ./$(BIN)

northstar-both: $(BIN)
	@set -e; app=$${ZIMAN_NORTHSTAR:-../health-record/health-record-backend-ziman}; 	if [ ! -x "$$app/src/test/other/run-all.sh" ]; then 	    echo "northstar-both: no North Star checkout at $$app (set ZIMAN_NORTHSTAR)"; exit 1; 	fi; 	cd "$$app/src/test/other" && ZIMAN=$(abspath $(BIN)) ./run-all.sh --both

# Both builds, because the TLS suite ran only against $(BIN) and that is exactly how A39 survived:
# two `value_string` calls handed a borrowed pointer to a stack array, which the default build
# happened to read back intact and `ziman-nogc` at -O2 did not -- `peer_certificate_subject`
# returned "" for every certificate there, 3 of 3 runs, while the gate stayed green. The whole
# suite takes under a second, so running it twice is the cheapest of the three gaps of this shape
# this file has now grown a fix for (see B7's --postgres job and E21's --fmt --check).
# Poppler's pdfinfo/pdftotext checking lib/graphics' PDF output -- an independent reader agreeing,
# which `pdfobj.check` cannot be: that is this project's reader agreeing with its own writer, and a
# malformed file can be perfectly self-consistent. Follows tls-if-available: run it when the tools
# are there, say so when they are not, never fail for their absence.
pdf-if-available: $(BIN)
	@if command -v pdfinfo >/dev/null 2>&1 && command -v pdftotext >/dev/null 2>&1; then \
	    ./tests/run_pdf_tests.sh ./$(BIN); \
	else \
	    echo "pdf-if-available: skipped -- no pdfinfo/pdftotext (poppler-utils)"; \
	fi

# python3's `jsonschema` holding `#[derive(Json(schema: true))]` to the decoder it describes -- a
# validator this project did not write, asked about thousands of documents the decoder is asked
# about too. Follows pdf-if-available: run it when the package is there, say so when it is not,
# never fail for its absence.
json-schema-if-available: $(BIN)
	@if command -v python3 >/dev/null 2>&1 && python3 -I -c "import jsonschema" >/dev/null 2>&1; then \
	    ./tests/run_json_schema_tests.sh ./$(BIN); \
	else \
	    echo "json-schema-if-available: skipped -- no python3 jsonschema package"; \
	fi

tls-if-available: $(BIN) ziman-nogc
	@if command -v openssl >/dev/null 2>&1; then \
	    ./tests/run_tls_tests.sh && BIN=./ziman-nogc ./tests/run_tls_tests.sh; \
	else \
	    echo "tls-if-available: skipped -- openssl is not on PATH, so the TLS suite cannot run"; \
	fi

# Fails when the generation benchmark's own reference solutions stop compiling or stop printing what
# their task says they print. The benchmark is 50 task prompts with expected outputs
# (docs/reviews/benchmark); an `expected.txt` records what Ziman did on the day it was written, not
# what it must do forever, so a failure here means a language or library change has moved under the
# task set and the *tasks* need revisiting. Half a second, because it is 50 small programs.
benchmark-check: $(BIN)
	@./docs/reviews/benchmark/run.sh docs/reviews/benchmark/reference ./$(BIN) | tail -1
	@./docs/reviews/benchmark/run.sh docs/reviews/benchmark/reference ./$(BIN) | grep -q "50 compiled, 50 correct, 0 missing" \
	    || { echo "benchmark-check: the reference solutions no longer match their expected output"; exit 1; }

# `--lint` over every library module. Two things had to be true before this could exist at all,
# and neither was (docs/reviews/tasks/ F133).
#
# `--lint` refused a module with no `main`, so it could only ever be pointed at an entry point.
# And a module reached through `use` is normally the *bundled* copy, whose declarations carry a
# NULL `source_file` -- which is exactly the flag the lint uses to tell "your code" from the
# standard library, so every finding in `lib/` was discarded before it was printed. Pointing
# ZIMAN_MODULE_PATH at the sources makes them load from disk with real paths, and the findings
# appear.
#
# What that was hiding: the `spawn` rule's own message is "whoever is waiting on that channel
# waits for ever", which is A47 word for word, and it could not see the two `spawn serve` calls
# that had it.
#
# **Gated since 2026-10-30**, which is what the note that stood here asked for: "either those
# three resolved or a way to record 'bounded, and here is why' in the source, the way `xalloc-ok:`
# does for check_xalloc.py". Both, in the end -- `// lint-ok: <reason>` exists (the reason is
# required, a bare marker is refused) and the findings went 43 -> 0, of which 7 are marked bounded
# and the rest were fixed. The three the old note named had already gone by then, which is its own
# small lesson about a comment listing specific line numbers.
#
# Two gaps it had on top of the findings: `lib/graphics` was missing from the module list, so its
# 12 modules had never been linted at all, and the prelude is not importable so no generated entry
# could reach it -- `--lint-bundled` is what lints it, and it found three discards that should have
# been the bare `_`. One of the 43 was the lint's own bug: a binding used only as the receiver of a
# called field (`c.close()`) was reported as never read, so `--lint` was telling people to delete
# bindings their program calls through.
lint lint-lib-check: $(BIN)
	@python3 tools/lint_lib.py

# A line-coverage figure for lib/, merged across the whole fixture suite. Not in `check`: it runs
# every fixture again under --coverage and takes a few minutes, which is a reporting job rather
# than a gate. See tools/lib_coverage.py on why `lib/` was invisible to --coverage until now
# (the same bundled-module blindness as F133's) and why the drivers are reported separately.
lib-coverage: $(BIN)
	@python3 tools/lib_coverage.py
