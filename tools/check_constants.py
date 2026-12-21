#!/usr/bin/env python3
"""Fail on superseded fundamental-constant citations or values anywhere in the repository.

HEM takes its physical constants from the CODATA 2022 adjustment (docs/standards.md,
entry `codata`). This check keeps older adjustments out of the tree:

1. Citations: "CODATA 2018", "CODATA-2014", "2018 CODATA" and the like, for any adjustment
   older than CODATA_CURRENT.
2. Values: the mantissas of the CODATA 2018 and 2014 recommended values that changed in the
   2022 adjustment, and the pre-2019 exact value of the magnetic constant
   (4 pi x 10^-7 = 1.2566370614...). The values below were copied from NIST's complete
   listings of the 2014, 2018 and 2022 adjustments (physics.nist.gov/cuu/Constants,
   ArchiveASCII/allascii_2014.txt and allascii_2018.txt, Table/allascii.txt; read 2026-12-20).
   Constants that are exact in the 2019 SI (h, e, k, N_A, c and those derived from them, such
   as R, sigma and F) did not change between 2018 and 2022 and are not listed.

Every tracked text file is checked, except released sections of CHANGELOG.md (frozen under
Keep a Changelog) and this file.

Usage:
  check_constants.py              check every tracked file
  check_constants.py FILE...      check the given files
  check_constants.py --self-test  run the built-in examples

Dependency-free; Python 3.8+.
"""

import os
import re
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
SELF = "tools/check_constants.py"
CODATA_CURRENT = 2022
SKIP_DIRS = (".git/", "third_party/", "external/", "_deps/", "build")
BINARY_EXT = (".png", ".jpg", ".jpeg", ".gif", ".ico", ".icns", ".ttf", ".otf", ".woff",
              ".woff2", ".pdf", ".zip", ".gz", ".wav", ".bin", ".hem", ".npy", ".lock")

# (mantissa as written in the NIST listing, quantity, adjustment, current value)
SUPERSEDED = [
    ("1.25663706212", "magnetic constant mu0", "CODATA 2018", "1.25663706127e-6 N A^-2"),
    ("1.2566370614", "magnetic constant mu0 = 4 pi 1e-7", "pre-2019 SI",
     "1.25663706127e-6 N A^-2"),
    ("8.8541878128", "electric constant eps0", "CODATA 2018", "8.8541878188e-12 F m^-1"),
    ("8.854187817", "electric constant eps0", "CODATA 2014", "8.8541878188e-12 F m^-1"),
    ("9.1093837015", "electron mass", "CODATA 2018", "9.1093837139e-31 kg"),
    ("9.10938356", "electron mass", "CODATA 2014", "9.1093837139e-31 kg"),
    ("1.67262192369", "proton mass", "CODATA 2018", "1.67262192595e-27 kg"),
    ("1.672621898", "proton mass", "CODATA 2014", "1.67262192595e-27 kg"),
    ("1.67492749804", "neutron mass", "CODATA 2018", "1.67492750056e-27 kg"),
    ("1.674927471", "neutron mass", "CODATA 2014", "1.67492750056e-27 kg"),
    ("1.66053906660", "atomic mass constant", "CODATA 2018", "1.66053906892e-27 kg"),
    ("1.6605390666", "atomic mass constant", "CODATA 2018", "1.66053906892e-27 kg"),
    ("1.660539040", "atomic mass constant", "CODATA 2014", "1.66053906892e-27 kg"),
    ("6.6446573357", "alpha particle mass", "CODATA 2018", "6.6446573450e-27 kg"),
    ("3.3435837724", "deuteron mass", "CODATA 2018", "3.3435837768e-27 kg"),
    ("7.2973525693", "fine-structure constant", "CODATA 2018", "7.2973525643e-3"),
    ("7.2973525664", "fine-structure constant", "CODATA 2014", "7.2973525643e-3"),
    ("137.035999084", "inverse fine-structure constant", "CODATA 2018", "137.035999177"),
    ("137.035999139", "inverse fine-structure constant", "CODATA 2014", "137.035999177"),
    ("5.29177210903", "Bohr radius", "CODATA 2018", "5.29177210544e-11 m"),
    ("0.52917721067", "Bohr radius", "CODATA 2014", "5.29177210544e-11 m"),
    ("2.8179403262", "classical electron radius", "CODATA 2018", "2.8179403205e-15 m"),
    ("9.2740100783", "Bohr magneton", "CODATA 2018", "9.2740100657e-24 J T^-1"),
    ("376.730313668", "characteristic impedance of vacuum", "CODATA 2018", "376.730313412 ohm"),
    ("376.730313461", "characteristic impedance of vacuum", "CODATA 2014", "376.730313412 ohm"),
    ("0.51099895000", "electron mass energy equivalent (MeV)", "CODATA 2018",
     "0.51099895069 MeV"),
    ("1836.15267343", "proton-electron mass ratio", "CODATA 2018", "1836.152673426"),
    ("931.49410242", "atomic mass constant energy equivalent (MeV)", "CODATA 2018",
     "931.49410372 MeV"),
    ("938.27208816", "proton mass energy equivalent (MeV)", "CODATA 2018", "938.27208943 MeV"),
    ("1.38064852", "Boltzmann constant", "CODATA 2014", "1.380649e-23 J K^-1 (exact)"),
    ("6.022140857", "Avogadro constant", "CODATA 2014", "6.02214076e23 mol^-1 (exact)"),
    ("6.626070040", "Planck constant", "CODATA 2014", "6.62607015e-34 J s (exact)"),
    ("1.6021766208", "elementary charge", "CODATA 2014", "1.602176634e-19 C (exact)"),
    ("8.3144598", "molar gas constant", "CODATA 2014", "8.314462618... J mol^-1 K^-1 (exact)"),
    ("5.670367", "Stefan-Boltzmann constant", "CODATA 2014", "5.670374419...e-8 (exact)"),
    ("6.67408", "Newtonian constant of gravitation", "CODATA 2014", "6.67430e-11"),
]

