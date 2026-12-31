# Tasks from the 2026-09-26 reviews

The two reviews merged and de-duplicated: [language-design-review.md](../language-design-review.md) (**L**) and [developer-experience-code-review.md](../developer-experience-code-review.md) (**D**). Items refer to the reports' own numbering (`L P0-1` is the language review's recommendation P0-1, `D B4` the developer review's bug B4, `D item 9` its action-list item 9, `D S1` its security issue S1).

A second pair of reviews was run on 2026-10-05 from the same prompts: [language-design-review-2026-10-05.md](../language-design-review-2026-10-05.md) (**L2**) and [developer-experience-code-review-2026-10-05.md](../developer-experience-code-review-2026-10-05.md) (**D2**), cited the same way (`L2 P0-3`, `D2 item 7`, `D2 B2`). Their tasks are appended to the sections below, de-duplicated across the pair as the first pair was: where both reviews found one thing there is one task citing both, which is also the strongest evidence in this list. Neither found a type-soundness hole, and both re-ran the earlier reports' reproductions rather than trusting the ticks here -- 44 of 45 language tasks and all four earlier DX P0s confirmed genuinely closed.

A third review followed on 2026-10-08, from a new prompt pointed at the hand-written C the other two judge only incidentally: [c-implementation-review-2026-10-08.md](../c-implementation-review-2026-10-08.md) (**I**), cited the same way (`I P0-1`, `I P1-3`). Its tasks are appended to the sections below. It is the first of the three to read the implementation as C -- sanitizers, a fuzzer, the two collectors' differing `free` -- and the first to find a segfault reachable from pure Ziman (A16) and a crash in the language server (A15); both P0s are small fixes and neither needs a language decision. It re-ran the earlier reports' reproductions as the second pair did: A11's quadratic `build_trace` and A12's spawned-thread hang are genuinely closed, measured not assumed. Two corrections it brought back are recorded where they belong rather than only here -- **A1 overclaims** (the parser guard it reports covers two of the three places that recurse; see A15), and a lead this file's own session formed, that `-fwrapv` was load-bearing for `native_bits.c:96`, it tested four ways and rejected (A21).

With the review backlog closed on 2026-10-09 (all 125 tasks), the next three are the first here that come from no review at all: they are lifted out of [../../roadmap/README.md](../../roadmap/README.md) (**R**, cited by the roadmap line they came from). Only the items that are *ready to start* were lifted. The ten open entries in the roadmap's "Larger, needs its own design pass" section were deliberately **not** mirrored here: each would flatten paragraphs of design reasoning into a headline, none has a checkable done condition, and keeping one item in two files is how "No map/dictionary type" survived long after `Map` shipped (c0ba4ab). The roadmap stays the home for a direction; this file holds work with a verifiable end.

A fourth prompt was added on 2026-10-11 and run the same day, the first here that is an architecture task rather than a critique: [code-style-and-colouring-2026-10-11.md](../code-style-and-colouring-2026-10-11.md) (**SC**, cited by its finding number -- `SC finding 1` -- since its findings are numbered rather than prioritised). Two letters, not `S`, because `S` is already the effort marker. It produced the first tasks in this file that come from reading a *tool's* behaviour rather than the language's: `ziman --fmt` was its oracle, so each of its findings is a difference between what the formatter does and what is written down, or a gap in the TextMate grammar. It also corrected two premises in its own prompt, both now fixed there (`--fmt-width N` does not exist; `documentHighlightProvider` is a word match and so is no evidence that occurrence resolution exists).

