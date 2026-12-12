#!/usr/bin/env python3
"""Markdown job summary of the validation reports (report.json) under a folder.

usage: validation_summary.py DIR
"""
import json
import os
import sys


def fmt(v, spec):
    return "-" if v is None else format(v, spec)


def summarise(path):
    with open(path, encoding="utf-8") as f:
        rep = json.load(f)
    s = rep.get("summary", {})
    out = [
        f"### {os.path.relpath(os.path.dirname(path))}: {rep.get('level', '?')} level, "
        f"{rep.get('device', '?')}",
        "",
        f"**{s.get('passed', 0)} passed, {s.get('failed', 0)} failed, "
        f"{s.get('errors', 0)} could not run, {s.get('skipped', 0)} skipped** "
        f"of {s.get('cases', 0)} cases (HEM {rep.get('version', '?')}, {rep.get('git_sha', '?')}).",
        "",
        "| case | standard | status | checks | FSV GDM (grade/spread) | observed order | GCI fine |",
        "|---|---|---|---|---|---|---|",
    ]
    failures = []
    for c in rep.get("cases", []):
        checks = c.get("checks", [])
        ok = sum(1 for k in checks if k.get("pass"))
        fsv = "-"
        for se in c.get("series", []):
            g = (se.get("fsv") or {}).get("gdm")
            if g:
                fsv = f"{fmt(g.get('mean'), '.3f')} ({g.get('grade')}/{g.get('spread')})"
                break
        order = gci = "-"
        st = c.get("studies", [])
        if st:
            g = st[0].get("gci", {})
            p = g.get("order_vs_exact")
            p = p if p is not None else g.get("observed_order")
            order = fmt(p, ".2f")
            if g.get("gci_fine") is not None:
                gci = f"{g['gci_fine'] * 100:.3g} %"
        out.append(f"| `{c['id']}` | {c.get('standard', '')} | {c.get('status')} | "
                   f"{ok}/{len(checks)} | {fsv} | {order} | {gci} |")
        if c.get("status") in ("FAIL", "ERROR"):
            bad = [k["quantity"] for k in checks if not k.get("pass")]
            bad += [f"order study: {x['quantity']}" for x in st if not x.get("pass")]
            failures.append(f"- `{c['id']}`: {c.get('message', '')}"
                            + (f" ({'; '.join(bad[:5])})" if bad else ""))
    if failures:
        out += ["", "Failed or could not run:", ""] + failures
    out.append("")
    return "\n".join(out)


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else "validation-report"
    found = []
    for d, _, files in os.walk(root):
        if "report.json" in files:
            found.append(os.path.join(d, "report.json"))
    print("## Validation report\n")
    print("Follows the procedures of the standards listed in docs/validation.md; evidence, not "
          "a certification. The full report (HTML with plots, Markdown, JSON) is the "
          "workflow's artifact.\n")
    if not found:
        print("No report was written.")
        return
    for p in sorted(found):
        try:
            print(summarise(p))
        except (OSError, ValueError, KeyError) as e:
            print(f"{p}: unreadable ({e})\n")


if __name__ == "__main__":
    main()
