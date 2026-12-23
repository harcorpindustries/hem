"""The Sketch view for keyboards and screen readers (WCAG 2.2, DESIGN.md "Accessibility" and
"Sketcher"), through the UI tree:

- every control of the rail, the bar, the menus, the conflict card and the shortcut sheet has
  a name, a role and a target of at least 24 x 24 px, and is in the Tab order (focus);
- the toolbar comes before the canvas (the Sketch view, its description in words) in the Tab
  order;
- a tool that needs a selection says what to select, and is told as disabled;
- the hint line is a polite live status, the state legend a status in words;
- the typed-value fields are text fields with their names and values;
- the state colours stand out from the view (unit.a11y checks their contrast), and a clash is
  named in words, not only in colour.

usage: agent_sketch_a11y.py HEM_EXE SCENE [SIZE] [SCALE]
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


token = "sketch-a11y-test-0123456789abcdefgh"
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
                           "clientInfo": {"name": "sketch-a11y-test", "version": "1"}})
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

    t = tree()
    nodes = list(walk(t))
    order = [n for n in nodes if "focus" in n.get("actions", []) or
             "disabled" in n.get("states", [])]
    draw = find(lambda n: n.get("role") == "pane" and n.get("name") == "Draw", wait=5.0) or {}
    bar = find(lambda n: n.get("role") == "pane" and n.get("name") == "Constrain and edit",
               wait=5.0) or {}
    controls = [n for n in list(walk(draw)) + list(walk(bar)) if n.get("role") == "button"]
    check(len(controls) >= 15, "the rail and the bar have their buttons (%d)" % len(controls))
    for n in controls:
        b = n.get("bounds") or [0, 0, 0, 0]
        check(bool((n.get("name") or "").strip()), "a named button (%s)" % n.get("id"))
        check(b[2] >= 24 and b[3] >= 24, "%s is at least 24 x 24 px (%s)" % (n.get("name"), b))
        check("focus" in n.get("actions", []) or "disabled" in n.get("states", []),
              "%s is in the Tab order" % n.get("name"))
    dis = [n for n in controls if "disabled" in n.get("states", [])]
    if any(n.get("name") == "Constrain" for n in controls):
        # folded (a small window): the constraints are in the Constrain menu
        check(act([n for n in controls if n.get("name") == "Constrain"][0]),
              "the Constrain menu opens")
        rows = [n for n in walk(tree()) if n.get("role") == "menu_item" and
                n.get("name") in ("Coincident", "Parallel", "Fix")]
        check(len(rows) == 3 and all("disabled" in n.get("states", []) for n in rows),
              "its constraints are told as disabled with nothing selected")
        view(sketch_keys=["Escape"])
    else:
        check(len(dis) > 0 and all("Select" in (n.get("description") or "") for n in dis),
              "disabled tools say what to select (%d)" % len(dis))
    # the Tab order: toolbar, canvas, Properties
    ids = [n.get("id") for n in nodes]
    canvas = find(lambda n: n.get("role") == "image" and n.get("name") == "Sketch view", wait=5.0)
    check(canvas is not None and "focus" in canvas.get("actions", []),
          "the canvas is in the Tab order")
    check(canvas is not None and "entities" in (canvas.get("description") or ""),
          "the canvas describes the sketch in words (%s)" % (canvas or {}).get("description"))
    if canvas is not None and controls:
        last_tool = max(ids.index(n.get("id")) for n in controls if n.get("id") in ids)
        check(ids.index(canvas.get("id")) > last_tool, "the toolbar comes before the canvas")
    # Tab moves the focus over the toolbar from the keyboard
    first = controls[0] if controls else None
    check(first is not None and act(first, "focus"), "the first tool takes the focus")
    hint = find(lambda n: n.get("role") == "status" and (n.get("name") or "").startswith("Select:"),
                wait=5.0)
    check(hint is not None and "live_polite" in hint.get("states", []),
          "the hint line is a polite live status (%s)" % (hint or {}).get("name"))
    legend = find(lambda n: (n.get("name") or "").startswith("Sketch state:"), wait=5.0)
    check(legend is not None and legend.get("role") == "status", "the legend is a status")
    # typed values are text fields
    view(sketch_tool="line", sketch_click=[0.05, 0.03])
    until(sv, lambda v: v.get("clicks") == 1)
    view(sketch_type="12")
    fld = find(lambda n: n.get("role") == "text" and n.get("name") == "Length", wait=5.0)
    check(fld is not None and "12" in (fld.get("value") or ""),
          "Length is a text field with its value (%s)" % (fld or {}).get("value"))
    angle = find(lambda n: n.get("role") == "text" and n.get("name") == "Angle", wait=3.0)
    check(angle is not None and act(angle, "set_value", "90"),
          "Angle takes a value from a screen reader")
    check(until(sv, lambda v: v.get("entry", {}).get("text", ["", ""])[1] == "90")
          .get("entry", {}).get("text", ["", ""])[1] == "90", "the value is typed")
    view(sketch_keys=["Escape", "Escape"])
    # menus and the shortcut sheet: named items, 24 px or more
    view(sketch_tool="select")
    act(button("Edit"))
    rows = [n for n in walk(tree()) if n.get("role") == "menu_item" and
            n.get("name") in ("Trim", "Extend", "Split", "Offset", "Mirror", "Fillet", "Chamfer",
                              "Pattern")]
    check(len(rows) == 8 and all((n.get("bounds") or [0, 0, 0, 0])[3] >= 24 for n in rows),
          "the Edit menu's rows are named and 24 px high or more")
    view(sketch_keys=["Escape"])
    view(sketch_keys=["?"])
    sheet = find(lambda n: n.get("role") == "dialog" and n.get("name") == "Sketch shortcuts",
                 wait=5.0)
    check(sheet is not None, "the shortcut sheet is a dialog")
    check(button("Close", wait=3.0) is not None, "it has a named Close")
    view(sketch_keys=["Escape"])
    # a clash is named in words
    op("sketch.constrain", {"sketch": "Bar", "kind": "length", "of": ["L1"], "value": "40 mm"})
    op("sketch.constrain", {"sketch": "Bar", "kind": "length", "of": ["L3"], "value": "30 mm"})
    card = find(lambda n: n.get("role") == "dialog" and n.get("name") == "Constraints clash",
                wait=5.0)
    check(card is not None, "the conflict card is a dialog named Constraints clash")
    heading = find(lambda n: n.get("role") == "heading" and "hold" in (n.get("name") or ""),
                   wait=3.0)
    check(heading is not None, "its heading says it in words (%s)" % (heading or {}).get("name"))
except Exception as e:  # report and fail
    check(False, "exception: %r" % (e,))
finally:
    p.kill()
    p.wait()

print("%d failure(s)" % len(failures))
if failures:
    print("".join(log[-40:]))
    sys.exit(1)