A fifth review, and the second from the C prompt, ran on 2026-10-14: [c-implementation-review-2026-10-14.md](../c-implementation-review-2026-10-14.md) (**I2**), cited as `I2 P0-1`. Its tasks are A37-A46 and F123-F132 below. Two things about it are worth recording here rather than only in the report. **It found HEAD committed red** -- its first act is to record the baseline `make check`, which was failing because `tests/run_api.sh` still asked `--api collections` for a module deleted hours earlier in F122 (fixed in 80c8cb1, and A46 is the gate hole that let it be pushed). And **two of its findings are about what the gates cannot see rather than about the code**: all three sanitizer targets build without `$(GC_FLAGS)`, so they are nogc builds that cannot reach any `#ifdef ZIMAN_GC` path -- which is exactly where A38 and A39 live -- and the previous review's fixes were applied one function at a time, leaving A43, F130 and F131, each the untouched sibling of something that was fixed. It corrected two premises in its own prompt (the Makefile does have sanitizer targets; there is no `__atomic` in `native_http.c`), both now fixed there, and three entries in this file, noted where they belong.

A sixth review, and the third from the developer-experience prompt, ran on 2026-10-14 alongside the C one: [developer-experience-code-review-2026-10-14.md](../developer-experience-code-review-2026-10-14.md) (**DX3**), cited as `DX3 item 4` for its action list and `DX3 D4` for its own bug numbering. `DX3` rather than `D3`, for the same reason `SC` is not `S`: this report numbers its bugs `D1`-`D22` and `D` is already a section letter here, so a bare `D3` would be three different things. Its tasks are A47-A49, B12, B13, C20, C21, D17-D22, E22-E28 and F133-F138 below. Three things from it belong here rather than only in the report. **It re-ran every earlier P0 and P1 and found them genuinely closed**, which is now the second review in a row to verify the ticks in this file rather than trust them. **The scaling question the 2026-10-05 review called decisive is answered**: throughput rises to a plateau at 16 clients and holds at 64 (628 to 2,808 rps on `/health`, 472 to 1,689 on an authenticated read) where six weeks ago every column peaked at 4-8 clients and fell below its single-client figure by 64; registration-burst RSS went from 66 MB climbing to 1.09 GB to 244 MB and flat. And **three of its findings are follow-throughs on tasks this file already ticks**, which is the most useful thing it did: C13 made a sibling test directory reachable *so that* the backend could have unit tests, and 39,000 lines of Ziman still contain zero `#[test]` functions (F134); F13 shipped machine-readable coverage, and `lib/` still has no coverage number because `--coverage` cannot see a bundled module (F135); D8 added `jwt.verify_claims(issuer:, audience:)` to the library, and the backend still calls bare `jwt.verify` (B13). A capability added and never adopted is indistinguishable from one that was never added.

F141 to F145 are the five phases of `lib/graphics`, a 2D drawing model with document and image
backends, raised 2026-10-16 out of asking what it would take to reach export parity with the Spring
backend (PDF is the one format Ziman cannot produce). They are the first tasks here that come from a
design written before any code: `docs/graphics/` has one document per phase plus the architecture
they share, so these entries say what each phase delivers and point there for how.

Effort: **S** = a day or less, **M** = a few days, **L** = a week or more. Tick a box when the task is done; note the commit beside it.

**This is a folder, and the parts are listed below.** It was one 5,333-line, 975 KB file until 2026-10-30; sections A-E have a part each, and F -- 259 entries -- is cut at entry boundaries into parts named for the range each covers, so a task is found by its number. The cut is on size rather than on round numbers because these entries grew from one-liners to full write-ups, and ranges of fifty gave parts of 55 lines and 2,148.

**A task written before 2026-10-30 names the paths of its own date**, and was left as written: `DESIGN.md` is `docs/design/journal/`, `SYNTAX.md` is `docs/syntax/`, `ROADMAP.md` is `docs/roadmap/`. These entries record work done on a day, so editing them to agree with today would falsify the record rather than fix it.

Suggested order: A and B first (B1, B2, B4 and B5 are each about a day or less, and the web client depends on some of them), then C1, C2 and D1, which remove the most everyday friction, then E.

## The parts

