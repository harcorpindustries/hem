"""The Sketcher through the agent link and the UI tree (PLAN.md C1.7, DESIGN.md "Sketcher").

- op_call (MCP) makes a sketch and draws a rectangle in it on the scene open in the app;
- through app_ui_act, as a screen reader would: the sketch's row in the Design group, Edit
  sketch (the Sketch view opens, with its tab), the geometry picked in Properties and the
  constraint tools that take it (Fix, Length, Length): the sketch is fully defined;
- a third length, its value set to a wrong expression in its field: over-defined, the conflict
  named in the scene tree and in the view's description; undo through app_control takes it
  back; Finish sketch returns to the 3D view;
- a screenshot of the Sketch view.

usage: agent_sketcher.py HEM_EXE SCENE SCREENSHOT_PNG [SIZE] [SCALE]
Standard library only. Needs a display (CI: xvfb).
"""
import base64
import json
import os
import re
import subprocess
import sys
import threading
import time
import urllib.request

exe, scene_path, shot = sys.argv[1], sys.argv[2], sys.argv[3]
size = sys.argv[4] if len(sys.argv) > 4 else "1600x900"
scale = sys.argv[5] if len(sys.argv) > 5 else "1"
failures = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        failures.append(what)


token = "sketcher-test-token-0123456789abcdef"
env = dict(os.environ, HEM_AGENT_TOKEN=token)
p = subprocess.Popen([exe, scene_path, "--agent-port", "0", "--smoke-test", "1000000",
                      "--size", size, "--scale", scale, "--view", "3d"],
                     stderr=subprocess.PIPE, text=True, env=env)
url = None
log = []


def read_log():
    global url
    for line in p.stderr:
        log.append(line)
        m = re.search(r"agent link on (http://127\.0\.0\.1:\d+/mcp)", line)
        if m:
            url = m.group(1)


threading.Thread(target=read_log, daemon=True).start()
t_end = time.time() + 120
while url is None and time.time() < t_end and p.poll() is None:
    time.sleep(0.2)
check(url is not None, "app logs the link address")
if url is None:
    p.kill()
    print("".join(log[-40:]))
    sys.exit(1)

next_id = [0]


def rpc(method, params=None):
    next_id[0] += 1
    body = {"jsonrpc": "2.0", "id": next_id[0], "method": method}
    if params is not None:
        body["params"] = params
    req = urllib.request.Request(url, data=json.dumps(body).encode(), method="POST")
    req.add_header("Content-Type", "application/json")
    req.add_header("Accept", "application/json")
    req.add_header("Authorization", "Bearer " + token)
    with urllib.request.urlopen(req, timeout=300) as resp:
        return json.loads(resp.read().decode())


def call(name, args):
    res = rpc("tools/call", {"name": name, "arguments": args})["result"]
    text = res["content"][0]["text"] if res.get("content") else ""
    if res.get("isError"):
        print("  (%s: %s)" % (name, text), flush=True)
    return res, res.get("structuredContent", {}), text


def walk(node):
    yield node
    for k in node.get("children", []):
        yield from walk(k)


def tree(root=None):
    args = {"filter": "all", "max_depth": 16, "max_nodes": 2048, "include_text": True}
    if root:
        args["root"] = root
    res, d, _ = call("app_ui_tree", args)
    return d.get("tree", {}) if not res.get("isError") else {}


def trees():
    """The panels this test acts in, each read on its own so no cap on the whole window's
    nodes (the menu bar is drawn in the window on Linux) leaves them out."""
    for root in ("scene", "properties", "view", None):
        yield tree(root)


def find(pred, wait=15.0):
    """The first node for which pred holds, read again until it shows up (frames on a software
    renderer are slow) or `wait` seconds pass."""
    end = time.time() + wait
    while True:
        for t in trees():
            for n in walk(t):
                if pred(n):
                    return n
        if time.time() >= end:
            return None
        time.sleep(0.5)


def named(start):
    return find(lambda n: (n.get("name") or "").strip().startswith(start))


def act(node, action="click", value=None):
    if node is None:
        return False
    if action == "click" and "scroll_into_view" in node.get("actions", []):
        call("app_ui_act", {"id": node["id"], "action": "scroll_into_view"})
    args = {"id": node["id"], "action": action}
    if value is not None:
        args["value"] = value
    res, _, _ = call("app_ui_act", args)
    time.sleep(0.2)
    return not res.get("isError")


def until(fn, ok, wait=10.0):
    """fn() again until ok(value) or `wait` seconds pass; the last value."""
    end = time.time() + wait
    v = fn()
    while not ok(v) and time.time() < end:
        time.sleep(0.5)
        v = fn()
    return v


def view_text():
    n = find(lambda n: n.get("role") == "image" and n.get("name") == "Sketch view", wait=5.0)
    return (n or {}).get("description", "")


def status():
    d = call("scene_get", {"scene": "app"})[1]
    for sk in d.get("json", {}).get("sketches", []):
        if sk.get("name") == "Plate":
            return sk.get("solve", {}).get("status")
    return None


def pick_and_constrain(entity, tool):
    check(act(named(entity + " ")), "pick %s in Properties" % entity)
    check(act(named(tool + "  ")), "the %s tool takes it" % tool)


