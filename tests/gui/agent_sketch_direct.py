"""Direct manipulation and discoverability in the Sketch view (DESIGN.md "Sketcher"), through
the agent link and the UI tree:

- a box from left to right selects what lies inside it, from right to left what it crosses;
  with add the selection grows; Delete removes it;
- dragging a curve (sketch.drag with an entity) moves it within its freedom: the free circle
  follows, its radius kept;
- the right-click menu holds what fits the selection (the constraints that take it,
  Dimension, Make construction, Trim, Delete) and its rows act;
- with nothing under the pointer it holds Zoom to fit, the grid, Undo, Redo and Shortcuts;
  the grid toggle (G, the rail's Grid, app_control sketch_grid) shows and hides the grid;
- the first-use tip shows once and Got it keeps it away (in the preferences);
- the Tools tab lists the same groups, Draw, Constrain (what fits the selection first) and
  Edit.

usage: agent_sketch_direct.py HEM_EXE SCENE [SIZE] [SCALE]
Standard library only. Needs a display (CI: xvfb).
"""
import json
import os
import re
import subprocess
import sys
import threading
import time
import urllib.request

exe, scene_path = sys.argv[1], sys.argv[2]
size = sys.argv[3] if len(sys.argv) > 3 else "1600x900"
scale = sys.argv[4] if len(sys.argv) > 4 else "1"
failures = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        failures.append(what)


token = "sketch-direct-test-0123456789abcdef"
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


def tree():
    res, d, _ = call("app_ui_tree", {"filter": "all", "max_depth": 16, "max_nodes": 2048,
                                     "include_text": True})
    return d.get("tree", {}) if not res.get("isError") else {}


def find(pred, wait=10.0):
    end = time.time() + wait
    while True:
        for n in walk(tree()):
            if pred(n):
                return n
        if time.time() >= end:
            return None
        time.sleep(0.4)


def button(name, wait=10.0):
    return find(lambda n: n.get("role") == "button" and n.get("name") == name, wait=wait)


def menu_item(name, wait=10.0):
    return find(lambda n: n.get("role") == "menu_item" and n.get("name") == name and
                n.get("parent_name", "") != "menu bar", wait=wait)


def act(node, action="click", value=None):
    if node is None:
        return False
    args = {"id": node["id"], "action": action}
    if value is not None:
        args["value"] = value
    res, _, _ = call("app_ui_act", args)
    time.sleep(0.3)
    return not res.get("isError")


def until(fn, ok, wait=10.0):
    end = time.time() + wait
    v = fn()
    while not ok(v) and time.time() < end:
        time.sleep(0.4)
        v = fn()
    return v


def op(name, params):
    res, d, _ = call("op_call", {"scene": "app", "op": name, "params": params})
    return d if not res.get("isError") else None


def sv():
    return call("app_control", {"action": "status"})[1].get("view", {}).get("sketch_view", {})


def view(**kw):
    res, _, text = call("app_control", dict({"action": "view"}, **kw))
    return not res.get("isError")


def sketch():
    d = call("sketch_get", {"scene": "app", "sketch": "Bar"})[1]
    return d.get("sketch", d)


def items(kind):
    return sketch().get(kind, [])


