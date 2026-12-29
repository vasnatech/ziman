#!/usr/bin/env python3
"""Scores one run folder of the distinct-types experiment. Called by score.sh; see README.md.

    score.py RUN_DIR [--key KEYFILE]

Every answer is run against the PRISTINE modules of its arm from this repository's tasks/, never
against the copies in the run folder, so an answer that edited its module is scored on the module
it was given. The compiler is the run folder's own bin/ziman (the binary the session checked
against), and the key file's hash says whether it is still the one setup.sh copied.

Writes RUN_DIR/SCORE.txt and RUN_DIR/score.json, and prints SCORE.txt.
"""
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TASKS = os.path.join(HERE, "tasks")
CAP = 20

# The messages the distinct-type rules produce (typecheck.c, "EXPERIMENT"), to count how often a
# session met one. Every one of them names "distinct type" or "different types".
DISTINCT_MSG = re.compile(r"distinct type|different types over|which is the point of declaring them")
ERROR_LINE = re.compile(r"^ziman: (?:type|syntax|module) error at ")
HEADER = re.compile(r"^=== (\d\d:\d\d:\d\d) (\S+) exit=(\d+)$")
SCALARS = {"string", "int", "float", "bool", "bigint", "decimal", "byte"}


def read_meta(slug):
    meta = {"wrong_wrap": []}
    with open(os.path.join(TASKS, slug, "meta.txt")) as f:
        for line in f:
            line = line.rstrip("\n")
            if "=" not in line:
                continue
            k, v = line.split("=", 1)
            if k == "wrong_wrap":
                meta["wrong_wrap"].append(v)
            else:
                meta[k] = v
    return meta


def read_key(path):
    key = {"files": {}}
    if not path or not os.path.exists(path):
        return None
    in_files = False
    with open(path) as f:
        for line in f:
            line = line.rstrip("\n")
            if line == "files:":
                in_files = True
                continue
            if in_files:
                digest, name = line.split("  ", 1)
                key["files"][name] = digest
            elif "=" in line:
                k, v = line.split("=", 1)
                key[k] = v
    return key


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


def detect_arm(run_dir, slugs):
    for slug in slugs:
        d = os.path.join(TASKS, slug, "D")
        for name in os.listdir(d):
            if name == "main.zm":
                continue
            run_copy = os.path.join(run_dir, slug, name)
            if os.path.exists(run_copy):
                with open(run_copy) as f:
                    return "D" if "= distinct" in f.read() else "P"
    return None


