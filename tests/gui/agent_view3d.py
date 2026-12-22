"""The 3D view's navigation over MCP and through the UI tree (UI and MCP parity; DESIGN.md,
"3D view navigation"):

- app_control view look_from each of +x .. -z: the state's view.camera says that side and the
  view's name (Right .. Bottom); projection orthographic and back; grid off (no spacing) and
  on (a 1-2-5 spacing); frame all; frame selected refused with nothing selected, then done
  for an object selected from the Scene tree;
- the gizmo's six circles and the column's buttons are in the UI tree with their names;
  clicking "Look from plus Z (top)" twice looks from the top, then (the flip) the bottom;
  the Orthographic button switches the projection, X-ray and Slice report pressed states.

usage: agent_view3d.py HEM_EXE
Standard library only. Needs a display (CI: xvfb).
"""
import json
import math
import os
import re
import subprocess
import sys
import threading
import time
import urllib.request

exe = sys.argv[1]
failures = []
token = "view3d-test-token-0123456789abcdef"


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        failures.append(what)


env = dict(os.environ, HEM_AGENT_TOKEN=token)
p = subprocess.Popen([exe, "--agent-port", "0", "--smoke-test", "1000000", "--size", "1600x900",
                      "--view", "3d", "--reduce-motion"],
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
    with urllib.request.urlopen(req, timeout=120) as resp:
        return json.loads(resp.read().decode())


def call(name, args):
    res = rpc("tools/call", {"name": name, "arguments": args})["result"]
    text = res["content"][0]["text"] if res.get("content") else ""
    return res, res.get("structuredContent", {}), text


def camera():
    """The camera once any eased move is over."""
    cam = {}
    for _ in range(60):
        cam = call("app_control", {"action": "status"})[1].get("view", {}).get("camera", {})
        if cam and not cam.get("moving"):
            break
        time.sleep(0.05)
    return cam


def view(**kw):
    args = {"action": "view"}
    args.update(kw)
    return call("app_control", args)


def walk(node):
    yield node
    for k in node.get("children", []):
        yield from walk(k)


def tree():
    res, d, _ = call("app_ui_tree", {"filter": "all", "max_depth": 16, "max_nodes": 2048})
    return d.get("tree", {})


def find(t, pred):
    return next((n for n in walk(t) if pred(n)), None)


def button(t, name):
    return find(t, lambda n: n.get("role") == "button" and n.get("name") == name)


try:
    rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                       "clientInfo": {"name": "view3d-test", "version": "1"}})
    names = {"+x": "Right", "-x": "Left", "+y": "Back", "-y": "Front", "+z": "Top",
             "-z": "Bottom"}
    for side, name in names.items():
        res, _, text = view(look_from=side)
        cam = camera()
        check(not res.get("isError") and cam.get("look_from") == side and
              cam.get("view_name") == name, "look_from %s: the %s view (%s)" % (side, name, cam))
    res, _, _ = view(look_from="+w")
    check(res.get("isError") is True, "a side that is not one is refused")
    view(projection="orthographic")
    check(camera().get("projection") == "orthographic", "projection orthographic")
    view(projection="perspective")
    check(camera().get("projection") == "perspective", "projection perspective")
    view(grid=False)
    cam = camera()
    check(cam.get("grid") is False and cam.get("grid_spacing") == 0, "grid off")
    view(grid=True)
    time.sleep(0.3)
    sp = camera().get("grid_spacing", 0)
    mant = sp / 10 ** math.floor(math.log10(sp)) if sp > 0 else 0
    check(sp > 0 and any(abs(mant - m) < 1e-6 for m in (1, 2, 5)),
          "grid on: a 1-2-5 spacing (%g m)" % sp)
    view(look_from="+z")
    d0 = camera().get("distance")
    view(frame="all")
    cam = camera()
    check(cam.get("look_from") == "+z" and cam.get("distance") == d0,
          "frame all keeps the direction (and, framed already, the distance)")
    res, _, text = view(frame="selected")
    check(res.get("isError") is True, "frame selected with nothing selected is refused")

    t = tree()
    for words in ("plus X (right)", "minus X (left)", "plus Y (back)", "minus Y (front)",
                  "plus Z (top)", "minus Z (bottom)"):
        check(button(t, "Look from " + words) is not None, "gizmo: 'Look from %s'" % words)
    for name in ("Orthographic (now perspective)", "Frame all", "Frame selected", "X-ray",
                 "Slice"):
        check(button(t, name) is not None, "column: '%s'" % name)
    check(find(t, lambda n: n.get("role") == "button" and
               n.get("name", "").startswith("Volume (now")) is not None, "column: Volume")
    sl = button(t, "Slice")
    check(sl is not None and "checked" in sl.get("states", []) or
          (sl or {}).get("toggled") is True or "pressed" in (sl or {}).get("states", []),
          "Slice reports it is on")

    view(look_from="-x")
    camera()
    top = button(tree(), "Look from plus Z (top)")
    call("app_ui_act", {"id": top["id"], "action": "click"})
    check(camera().get("look_from") == "+z", "the +Z circle: the top view")
    top = button(tree(), "Look from plus Z (top)")
    call("app_ui_act", {"id": top["id"], "action": "click"})
    check(camera().get("look_from") == "-z", "+Z again, already there: the bottom view")
    ob = button(tree(), "Orthographic (now perspective)")
    call("app_ui_act", {"id": ob["id"], "action": "click"})
    check(camera().get("projection") == "orthographic", "the column's Orthographic button")
    time.sleep(0.2)
    check(button(tree(), "Perspective (now orthographic)") is not None,
          "its name follows the projection")

    # an object selected from the Scene tree: frame selected moves the target to it (the
    # Materials group folded first, so the objects are in the panel's view: a row out of view
    # has no node)
    mats = find(tree(), lambda n: n.get("role") == "tree_item" and
                n.get("name", "").startswith("Materials"))
    if mats is not None and "expanded" in mats.get("states", ["expanded"]):
        call("app_ui_act", {"id": mats["id"], "action": "click"})
    row = find(tree(), lambda n: n.get("role") == "tree_item" and
               re.search(r"Sphere|Box|Cylinder|Mesh", n.get("name", "")) is not None)
    check(row is not None, "an object's row in the Scene tree")
    if row is not None:
        call("app_ui_act", {"id": row["id"], "action": "click"})
        time.sleep(0.2)
        before = camera().get("target")
        res, _, text = view(frame="selected")
        after = camera().get("target")
        check(not res.get("isError") and after != before,
              "frame selected moves the camera to the selection (%s -> %s)" % (before, after))
except Exception as e:  # report and fail
    check(False, "exception: %r" % (e,))
finally:
    p.kill()
    p.wait()

print("%d failure(s)" % len(failures))
if failures:
    print("".join(log[-40:]))
sys.exit(1 if failures else 0)
