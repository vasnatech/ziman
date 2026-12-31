# make/docs.mk -- generating the documentation and checking it has not drifted.
#
# docs/lib/ and docs/CORELIB.md are generated from lib/'s own declarations, docs/design/journal/ carries
# a generated section index, and the rest of these read the hand-written pages looking for a claim
# the sources no longer support -- a module that was deleted, a "not yet" that shipped, an example
# that stopped compiling.
#
# Variables live in the top-level Makefile, never here.

# docs/CORELIB.md and the manual in docs/lib/ are generated from the lib/core and lib/db modules' own `pub` declarations
# (see tools/gen_corelib_reference.sh) -- not run as part of `make`/`make
# all` since it's a doc, not a build input; run by hand after touching
# any core module's public API. The generated file is still checked into
# git (unlike build/*_source.h) since it's meant to be read on GitHub, not
# just consumed by the build.
corelib-reference:
	./tools/gen_corelib_reference.sh > docs/CORELIB.md
	python3 tools/gen_lib_manual.py
	python3 tools/gen_lib_deps.py

# Fails when docs/CORELIB.md is not what the current lib/ sources generate (run
# `make corelib-reference`). Added in F167, which found the committed file already wrong: it had
# the `schedule` section before `sqlite` and `server`, where the generator emits `lib/time/*.zm`
# last. `lib-manual-check` below diffs `docs/lib` only, so the other generated page had no gate at
# all and nobody could have noticed -- the same hole, in the same shape, as `src/lsp.c`'s
# hand-kept builtin list that the same task replaced.
corelib-reference-check:
	./tools/gen_corelib_reference.sh > docs/CORELIB.md
	git diff --exit-code --stat -- docs/CORELIB.md

# Fails when docs/lib is not what the current lib/ sources generate (run `make corelib-reference`).
lib-manual-check: $(BIN)
	python3 tools/gen_lib_manual.py
	python3 tools/gen_lib_deps.py
	git diff --exit-code --stat -- docs/lib

# Fails when a lib/ comment says a shipped feature does not exist.
#
# `docs/reviews/tasks/` records what shipped; `tools/gen_lib_manual.py` republishes lib/ comments
# verbatim into docs/lib/ and `ziman --api` prints them. So a comment saying F277 does not exist is
# not a private note going stale -- it is the library's own manual telling a reader that what they
# are using has not been written. Narrow on purpose: see the script's header for why `until F54` is
# correct history and must not be flagged, and for the one exemption this has.
feature-claims-check:
	python3 tools/check_feature_claims.py

# Fails when `tools/gen_lib_map.py` cannot run.
#
# **It is here because nothing ran it.** The script raised `KeyError: 5` for an unknown length of
# time -- its layer-label table was written for a four-layer lib/ and the sources grew to six --
# and no target noticed, because its output is for a website that does not exist yet and is not
# committed, so the usual `git diff --exit-code` shape does not apply. Running it and throwing the
# output away is the whole check: a generator that crashes is the only failure it can have, and
# that is exactly the failure it had.
lib-map-check:
	@python3 tools/gen_lib_map.py $(shell mktemp -t ziman-lib-map-XXXXXX.html) >/dev/null
	@echo "ok   gen_lib_map.py runs"

# Fails when a page shows a program that is not the program it names. `tools/gen_highlight.py`
# fills every `<pre data-ziman="...">` on ziman.dev and the one fenced block in README.md from the
# fixture each declares, and this says whether doing so would change anything.
#
# **The README has claimed since it was written that its example is `tests/lang/readme_example.zm`,
# "run by the test suite, so it stays true".** It was true by hand until 2026-11-15, which is to
# say it was true until someone edited one of the two -- and the site's copy had already drifted: a
# line the page wrapped to fit its column was not the line in the file. Now both are generated from
# it, and the claim is enforced rather than repeated.
highlight-check:
	@python3 tools/gen_highlight.py --check websites/ziman.dev/index.html
	@python3 tools/gen_highlight.py --check README.md

# Fails when the site would not publish: a file missing, the title gone, the CNAME wrong, an
# unclosed tag, or -- the one that actually bit -- a worked example the page does not link.
#
# **It is here because the deploy was the only thing running it, and a deploy reports after the
# push.** `websites/README.md` says in as many words that `make check` does not look at
# `websites/`, and on 2026-11-15 that cost four red deploys in a row: four examples were added over
# a day's work (charset, ini, svg, icons) and nothing local knew the page had to list them. The
# check was always cheap; it was only ever in the wrong place.
#
# **The map is drawn first, as the deploy draws it.** `library-map.html` is generated from lib/ and
# gitignored, so a clean clone does not have it -- and `index.html` links to it, which the file
# check added in 943fbe08 now reports. Drawing it here matches the workflow's own order and has
# the side benefit that the generator, and the HTML it produces, are gated before a push rather
# than only during one.
site-check:
	@python3 tools/gen_lib_map.py websites/ziman.dev/library-map.html
	@python3 tools/check_site.py websites/ziman.dev --examples docs/lib/examples

