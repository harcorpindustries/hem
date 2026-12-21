#!/usr/bin/env python3
"""Fail when a credential is committed: a heuristic scan for hard-coded secrets.

NISTIR 8397 (2021) section 2.4 asks developers to use heuristic tools that look for
hard-coded secrets. This is HEM's: a small, dependency-free scanner with high-confidence
patterns (private keys, access tokens with a fixed prefix, credentials in URLs) and one
heuristic (a long, random-looking value assigned to a name such as `password`, `secret`,
`api_key` or `token`). It runs in CI on every change (`.github/workflows/ci.yml`, job
`secrets`) over every tracked file, and on pushes to main over the whole history.

A line that must hold such a value on purpose (a test's fake token, a documented example)
carries the marker `secret-scan: allow` in a comment on the same line. Never allow a real
credential: revoke it, then remove it.

Usage:
  check_secrets.py               scan every tracked file
  check_secrets.py FILE...       scan the given files
  check_secrets.py --history     scan every added line in the history of all branches
  check_secrets.py --self-test   run the built-in examples

Dependency-free; Python 3.8+.
"""

import math
import os
import re
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
SELF = "tools/check_secrets.py"
ALLOW = "secret-scan: allow"
SKIP_DIRS = (".git/", "third_party/", "external/", "_deps/", "build")
BINARY_EXT = (".png", ".jpg", ".jpeg", ".gif", ".ico", ".icns", ".ttf", ".otf", ".woff",
              ".woff2", ".pdf", ".zip", ".gz", ".wav", ".bin", ".hem", ".npy")
MAX_BYTES = 4 << 20  # larger files are data, not source

# (name, pattern): formats with a fixed shape, reported whatever their context
PATTERNS = [
    ("private key", re.compile(r"-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY(?: BLOCK)?-----")),
    ("code-hosting access token",
     re.compile(r"\b(?:gh[pousr]_[A-Za-z0-9]{36,255}|github_pat_[A-Za-z0-9_]{60,255})\b")),
    ("cloud access key id", re.compile(r"\b(?:AKIA|ASIA|AGPA|AIDA|AROA|ANPA)[A-Z0-9]{16}\b")),
    ("web API key", re.compile(r"\bAIza[0-9A-Za-z_\-]{35}\b")),
    ("chat workspace token", re.compile(r"\bxox[abposr]-[0-9A-Za-z\-]{10,}")),
    ("payment live secret key", re.compile(r"\b[rs]k_live_[0-9A-Za-z]{20,}\b")),
    ("package registry token", re.compile(r"\bnpm_[A-Za-z0-9]{36}\b")),
    ("signed web token",
     re.compile(r"\beyJ[A-Za-z0-9_\-]{10,}\.eyJ[A-Za-z0-9_\-]{10,}\.[A-Za-z0-9_\-]{10,}")),
    ("password in a URL", re.compile(r"\b[a-z][a-z0-9+.\-]*://[^/\s:@'\"]+:[^/\s:@'\"]{6,}@")),
]

# a value assigned to a secret-like name
ASSIGN = re.compile(
    r"(?i)\b([a-z0-9_.\-]*(?:password|passwd|secret|api[_\-]?key|access[_\-]?key|"
    r"auth[_\-]?token|bearer|private[_\-]?key|token))\b[\"']?\s*(?:[:=]|=>|\s)\s*"
    r"[\"']([^\"'\s]{20,})[\"']")
PLACEHOLDER = re.compile(r"(?i)(example|placeholder|dummy|fake|test|sample|redacted|xxxx|your[_\-]|<|\$\{|"
                         r"%s|\{\{|\.\.\.)")


def entropy(s):
    """Shannon entropy in bits per character."""
    counts = {}
    for c in s:
        counts[c] = counts.get(c, 0) + 1
    return -sum(n / len(s) * math.log2(n / len(s)) for n in counts.values())


def random_looking(value):
    # mixed letters and digits with high entropy: not a word, path, sentence or format string
    if PLACEHOLDER.search(value) or "/" in value or " " in value:
        return False
    if not (re.search(r"[0-9]", value) and re.search(r"[A-Za-z]", value)):
        return False
    return entropy(value) >= 4.0


