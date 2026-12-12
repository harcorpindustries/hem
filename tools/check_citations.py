#!/usr/bin/env python3
"""Check that the first use of each standards-registry term in a Markdown file is cited.

The registry is docs/standards.md. Each entry there has an anchor line
`<a id="..."></a>`, a `- **Terms:** a, b, c` line and a `- **Cite as:** text` line.
In every checked Markdown file, the first occurrence of any of an entry's terms must
have, in the same paragraph, list item or table row, either a link to
`standards.md#<anchor>` or the entry's "Cite as" text.

Terms written in capitals (with digits or punctuation: RCS, T30, IF97) match
case-sensitively; other terms match case-insensitively. Both match whole words only.
Fenced and indented code, inline code, headings, HTML comments and URLs are ignored.

Usage:
  check_citations.py --all                 check every Markdown file in the repository
  check_citations.py --base origin/main    check Markdown files changed since the merge base
  check_citations.py FILE...               check the given files
  add --fix to insert the missing citations (review the result by hand)

Dependency-free; Python 3.8+.
"""

import argparse
import os
import re
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
REGISTRY = "docs/standards.md"
EXCLUDE = {REGISTRY, "THIRD_PARTY_NOTICES.md"}
EXCLUDE_DIRS = (".git/", ".github/", "build", "third_party/", "external/", "_deps/")


class Entry:
    def __init__(self, anchor):
        self.anchor = anchor
        self.terms = []
        self.cite = ""


def load_registry(path):
    entries = []
    cur = None
    with open(path, encoding="utf-8") as f:
        for line in f:
            m = re.match(r'\s*<a id="([^"]+)"></a>', line)
            if m:
                cur = Entry(m.group(1))
                entries.append(cur)
                continue
            if cur is None:
                continue
            m = re.match(r"\s*- \*\*Terms:\*\*\s*(.*)$", line)
            if m:
                body = m.group(1).strip()
                if body not in ("", "—", "-"):
                    cur.terms = [t.strip() for t in body.split(",") if t.strip()]
                continue
            m = re.match(r"\s*- \*\*Cite as:\*\*\s*(.*)$", line)
            if m:
                cur.cite = m.group(1).strip()
    bad = [e.anchor for e in entries if e.terms and not e.cite]
    if bad:
        sys.exit("standards registry: entries without 'Cite as': " + ", ".join(bad))
    return [e for e in entries if e.terms]


def term_regex(term):
    sensitive = term.upper() == term and any(c.isalpha() for c in term)
    body = re.escape(term)
    # en dash and hyphen spell the same name (Child–Langmuir, Child-Langmuir)
    body = body.replace("–", "[–-]").replace(r"\-", "[–-]")
    pat = r"(?<![\w\-–.])" + body + r"(?![\w]|[\-–]\w)"
    return re.compile(pat, 0 if sensitive else re.IGNORECASE)


def mask(line):
    """Blank out the parts of a line that are not prose, keeping column positions."""
    def blank(m):
        return " " * len(m.group(0))
    # citations themselves ([ASME V&V 20-2009](docs/standards.md#vv-20)) are not uses
    line = re.sub(r"\[[^\]]*\]\([^)]*standards\.md#[^)]*\)", blank, line)
    line = re.sub(r"`[^`]*`", blank, line)
    line = re.sub(r"\]\([^)]*\)", lambda m: "]" + " " * (len(m.group(0)) - 1), line)
    line = re.sub(r"<[^>\n]*>", blank, line)
    line = re.sub(r"https?://\S+", blank, line)
    return line


def prose_lines(lines):
    """Yield (index, masked text) for the lines that hold prose."""
    fence = None
    prev_blank = True
    in_indented = False
    for i, raw in enumerate(lines):
        s = raw.rstrip("\n")
        stripped = s.lstrip()
        m = re.match(r"(`{3,}|~{3,})", stripped)
        if fence:
            if m and stripped.startswith(fence):
                fence = None
            prev_blank = False
            continue
        if m:
            fence = m.group(1)
            continue
        if not stripped:
            prev_blank = True
            in_indented = False
            continue
        if (s.startswith("    ") or s.startswith("\t")) and (prev_blank or in_indented) \
                and not re.match(r"\s*([-*+]|\d+[.)])\s", s):
            in_indented = True
            prev_blank = False
            continue
        in_indented = False
        prev_blank = False
        if stripped.startswith("#"):
            continue
        yield i, mask(s)


def first_uses(lines, entries, regexes):
    """Return {anchor: (line index, start, end)} of each entry's first use."""
    found = {}
    for i, text in prose_lines(lines):
        hits = []
        for e in entries:
            for rx in regexes[e.anchor]:
                for m in rx.finditer(text):
                    hits.append((m.start(), m.end(), e.anchor))
        # a longer match hides shorter ones inside it (sound pressure level vs sound pressure)
        hits.sort(key=lambda h: (h[0], -(h[1] - h[0])))
        kept = []
        for h in hits:
            if any(k[0] <= h[0] and h[1] <= k[1] for k in kept):
                continue
            kept.append(h)
        for start, end, anchor in kept:
            if anchor not in found:
                found[anchor] = (i, start, end)
    return found


ITEM = re.compile(r"\s*([-*+]|\d+[.)])\s|\s*#")


