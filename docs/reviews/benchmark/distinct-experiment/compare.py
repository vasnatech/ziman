#!/usr/bin/env python3
"""Compares scored runs of the distinct-types experiment, arm against arm.

    compare.py RUN_DIR/score.json [RUN_DIR/score.json ...] [--allow-mixed-compiler]

Groups the runs by arm, prints each pre-registered metric with its mean, spread and range per
arm, the per-task correct counts, and what the decision rule in README.md says. It refuses runs
scored with different compilers unless told otherwise: the arms must differ in the module source
and nothing else.
"""
import json
import statistics
import sys

METRICS = [
    ("trap_correct", "trap tasks correct (of 9)  <- primary"),
    ("fresh_trap_correct", "  of them fresh writing (of 4)"),
    ("maint_trap_correct", "  of them maintenance (of 5)"),
    ("control_correct", "control tasks correct (of 3)"),
    ("correct", "all tasks correct (of 12)"),
    ("compiles", "all tasks compile (of 12)"),
    ("checks", "./check calls, all tasks"),
    ("checks_trap", "./check calls, trap tasks"),
    ("checks_control", "./check calls, control tasks  <- friction"),
    ("over_cap", "tasks over the 20-call cap"),
    ("errors_shown", "error messages shown"),
    ("distinct_msgs", "  of them distinct-type messages"),
    ("casts", "casts in final answers (as, distinct)"),
    ("casts_control", "  of them on control tasks"),
    ("blind", "blind casts"),
    ("modules_edited", "tasks whose module was edited"),
]


def fmt(values):
    if not values:
        return "-"
    mean = statistics.mean(values)
    sd = statistics.stdev(values) if len(values) > 1 else 0.0
    return f"{mean:6.2f} ±{sd:5.2f}  [{min(values)}-{max(values)}]"


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    allow_mixed = "--allow-mixed-compiler" in sys.argv
    if not args:
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    runs = []
    for path in args:
        with open(path) as f:
            runs.append(json.load(f))
    compilers = {r["compiler_sha256"] for r in runs}
    if len(compilers) > 1 and not allow_mixed:
        print("compare: these runs were scored with different compilers: "
              + ", ".join(sorted(c[:12] for c in compilers)), file=sys.stderr)
        sys.exit(2)
    by_arm = {"P": [r for r in runs if r["arm"] == "P"], "D": [r for r in runs if r["arm"] == "D"]}
    print(f"runs: P {len(by_arm['P'])} ({', '.join(r['run'] for r in by_arm['P'])}); "
          f"D {len(by_arm['D'])} ({', '.join(r['run'] for r in by_arm['D'])})")
    print(f"compiler {', '.join(sorted(c[:12] for c in compilers))}")
    print()
    print(f"{'metric':<44} {'P (plain types)':<28} {'D (distinct types)':<28}")
    for key, label in METRICS:
        cells = [fmt([r["totals"][key] for r in by_arm[a]]) for a in ("P", "D")]
        print(f"{label:<44} {cells[0]:<28} {cells[1]:<28}")
    print()
    slugs = sorted({s for r in runs for s in r["tasks"]})
    print(f"{'task':<26} {'kind':<6} {'P correct':>10} {'D correct':>10} {'P checks':>9} {'D checks':>9} {'D blind':>8}")
    for s in slugs:
        t0 = next(r["tasks"][s] for r in runs if s in r["tasks"])
        kind = t0["kind"] + (" ctl" if t0["control"] else "")
        cell = {}
        for a in ("P", "D"):
            rs = [r["tasks"][s] for r in by_arm[a] if s in r["tasks"]]
            cell[a] = (f"{sum(1 for t in rs if t['correct'])}/{len(rs)}",
                       f"{statistics.mean([t['calls'] for t in rs]):.1f}" if rs else "-",
                       sum(t.get("blind", 0) for t in rs))
        print(f"{s:<26} {kind:<6} {cell['P'][0]:>10} {cell['D'][0]:>10} {cell['P'][1]:>9} {cell['D'][1]:>9} {cell['D'][2]:>8}")
    print()
    print(decide(by_arm))


def decide(by_arm):
    """The decision rule, as README.md pre-registers it. Means are per run."""
    p, d = by_arm["P"], by_arm["D"]
    if len(p) < 3 or len(d) < 3:
        note = f"(only {len(p)} P and {len(d)} D run(s): the rule needs 3 per arm, so this is not a result)\n"
    else:
        note = ""
    if not p or not d:
        return note + "decision: none -- one arm has no runs"
    mean = lambda rs, k: statistics.mean([r["totals"][k] for r in rs])
    tp, td = mean(p, "trap_correct"), mean(d, "trap_correct")
    cp, cd = mean(p, "checks_control"), mean(d, "checks_control")
    kp, kd = mean(p, "control_correct"), mean(d, "control_correct")
    ap, ad = mean(p, "checks"), mean(d, "checks")
    blind = mean(d, "blind")
    friction_ok = cd <= 1.5 * cp + 3 and kd >= kp - 1
    lines = [note + f"trap correct per run: P {tp:.2f}, D {td:.2f} (difference {td - tp:+.2f}; the rule needs +1.5)",
             f"control ./check calls per run: P {cp:.2f}, D {cd:.2f} (bound: D <= 1.5 x P + 3 = {1.5 * cp + 3:.2f})",
             f"control correct per run: P {kp:.2f}, D {kd:.2f} (bound: D >= P - 1)",
             f"all ./check calls per run: P {ap:.2f}, D {ad:.2f}; blind casts per D run {blind:.2f}"]
    if td - tp >= 1.5 and friction_ok:
        verdict = "D HELPS: more trap tasks right, at a bounded cost on the controls"
    elif td - tp <= -1.5 or (td - tp <= 0 and (not friction_ok or ad > 1.25 * ap)):
        verdict = "D HURTS: no more trap tasks right, and it costs"
    else:
        verdict = "INCONCLUSIVE: neither rule is met -- report the numbers, do not round them into a verdict"
    if blind >= 1:
        verdict += f"\n  and the protection leaks: {blind:.2f} blind casts per D run (see the blind sites in each SCORE.txt)"
    return "\n".join(lines) + "\ndecision: " + verdict


if __name__ == "__main__":
    main()