CITATION = [
    re.compile(r"\bCODATA[\s_-]*((?:19|20)\d\d)\b", re.IGNORECASE),
    re.compile(r"\b((?:19|20)\d\d)[\s_-]*CODATA\b", re.IGNORECASE),
]


def value_regex(mantissa):
    # whole number only: not inside a longer number, so 1.6605390666 does not match the
    # current 1.66053906892
    return re.compile(r"(?<![\d.])" + re.escape(mantissa) + r"(?!\d)")


VALUES = [(value_regex(m), m, what, adj, now) for m, what, adj, now in SUPERSEDED]


def check_text(text, frozen_changelog=False):
    """Return [(line number, message)] for one file's text."""
    lines = text.splitlines()
    if frozen_changelog:
        for k, line in enumerate(lines):
            if re.match(r"## \[\d", line):
                lines = lines[:k]
                break
    out = []
    for i, line in enumerate(lines, 1):
        for rx in CITATION:
            for m in rx.finditer(line):
                year = int(m.group(1))
                if year < CODATA_CURRENT:
                    out.append((i, "cites CODATA %d; HEM uses CODATA %d (docs/standards.md#codata)"
                                % (year, CODATA_CURRENT)))
        for rx, mant, what, adj, now in VALUES:
            if rx.search(line):
                out.append((i, "%s %s is the %s value; CODATA %d gives %s"
                            % (what, mant, adj, CODATA_CURRENT, now)))
    return out


def tracked():
    out = subprocess.run(["git", "-C", ROOT, "ls-files"], check=True, capture_output=True,
                         text=True).stdout
    return [p for p in out.split("\n") if p]


def skipped(path):
    p = path.replace(os.sep, "/")
    return (p == SELF or p.lower().endswith(BINARY_EXT)
            or any(p.startswith(d) or ("/" + d) in p for d in SKIP_DIRS))


def check_file(path):
    full = os.path.join(ROOT, path)
    try:
        with open(full, encoding="utf-8") as f:
            text = f.read()
    except (UnicodeDecodeError, IsADirectoryError, FileNotFoundError):
        return []
    return check_text(text, frozen_changelog=path.replace(os.sep, "/") == "CHANGELOG.md")


def self_test():
    cases = [
        ("#define S 5.670374419e-8 /* CODATA 2018 */", 1),
        ("R from the 2014 CODATA adjustment", 1),
        ("constants from CODATA 2022", 0),
        ("me = 9.1093837015e-31", 1),
        ("me = 9.1093837139e-31", 0),
        ("u = 1.66053906660e-27 and 1.66053906892e-27", 1),
        ("mu0 = 1.2566370614e-6", 1),
        ("mu0 = 1.25663706127e-6", 0),
        ("sigma = 5.670374419e-8", 0),
        ("x = 15.670367", 0),
        ("CODATA-2006 table", 1),
    ]
    bad = 0
    for text, want in cases:
        got = len(check_text(text))
        if got != want:
            print("self-test: %r gave %d finding(s), want %d" % (text, got, want))
            bad += 1
    frozen = "## [Unreleased]\n- CODATA 2022\n## [1.0.0]\n- was CODATA 2018\n"
    if check_text(frozen, frozen_changelog=True):
        print("self-test: a released CHANGELOG section was checked")
        bad += 1
    print("self-test: %d case(s), %d failure(s)" % (len(cases) + 1, bad))
    return 1 if bad else 0


def main(argv):
    if argv[1:] == ["--self-test"]:
        return self_test()
    files = [os.path.relpath(os.path.abspath(f), ROOT) for f in argv[1:]] or tracked()
    files = [f for f in files if not skipped(f)]
    failed = 0
    for path in files:
        for line, msg in check_file(path):
            print("%s:%d: %s" % (path, line, msg))
            failed += 1
    print("checked %d file(s) for superseded CODATA citations and values" % len(files))
    if failed:
        print("\n%d finding(s). Use the CODATA %d values (include/hem/scene.h holds the shared "
              "ones) and cite CODATA %d." % (failed, CODATA_CURRENT, CODATA_CURRENT))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