def block(lines, i):
    """The paragraph, list item or table row that holds line i."""
    def table(k):
        return lines[k].lstrip().startswith("|")
    if table(i):
        return i, i + 1
    lo = i
    while lo > 0 and not ITEM.match(lines[lo]) and lines[lo - 1].strip() and not table(lo - 1):
        lo -= 1
    hi = i + 1
    while hi < len(lines) and lines[hi].strip() and not ITEM.match(lines[hi]) and not table(hi):
        hi += 1
    return lo, hi


def is_cited(lines, i, e):
    lo, hi = block(lines, i)
    window = "".join(lines[lo:hi])
    return ("standards.md#" + e.anchor) in window or e.cite in window


def insertion_point(line, end):
    """Move an insertion past the closing of a link, emphasis or bracketed group."""
    # inside link text [..](..): go past the link
    open_br = line.rfind("[", 0, end)
    close_br = line.rfind("]", 0, end)
    if open_br > close_br:
        j = line.find("](", end)
        k = line.find("]", end)
        if j != -1 and j == k:
            p = line.find(")", j)
            if p != -1:
                return p + 1
        if k != -1:
            return k + 1
    while line[end:end + 2] in ("**", "__") or line[end:end + 1] in ("*", "_"):
        end += 2 if line[end:end + 2] in ("**", "__") else 1
    return end


def check_file(path, entries, regexes, fix):
    with open(os.path.join(ROOT, path), encoding="utf-8") as f:
        text = f.read()
    lines = text.splitlines(True)
    # HTML comments, possibly over several lines, are not prose
    masked = re.sub(r"<!--.*?(-->|\Z)", lambda m: re.sub(r"[^\n]", " ", m.group(0)), text,
                    flags=re.S).splitlines(True)
    if path.replace(os.sep, "/") == "CHANGELOG.md":
        # released versions are frozen (Keep a Changelog); only [Unreleased] is checked, so a
        # new registry term never asks for an edit to a released section
        for k, line in enumerate(masked):
            if re.match(r"## \[\d", line):
                masked[k:] = ["\n"] * (len(masked) - k)
                break
    found = first_uses(masked, entries, regexes)
    by_anchor = {e.anchor: e for e in entries}
    problems = []
    rel = os.path.relpath(os.path.join(ROOT, REGISTRY), os.path.dirname(os.path.join(ROOT, path)))
    rel = rel.replace(os.sep, "/")
    todo = []
    for anchor, (i, start, end) in found.items():
        e = by_anchor[anchor]
        if is_cited(lines, i, e):
            continue
        raw = lines[i].rstrip("\n")
        term = raw[start:end]
        problems.append((i + 1, term, e, "[%s](%s#%s)" % (e.cite, rel, anchor)))
        todo.append((i, end, " ([%s](%s#%s))" % (e.cite, rel, anchor)))
    if fix and todo:
        # right to left so earlier columns stay valid
        for i, end, text in sorted(todo, key=lambda t: (t[0], -t[1])):
            line = lines[i]
            p = insertion_point(line, end)
            lines[i] = line[:p] + text + line[p:]
        with open(os.path.join(ROOT, path), "w", encoding="utf-8") as f:
            f.writelines(lines)
    return sorted(problems, key=lambda p: p[0])


def git(*args):
    return subprocess.run(["git", "-C", ROOT] + list(args), check=True,
                          capture_output=True, text=True).stdout


def excluded(path):
    p = path.replace(os.sep, "/")
    return p in EXCLUDE or any(p.startswith(d) or ("/" + d) in p for d in EXCLUDE_DIRS)


def all_markdown():
    out = git("ls-files", "*.md")
    return [p for p in out.split("\n") if p]


def changed_markdown(base):
    out = git("diff", "--name-only", "--diff-filter=AMR", base + "...HEAD", "--", "*.md")
    return [p for p in out.split("\n") if p]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("files", nargs="*")
    ap.add_argument("--all", action="store_true", help="check every tracked Markdown file")
    ap.add_argument("--base", help="check Markdown files changed since this git ref")
    ap.add_argument("--fix", action="store_true", help="insert missing citations")
    args = ap.parse_args()

    entries = load_registry(os.path.join(ROOT, REGISTRY))
    regexes = {e.anchor: [term_regex(t) for t in e.terms] for e in entries}

    if args.all:
        files = all_markdown()
    elif args.base:
        files = changed_markdown(args.base)
    else:
        files = [os.path.relpath(os.path.abspath(f), ROOT) for f in args.files]
    files = [f for f in files if not excluded(f) and os.path.exists(os.path.join(ROOT, f))]

    failed = 0
    for path in files:
        for line, term, e, cite in check_file(path, entries, regexes, args.fix):
            failed += 1
            verb = "cited" if args.fix else "uncited"
            print("%s:%d: first use of '%s' is %s; add %s" % (path, line, term, verb, cite))
    print("checked %d Markdown file(s) against %d registry entries" % (len(files), len(entries)))
    if failed and not args.fix:
        print("\n%d first use(s) lack a citation. Each registry term's first use in a file "
              "needs a link to docs/standards.md#<anchor> (or the entry's 'Cite as' text) "
              "in the same paragraph, list item or table row. See docs/standards.md." % failed)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
