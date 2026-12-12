#!/usr/bin/env python3
"""Read HEM's accessibility tree back over AT-SPI, as Orca would (CI, Linux).

Starts `hem --a11y-adapter-test hold`, which shows a window with a small tree (a pane named
"Simulation" holding a "Run" button, a "Smooth field" switch that is on, and a status reading
"Ready") and hands it to AccessKit's AT-SPI adapter. This script then walks the desktop's
accessibility tree with pyatspi on the same session bus and checks the roles, names and states
it finds. Run it inside a D-Bus session whose accessibility bus is enabled, with a display
(see .github/workflows/ci.yml).

usage: atspi_readback.py PATH_TO_HEM
"""

import subprocess
import sys
import time

import pyatspi  # python3-pyatspi

# name -> the AT-SPI role names accepted for it
WANT = {
    "Simulation": {"panel", "filler", "section", "grouping"},
    "Run": {"push button", "button"},
    "Smooth field": {"switch", "toggle button", "check box"},
    "Status": {"status bar", "status", "label", "statusbar"},
}


def walk(acc, found, depth=0):
    if acc is None or depth > 16:
        return
    try:
        name = acc.name
        role = acc.getRoleName()
    except Exception:  # a node that went away while we looked
        return
    if name in WANT and name not in found:
        states = set()
        try:
            states = {pyatspi.stateToString(s) for s in acc.getState().getStates()}
        except Exception:
            pass
        found[name] = (role, states)
    try:
        n = acc.childCount
    except Exception:
        return
    for i in range(n):
        try:
            walk(acc.getChildAtIndex(i), found, depth + 1)
        except Exception:
            continue


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    hem = subprocess.Popen([sys.argv[1], "--a11y-adapter-test", "hold"],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    found = {}
    try:
        deadline = time.time() + 40.0
        while time.time() < deadline and len(found) < len(WANT):
            desktop = pyatspi.Registry.getDesktop(0)
            for i in range(desktop.childCount):
                walk(desktop.getChildAtIndex(i), found)
            time.sleep(0.5)
    finally:
        hem.terminate()
        try:
            out, _ = hem.communicate(timeout=15)
        except subprocess.TimeoutExpired:
            hem.kill()
            out, _ = hem.communicate()
        print(out.strip())
    ok = True
    for name, roles in WANT.items():
        if name not in found:
            print(f"atspi: no node named {name!r} on the accessibility bus")
            ok = False
            continue
        role, states = found[name]
        good = role in roles
        print(f"atspi: {name!r}: {role}{' (' + ', '.join(sorted(states)) + ')' if states else ''}"
              f"{'' if good else '  <- expected ' + ' or '.join(sorted(roles))}")
        ok = ok and good
    if "Smooth field" in found and found["Smooth field"][1] and \
            not ({"checked", "pressed"} & found["Smooth field"][1]):
        print("atspi: the switch is on in the tree but not checked or pressed on the bus")
        ok = False
    print("atspi: read back" if ok else "atspi: FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
