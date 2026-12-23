"""Sketching stays smooth while the run goes (DESIGN.md "Sketcher"): with the demo scene
running and a sketch open in the Sketch view, the run keeps to the drag's frame budget (the
state's view.sketch_view.run_slowed), the Simulation panel says so in words, and frames stay
short while the sketch is drawn and dragged; with the sketch closed the run goes back to full
speed.

The frame times are printed (the last and the longest, ms). The check is that no drawn frame
takes more than 250 ms (a software renderer in CI); on a GPU the longest frame is far less.

usage: agent_sketch_smooth.py HEM_EXE SCENE [SIZE] [SCALE]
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


token = "sketch-smooth-test-0123456789abcdef"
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
                           "clientInfo": {"name": "sketch-smooth-test", "version": "1"}})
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

    def status():
        return call("app_control", {"action": "status"})[1]

    def frames(what, steps):
        status()  # starts the count of the longest frame
        worst, last = [], []
        for st in steps:
            st()
            time.sleep(0.25)
            s = status()
            worst.append(s.get("frame_ms_max", -1.0))
            last.append(s.get("frame_ms", -1.0))
        print("  %s: frame ms last %s, longest %s" % (what, ["%.1f" % x for x in last],
                                                    ["%.1f" % x for x in worst]), flush=True)
        check(max(worst) < 250.0, "%s: every frame under 250 ms (%.1f)" % (what, max(worst)))
        return worst

    call("app_control", {"action": "run"})
    time.sleep(1.0)
    s = until(sv, lambda v: v.get("run_slowed"))
    check(s.get("run_slowed") is True, "the run slows while the sketch is open")
    note = find(lambda n: "The run slows down while you draw" in (n.get("name") or ""), wait=5.0)
    check(note is not None, "the Simulation panel says why")
    view(sketch_tool="line")
    pts = [[0.05 + 0.002 * i, 0.03 + 0.001 * (i % 3)] for i in range(8)]
    frames("drawing lines", [lambda p=p: view(sketch_click=p) for p in pts])
    view(sketch_tool="select")
    frames("dragging the circle", [lambda i=i: op("sketch.drag", {
        "sketch": "Bar", "entity": "Hole", "from": [0.024 + 0.001 * i, 0.01],
        "to": [0.025 + 0.001 * i, 0.01]}) for i in range(8)])
    view(sketch="")
    s = until(lambda: status().get("view", {}).get("sketch_view", {}),
              lambda v: not v.get("run_slowed"))
    check(s.get("run_slowed") is False, "closed: the run goes back to full speed")
    call("app_control", {"action": "pause"})
except Exception as e:  # report and fail
    check(False, "exception: %r" % (e,))
finally:
    p.kill()
    p.wait()

print("%d failure(s)" % len(failures))
if failures:
    print("".join(log[-40:]))
    sys.exit(1)