# Fails when the editor grammar stops giving a token the scope it is meant to. The grammar had no
# test of any kind until 2026-10-12 -- nothing loaded it, nothing asserted a scope -- and three real
# gaps sat in it unnoticed (`internal` matched nothing, `#![...]` was not an attribute, `val`/`var`
# shared one scope). It needs no binary: the grammar is data and this reads it.
grammar-check:
	python3 tools/check_grammar.py

# Fails when docs/syntax/ or a lib/**/*.zm doc comment claims some `pub` name is "not yet"
# supported when it's already declared -- see tools/check_not_yet.py's own header comment.
not-yet-check:
	python3 tools/check_not_yet.py
	python3 tools/check_claims_have_proof.py

# Fails when README.md's module table disagrees with the modules' own `#![experimental]`
# attribute -- see tools/check_experimental.py's own header comment.
experimental-check:
	python3 tools/check_experimental.py

# Fails when README.md, docs/TUTORIAL.md, docs/syntax/ or docs/CHEATSHEET.md names a module that
# lib/ no longer has, or a function a module no longer exports -- see tools/check_doc_modules.py's
# own header comment. The generated docs (docs/lib/, docs/CORELIB.md) cannot go stale; these four
# can, and F138 was one that did, for months, in the first file a newcomer reads.
doc-module-check:
	python3 tools/check_doc_modules.py

# Regenerates the design journal's index, docs/design/journal/README.md -- see
# tools/gen_design_index.py.
design-index:
	python3 tools/gen_design_index.py

# Rewrites lib/core/charset/tables.zm, the single-byte character sets -- see
# tools/gen_charsets.py for why they are generated rather than written.
charsets:
	python3 tools/gen_charsets.py

# Fails when the committed tables are not what the generator emits, the same `git diff` shape
# `lib-manual-check` uses. **The tables come from Python's codec data, so this also catches a
# Python whose tables differ** -- which would be news worth having rather than a nuisance: these
# mappings have not changed in twenty years. The aliases are the generator's own list and the file
# names no Python version, so upgrading Python alone does not turn this red.
charsets-check:
	python3 tools/gen_charsets.py
	git diff --exit-code --stat -- lib/core/charset/tables.zm

# Fails when the committed index is not what the journal's entries now are: the same `git diff`
# shape lib-manual-check uses, because a hand-kept index of that much text is wrong within a month.
design-index-check:
	python3 tools/gen_design_index.py
	git diff --exit-code --stat -- docs/design/journal/README.md

# Fails when a Ziman example in docs/syntax/ no longer compiles (or, if it is tagged `fails`,
# when it starts compiling) -- see tools/check_syntax_examples.py's own header comment. Needs the
# binary, since it compiles every example with it.
syntax-check: $(BIN)
	python3 tools/check_syntax_examples.py

# The editor grammar, generated like the manuals rather than hand-kept. On 2026-10-19 its lists
# still named `ArrayBuilder`, `sb_append`, `mapb_set` and `concat_arrays` -- all deleted during
# F149-F162 -- and knew none of the 28 names F178-F180 unprefixed. Nothing was watching, which is
# the same hole `src/lsp.c` had before F168 and the reason both are now derived.
vscode-grammar:
	python3 tools/gen_vscode_grammar.py ./$(BIN)

vscode-grammar-check: $(BIN)
	python3 tools/gen_vscode_grammar.py ./$(BIN)
	git diff --exit-code -- editors/vscode/syntaxes/ziman.tmLanguage.json

# The grammar's name lists are derived, but `showcase.zm` -- the file the extension's README sends a
# reader to in order to eyeball a highlighting change -- was hand-written and compiled by nothing.
# By 2026-10-21 it called `set_union` and `map_get`, renamed to `union` and `get` by F195-F201, so
# the demonstration of the language named two functions the language does not have. Compiling it is
# the whole guard, and it catches the next rename for free. `--fmt --check` as well, since a file
# shown off as exemplary should be formatted the way the formatter formats it.
#
# This checks `models/user.zm` too, which showcase.zm `use`s and which has no `main` of its own.
showcase-check: $(BIN)
	./$(BIN) --check editors/vscode/showcase.zm
	./$(BIN) --fmt --check editors/vscode/showcase.zm

