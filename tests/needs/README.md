# What a build can do, asked rather than assumed

A fixture with a sibling `tests/lang/<name>.needs` names the capabilities it requires, one per
line. `tests/run_tests.sh` runs every probe in this directory once at startup, keeps the tokens
whose probe exited 0, and reports any fixture needing a token that is missing as
`SKIP <name> (needs <token>)`.

**Why probes and not a list per platform.** Before this, each platform's absences were a `SKIP=`
string hand-written into a workflow: four of them across two files, naming the same fixtures for
different reasons, every one of which had to be edited when a fixture was renamed or split. The
build already knows what it can do. Asking it means a new platform needs no list at all, and a
fixture states its own requirements once, beside itself.

**Why one process per probe.** An absent native does not answer `false` -- it raises, and so does
`bcrypt_verify` on a C library with no reentrant `crypt`. A single program asking every question
would die on the first absence and report nothing about the rest. One process per token costs a
handful of launches per suite run and cannot be confused by a raise.

**A probe exits 0 when the capability is present and non-zero when it is not**, which a raise does
by itself. Keep each one to the smallest call that settles the question: these run on every suite
invocation, including under wasm32 where every process pays for ~23 MB of bundled library.

Adding a token: write `<token>.zm` here, and `tools/check_needs.py` will then accept it in a
`.needs` file. It refuses a `.needs` naming a token with no probe, because that would silently skip
the fixture everywhere -- or silently run it everywhere, which is worse.
