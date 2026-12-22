#!/usr/bin/env python3
"""Generates one cold attempt per benchmark task, through a direct Anthropic API call.

    usage: generate.py <attempts-dir> [--model ID] [--effort LEVEL] [--dry-run] [--only NN]

**Why this exists.** Round 1 of this benchmark measures what a model writes with no knowledge of
Ziman. Until 2026-12-19 it was run by spawning agents from a working session, and the 2026-12-15
wave proved that does not measure that: `let` fell from 45/50 to 0/50 while `val` and `var` arrived
at 39 and 38, four training-distribution habits going to zero at once in a model that never compiles
anything. A probe agent, given no tools, reported the cause -- the user's auto-memory index arrives
in a system-reminder at the top of every agent's conversation, carrying roughly forty Ziman entries.
The oldest file in that memory directory is 2026-10-16; the last clean run is 2026-10-12.

**A round is only cold if the generating model's entire context is the task text.** An agent cannot
promise that, however the prompt is worded: the prompt governs what an agent *reads*, and this
arrived without a read. So generation leaves the harness. Each task is one request carrying exactly
a fixed system prompt and the task's own `prompt.txt` -- no tools, no files, no memory, no skills,
no environment block, and no conversation.

**The input is written down, which is the other half of the fix.** `screen.sh` greps the attempts
for Ziman-only spellings: it checks the *output*, and the contamination was in the *input*. It could
not have caught this and never will. So every run writes `requests/NN-slug.json` -- the exact body
sent -- and `manifest.json`, naming the model, the effort, the API version, the SDK version and the
SHA-256 of the system prompt and of every task prompt. `--dry-run` writes those and calls nothing, so
the claim "this context held no Ziman knowledge" is auditable by anyone, with no key and no spend.

**Reproducible by someone who is not this session**: the system prompt is a file beside this script,
the model is recorded rather than assumed, and `verify.py` re-checks a finished run's manifest
against the files it names.
"""
import argparse
import hashlib
import json
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
# Recorded, not assumed: a wave is only comparable with another on the same model and effort.
DEFAULT_MODEL = "claude-opus-5-5"
DEFAULT_EFFORT = "medium"   # Claude Opus 5.5's own default; set explicitly so a run states it.
MAX_TOKENS = 16000          # Non-streaming: enough for any of these programs, under the timeout.


def sha256_of(text):
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def task_dirs():
    base = os.path.join(HERE, "tasks")
    return sorted(d for d in os.listdir(base) if os.path.isdir(os.path.join(base, d)))


def read(path):
    with open(path, encoding="utf-8") as fh:
        return fh.read()


# A program, out of a reply that may or may not be fenced. Deterministic, and the raw reply is kept
# beside it either way, so an extraction can be re-judged without re-spending the tokens.
FENCE = re.compile(r"```(?:[A-Za-z0-9_+-]*)\n(.*?)```", re.S)


def program_from(text):
    hit = FENCE.search(text)
    if hit:
        return hit.group(1)
    return text


