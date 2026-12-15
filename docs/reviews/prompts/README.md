# Review prompts

Prompts for independent work on Ziman by someone with no prior context, meant to be re-run every so often (before a release, after a large batch of changes) to see what changed. Each takes a different seat, and they deliberately do not overlap: one judges the language, one judges using it, one judges the C it is written in, and one designs how the code should look. (`generation-benchmark.prompt.md` is a fifth file here but not a fifth seat -- it is the protocol for a benchmark wave, documented beside these because a wave whose prompt is not written down cannot be repeated.)

**Keeping these current is part of running them.** Every factual claim in a prompt is a claim about a repository that moves, and a stale one costs the agent real work: the 2026-12-14 pass found the C prompt asserting there was no sanitizer target (there are four), the developer prompt pointing at `tests/run-all.sh` (moved to `src/test/other/run-all.sh`), two prompts citing `lib/prelude.zm` (ten files under `lib/prelude/` since the split), and every size figure in the C prompt understating the tree by a third or more. Before a wave, re-measure the numbers and re-check the paths; the prompts now say where they have been wrong before, so the agent distrusts the right lines.

| Prompt | Reviewer | Reads | Writes |
|---|---|---|---|
| `language-design-review.prompt.md` | a programming-language design and implementation expert | the manuals, `src/`, `lib/`, the tests, and the backend as evidence | `../language-design-review-{DATE}.md` |
| `developer-experience-code-review.prompt.md` | a backend developer who learns Ziman from the manuals, then reviews the library and the Ziman backend | the manuals, `lib/`, `health-record-backend-ziman`, the Spring backend as the reference | `../developer-experience-code-review-{DATE}.md` |
| `c-implementation-review.prompt.md` | a senior C programmer, judging the implementation **as C** rather than the language it implements | `src/` (not the generated `*_source.h`), `docs/MEMORY.md`, `tests/c/`, the Makefile and the vendored collector's flags | `../c-implementation-review-{DATE}.md` |
| `code-style-and-colouring.prompt.md` | a language-tooling architect who designs formatters and highlighting | `docs/syntax/`, `src/format.c` with `ziman --fmt` as the oracle, `editors/vscode/` as prior art, `src/lsp.c` | `../code-style-and-colouring-{DATE}.md` |

The last one is the odd one out, and it is worth knowing why. It is an architecture task rather than a critique: it produces a formatting reference and a colouring strategy. It is still a review in the sense that matters, because **Ziman already has a formatter and already has a TextMate grammar**, so the prompt's main job is to stop the architect designing from taste. `ziman --fmt` is named as the oracle, every rule has to be verified by running it, and a formatter decision the architect disagrees with becomes a question for the maintainer rather than a rule in the guide.

## How to run

Start each as a fresh general-purpose agent (they need no context), pasting the text after the `---` line with `{DATE}` replaced by today's date. They can run in parallel, but two of them contend for the machine: the developer review starts servers and runs `src/test/other/run-all.sh`, and the C review builds the whole project several times over with sanitizers and fuzzes the parser — so do not run the backend tests yourself alongside either, and expect the C review to be the slow one. The style prompt is cheap by comparison: it builds once and then runs the formatter on small files. Each reviewer only writes its own report; nothing else in the repos is touched, and the C prompt says explicitly that `git status` must show only its report when it finishes, since it is the one with a reason to try a change.

`/ziman-style-architect` (under `.claude/skills/`) loads the style prompt in the current session instead of starting a fresh agent. It is a pointer at this file rather than a second copy, so there is one source of truth to keep current.

Each prompt tells the reviewer to read the earlier reports last, and to re-run their reproductions to say what is fixed, what still holds and what it disagrees with. Keep old reports: they are the baseline for the next run.

The reports so far, newest per seat first:

| seat | latest report | age at 2026-12-14 |
|---|---|---|
| language design | `language-design-review-2026-10-05.md` | **10 weeks -- the stalest** |
| developer experience | `developer-experience-code-review-2026-10-14.md` | 9 weeks |
| C implementation | `c-implementation-review-2026-10-14.md` | 9 weeks |
| style and colouring | `code-style-and-colouring-2026-11-16.md` | 4 weeks |

Plus the undated originals (`language-design-review.md`, `developer-experience-code-review.md`, 2026-09-26 at commit `0345ba9`), `pl-expert-review-2026-09-23.md`, and the benchmark reports `llm-benchmark-2026-09-28/10-09/10-12.md`.

The style prompt's first run corrected two of its own premises, which is the point of writing them down: `--fmt-width N` does not exist (the flag is `--width=N`) and `documentHighlightProvider` turned out to be a plain word match, so it is no evidence that occurrence resolution exists. Both are fixed in the prompt. Its headline finding is a formatter bug: three or more operator-continued lines get an alternating indent, idempotently, so `fmt-check` enforces the zigzag.
