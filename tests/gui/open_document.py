"""Opening a .hem file from the operating system (docs/hem-format.md, "How the operating system
recognises a .hem file").

Every platform, the command line a file manager starts HEM with (`hem <path>`, the desktop
entry's %f, Explorer's "%1"):

1. a project given as the only path loads (the layout's "document" is that file), also from a
   folder and with a name in other scripts (on Windows read from the UTF-16 command line,
   src/platform/cmdline_utf8.h);
2. a damaged .hem given that way is refused as File > Open refuses it ("Could not open"), and
   the app runs on with no document.

Windows, a file opened while HEM runs: a second `hem.exe <path>` hands the path to the running
HEM (a named mutex and WM_COPYDATA, the path as UTF-16) and exits; the running HEM opens it,
also a path in other scripts.

macOS, through LaunchServices with a scratch HEM.app made from the build and
packaging/macos/Info.plist.in (the "open documents" Apple event, as a double click in Finder
sends it):

3. a launch to open a file (`open -a HEM.app file.hem`) loads it;
4. a file opened while HEM runs goes to the running HEM, which loads it (no second instance).

usage: open_document.py HEM_EXE HEM_CLI OUT_DIR
Standard library only. Needs a display (CI: Xvfb on Linux, the runner's desktop on Windows and
macOS).
"""
import argparse
import json
import os
import plistlib
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
SMOKE = ["--smoke-test", "25", "--smoke-steps", "0", "--size", "1024x640"]


class Checker:
    def __init__(self):
        self.failures = []

    def check(self, cond, what):
        print(("ok   " if cond else "FAIL ") + what, flush=True)
        if not cond:
            self.failures.append(what)
        return cond


def same_file(a, b):
    return bool(a) and bool(b) and os.path.realpath(a) == os.path.realpath(b)


def read(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def wait_for(path, text, timeout):
    """True once the file at `path` holds `text`."""
    end = time.time() + timeout
    while time.time() < end:
        if text in read(path):
            return True
        time.sleep(0.25)
    return False


# a folder and a file name outside every legacy code page: Latin, CJK and an emoji (a UTF-16
# surrogate pair)
NON_ASCII_DIR = "Pr\u00fcfung \u8a66\u9a13 \U0001f9ea"
NON_ASCII_NAME = "Kavit\u00e4t \u7a7a\u6d1e.hem"


def layout_document(path):
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f).get("document")
    except (OSError, ValueError):
        return None


def make_projects(cli, out):
    """Two projects (one with a space in its name), a copy of the first in a folder with a
    non-ASCII name and a damaged one."""
    a = os.path.join(out, "cavity.hem")
    b = os.path.join(out, "second project.hem")
    for p in (a, b):
        r = subprocess.run([cli, "project", "save", os.path.join(ROOT, "examples", "pec_cavity.json"),
                            "-o", p], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                           timeout=300)
        if r.returncode != 0:
            print(r.stdout)
            sys.exit("hem-cli project save failed")
    folder = os.path.join(out, NON_ASCII_DIR)
    os.makedirs(folder, exist_ok=True)
    uni = os.path.join(folder, NON_ASCII_NAME)
    shutil.copyfile(a, uni)
    bad = os.path.join(out, "damaged.hem")
    with open(a, "rb") as f:
        data = bytearray(f.read())
    data[-40:-8] = bytes(32)  # the manifest's digest in the trailer
    with open(bad, "wb") as f:
        f.write(data)
    return a, b, uni, bad


def run_text(args, **kw):
    """subprocess.run with the output read as UTF-8 (HEM writes paths in UTF-8)."""
    return subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          encoding="utf-8", errors="replace", **kw)


def write_log(path, text):
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


def command_line(c, exe, out, env, project, uni, damaged):
    for name, path, ok in (("cmdline", project, True), ("non-ascii", uni, True),
                           ("damaged", damaged, False)):
        lay = os.path.join(out, "open_%s.json" % name)
        r = run_text([exe, path] + SMOKE + ["--layout-out", lay], timeout=600, env=env)
        write_log(os.path.join(out, "open_%s.log" % name), r.stdout)
        c.check(r.returncode == 0, "%s: hem exits 0 (got %d)" % (name, r.returncode))
        doc = layout_document(lay)
        if ok:
            c.check(same_file(doc, path), "%s: the project given on the command line is open"
                    " (document %r)" % (name, doc))
            c.check("Could not open" not in r.stdout, "%s: no error opening it" % name)
        else:
            c.check("Could not open" in r.stdout, "%s: the damaged file is refused" % name)
            c.check(not same_file(doc, path), "%s: it is not the open document" % name)


def windows_forward(c, exe, out, env, projects):
    """A second launch with one path hands it to the HEM that runs (each of `projects` in
    turn: the last has a non-ASCII name)."""
    log_a = os.path.join(out, "forward_running.log")
    with open(log_a, "w") as f:
        a = subprocess.Popen([exe, "--smoke-test", "1000000", "--smoke-steps", "0", "--size",
                              "1024x640"], stdout=f, stderr=subprocess.STDOUT, env=env)
    try:
        c.check(wait_for(log_a, "taking files opened from the system", 300),
                "forward: the running HEM listens")
        for k, project in enumerate(projects):
            r = run_text([exe, project], timeout=120, env=env)
            write_log(os.path.join(out, "forward_launch_%d.log" % k), r.stdout)
            c.check(r.returncode == 0,
                    "forward %d: the second launch exits 0 (got %d)" % (k, r.returncode))
            c.check("to the HEM that is running" in r.stdout,
                    "forward %d: it handed the path over" % k)
            c.check(wait_for(log_a, "opened by the system: %s" % project, 60),
                    "forward %d: the running HEM was asked to open it" % k)
            c.check(wait_for(log_a, "project %s opened" % project, 120),
                    "forward %d: the running HEM opened it" % k)
    finally:
        a.kill()  # this test's own HEM
        a.wait(timeout=60)


