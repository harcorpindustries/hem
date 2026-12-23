"""The Sketch view's toolbar, guidance and state (DESIGN.md "Sketcher"; the owner's Main,
Conflict and Shortcuts mockups), through the agent link and the UI tree as a screen reader
would use them:

- the left rail (Select, Line, Polyline, Rectangle, Circle, Arc, Ellipse, Spline, Point,
  Construction geometry) and the top bar (the constraints, Dimension, Edit, Undo, Redo, Finish
  sketch) are there, each a named button; a constraint that needs a selection is disabled and
  says what to select; choosing a tool marks it (selected) and the hint line names its step;
- the view's own keys: L, P, R, C, A, D, T choose their tools; ? opens the shortcut sheet;
- exact values while drawing: a click, then 30, Tab, 0 and Enter draws a line 30 mm long
  with a length dimension of 30 mm, and a level angle makes it horizontal;
- the Edit menu lists the editing tools; Offset on a selected circle asks for a distance and
  makes the offset circle (an operator, sketch.offset);
- Dimension on a selected line opens its value for typing; Enter sets it (sketch.set_dimension);
- a clashing dimension shows the conflict card, which names the clashing constraints with a
  Remove button each; Remove takes one away and the clash is gone;
- the state legend and the app state (app_control status: view.sketch_view) give the degrees
  of freedom left, the tool, the hint, the selection and the clashing constraints;
- in a small window at twice the interface size the bar folds the constraints into a
  Constrain menu (and its menu lists them); no button of the bar is outside the view.

The GUI tests share one preferences folder, so the test starts from a known state (its own
sketch, the Select tool).

usage: agent_sketch_toolbar.py HEM_EXE SCENE [SIZE] [SCALE]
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


token = "sketch-toolbar-test-0123456789abcd"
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


narrow = float(scale) > 1.5  # the narrow run doubles the interface in a small window

try:
    r = rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                           "clientInfo": {"name": "sketch-toolbar-test", "version": "1"}})
    check(r["result"]["serverInfo"]["name"] == "hem", "initialize")
    check(op("project.capability.set", {"capability": "modelling", "on": True}) is not None,
          "Modelling on")
    check(op("sketch.create", {"name": "Bar"}) is not None, "a sketch of its own")
    check(op("sketch.add_rectangle", {"sketch": "Bar", "corner": [0, 0],
                                      "opposite": [0.04, 0.02]}) is not None, "a rectangle")
    check(op("sketch.add_entity", {"sketch": "Bar", "name": "Hole", "kind": "circle",
                                   "points": [[0.02, 0.01]], "radius": 0.004}) is not None,
          "a circle")
    # a fixed zoom, 40 px a millimetre: the clicks below land on what they name whatever the
    # window's size (fitted into a small view, the circle's centre point is within reach of a
    # click on its curve or on the bottom side, and points are picked first)
    check(view(mode="sketch", sketch="Bar", sketch_zoom=40000.0, sketch_centre=[0.02, 0.01],
               sketch_tool="select"), "the sketch is open in the Sketch view, Select chosen")
    check(until(lambda: call("app_control", {"action": "status"})[1].get("view", {})
                .get("sketch_zoom"), lambda z: z == 40000.0) == 40000.0, "at 40 px a millimetre")

    # the rail and the bar
    for name in ("Select (Esc)", "Line (L)", "Polyline (P)", "Rectangle (R)", "Circle (C)",
                 "Arc (A)", "Ellipse (E)", "Spline (S)", "Point (.)",
                 "Construction geometry (X)", "Dimension", "Edit", "Finish sketch"):
        check(button(name, wait=5.0) is not None, "the toolbar has %s" % name)
    folded = button("Constrain", wait=2.0) is not None
    if narrow:
        check(folded, "narrow: the constraints are folded into a Constrain menu")
    if folded:
        check(act(button("Constrain")), "Constrain opens its menu")
        check(until(sv, lambda v: v.get("menu") == "constrain").get("menu") == "constrain",
              "the Constrain menu is open")
        for name in ("Coincident", "Horizontal", "Parallel", "Fix", "Dimension"):
            check(find(lambda n: n.get("role") == "menu_item" and n.get("name") == name,
                       wait=3.0) is not None, "the Constrain menu has %s" % name)
        view(sketch_keys=["Escape"])
        check(until(sv, lambda v: v.get("menu") == "none").get("menu") == "none",
              "Esc closes the menu")
    else:
        for name in ("Coincident", "Horizontal", "Vertical", "Parallel", "Perpendicular",
                     "Equal", "Tangent", "Fix", "Undo", "Redo"):
            check(button(name, wait=5.0) is not None, "the bar has %s" % name)
        par = button("Parallel", wait=2.0)
        check(par is not None and "disabled" in par.get("states", []) and
              "Select two lines" in (par.get("description") or ""),
              "Parallel needs a selection: disabled, says what to select (%s)" %
              (par or {}).get("description"))
    # every button of the bar inside the view (no label cut off at this size)
    img = find(lambda n: n.get("role") == "image" and n.get("name") == "Sketch view", wait=5.0)
    vb = (img or {}).get("bounds") or [0, 0, 1e9, 1e9]
    bar = find(lambda n: n.get("role") == "pane" and n.get("name") == "Constrain and edit",
               wait=5.0) or {}
    check(len(list(walk(bar))) > 5, "the bar is a pane named Constrain and edit")
    for n in walk(bar):
        if n.get("role") == "button":
            b = n.get("bounds") or [0, 0, 0, 0]
            check(b[0] >= vb[0] - 1 and b[0] + b[2] <= vb[0] + vb[2] + 1,
                  "%s inside the view (%s in %s)" % (n.get("name"), b, vb))

    # a tool chosen with its button: marked, and the hint names its step
    check(act(button("Rectangle (R)")), "Rectangle chosen with its button")
    s = until(sv, lambda v: v.get("tool") == "Rectangle")
    check(s.get("tool") == "Rectangle", "the tool is Rectangle (%s)" % s.get("tool"))
    rb = button("Rectangle (R)", wait=2.0)
    check(rb is not None and "selected" in rb.get("states", []), "its button is marked")
    check("Rectangle: Click a corner" in s.get("hint", ""), "the hint: %s" % s.get("hint"))

    # the view's own keys
    for key, tool in (("L", "Line"), ("P", "Polyline"), ("R", "Rectangle"), ("C", "Circle"),
                      ("A", "Arc"), ("T", "Trim"), ("D", "Dimension")):
        view(sketch_tool="select", sketch_keys=[key])
        check(until(sv, lambda v: v.get("tool") == tool).get("tool") == tool,
              "%s chooses %s" % (key, tool))
    view(sketch_keys=["?"])
    check(until(sv, lambda v: v.get("shortcuts_open")).get("shortcuts_open") is True,
          "? opens the shortcut sheet")
    check(find(lambda n: n.get("name") == "Sketch shortcuts", wait=5.0) is not None,
          "the sheet is named for screen readers")
    view(sketch_keys=["Escape"])
    check(until(sv, lambda v: not v.get("shortcuts_open")).get("shortcuts_open") is False,
          "Esc closes it")

    # exact values while drawing: a line 30 mm long, level
    view(sketch_tool="line")
    n_before = len(items("entities"))
    view(sketch_click=[0.06, 0.03])
    s = until(sv, lambda v: v.get("clicks") == 1)
    check(s.get("clicks") == 1 and "Click the end point" in s.get("hint", ""),
          "the line's first click; the hint asks for the end (%s)" % s.get("hint"))
    view(sketch_type="30")
    s = until(sv, lambda v: v.get("entry", {}).get("kind") == "draw")
    check(s.get("entry", {}).get("text", [""])[0] == "30", "30 typed into Length (%s)" %
          s.get("entry"))
    view(sketch_keys=["Tab"])
    view(sketch_type="0")
    view(sketch_keys=["Enter"])
    s = until(sv, lambda v: v.get("clicks") == 0)
    ents = items("entities")
    lines = [e for e in ents if e.get("kind") == "line"]
    check(len(ents) == n_before + 3, "a line and its end point were added (%d)" %
          (len(ents) - n_before))
    cons = items("constraints")
    new_len = [c for c in cons if c.get("kind") == "length" and c.get("value") == "30 mm"]
    check(len(new_len) == 1, "a length dimension of 30 mm (%s)" %
          [c.get("value") for c in cons])
    check(any(c.get("kind") == "horizontal" and c.get("of") == new_len[0].get("of")
              for c in cons) if new_len else False, "a level angle made it horizontal")
    if new_len:
        line = [e for e in ents if e.get("id") == new_len[0]["of"][0]][0]
        pts = {e["id"]: e for e in ents}
        a, b = pts[line["points"][0]]["at"], pts[line["points"][1]]["at"]
        check(abs(((b[0] - a[0]) ** 2 + (b[1] - a[1]) ** 2) ** 0.5 - 0.03) < 1e-9,
              "the line is 30 mm long")

    # Dimension on a selected line: its value opens; Enter sets it
    view(sketch_tool="select")
    view(sketch_click=[0.02, 0.0])  # the bottom side
    s = until(sv, lambda v: len(v.get("selection", [])) == 1)
    ids = {e.get("name"): e.get("id") for e in items("entities")}
    check(s.get("selection") == [ids.get("L1")], "the bottom side selected (%s)" %
          s.get("selection"))
    view(sketch_keys=["D"])
    s = until(sv, lambda v: v.get("entry", {}).get("kind") == "dimension")
    check(s.get("entry", {}).get("kind") == "dimension",
          "D on a line opens its new dimension's value (%s; tool %s, selection %s, message %s)" %
          (s.get("entry"), s.get("tool"), s.get("selection"), s.get("message")))
    view(sketch_keys=["Backspace"] * 12)
    view(sketch_type="45")
    view(sketch_keys=["Enter"])
    s = until(sv, lambda v: v.get("entry", {}).get("kind") == "none")
    check(any(c.get("kind") == "length" and c.get("value") == "45 mm"
              for c in items("constraints")), "the dimension is 45 mm")

    # the Edit menu: Offset on the selected circle asks for a distance
    view(sketch_click=[0.024, 0.01])
    s = until(sv, lambda v: len(v.get("selection", [])) == 1)
    check(s.get("selection") == [ids.get("Hole")], "the circle selected (%s)" %
          s.get("selection"))
    eb = button("Edit")
    check(act(eb), "Edit opens its menu")
    check(until(sv, lambda v: v.get("menu") == "edit").get("menu") == "edit", "the menu is open")
    for name in ("Trim", "Extend", "Split", "Offset", "Mirror", "Fillet", "Chamfer", "Pattern"):
        check(find(lambda n: n.get("role") == "menu_item" and n.get("name") == name, wait=3.0)
              is not None, "the Edit menu has %s" % name)
    off = find(lambda n: n.get("role") == "menu_item" and n.get("name") == "Offset", wait=3.0)
    check(off is not None and "disabled" not in off.get("states", []),
          "Offset takes the circle")
    act(off)
    s = until(sv, lambda v: v.get("entry", {}).get("kind") == "value")
    check(s.get("entry", {}).get("target") == "sketch.offset", "Offset asks for a distance")
    view(sketch_type="2")
    view(sketch_keys=["Enter"])
    s = until(sv, lambda v: v.get("entry", {}).get("kind") == "none")
    circles = [e for e in items("entities") if e.get("kind") == "circle"]
    check(len(circles) == 2 and any(e.get("origin", {}).get("op") == "offset" for e in circles),
          "an offset circle, with its origin (%d circles)" % len(circles))

    # a clash: the conflict card names the clashing constraints, Remove takes one away
    check(op("sketch.constrain", {"sketch": "Bar", "kind": "length", "of": ["L3"],
                                   "value": "32 mm"}) is not None, "a clashing length")
    s = until(sv, lambda v: len(v.get("conflicting", [])) > 0)
    check(s.get("status") == "over_conflicting" and len(s.get("conflicting", [])) >= 2,
          "the state names the clash (%s)" % s.get("conflicting"))
    card = find(lambda n: n.get("name") == "Constraints clash", wait=5.0)
    check(card is not None, "the conflict card is there")
    rm = find(lambda n: n.get("role") == "button" and
              (n.get("name") or "").startswith("Remove Length 32 mm"), wait=5.0)
    check(rm is not None, "it offers Remove on the new length")
    act(rm)
    s = until(sv, lambda v: len(v.get("conflicting", [])) == 0)
    check(len(s.get("conflicting", [])) == 0, "Remove took the clash away")
    legend = find(lambda n: (n.get("name") or "").startswith("Sketch state:"), wait=5.0)
    check(legend is not None and ("left to define" in legend.get("name", "") or
                                  "Fully defined" in legend.get("name", "")),
          "the legend gives the state (%s)" % (legend or {}).get("name"))
    check(isinstance(s.get("dof"), int), "the state gives the degrees of freedom (%s)" %
          s.get("dof"))
except Exception as e:  # report and fail
    check(False, "exception: %r" % (e,))
finally:
    p.kill()
    p.wait()

print("%d failure(s)" % len(failures))
if failures:
    print("".join(log[-40:]))
    sys.exit(1)
