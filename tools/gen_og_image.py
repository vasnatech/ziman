#!/usr/bin/env python3
"""Draw websites/ziman.dev/og-image.png -- the card a link to ziman.dev unfurls as.

Every link to the site previewed as a bare URL until this existed: the release, the playground,
a shared program. What it shows is the site's own argument rather than a logo -- a function that
parses JSON and answers a `Result`, and the two lines it really prints, including the error.

**Nothing here is written by hand.** The code comes from the same `tests/lang/readme_example.zm`
the home page shows, the output from its `.out`, and the colouring from `gen_highlight.marked`,
which is what colours the page. So the card cannot claim something the page does not, and it
cannot drift into a different palette.

It shows `summarize` and its two lines rather than the whole 31-line program, because a card is
read at thumbnail size and thirty lines of 9px type is a grey rectangle. The extraction is by
name and by prefix, and fails loudly rather than guessing.

    python3 tools/gen_og_image.py          # needs chromium-browser on PATH

Writes the PNG and `og-image.sources`, a hash of the two files it was drawn from, which
tools/check_og_image.py holds it to.
"""

import hashlib
import io
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_highlight  # noqa: E402  -- same directory, and the point is to share its colouring

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCE = "tests/lang/readme_example.zm"
EXPECTED = "tests/lang/readme_example.out"
OUT_PNG = "websites/ziman.dev/og-image.png"
OUT_HASH = "websites/ziman.dev/og-image.sources"
FUNCTION = "summarize"


def read(path):
    return io.open(os.path.join(ROOT, path), encoding="utf-8").read()


def the_function(source, name):
    """`fn <name>` down to the closing brace in column 0 -- the shape every function here has."""
    start = re.search(r"^fn %s\b" % re.escape(name), source, re.M)
    if start is None:
        raise SystemExit("gen_og_image: %s has no `fn %s`" % (SOURCE, name))
    end = source.index("\n}", start.start())
    return source[start.start():end + 2]


def its_output(expected):
    """Every line the program prints, because the card shows the command that prints them.

    An earlier draft showed only the two lines `summarize` is responsible for, under a prompt
    that said `ziman readme_example.zm` -- and that file prints three. The command and its
    output both have to be real, so this is all of them; the code block is visibly an excerpt
    of the same file."""
    lines = expected.rstrip("\n").split("\n")
    if not lines or not any(l.startswith("Err(") for l in lines):
        raise SystemExit("gen_og_image: %s no longer ends in an Err line, so the card would no "
                         "longer show what it is for" % EXPECTED)
    return lines


def main():
    source, expected = read(SOURCE), read(EXPECTED)
    code = gen_highlight.marked(the_function(source, FUNCTION))
    printed = "\n".join(gen_highlight.escaped(l) for l in its_output(expected))

    palette = read("websites/ziman.dev/index.html")
    palette = palette[palette.index(":root {"):palette.index("@media (prefers-color-scheme: dark)")]

    html = """<!doctype html><meta charset="utf-8">
<link rel="stylesheet" href="https://fonts.googleapis.com/css2?family=Literata:opsz,wght@7..72,600&family=Source+Sans+3:wght@400;600&family=JetBrains+Mono:wght@400;700&display=swap">
<style>
%s
* { box-sizing: border-box }
html, body { margin: 0; width: 1200px; height: 630px; overflow: hidden }
body { background: var(--paper); color: var(--ink); font-family: var(--body);
       padding: 54px 64px; display: flex; flex-direction: column; gap: 22px }
h1 { font-family: var(--display); font-weight: 600; font-size: 54px; margin: 0; letter-spacing: -.01em }
h1 span { color: var(--structure) }
.lede { font-size: 23px; color: var(--ink-soft); margin: 0 }
pre { font-family: var(--mono); font-size: 19px; line-height: 1.5; margin: 0;
      background: var(--code-bg); color: var(--code-fg); padding: 22px 26px; border-radius: 6px }
pre b { color: var(--code-key); font-weight: 700 }
pre .grn { color: var(--code-lit) }
pre .dim { color: var(--code-dim) }
.out { font-family: var(--mono); font-size: 19px; line-height: 1.5; margin: 0;
       color: var(--ink-soft); white-space: pre }
.out b { color: var(--structure); font-weight: 400 }
</style>
<h1>Ziman <span>&mdash; errors are values</span></h1>
<p class="lede">A small, statically typed language, cheap for an LLM to write correctly
and for a person to read without running it.</p>
<pre>%s</pre>
<p class="out"><b>$ ziman readme_example.zm</b>
%s</p>
""" % (palette, code, printed)

    work = os.path.join(ROOT, "build", "og")
    os.makedirs(work, exist_ok=True)
    page = os.path.join(work, "card.html")
    io.open(page, "w", encoding="utf-8").write(html)

    png = os.path.join(ROOT, OUT_PNG)
    cmd = ["chromium-browser", "--headless", "--disable-gpu", "--no-sandbox",
           "--hide-scrollbars", "--window-size=1200,630",
           "--screenshot=" + png, "--virtual-time-budget=9000", "file://" + page]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0 or not os.path.isfile(png):
        raise SystemExit("gen_og_image: chromium failed: %s" % r.stderr.strip()[:300])

    digest = hashlib.sha256((source + expected).encode("utf-8")).hexdigest()
    io.open(os.path.join(ROOT, OUT_HASH), "w", encoding="utf-8").write(
        "# What og-image.png was drawn from. tools/check_og_image.py compares this against the\n"
        "# files themselves, so editing the example without redrawing the card fails the gate.\n"
        "%s  %s + %s\n" % (digest, SOURCE, EXPECTED))
    print("gen_og_image: wrote %s (%d bytes) and %s"
          % (OUT_PNG, os.path.getsize(png), OUT_HASH))


if __name__ == "__main__":
    main()