def check_line(line):
    """Return the names of the findings on one line."""
    if ALLOW in line:
        return []
    out = [name for name, rx in PATTERNS if rx.search(line)]
    for m in ASSIGN.finditer(line):
        if random_looking(m.group(2)):
            out.append("value assigned to '%s'" % m.group(1))
    return out


def tracked():
    out = subprocess.run(["git", "-C", ROOT, "ls-files"], check=True, capture_output=True,
                         text=True).stdout
    return [p for p in out.split("\n") if p]


def skipped(path):
    p = path.replace(os.sep, "/")
    return (p == SELF or p.lower().endswith(BINARY_EXT)
            or any(p.startswith(d) or ("/" + d) in p for d in SKIP_DIRS))


def scan_file(path):
    full = os.path.join(ROOT, path)
    try:
        if os.path.getsize(full) > MAX_BYTES:
            return []
        with open(full, encoding="utf-8", errors="replace") as f:
            lines = f.read().splitlines()
    except (IsADirectoryError, FileNotFoundError):
        return []
    return [(i, name) for i, line in enumerate(lines, 1) for name in check_line(line)]


def scan_history():
    """Every line added by any commit on any branch: (commit, path, finding)."""
    proc = subprocess.Popen(["git", "-C", ROOT, "log", "--all", "-p", "--no-color",
                             "--no-ext-diff", "--format=commit %H", "--unified=0"],
                            stdout=subprocess.PIPE, text=True, errors="replace")
    commit, path, out = "", "", []
    for line in proc.stdout:
        if line.startswith("commit "):
            commit = line.split()[1][:12]
        elif line.startswith("+++ "):
            path = line[6:].strip() if line.startswith("+++ b/") else ""
        elif line.startswith("+") and path and not skipped(path):
            for name in check_line(line[1:]):
                out.append((commit, path, name))
    proc.wait()
    return out


def self_test():
    fake_gh = "ghp_" + "a1B2" * 9
    fake_key = "AKIA" + "ABCDEFGH12345678"
    cases = [
        ("-----BEGIN RSA PRIVATE KEY-----", 1),
        ("-----BEGIN OPENSSH PRIVATE KEY-----", 1),
        ("-----BEGIN PUBLIC KEY-----", 0),
        ("token = '%s'" % fake_gh, 1),
        ("key: %s" % fake_key, 1),
        ("url = https://user:hunter2pass@example.org/x", 1),
        ("url = https://example.org/x", 0),
        ('password = "Zq8xT3vLp9Kd2Wm7Yr4Nc6Hb"', 1),
        ('password = "correct horse battery staple"', 0),
        ('token = "your_token_here_please_change"', 0),
        ('token = "smoke-test-token-0123456789"', 0),
        ('"token": "%s"' % ("a" * 40), 0),
        ('api_key = "Zq8xT3vLp9Kd2Wm7Yr4Nc6Hb"  // secret-scan: allow', 0),
        ("#define SHA_EXAMPLE 0x6a09e667f3bcc908", 0),
    ]
    bad = 0
    for text, want in cases:
        got = len(check_line(text))
        if got != want:
            print("self-test: %r gave %d finding(s), want %d" % (text, got, want))
            bad += 1
    print("self-test: %d case(s), %d failure(s)" % (len(cases), bad))
    return 1 if bad else 0


def main(argv):
    if argv[1:] == ["--self-test"]:
        return self_test()
    if argv[1:] == ["--history"]:
        found = scan_history()
        for commit, path, name in found:
            print("%s %s: %s" % (commit, path, name))
        print("scanned the history of every branch for committed secrets")
    else:
        files = [os.path.relpath(os.path.abspath(f), ROOT) for f in argv[1:]] or tracked()
        files = [f for f in files if not skipped(f)]
        found = [(f, i, n) for f in files for i, n in scan_file(f)]
        for path, line, name in found:
            print("%s:%d: possible %s" % (path, line, name))
        print("scanned %d file(s) for committed secrets" % len(files))
    if found:
        print("\n%d finding(s). A real credential must be revoked first, then removed (it "
              "stays in the history). A deliberate fake value takes the marker '%s' on its "
              "line." % (len(found), ALLOW))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
