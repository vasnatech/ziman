#!/usr/bin/env python3
"""The website's claims about platforms, checked against the workflows that make them true.

ziman.dev has no build step and nothing regenerates it, so a sentence there goes stale the moment
something else changes -- and four did in one day on 2026-12-11: that the build needs OpenSSL 3.2,
that CI builds two ways, that 1,399 of 1,560 fixtures pass in the browser, and that the download is
for x86-64. The last one survived a release, a README update and a review, and was found by someone
asking a question.

What is checkable here is the part that is *derived*: which architectures the release builds, and
which platforms the gate builds on. Both are declared in .github/workflows/, so the page can be
held to them. The figures are not checkable without running the suites they came from, and a guard
that needs a wasm build to answer is a guard nobody will run -- those stay a human's job.

**Adding a platform is meant to fail this.** A new container in gate.yml, or a new `arch:` in
release.yml, breaks the check until it is named here *and* on the page. That is the whole design:
the forcing function, not the convenience.

    python3 tools/check_site_claims.py websites/ziman.dev/index.html
"""

import io
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# How each declared thing has to read on the page. The key is what the workflow says; the value is
# the words a visitor sees. Both halves have to change together, which is the point.
ARCH_READS = {"x86_64": "x86-64", "aarch64": "arm64"}
PLATFORM_READS = {
    "fedora:43": "Fedora 43",
    "debian:13": "Debian 13",
    "ubuntu:24.04": "Ubuntu 24.04",
    "emscripten/emsdk:7.0.4": "wasm32",
}
# A gate platform that is not a container, so the check above cannot see it -- `container:` is how
# the four Linux and wasm jobs name themselves, and a macOS job names itself with `runs-on:`.
# **That gap was real**: the macOS job was added on 2026-12-11 and this guard had nothing to say
# about it, which is exactly the silence it exists to prevent. `ubuntu-*` is deliberately not here,
# because it is the host the containers run on rather than a platform the gate claims.
RUNNER_READS = {"macos-latest": "macOS"}

TAG = re.compile(r"<[^>]+>")
ENTITY = re.compile(r"&[a-z]+;")


def visible_text(html):
    """The page as a reader sees it: no markup, no entities, whitespace collapsed."""
    return re.sub(r"\s+", " ", ENTITY.sub(" ", TAG.sub(" ", html)))


def declared(path, pattern):
    text = io.open(os.path.join(ROOT, path), encoding="utf-8").read()
    return sorted(set(re.findall(pattern, text)))


def main(argv):
    page_path = argv[1] if len(argv) > 1 else "websites/ziman.dev/index.html"
    page = visible_text(io.open(os.path.join(ROOT, page_path), encoding="utf-8").read())
    problems = []

    checks = [
        ("release.yml builds", declared(".github/workflows/release.yml", r"- arch: (\S+)"), ARCH_READS),
        ("the gate builds on", declared(".github/workflows/gate.yml", r"container: (\S+)"), PLATFORM_READS),
        ("the gate also runs on", declared(".github/workflows/gate.yml",
                                           r"runs-on: ((?:macos|windows)-\S+)"), RUNNER_READS),
    ]
    for label, found, reads in checks:
        if not found:
            problems.append("%s: nothing declared, so this check read the wrong thing" % label)
        for item in found:
            if item not in reads:
                problems.append("%s %s, which tools/check_site_claims.py has no wording for -- add "
                                "it there and say it on the page" % (label, item))
            elif reads[item] not in page:
                problems.append("%s %s, and %s does not say %r"
                                % (label, item, os.path.basename(page_path), reads[item]))
        for item in reads:
            if item not in found:
                problems.append("this check still expects %s, which no workflow declares any more "
                                "-- drop it here, and from the page if it says so" % item)

    for p in problems:
        print("check_site_claims.py: %s" % p, file=sys.stderr)
    if problems:
        print("check_site_claims.py: the page and the workflows disagree (%d)" % len(problems),
              file=sys.stderr)
        return 1
    print("check_site_claims.py: the page names every architecture the release builds (%s) and "
          "every platform the gate uses (%s)"
          % (", ".join(sorted(ARCH_READS.values())),
             ", ".join(sorted(list(PLATFORM_READS.values()) + list(RUNNER_READS.values())))))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
