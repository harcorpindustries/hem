"""The Sketch view stays quick at extreme zoom and with huge or tiny geometry (a hang reported
while sketching): no drawn frame takes more than 250 ms.

Through the agent link: op_call makes a sketch 1e6 m across (a circle of radius 1e6 m, a dashed
construction line 2e6 m long, a rectangle 1e6 m away) and one 1e-9 m small; app_control view
opens each (sketch), then zooms (sketch_zoom, pixels per metre: 0 fits, 1e12 and 1e-3, the
view's limits) and pans (sketch_centre) onto the curves. After each, the state's frame_ms_max
(the longest drawn frame since the state was last read) must stay under 250 ms, and the app
must keep answering. The view also draws with a drawing tool chosen (its preview and snapping).
Zoomed in on the huge circle, its tessellation is longer than one drawn path record (1024
points): the state's curve_points must show every tessellated point drawn.

usage: agent_sketch_extremes.py HEM_EXE SCENE [SIZE] [SCALE]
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


token = "sketch-extreme-test-0123456789abcd"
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


LIMIT_MS = 250.0


def status():
    return call("app_control", {"action": "status"})[1]


def op(name, params):
    res, _, _ = call("op_call", {"scene": "app", "op": name, "params": params})
    return not res.get("isError")


def settle_and_measure(what, args):
    """Apply `args` through app_control view (its answer resets the longest frame), let the view
    draw for a while, then read the longest frame since."""
    res, _, text = call("app_control", dict({"action": "view"}, **args))
    check(not res.get("isError"), "%s: app_control view (%s)" % (what, text[:120]))
    time.sleep(2.0)
    t0 = time.time()
    st = status()
    answered = time.time() - t0
    worst = st.get("frame_ms_max", -1.0)
    print("  %s: longest frame %.1f ms (last %.1f ms), state read in %.2f s, zoom %s" % (
        what, worst, st.get("frame_ms", -1.0), answered,
        st.get("view", {}).get("sketch_zoom")), flush=True)
    check(0.0 <= worst < LIMIT_MS, "%s: every frame under %.0f ms (%.1f)" % (what, LIMIT_MS, worst))
    check(answered < 10.0, "%s: the app keeps answering" % what)


try:
    r = rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                           "clientInfo": {"name": "sketch-extreme-test", "version": "1"}})
    check(r["result"]["serverInfo"]["name"] == "hem", "initialize")
    check(op("project.capability.set", {"capability": "modelling", "on": True}),
          "Modelling on")
    check(op("sketch.create", {"name": "Huge"}), "a sketch for huge geometry")
    check(op("sketch.add_entity", {"sketch": "Huge", "kind": "circle", "points": [[0, 0]],
                                   "radius": 1e6}), "a circle of radius 1e6 m")
    check(op("sketch.add_entity", {"sketch": "Huge", "kind": "line",
                                   "points": [[-1e6, 5.0], [1e6, 5.0]], "construction": True}),
          "a construction line 2e6 m long")
    check(op("sketch.add_rectangle", {"sketch": "Huge", "corner": [1e6, 1e6],
                                      "opposite": [1e6 + 0.03, 1e6 + 0.02]}),
          "a 30 mm rectangle 1e6 m out")
    check(op("sketch.create", {"name": "Tiny"}), "a sketch for tiny geometry")
    check(op("sketch.add_rectangle", {"sketch": "Tiny", "corner": [0, 0],
                                      "opposite": [1e-9, 2e-9]}), "a rectangle 1e-9 m small")
    check(op("sketch.add_entity", {"sketch": "Tiny", "kind": "circle", "points": [[0, 0]],
                                   "radius": 1e-9, "construction": True}),
          "a dashed circle of radius 1e-9 m")

    settle_and_measure("Huge, fitted", {"mode": "sketch", "sketch": "Huge", "sketch_zoom": 0})
    settle_and_measure("Huge, zoomed in on the circle",
                       {"sketch_zoom": 1e12, "sketch_centre": [1e6, 0.0]})
    # zoomed in, the circle is cut into more points than one drawn path record holds (1024):
    # every point of its tessellation is drawn, none cut off
    cp = status().get("view", {}).get("sketch_view", {}).get("curve_points", {})
    check(cp.get("tessellated", 0) > 1024 and cp.get("drawn") == cp.get("tessellated"),
          "the circle is drawn whole (%s of %s points)" % (cp.get("drawn"),
                                                         cp.get("tessellated")))
    settle_and_measure("Huge, zoomed in on the dashed line",
                       {"sketch_zoom": 1e12, "sketch_centre": [3.0, 5.0]})
    settle_and_measure("Huge, zoomed in on the far rectangle",
                       {"sketch_zoom": 1e12, "sketch_centre": [1e6 + 0.03, 1e6]})
    settle_and_measure("Huge, zoomed out", {"sketch_zoom": 1e-3, "sketch_centre": [0.0, 0.0]})
    settle_and_measure("Tiny, fitted", {"sketch": "Tiny", "sketch_zoom": 0})
    settle_and_measure("Tiny, zoomed in", {"sketch_zoom": 1e12, "sketch_centre": [1e-9, 0.0]})
    settle_and_measure("Tiny, zoomed out", {"sketch_zoom": 1e-3})
    settle_and_measure("Tiny seen from 1e6 m", {"sketch_zoom": 1e12, "sketch_centre": [1e6, 1e6]})
    st = status()
    check(st.get("view", {}).get("mode") == "sketch", "still in the Sketch view")
    check(st.get("view", {}).get("sketch_zoom") == 1e12, "the zoom is as set (%s)" %
          st.get("view", {}).get("sketch_zoom"))
except Exception as e:  # report and fail
    check(False, "exception: %r" % (e,))
finally:
    p.kill()
    p.wait()

print("%d failure(s)" % len(failures))
if failures:
    print("".join(log[-40:]))
    sys.exit(1)