- [A. Ziman runtime and safety (P0)](a-runtime-and-safety.md)
- [B. Backend bugs and security (P0)](b-backend-bugs.md)
- [C. Ziman language ergonomics (P1)](c-language-ergonomics.md)
- [D. Ziman library (P1)](d-library.md)
- [E. Backend hardening and features (P1)](e-backend-hardening.md)
- [F1 to F22](f001-f022.md)
- [F23 to F70](f023-f070.md)
- [F71 to F128](f071-f128.md)
- [F129 to F164](f129-f164.md)
- [F165 to F208](f165-f208.md)
- [F209 to F249](f209-f249.md)
- [F250 to F265](f250-f262.md)
- [F269 to F277 — desktop applications (route B)](f269-f277.md)
- [F278 to F279 — the builder half of the variadic builtins](f278-f279.md)
- [F280 — the tab strip](f280.md)
- [F281 — the masked field](f281.md)
- [F282 — the tree](f282.md)
- [F283 — a glyph the face lacks is .notdef, not a crash](f283.md)
- [F284 — the scroll bar](f284.md)
- [F285 — the layout rewrite, declined on measurement](f285.md)
- [F286 — the box widening](f286.md)
- [F287 — the box model learns to centre](f287.md)
- [F288 to F290 — the split pane, the table, and the three roles that had no control](f288-f289.md)
- [F291 to F297 — the look and feel decisions, built](f291-f297.md)
- [F298 to F301 — four more controls](f298-f301.md)
- [F303 to F316 — four more controls, the mouse button nobody could see, and the calendar made real](f303-f308.md)
- [F317 to F320 — a grid, a flow, a border, and the baseline the layout protocol never reported](f317-f318.md)
- [F321 — a table cell holds a value, not a string](f321.md)
- [F322 to F329 — the controls health-record's front end needs](f322-f328.md)
- [F330 — a list holds a value, and the search field learns its own height](f330.md)
- [F331 — navigation: a history, and what a screen change owes the user](f331.md)
- [F332 — charts, the drawing half](f332.md)
- [F333 — a canvas, and the chart that needed one](f333.md)
- [F334 — the virtualised list that was not needed, and the signal that was](f334.md)
- [F335 — the first ported screen, and the badge nobody could see](f335.md)
- [F336 — the first form, and the text area that measured nothing](f336.md)
- [F337 — the first charts an application drew, and the axis that read 11.5](f337.md)
- [F338 — a label that wraps, and the width the measure protocol never had](f338.md)
- [F339 — the retry on a reused connection, and the two things it got wrong](f339.md)
- [F340 — a list row that is an icon *and* its words](f340.md)
- [F341 — a file only its owner can read](f341.md)
- [F342 — the button a form is expecting to be pressed](f342.md)
- [F343 — how roomy a list is, and how loud its marks are](f343.md)
- [F344 — a scroll bar painted over the dialog in front of it](f344.md)
- [F345 — measuring a word cost more than drawing it](f345.md)
- [F346 — eliding a title cost more than laying out the screen it was on](f346.md)
- [F347 — a press is hit-tested and a wheel is not](f347.md)
- [F348 — a tooltip could not name the one control that needs one](f348.md)
- [F349 — one look, one row air, and a window full of different lists](f349.md)
- [F350 — an overlay scroll bar, over a border](f350.md)
- [F351 — two marks and a gap, all measured in points nobody chose](f351.md)
- [F352 — a segment gave up more padding than it had](f352.md)
- [F353 — the calendar, against a design](f353.md)
- [F354 — the same design, read again](f354.md)
- [F355 — a button is not a row tall](f355.md)
- [F356 — a clip that is a rectangle should not cost a canvas](f356.md)
- [F357 — the plan is a filter in front of a filter](f357.md)
- [F358 — a window with a back buffer](f358.md)
- [F359 — a layer should not cost a second layout of the window](f359.md)
- [F360 — flattening the curves in C, and why it was reverted](f360.md)
- [F361 — a window title bar of our own](f361.md)
- [F362 — a file chooser, because an application cannot ask for a file](f362.md)
- [F364 — a QR code encoder, because an authenticator cannot be set up without one](f364.md)
- [Closed — `api-check` failed intermittently under make, never on its own](open-api-check-flake.md)