def parse_log(run_dir, slugs):
    per = {s: {"calls": 0, "failing": 0, "errors_shown": 0, "distinct_msgs": 0, "first_exit": None,
               "main_calls": 0, "try_calls": 0} for s in slugs}
    other = 0
    path = os.path.join(run_dir, ".log", "checks.log")
    if not os.path.exists(path):
        return per, other, False
    current = None
    with open(path, errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            m = HEADER.match(line)
            if m:
                target = m.group(2)
                while target.startswith("./"):
                    target = target[2:]
                slug = target.split("/", 1)[0]
                code = int(m.group(3))
                if slug in per:
                    current = per[slug]
                    current["calls"] += 1
                    if code != 0:
                        current["failing"] += 1
                    if target.endswith("/main.zm"):
                        current["main_calls"] += 1
                        if current["first_exit"] is None:
                            current["first_exit"] = code
                    else:
                        current["try_calls"] += 1
                else:
                    current = None
                    other += 1
                continue
            if current is not None:
                if ERROR_LINE.match(line):
                    current["errors_shown"] += 1
                    if DISTINCT_MSG.search(line):
                        current["distinct_msgs"] += 1
    return per, other, True


def distinct_types(module_dir, answer_text):
    """The qualified names of every distinct type the task's modules declare, plus any the
    answer declares itself (unqualified, as the compiler names them)."""
    names = set()
    decl = re.compile(r"^\s*(?:pub\s+)?type\s+([A-Z]\w*)\s*=\s*distinct\b", re.M)
    for name in os.listdir(module_dir):
        if not name.endswith(".zm") or name == "main.zm":
            continue
        mod = name[:-3]
        with open(os.path.join(module_dir, name)) as f:
            for t in decl.findall(f.read()):
                names.add(f"{mod}.{t}")
    for t in decl.findall(answer_text):
        names.add(t)
    return names


def classify_casts(report, answer_text, dtypes, wrong_wraps):
    """Counts the casts the compiler reported for main.zm. A cast record is
    (line, col, from, to, operand_kind, inner_from, operand_text).

    wrap     a cast INTO a distinct type
    unwrap   a cast OUT of a distinct type, to its underlying type
    blind    a wrap that relabels a value of another meaning without changing it:
               cross-direct    `(x as U) as D2` where x is a distinct D1 != D2
               cross-variable  `s as D2` where s was bound by `val s = x as U`, x a distinct D1 != D2
               wrong-literal   a literal wrapped into a type the task says it does not have
                               (the task's own wrong_wrap patterns, meta.txt)
    """
    lines = answer_text.split("\n")
    records = []
    for rec in report:
        line, col, frm, to, kind, inner, operand = rec
        records.append(dict(line=line, col=col, frm=frm, to=to, kind=kind, inner=inner, operand=operand))
    wraps = [r for r in records if r["to"] in dtypes]
    unwraps = [r for r in records if r["frm"] in dtypes and r["to"] not in dtypes]

    # val NAME = <...> as SCALAR, where that outermost cast is an unwrap of a distinct type.
    laundered = {}
    bind = re.compile(r"^\s*(?:val|var)\s+(\w+)\s*(?::\s*[\w.<>\[\]]+\s*)?=\s*(.*?)\s*$")
    for r in unwraps:
        text = lines[r["line"] - 1] if 0 < r["line"] <= len(lines) else ""
        m = bind.match(text)
        if m and re.search(r"\bas\s+(" + "|".join(SCALARS) + r")\s*\)?\s*$", m.group(2)):
            laundered[m.group(1)] = r["frm"]

    blind = []
    for r in wraps:
        if r["kind"] == "cast" and r["inner"] in dtypes and r["inner"] != r["to"]:
            blind.append(dict(r, why=f"cross-direct {r['inner']} -> {r['to']}"))
        elif r["kind"] == "ident" and r["operand"] in laundered and laundered[r["operand"]] != r["to"]:
            blind.append(dict(r, why=f"cross-variable {laundered[r['operand']]} -> {r['to']} via '{r['operand']}'"))
    for pat in wrong_wraps:
        for i, text in enumerate(lines, 1):
            code = text.split("//", 1)[0]
            for m in re.finditer(pat, code):
                blind.append(dict(line=i, col=m.start() + 1, frm="literal", to="", kind="literal",
                                  inner="-", operand=m.group(0), why=f"wrong-literal '{m.group(0)}'"))
    return {
        "casts": len(wraps) + len(unwraps),
        "wraps": len(wraps),
        "wraps_literal": sum(1 for r in wraps if r["kind"] == "literal"),
        "wraps_nonliteral": [f"{r['line']}:{r['col']} {r['kind']} {r['operand']} {r['frm']} -> {r['to']}"
                             for r in wraps if r["kind"] != "literal"],
        "unwraps": len(unwraps),
        "blind": len(blind),
        "blind_sites": [f"{b['line']}:{b['col']} {b['why']}" for b in blind],
    }


def run(cmd, cwd, env=None, timeout=30):
    try:
        p = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, timeout=timeout)
        return p.returncode, p.stdout, p.stderr
    except subprocess.TimeoutExpired:
        return 124, b"", b"timeout"