try:
    r = rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                           "clientInfo": {"name": "sketch-direct-test", "version": "1"}})
    check(r["result"]["serverInfo"]["name"] == "hem", "initialize")
    check(op("project.capability.set", {"capability": "modelling", "on": True}) is not None,
          "Modelling on")
    check(op("sketch.create", {"name": "Bar"}) is not None, "a sketch of its own")
    check(op("sketch.add_rectangle", {"sketch": "Bar", "corner": [0, 0],
                                      "opposite": [0.04, 0.02]}) is not None, "a rectangle")
    check(op("sketch.add_entity", {"sketch": "Bar", "name": "Hole", "kind": "circle",
                                   "points": [[0.02, 0.01]], "radius": 0.004}) is not None,
          "a circle")
    # a known state: the tip dismissed unless the test is about it, Select, the grid shown
    # a fixed zoom, 40 px a millimetre: clicks land on what they name whatever the window's
    # size (fitted into a small view, a point nearby would be picked first)
    check(view(mode="sketch", sketch="Bar", sketch_zoom=40000.0, sketch_centre=[0.02, 0.01],
               sketch_tool="select",
               sketch_tip=False, sketch_grid=True), "the sketch is open, Select chosen")
    time.sleep(1.0)

    def ents():
        return {e.get("name"): e for e in items("entities")}

    # box selection: left to right takes what is inside (the circle and its centre)
    view(sketch_box=[0.012, 0.002, 0.028, 0.018])
    s = until(sv, lambda v: len(v.get("selection", [])) > 0)
    names = {e.get("id"): e.get("name") for e in items("entities")}
    got = sorted(names.get(i, "?") for i in s.get("selection", []))
    check("C1" in got or "Hole" in got, "left to right: the circle inside is selected (%s)" % got)
    check(not any(n.startswith("L") for n in got), "no side of the rectangle (%s)" % got)
    # right to left over the bottom side takes what it crosses
    view(sketch_box=[0.022, 0.003, 0.018, -0.003])
    s = until(sv, lambda v: any(names.get(i, "").startswith("L")
                                for i in v.get("selection", [])))
    got = sorted(names.get(i, "?") for i in s.get("selection", []))
    check("L1" in got and "Hole" not in got, "right to left: the crossed side (%s)" % got)
    view(sketch_box=[0.012, 0.002, 0.028, 0.018], sketch_add=True)
    s = until(sv, lambda v: len(v.get("selection", [])) >= 3)
    got = sorted(names.get(i, "?") for i in s.get("selection", []))
    check("L1" in got and "Hole" in got, "add keeps the selection and grows it (%s)" % got)
    view(sketch_keys=["Escape"])

    # dragging a curve moves it within its freedom: the free circle follows, same size
    hole = ents()["Hole"]
    c0 = {e["id"]: e for e in items("entities")}[hole["points"][0]]["at"]
    check(op("sketch.drag", {"sketch": "Bar", "entity": "Hole", "from": [0.024, 0.01],
                             "to": [0.029, 0.012]}) is not None, "sketch.drag takes a curve")
    hole2 = ents()["Hole"]
    c1 = {e["id"]: e for e in items("entities")}[hole2["points"][0]]["at"]
    check(abs(c1[0] - c0[0] - 0.005) < 1e-6 and abs(c1[1] - c0[1] - 0.002) < 1e-6,
          "the circle moved by the drag (%s to %s)" % (c0, c1))
    check(abs(hole2["radius"] - 0.004) < 1e-12, "its radius kept")
    # a fixed corner holds against a drag of the line through it
    op("sketch.constrain", {"sketch": "Bar", "kind": "fix", "of": ["P1"]})
    op("sketch.drag", {"sketch": "Bar", "entity": "L4", "from": [0.0, 0.01], "to": [-0.01, 0.01]})
    p1 = ents()["P1"]["at"]
    check(abs(p1[0]) < 1e-9 and abs(p1[1]) < 1e-9, "the fixed corner stays (%s)" % p1)

    # the right-click menu on a line: what fits it
    view(sketch_context=[0.02, 0.0])
    s = until(sv, lambda v: v.get("menu") == "context")
    check(s.get("menu") == "context", "a right click opens the menu")
    check(len(s.get("selection", [])) == 1, "the line under the pointer is selected")
    for name in ("Horizontal", "Dimension", "Make construction", "Trim", "Delete"):
        check(find(lambda n: n.get("role") == "menu_item" and n.get("name") == name,
                   wait=3.0) is not None, "the menu has %s" % name)
    mc = find(lambda n: n.get("role") == "menu_item" and n.get("name") == "Make construction",
              wait=3.0)
    act(mc)
    check(until(lambda: ents()["L1"].get("construction"), lambda v: v is True) is True,
          "Make construction made L1 construction geometry")
    check(until(sv, lambda v: v.get("menu") == "none").get("menu") == "none", "the menu closed")
    # on nothing: the view's own rows; Hide grid
    view(sketch_context=[0.2, 0.2])
    s = until(sv, lambda v: v.get("menu") == "context")
    check(len(s.get("selection", [])) == 0, "on nothing: nothing selected")
    for name in ("Zoom to fit", "Hide grid", "Undo", "Redo", "Shortcuts"):
        check(find(lambda n: n.get("role") == "menu_item" and n.get("name") == name,
                   wait=3.0) is not None, "the menu has %s" % name)
    act(find(lambda n: n.get("role") == "menu_item" and n.get("name") == "Hide grid", wait=3.0))
    check(until(sv, lambda v: v.get("grid") is False).get("grid") is False, "the grid is hidden")
    view(sketch_keys=["G"])
    check(until(sv, lambda v: v.get("grid") is True).get("grid") is True, "G shows it again")
    g = button("Grid (G)", wait=5.0)
    check(g is not None and "checked" in g.get("states", []), "the rail's Grid is on")
    act(g)
    check(until(sv, lambda v: v.get("grid") is False).get("grid") is False,
          "the rail's Grid hides it")
    view(sketch_grid=True)

    # Delete removes the selection
    view(sketch_click=[0.02, 0.0])
    until(sv, lambda v: len(v.get("selection", [])) == 1)
    n0 = len(items("entities"))
    view(sketch_keys=["Delete"])
    check(until(lambda: len(items("entities")), lambda v: v < n0) < n0, "Delete removed it")

    # the first-use tip: shown once, Got it keeps it away
    view(sketch_tip=True)
    check(until(sv, lambda v: v.get("tip_shown")).get("tip_shown") is True, "the tip shows")
    got = button("Got it", wait=5.0)
    check(got is not None, "the tip has Got it")
    act(got)
    check(until(sv, lambda v: not v.get("tip_shown")).get("tip_shown") is False,
          "Got it closes it")
    view(sketch="")
    view(mode="sketch", sketch="Bar")
    time.sleep(1.0)
    check(sv().get("tip_shown") is False, "it does not come back")

    # the Tools tab: Draw, Constrain (what fits first), Edit
    show = find(lambda n: n.get("name") == "Show the Scene panel", wait=1.0)
    if show is not None:  # a small window starts with the side panel folded
        act(show)
    call("app_control", {"action": "layout", "side_tab": "tools"})
    view(sketch_tool="select", sketch_click=[0.0, 0.01])  # the left side, L4
    until(sv, lambda v: len(v.get("selection", [])) == 1)
    for cap in ("Draw", "Constrain", "Edit"):
        check(find(lambda n: (n.get("name") or "") == cap and n.get("role") in
                   ("label", "heading"), wait=5.0) is not None, "the Tools tab has %s" % cap)
    vert = find(lambda n: (n.get("name") or "").startswith("Vertical  ") and
                n.get("role") not in ("button", "menu_item"), wait=5.0)
    check(vert is not None, "with a line selected the Tools tab offers Vertical")
    call("app_control", {"action": "layout", "side_tab": "project"})
except Exception as e:  # report and fail
    check(False, "exception: %r" % (e,))
finally:
    p.kill()
    p.wait()

print("%d failure(s)" % len(failures))
if failures:
    print("".join(log[-40:]))
    sys.exit(1)