def make_bundle(exe, out):
    """A scratch HEM.app around the built executable, with the packaged Info.plist."""
    app = os.path.join(out, "HEM.app")
    shutil.rmtree(app, ignore_errors=True)
    macos = os.path.join(app, "Contents", "MacOS")
    os.makedirs(macos)
    shutil.copy2(exe, os.path.join(macos, "hem"))
    lib = os.path.join(os.path.dirname(exe), "libaccesskit.dylib")
    if os.path.exists(lib):
        os.makedirs(os.path.join(app, "Contents", "Frameworks"))
        shutil.copy2(lib, os.path.join(app, "Contents", "Frameworks"))
    with open(os.path.join(ROOT, "packaging", "macos", "Info.plist.in")) as f:
        plist = f.read().replace("@VERSION@", "0.0.0")
    with open(os.path.join(app, "Contents", "Info.plist"), "w") as f:
        f.write(plist)
    with open(os.path.join(app, "Contents", "Info.plist"), "rb") as f:
        info = plistlib.load(f)  # the template is a valid property list
    subprocess.run(["codesign", "--force", "--deep", "--sign", "-", app], check=True)
    return app, info


def mac_open_args(app, log, env):
    args = ["open", "-a", app, "--stdout", log, "--stderr", log]
    for k in ("HEM_CONFIG_DIR", "HEM_FORCE_FALLBACK_ADAPTER"):
        if k in env:
            args += ["--env", "%s=%s" % (k, env[k])]
    return args


def mac_launch_services(c, exe, out, env, project, second):
    app, info = make_bundle(exe, out)
    types = info.get("UTExportedTypeDeclarations", [])
    c.check(any(t.get("UTTypeIdentifier") == "com.harcorpindustries.hem.project" and
                "hem" in t.get("UTTypeTagSpecification", {}).get("public.filename-extension", [])
                for t in types), "Info.plist exports the .hem type")
    docs = info.get("CFBundleDocumentTypes", [])
    c.check(any("com.harcorpindustries.hem.project" in d.get("LSItemContentTypes", []) and
                d.get("LSHandlerRank") == "Owner" for d in docs), "HEM owns the .hem type")
    c.check(not any("public.json" in d.get("LSItemContentTypes", []) and
                    d.get("LSHandlerRank") not in ("Alternate", "None") for d in docs),
            "HEM does not claim .json")

    # 3. a launch to open a file: the "open documents" event arrives inside glfwInit
    log = os.path.join(out, "mac_launch.log")
    lay = os.path.join(out, "open_mac_launch.json")
    r = subprocess.run(mac_open_args(app, log, env) + ["-n", "-W", project, "--args"] + SMOKE +
                       ["--layout-out", lay], timeout=600)
    c.check(r.returncode == 0, "launch: open exits 0")
    text = read(log)
    c.check("opened by the system:" in text, "launch: HEM got the open-documents event")
    doc = layout_document(lay)
    c.check(same_file(doc, project), "launch: the project is open (document %r)" % doc)

    # 4. while it runs: the same HEM opens the second file
    log = os.path.join(out, "mac_running.log")
    running = subprocess.Popen(mac_open_args(app, log, env) + [
        "-n", "-W", "--args", "--smoke-test", "1500", "--smoke-steps", "0", "--size",
        "1024x640"])
    try:
        c.check(wait_for(log, "taking files opened from the system", 300),
                "running: HEM listens")
        r = subprocess.run(["open", "-a", app, second], timeout=120)
        c.check(r.returncode == 0, "running: open exits 0")
        c.check(wait_for(log, "opened by the system: ", 60),
                "running: the running HEM got the event")
        c.check(wait_for(log, "second project.hem opened", 120),
                "running: the running HEM opened the file")
        inside = os.path.join(app, "Contents", "MacOS", "hem")
        ps = subprocess.run(["pgrep", "-f", inside], stdout=subprocess.PIPE, text=True)
        n = len(ps.stdout.split())
        c.check(n == 1, "running: one HEM from the bundle runs (%d)" % n)
    finally:
        try:
            running.wait(timeout=900)  # the smoke run ends by itself
        except subprocess.TimeoutExpired:
            running.kill()
    c.check(running.returncode == 0, "running: HEM exits 0")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("hem")
    ap.add_argument("cli")
    ap.add_argument("out")
    a = ap.parse_args()
    # the check lines name non-ASCII files: print them as UTF-8 whatever the console's code page
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    env = dict(os.environ)
    env["HEM_CONFIG_DIR"] = os.path.join(out, "config")
    os.makedirs(env["HEM_CONFIG_DIR"], exist_ok=True)
    project, second, uni, damaged = make_projects(os.path.abspath(a.cli), out)
    exe = os.path.abspath(a.hem)
    c = Checker()
    command_line(c, exe, out, env, project, uni, damaged)
    if sys.platform == "win32":
        windows_forward(c, exe, out, env, [second, uni])
    elif sys.platform == "darwin":
        mac_launch_services(c, exe, out, env, project, second)
    if c.failures:
        print("%d check(s) failed" % len(c.failures))
        sys.exit(1)
    print("all checks passed")


if __name__ == "__main__":
    main()