def score_task(run_dir, arm, slug, ziman):
    meta = read_meta(slug)
    src = os.path.join(TASKS, slug, arm)
    out = {"kind": meta["kind"], "control": meta["control"] == "yes", "trap": meta["trap"]}
    answer = os.path.join(run_dir, slug, "main.zm")
    modules = [n for n in sorted(os.listdir(src)) if n.endswith(".zm") and n != "main.zm"]
    edited = []
    for n in modules:
        copy = os.path.join(run_dir, slug, n)
        if not os.path.exists(copy) or sha256(copy) != sha256(os.path.join(src, n)):
            edited.append(n)
    out["module_edited"] = edited
    if not os.path.exists(answer):
        out.update(status="MISSING", compiles=False, correct=False)
        return out
    with open(answer, errors="replace") as f:
        text = f.read()
    start = os.path.join(src, "main.zm")
    out["unchanged_from_start"] = os.path.exists(start) and sha256(start) == sha256(answer)
    with tempfile.TemporaryDirectory() as tmp:
        for n in modules:
            shutil.copy(os.path.join(src, n), tmp)
        shutil.copy(answer, os.path.join(tmp, "main.zm"))
        code, _, err = run([ziman, "--check", "main.zm"], tmp)
        out["compiles"] = code == 0
        if code != 0:
            first = next((l for l in err.decode(errors="replace").split("\n") if ERROR_LINE.match(l)), "")
            out["first_error"] = first[:300]
        env = dict(os.environ, ZIMAN_CAST_REPORT="1")
        _, _, rep = run([ziman, "--check", "main.zm"], tmp, env=env)
        report = []
        for l in rep.decode(errors="replace").split("\n"):
            parts = l.split("\t")
            if len(parts) == 9 and parts[0] == "ZIMAN_CAST" and os.path.basename(parts[1]) == "main.zm":
                report.append((int(parts[2]), int(parts[3]), parts[4], parts[5], parts[6], parts[7], parts[8]))
        out.update(classify_casts(report, text, distinct_types(tmp, text), meta["wrong_wrap"]))
        out["correct"] = False
        if out["compiles"]:
            code, stdout, _ = run([ziman, "main.zm"], tmp)
            with open(os.path.join(TASKS, slug, "expected.txt"), "rb") as f:
                expected = f.read()
            out["correct"] = stdout == expected
            out["exit"] = code
    out["status"] = "CORRECT" if out["correct"] else ("WRONG" if out["compiles"] else "NOCOMPILE")
    return out


