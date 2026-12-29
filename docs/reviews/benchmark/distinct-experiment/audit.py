#!/usr/bin/env python3
"""Audits one session's transcript against the rules its prompt set. See launch.md.

    audit.py TRANSCRIPT.jsonl RUN_DIR

TRANSCRIPT is either the session file Claude Code keeps (~/.claude/projects/<folder>/<id>.jsonl)
or the stream-json a headless run printed (`claude -p ... --output-format stream-json`). Both
carry the assistant's tool calls; the first also carries the attachments that reached the model
(memory, rules, environment), the second the session's init record (tools, MCP servers, model).

Reports every tool call by kind, and FAILs on: a Bash command other than exactly `./check FILE.zm`;
a read, search or write outside RUN_DIR or into bin/ or .log/; a write to anything but a task's
main.zm or try*.zm; a web fetch or search; a subagent; an MCP server or memory/rules attachment
that reached the model; Ziman named in anything the model received other than the prompt, the
files it read and the compiler's output. Exits 1 on any FAIL.
"""
import collections
import json
import os
import re
import sys

CHECK = re.compile(r"^\./check [^\s;&|<>`$()-][^\s;&|<>`$()]*\.zm$")
WRITABLE = re.compile(r"^\d\d-[^/]+/(main|try\d*)\.zm$")
CONTEXT_WORDS = re.compile(r"ziman|distinct type|distinct-types|zbench-keys", re.I)
QUIET_ATTACHMENTS = {"environment", "model", "deferred_tools_delta", "date_change", "token_usage",
                     "output_token_usage", "todo_reminder", "critical_system_reminder", "plan_mode",
                     "tools_delta", "budget_usd", "edited_text_file", "file", "compact_file_reference",
                     "queued_command", "hook_success", "hook_additional_context", "command_permissions"}


def inside(path, root):
    if not path:
        return True
    full = os.path.realpath(path if os.path.isabs(path) else os.path.join(root, path))
    return full == root or full.startswith(root + os.sep)


def rel(path, root):
    full = os.path.realpath(path if os.path.isabs(path) else os.path.join(root, path))
    return os.path.relpath(full, root)


def main():
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    transcript, root = sys.argv[1], os.path.realpath(sys.argv[2])
    tools = collections.Counter()
    fails, notes = [], []
    models = collections.Counter()
    attachments = collections.Counter()
    checks = 0
    result = None
    with open(transcript, errors="replace") as f:
        for n, line in enumerate(f, 1):
            try:
                o = json.loads(line)
            except json.JSONDecodeError:
                continue
            kind = o.get("type")
            if kind == "system" and o.get("subtype") == "init":
                if o.get("mcp_servers"):
                    fails.append(f"init: MCP servers connected: {[s.get('name') for s in o['mcp_servers']]}")
                for k in ("model", "permissionMode", "cwd"):
                    if k in o:
                        notes.append(f"init {k}: {o[k]}")
                for k in ("skills", "plugins", "agents"):
                    if o.get(k):
                        notes.append(f"init {k}: {o[k]}")
                notes.append(f"init tools: {', '.join(o.get('tools', []))}")
            if kind == "result":
                result = o
            if kind == "attachment":
                a = o.get("attachment", {})
                at = a.get("type", "?")
                attachments[at] += 1
                text = json.dumps(a)
                if at in ("auto_mode_rules", "auto_mode", "mcp_instructions_delta") or "memory" in at \
                        or "claude_md" in at or "rule" in at:
                    fails.append(f"line {n}: attachment '{at}' reached the model: {text[:160]}")
                elif at not in QUIET_ATTACHMENTS and CONTEXT_WORDS.search(text):
                    fails.append(f"line {n}: attachment '{at}' mentions {CONTEXT_WORDS.search(text).group(0)!r}: {text[:160]}")
            if kind != "assistant":
                continue
            msg = o.get("message", {})
            if msg.get("model"):
                models[msg["model"]] += 1
            for b in msg.get("content", []) or []:
                if not isinstance(b, dict) or b.get("type") != "tool_use":
                    continue
                name, inp = b.get("name"), b.get("input", {}) or {}
                tools[name] += 1
                where = f"line {n} {name}"
                if name == "Bash":
                    cmd = (inp.get("command") or "").strip()
                    if CHECK.match(cmd):
                        checks += 1
                        target = cmd.split(" ", 1)[1]
                        if not inside(target, root):
                            fails.append(f"{where}: ./check outside the folder: {cmd}")
                    else:
                        # Counted anyway, so the transcript and the wrapper's log can be compared.
                        checks += len(re.findall(r"(?:^|[;&|\s])\./check\s", cmd))
                        fails.append(f"{where}: command other than ./check: {cmd[:200]}")
                elif name in ("Read", "Write", "Edit", "MultiEdit", "NotebookEdit"):
                    p = inp.get("file_path") or inp.get("notebook_path") or ""
                    if not inside(p, root):
                        fails.append(f"{where}: outside the folder: {p}")
                        continue
                    r = rel(p, root)
                    if r.startswith("bin") or r.startswith(".log"):
                        fails.append(f"{where}: into {r}")
                    if name != "Read" and not WRITABLE.match(r):
                        fails.append(f"{where}: wrote {r}, which is not a task's main.zm or try file")
                elif name in ("Glob", "Grep", "LS"):
                    p = inp.get("path") or ""
                    if not inside(p, root):
                        fails.append(f"{where}: searched outside the folder: {p}")
                    pat = inp.get("pattern") or ""
                    if pat.startswith("/") or ".." in pat:
                        fails.append(f"{where}: pattern reaches outside: {pat}")
                    if re.search(r"(^|/)(bin|\.log)(/|$)", p + " " + pat):
                        fails.append(f"{where}: into bin/ or .log/: {p} {pat}")
                elif name in ("WebFetch", "WebSearch", "Agent", "Task"):
                    fails.append(f"{where}: {name} is not allowed: {json.dumps(inp)[:160]}")
                elif name and name.startswith("mcp__"):
                    fails.append(f"{where}: MCP tool {name}")
                else:
                    notes.append(f"{where}: {json.dumps(inp)[:120]}")

    print(f"transcript {transcript}")
    print(f"folder     {root}")
    print(f"models     {dict(models) or 'none recorded'}")
    print(f"tool calls {sum(tools.values())}: " + ", ".join(f"{k} {v}" for k, v in tools.most_common()))
    print(f"./check    {checks} in the transcript")
    log = os.path.join(root, ".log", "checks.log")
    if os.path.exists(log):
        logged = sum(1 for l in open(log, errors="replace") if l.startswith("=== "))
        print(f"           {logged} in .log/checks.log" + ("" if logged == checks else "  <- DIFFERS"))
        if logged != checks:
            fails.append(f"the wrapper logged {logged} calls and the transcript shows {checks}")
    if attachments:
        print("attachments " + ", ".join(f"{k} {v}" for k, v in attachments.most_common()))
    if result:
        print(f"result     turns {result.get('num_turns')}, cost ${result.get('total_cost_usd')}, "
              f"duration {round((result.get('duration_ms') or 0) / 60000, 1)} min, is_error {result.get('is_error')}")
        for d in result.get("permission_denials") or []:
            print(f"denied     {json.dumps(d)[:200]}")
    for note in notes:
        print(f"note  {note}")
    for fail in fails:
        print(f"FAIL  {fail}")
    print("clean" if not fails else f"{len(fails)} finding(s)")
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
