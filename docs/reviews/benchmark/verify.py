#!/usr/bin/env python3
"""Checks that a round-1 run's INPUT carried no Ziman knowledge.

    usage: verify.py <attempts-dir>

**`screen.sh` cannot do this and never could.** It greps the attempts for library spellings that
exist nowhere but Ziman -- it checks what the model *wrote*. The 2026-12-15 contamination was in
what the model was *told*, and the screen reported one problem that was not real while staying
silent on the one that was. This reads the other side.

For every task it re-reads `requests/NN-slug.json` -- the exact body `generate.py` sent -- and
asserts four things:

  1. the context is **only** a system prompt and one user message; no tools, no conversation, no
     extra keys that could carry anything;
  2. the user message is byte-identical to the task's own `prompt.txt`;
  3. the system prompt is byte-identical to `system-prompt.txt`, by hash;
  4. neither of them contains any Ziman-only spelling.

(4) is the same list `screen.sh` greps for, pointed at the input instead of the output. A term
appearing in a *task prompt* is legitimate -- a task may say "parse this CSV" -- so a hit is reported
with its source and judged, not failed automatically: the test that fails outright is a Ziman
spelling in the SYSTEM prompt, which no task can justify.

The manifest is re-derived rather than trusted: a hash it states is recomputed from the file it
names, so a run whose attempts were edited after the fact cannot pass.
"""
import hashlib
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))

# Spellings that exist in Ziman and in no mainstream language -- the same question `screen.sh` asks
# of the output. `val`/`var` are deliberately NOT here: both are ordinary words in Kotlin, Scala and
# Swift, so their presence in an attempt is a habit and their presence in a prompt is nothing.
ZIMAN_ONLY = [
    "ziman --", "--api builtins", "mutable_string_new", "mutable_array_new", "mutable_map_new",
    "snapshot(", "is_char_at", "byte_len(", "char_iter", "byte_iter", "prelude.",
    "collections.sort_with", "set_items", "map_keys", "parse_pattern", "format_number",
    "#[derive(", "#[route(", "pub fn ", "use core/", "unwrap_Some", "Option.is_Some",
]

ALLOWED_KEYS = {"model", "max_tokens", "system", "messages", "output_config"}


def sha256_of(text):
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def read(path):
    with open(path, encoding="utf-8") as fh:
        return fh.read()


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: verify.py <attempts-dir>")
    attempts = sys.argv[1]
    req_dir = os.path.join(attempts, "requests")
    if not os.path.isdir(req_dir):
        sys.exit("no requests/ directory in %s -- was this run by generate.py?" % attempts)

    manifest_path = os.path.join(attempts, "manifest.json")
    manifest = json.loads(read(manifest_path)) if os.path.exists(manifest_path) else {}

    system_prompt = read(os.path.join(HERE, "system-prompt.txt"))
    system_hash = sha256_of(system_prompt)

    failures, notes, checked = [], [], 0

    # The system prompt itself, once: a Ziman spelling here would contaminate every task at once.
    for term in ZIMAN_ONLY:
        if term in system_prompt:
            failures.append("system-prompt.txt contains the Ziman-only spelling %r" % term)

    if manifest.get("system_prompt_sha256") not in (None, system_hash):
        failures.append("manifest's system_prompt_sha256 is not the hash of system-prompt.txt "
                        "-- the prompt changed after the run")

    for fname in sorted(os.listdir(req_dir)):
        if not fname.endswith(".json"):
            continue
        name = fname[:-5]
        checked += 1
        request = json.loads(read(os.path.join(req_dir, fname)))

        extra = set(request) - ALLOWED_KEYS
        if extra:
            failures.append("%s: request carries unexpected keys %s" % (name, sorted(extra)))
        if "tools" in request:
            failures.append("%s: request declares tools -- a round-1 attempt has none" % name)

        messages = request.get("messages", [])
        if len(messages) != 1 or messages[0].get("role") != "user":
            failures.append("%s: context is not exactly one user message" % name)
            continue

        sent = messages[0]["content"]
        task_path = os.path.join(HERE, "tasks", name, "prompt.txt")
        if not os.path.exists(task_path):
            failures.append("%s: no such task" % name)
            continue
        expected = read(task_path)
        if sent != expected:
            failures.append("%s: the user message is not the task's prompt.txt byte for byte" % name)

        if request.get("system") != system_prompt:
            failures.append("%s: the system prompt is not system-prompt.txt byte for byte" % name)

        stated = manifest.get("tasks", {}).get(name, {}).get("task_prompt_sha256")
        if stated is not None and stated != sha256_of(expected):
            failures.append("%s: manifest's task_prompt_sha256 does not match prompt.txt" % name)

        # A Ziman spelling in a task prompt is the task's business; it is reported, not failed.
        for term in ZIMAN_ONLY:
            if term in sent:
                notes.append("%s: task prompt contains %r (a task may legitimately say this)"
                             % (name, term))

    print("verify.py: %d request bodies checked against tasks/ and system-prompt.txt" % checked)
    if manifest:
        print("  model %s, effort %s, %s" % (manifest.get("model"), manifest.get("effort"),
                                             "DRY RUN" if manifest.get("dry_run") else "live"))
    for note in notes:
        print("  note: %s" % note)
    if failures:
        print("\n%d FAILURE(S):" % len(failures))
        for f in failures:
            print("  %s" % f)
        sys.exit(1)
    print("  no contamination found in the input: every context is the system prompt plus one task")


main()