def build_request(system_prompt, task_prompt, model, effort):
    """The entire context of one attempt. Everything the model will see is in this dict."""
    return {
        "model": model,
        "max_tokens": MAX_TOKENS,
        "system": system_prompt,
        "messages": [{"role": "user", "content": task_prompt}],
        # Effort is stated rather than defaulted: Claude Opus 5.5 defaults to `medium`, and a run
        # that did not record which level it used cannot be compared with one that did.
        "output_config": {"effort": effort},
        # **No `tools`, and no `fallbacks`.** The skill's standing advice is to enable server-side
        # refusal fallbacks on this model; a benchmark must not. A fallback would answer with a
        # different model and the run would report that number under this model's name -- the exact
        # class of error this rewrite exists to remove. A refusal is recorded as a refusal instead.
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("attempts")
    ap.add_argument("--model", default=DEFAULT_MODEL)
    ap.add_argument("--effort", default=DEFAULT_EFFORT,
                    choices=["low", "medium", "high", "xhigh", "max"])
    ap.add_argument("--dry-run", action="store_true",
                    help="write the request bodies and the manifest, call nothing")
    ap.add_argument("--only", default=None, help="one task directory, for a single check")
    args = ap.parse_args()

    system_prompt = read(os.path.join(HERE, "system-prompt.txt"))
    names = task_dirs()
    if args.only:
        names = [n for n in names if n == args.only or n.startswith(args.only)]
        if not names:
            sys.exit("no task matches %r" % args.only)

    os.makedirs(args.attempts, exist_ok=True)
    req_dir = os.path.join(args.attempts, "requests")
    raw_dir = os.path.join(args.attempts, "raw")
    os.makedirs(req_dir, exist_ok=True)
    if not args.dry_run:
        os.makedirs(raw_dir, exist_ok=True)

    client = None
    sdk_version = None
    if not args.dry_run:
        try:
            import anthropic
        except ImportError:
            sys.exit("the anthropic SDK is not installed: pip install anthropic")
        sdk_version = anthropic.__version__
        client = anthropic.Anthropic()

    manifest = {
        "model": args.model,
        "effort": args.effort,
        "max_tokens": MAX_TOKENS,
        "generated_by": "docs/reviews/benchmark/generate.py",
        "dry_run": bool(args.dry_run),
        "sdk_version": sdk_version,
        "system_prompt_sha256": sha256_of(system_prompt),
        "system_prompt_bytes": len(system_prompt.encode("utf-8")),
        "tasks": {},
    }

    refusals, errors, written = 0, 0, 0
    for name in names:
        task_prompt = read(os.path.join(HERE, "tasks", name, "prompt.txt"))
        request = build_request(system_prompt, task_prompt, args.model, args.effort)

        # The request goes to disk BEFORE the call, so a crashed run still leaves its input
        # auditable -- which is the property the old flow never had.
        with open(os.path.join(req_dir, name + ".json"), "w", encoding="utf-8") as fh:
            json.dump(request, fh, indent=2, sort_keys=True, ensure_ascii=False)
            fh.write("\n")

        entry = {
            "task_prompt_sha256": sha256_of(task_prompt),
            "request_sha256": sha256_of(json.dumps(request, sort_keys=True, ensure_ascii=False)),
        }

        if args.dry_run:
            manifest["tasks"][name] = entry
            continue

        try:
            response = client.messages.create(**request)
        except Exception as exc:                      # noqa: BLE001 - recorded, not raised
            entry["error"] = "%s: %s" % (type(exc).__name__, exc)
            manifest["tasks"][name] = entry
            errors += 1
            print("%-24s ERROR %s" % (name, type(exc).__name__))
            continue

        # Always before reading content: a safety classifier may decline with HTTP 200.
        entry["stop_reason"] = response.stop_reason
        entry["usage"] = {
            "input_tokens": response.usage.input_tokens,
            "output_tokens": response.usage.output_tokens,
        }
        if response.stop_reason == "refusal":
            detail = getattr(response, "stop_details", None)
            entry["refusal_category"] = getattr(detail, "category", None)
            manifest["tasks"][name] = entry
            refusals += 1
            print("%-24s REFUSED (%s)" % (name, entry["refusal_category"]))
            continue

        text = "".join(b.text for b in response.content if b.type == "text")
        with open(os.path.join(raw_dir, name + ".txt"), "w", encoding="utf-8") as fh:
            fh.write(text)
        program = program_from(text)
        with open(os.path.join(args.attempts, name + ".zm"), "w", encoding="utf-8") as fh:
            fh.write(program)
        entry["reply_sha256"] = sha256_of(text)
        entry["fenced"] = bool(FENCE.search(text))
        manifest["tasks"][name] = entry
        written += 1
        print("%-24s %5d out, %s" % (name, response.usage.output_tokens,
                                     "fenced" if entry["fenced"] else "bare"))
        time.sleep(0.2)

    # Summed here so a run states its own size: the per-task figures were always recorded, but
    # 2026-12-22's report went looking in raw/ (reply text only) and called them missing.
    usages = [t["usage"] for t in manifest["tasks"].values() if "usage" in t]
    manifest["usage_total"] = {
        "input_tokens": sum(u["input_tokens"] for u in usages),
        "output_tokens": sum(u["output_tokens"] for u in usages),
    }
    manifest["written"] = written
    manifest["refusals"] = refusals
    manifest["errors"] = errors
    manifest["finished_at"] = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
    with open(os.path.join(args.attempts, "manifest.json"), "w", encoding="utf-8") as fh:
        json.dump(manifest, fh, indent=2, sort_keys=True, ensure_ascii=False)
        fh.write("\n")

    if args.dry_run:
        print("\ndry run: %d request bodies and a manifest written to %s, nothing called"
              % (len(names), args.attempts))
    else:
        print("\n%d written, %d refused, %d errored; %d input and %d output tokens"
              % (written, refusals, errors, manifest["usage_total"]["input_tokens"],
                 manifest["usage_total"]["output_tokens"]))


main()