try:
    r = rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                           "clientInfo": {"name": "sketcher-test", "version": "1"}})
    check(r["result"]["serverInfo"]["name"] == "hem", "initialize")
    res, d, _ = call("batch", {"scene": "app", "label": "Plate", "calls": [
        {"op": "sketch.create", "params": {"name": "Plate"}},
        {"op": "sketch.add_rectangle", "params": {"sketch": "Plate", "corner": [0, 0],
                                                  "opposite": [0.031, 0.019]}}]})
    check(not res.get("isError"), "op_call batch: a sketch with a rectangle")
    check(status() == "under", "the rectangle is under-defined")
    time.sleep(0.5)

    # the Scene panel may start collapsed (the preferences are shared with earlier GUI tests)
    show = find(lambda n: n.get("name") == "Show the Scene panel", wait=1.0)
    if show is not None:
        act(show)
        time.sleep(0.5)
    # fold the scene tree's other groups, so the Design group is in view
    for group in ("Materials", "Objects", "Sources", "Measurement", "World"):
        n = find(lambda n: n.get("role") == "tree_item" and
                 (n.get("name") or "").startswith(group + "  ") and "expanded" in n.get("states", []),
                 wait=0.0)
        if n is not None:
            act(n, "collapse")
    # open the Design group and its Sketches when they start folded (a fresh preferences
    # folder folds the groups it has not seen)
    for group in ("Design", "Sketches"):
        n = find(lambda n: (n.get("name") or "").startswith(group + "  "), wait=2.0)
        if n is None:
            continue
        print("  %s row: role %s, states %s, actions %s" % (
            group, n.get("role"), n.get("states"), n.get("actions")), flush=True)
        if "expanded" in n.get("states", []):
            continue
        if not ("expand" in n.get("actions", []) and act(n, "expand")):
            act(n)  # a group without an expand action opens on a click
        time.sleep(0.5)
    # Edit sketch, as a screen reader would
    row = named("Plate ")
    if row is None:  # say what the scene panel holds, to see why
        res, d, _ = call("app_ui_tree", {"root": "scene", "filter": "all", "max_depth": 16})
        print("  scene panel: truncated %s, %s" % (d.get("truncated"), [
            n.get("name") for n in walk(d.get("tree", {})) if n.get("name")][:60]), flush=True)
    check(act(row), "the sketch's row in the Design group")
    check(act(find(lambda n: n.get("role") == "button" and n.get("name") == "Edit sketch")),
          "Edit sketch")
    mode = until(lambda: call("app_control", {"action": "status"})[1].get("view", {}).get("mode"),
                 lambda m: m == "sketch")
    check(mode == "sketch", "the Sketch view is open (%s)" % mode)
    check(named("Sketch") is not None and
          "4 degrees of freedom" in until(view_text, lambda t: "4 degrees" in t),
          "the view says the sketch has 4 degrees of freedom (%s)" % view_text())

    pick_and_constrain("P1", "Fix")
    pick_and_constrain("L1", "Length")
    pick_and_constrain("L2", "Length")
    check(until(status, lambda v: v == "well") == "well" and
          "fully defined" in until(view_text, lambda t: "fully defined" in t),
          "fully defined (%s)" % view_text())

    # a third length, then a wrong value in its field: a conflict, named
    pick_and_constrain("L3", "Length")
    check(until(status, lambda v: v == "over_redundant") == "over_redundant",
          "the same length again is redundant")
    check(act(named("D3 ")), "pick D3 in the constraints list")
    field = find(lambda n: n.get("role") == "text" and n.get("name") == "Value")
    check(act(field, "set_value", "25 mm"), "D3's value set to 25 mm in its field")
    time.sleep(0.3)
    check(until(status, lambda v: v == "over_conflicting") == "over_conflicting",
          "over-defined: conflicting")
    check("conflict" in until(view_text, lambda t: "conflict" in t),
          "the view says so (%s)" % view_text())
    check(named("Plate  ·  Over-defined: D3 conflicts") is not None or
          named("Plate  ·  Over-defined:") is not None,
          "the scene tree names the conflict")

    res, d, _ = call("app_screenshot", {})
    imgs = [b for b in res.get("content", []) if b.get("type") == "image"]
    check(len(imgs) == 1, "screenshot returned")
    if imgs:
        with open(shot, "wb") as f:
            f.write(base64.b64decode(imgs[0]["data"]))

    # undo takes the conflict back
    call("app_control", {"action": "undo"})
    time.sleep(0.3)
    # (the app makes one undo step of what is edited while a text field keeps the focus)
    check(status() in ("over_redundant", "well", "under"),
          "undo: the conflict is gone (%s)" % status())

    # back to the top of the sketch's page, where Finish sketch is (the narrow window scrolls)
    for row in ("K1 ", "Rectangle ", "Delete constraint", "Set variable"):
        # rows round the two Finish sketch buttons: the page's first, the sketch tools' last
        r = named(row)
        if r is not None:
            call("app_ui_act", {"id": r["id"], "action": "scroll_into_view"})
            time.sleep(0.3)
        if find(lambda n: n.get("role") == "button" and
                (n.get("name") or "").startswith("Finish sketch"), wait=2.0):
            break
    check(act(find(lambda n: n.get("role") == "button" and
                   (n.get("name") or "").startswith("Finish sketch"))), "Finish sketch")
    mode = until(lambda: call("app_control", {"action": "status"})[1].get("view", {}).get("mode"),
                 lambda m: m == "3d")
    check(mode == "3d", "back in the 3D view (%s)" % mode)
except Exception as e:  # report and fail
    check(False, "exception: %r" % (e,))
finally:
    p.kill()
    p.wait()

print("%d failure(s)" % len(failures))
if failures:
    print("".join(log[-40:]))
    sys.exit(1)