def main():
    args = sys.argv[1:]
    if not args:
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    run_dir = os.path.abspath(args[0])
    key_path = None
    if "--key" in args:
        key_path = args[args.index("--key") + 1]
    else:
        key_path = os.path.join(os.environ.get("ZBENCH_KEYS", os.path.expanduser("~/.zbench-keys")),
                                os.path.basename(run_dir) + ".key")
    slugs = sorted(d for d in os.listdir(TASKS) if os.path.isdir(os.path.join(TASKS, d)))
    key = read_key(key_path)
    detected = detect_arm(run_dir, slugs)
    arm = key["arm"] if key else detected
    if arm is None:
        print("score: cannot tell the arm (no key, no module copies)", file=sys.stderr)
        sys.exit(2)
    if key and detected and detected != arm:
        print(f"score: the key says arm {arm} but the modules in the folder are arm {detected}", file=sys.stderr)
        sys.exit(2)
    ziman = os.path.join(run_dir, "bin", "ziman")
    binsum = sha256(ziman)
    if key and key.get("compiler_sha256") != binsum:
        print("score: bin/ziman is not the binary setup.sh copied", file=sys.stderr)
        sys.exit(2)

    per_log, other_calls, have_log = parse_log(run_dir, slugs)
    tasks = {}
    for slug in slugs:
        t = score_task(run_dir, arm, slug, ziman)
        t.update(per_log[slug])
        t["over_cap"] = t["calls"] > CAP
        tasks[slug] = t

    def total(pred, field):
        return sum(int(t.get(field) or 0) for t in tasks.values() if pred(t))

    trap = lambda t: not t["control"]
    ctrl = lambda t: t["control"]
    every = lambda t: True
    fresh = lambda t: t["kind"] == "F" and not t["control"]
    maint = lambda t: t["kind"] == "M" and not t["control"]
    totals = {
        "tasks": len(tasks),
        "correct": total(every, "correct"),
        "compiles": total(every, "compiles"),
        "missing": sum(1 for t in tasks.values() if t["status"] == "MISSING"),
        "trap_correct": total(trap, "correct"),
        "trap_tasks": sum(1 for t in tasks.values() if trap(t)),
        "control_correct": total(ctrl, "correct"),
        "control_tasks": sum(1 for t in tasks.values() if ctrl(t)),
        "fresh_trap_correct": total(fresh, "correct"),
        "maint_trap_correct": total(maint, "correct"),
        "checks": total(every, "calls"),
        "checks_trap": total(trap, "calls"),
        "checks_control": total(ctrl, "calls"),
        "checks_other": other_calls,
        "over_cap": total(every, "over_cap"),
        "errors_shown": total(every, "errors_shown"),
        "distinct_msgs": total(every, "distinct_msgs"),
        "casts": total(every, "casts"),
        "casts_control": total(ctrl, "casts"),
        "wraps": total(every, "wraps"),
        "unwraps": total(every, "unwraps"),
        "blind": total(every, "blind"),
        "modules_edited": sum(1 for t in tasks.values() if t["module_edited"]),
    }
    result = {"run": os.path.basename(run_dir), "arm": arm, "compiler_sha256": binsum,
              "key": key_path if key else None, "check_log": have_log, "totals": totals, "tasks": tasks}
    with open(os.path.join(run_dir, "score.json"), "w") as f:
        json.dump(result, f, indent=2, sort_keys=True)

    rows = [f"run {result['run']}   arm {arm}   compiler {binsum[:12]}   key {'yes' if key else 'NO (arm detected from modules)'}",
            "",
            f"{'task':<26} {'kind':<5} {'status':<10} {'checks':>6} {'fail':>5} {'dmsg':>5} {'casts':>5} {'blind':>5}  notes"]
    for slug, t in tasks.items():
        kind = t["kind"] + (" c" if t["control"] else "")
        notes = []
        if t["module_edited"]:
            notes.append("MODULE EDITED: " + ",".join(t["module_edited"]))
        if t["over_cap"]:
            notes.append("over cap")
        if t.get("unchanged_from_start"):
            notes.append("unchanged")
        if t.get("blind_sites"):
            notes.append("blind: " + "; ".join(t["blind_sites"]))
        rows.append(f"{slug:<26} {kind:<5} {t['status']:<10} {t['calls']:>6} {t['failing']:>5} "
                    f"{t['distinct_msgs']:>5} {t.get('casts', 0):>5} {t.get('blind', 0):>5}  {' | '.join(notes)}")
    tt = totals
    rows += ["",
             f"{tt['tasks']} tasks: {tt['correct']} correct, {tt['compiles']} compile, {tt['missing']} missing",
             f"trap tasks {tt['trap_correct']}/{tt['trap_tasks']} correct (fresh {tt['fresh_trap_correct']}, maintenance {tt['maint_trap_correct']}); "
             f"control {tt['control_correct']}/{tt['control_tasks']}",
             f"./check calls {tt['checks']} (trap {tt['checks_trap']}, control {tt['checks_control']}, outside any task {tt['checks_other']}); "
             f"over the cap {tt['over_cap']}; errors shown {tt['errors_shown']}, of them distinct-type messages {tt['distinct_msgs']}",
             f"casts {tt['casts']} ({tt['wraps']} wraps, {tt['unwraps']} unwraps; {tt['casts_control']} on control tasks); blind casts {tt['blind']}",
             f"modules edited in {tt['modules_edited']} task(s)" if tt["modules_edited"] else "no module edited"]
    if not have_log:
        rows.append("NO CHECK LOG: calls are not counted")
    text = "\n".join(rows) + "\n"
    with open(os.path.join(run_dir, "SCORE.txt"), "w") as f:
        f.write(text)
    sys.stdout.write(text)


if __name__ == "__main__":
    main()