# Fails when any **program** this repository ships does not pass `--lint`: the 67 worked examples
# the library manual prints, and `showcase.zm`.
#
# **Why programs and not `lib/`.** `--lint` reports findings in your own code, and a library module
# is not a program: `ziman --lint lib/core/uuid.zm` loads it as an *entry*, where its own
# declarations go unqualified -- so `pub fn format(u: Uuid)` shadows the builtin `format` for every
# other module in the graph and `lib/core/net.zm` is reported as calling it with two arguments.
# `--check` on the same path says the same thing plus "no 'main' function found", so this is not a
# `--lint` fault; linting a bundled module in place is a thing the compiler cannot do yet, and
# `lib/db/eql.zm`'s real unused `val d` is only visible in the broken mode. That gap is recorded in
# docs/roadmap/ rather than worked around here.
#
# **It found five real things on the first run**, which is the argument for having it: three
# `spawn` without `on_error` holding a Channel -- the deadlock the rule exists for -- and three
# unused vals in `showcase.zm`, the file the extension's README sends a reader to as exemplary.
# `showcase-check` already argues that such a file should be formatted the way the formatter
# formats it; passing the linter is the same argument.
# Fails when the formatter's 16 MB output cap stops being comfortably larger than the largest
# real file, which is the claim `src/format.c`'s own comment makes about it. That claim was a
# number written by hand and it went stale twice as lib/ grew and lib/http/server.zm was split
# into eight parts -- 180x, then 90.3x, then 31.1x -- so the margin is computed here instead.
#
# **The floor is 10x rather than today's figure.** This guards against the cap becoming tight,
# not against lib/ui growing, and a gate that fails the day a file grows is a gate somebody
# deletes.
format-cap-check:
	@biggest=$$(find lib gallery -name '*.zm' -printf '%s\n' | sort -n | tail -1); \
	ratio=$$((16777216 / $$biggest)); \
	if [ "$$ratio" -lt 10 ]; then \
		echo "format-cap-check: the 16 MB output cap is only $${ratio}x the largest .zm ($$biggest bytes) -- raise the cap or split the file" >&2; \
		exit 1; \
	fi; \
	echo "format-cap-check: 16 MB is $${ratio}x the largest .zm ($$biggest bytes)"
lint-check: $(BIN)
	@set -e; for f in docs/lib/examples/*/*_example.zm editors/vscode/showcase.zm; do \
		./$(BIN) --lint "$$f" || { echo "lint-check: $$f has findings" >&2; exit 1; }; \
	done; echo "lint-check: $$(ls docs/lib/examples/*/*_example.zm | wc -l) examples and showcase.zm, no findings"

# Fails when a design doc has no `Status:` and when one claiming nothing is built sits above a
# dated "this shipped" marker in its own body. Three documents drifted that way before this
# existed -- see the script's own header.
design-status-check:
	python3 tools/check_design_status.py

# Fails when the worked example above a `template.must_parse(` is not text a fixture shows being
# generated. Those comments are copies of generated output -- see tools/check_template_examples.py
# for why a copy of generated output is checked here rather than trusted.
template-example-check:
	python3 tools/check_template_examples.py

# AGENTS.md promises that everything in it is a command you can run. This is what keeps that
# true: every `--flag` it names is one `ziman --help` knows, and every path it points at exists.
# It needs the binary, which is why it takes $(BIN) rather than being pure Python like its
# neighbours here.
agents-check: $(BIN)
	@python3 tools/check_agents_doc.py ./$(BIN)

# A download URL has to name a version, so it is the one thing in the tree that goes stale
# because someone cut a tag rather than because someone edited a file.
release-link-check:
	@python3 tools/check_release_links.py

# The website has no build step and nothing regenerates it, so its sentences go stale when
# something else changes -- four did on 2026-12-11 alone. This holds the two that are *derived*,
# the architectures the release builds and the platforms the gate builds on, to the workflows
# that declare them. Adding a platform is meant to fail until the page says so.
site-claims-check:
	@python3 tools/check_site_claims.py websites/ziman.dev/index.html

# A capability a fixture asks for must be one a probe can answer. A token with no probe is never
# available, so that fixture is skipped on every platform for ever and still reports -- nothing
# looks wrong and the coverage is simply gone. A typo does exactly that.
needs-check:
	@python3 tools/check_needs.py

# A fixture a workflow skips must exist. `tests/run_tests.sh` cannot tell a typo from a deleted
# fixture, so a SKIP word matching nothing is silently a no-op and the skip stops happening --
# which surfaces as a platform going red for a reason its workflow thought it had covered. Twelve
# such names across two workflows as of the crypto_passwords split, one of them the release build's.
skip-names-check:
	@python3 tools/check_skip_names.py

# The card every link to the site unfurls as is drawn from a live fixture, so editing that
# fixture would leave it quoting code the project no longer has. Drawing needs a browser; this
# checks offline that the sources are the ones it was drawn from.
og-image-check:
	@python3 tools/check_og_image.py

docs-check: feature-claims-check format-cap-check lint-check lib-manual-check corelib-reference-check charsets-check not-yet-check experimental-check doc-module-check syntax-check design-index-check design-status-check vscode-grammar-check showcase-check lib-map-check highlight-check site-check template-example-check agents-check release-link-check site-claims-check og-image-check skip-names-check needs-check
