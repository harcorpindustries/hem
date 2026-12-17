"""The Structures view over the agent link: UI and MCP parity.

- app_control view mode structures opens the view; its state (view.structures) has the
  settings, the module, its analysis, report, frequencies and the mode shown;
- struct_quantity, struct_axis, struct_position, struct_deformed, struct_magnification and
  struct_range set the view, and the state shows what is drawn;
- struct_mode picks the mode a modal analysis shows: the scene's mode_shown changes (scene_get)
  and app_control undo / redo take it back and forth; a mode that was not found is refused;
- the view's controls are in the UI tree with their names (the quantity and mode pickers, the
  plane, the deformed-shape switch, the scale and its Auto button), and the switch used
  through app_ui_act changes the same setting app_control reports.

usage: agent_struct.py HEM_EXE SCENE SCREENSHOT_PNG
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
failures = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        failures.append(what)


token = "struct-view-test-token-0123456789"
env = dict(os.environ, HEM_AGENT_TOKEN=token)
p = subprocess.Popen([exe, scene_path, "--agent-port", "0", "--smoke-test", "1000000",
                      "--size", "1600x900"], stderr=subprocess.PIPE, text=True, env=env)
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


def find(tree, pred):
    for n in walk(tree):
        if pred(n):
            return n
    return None


def results_tree():
    res, d, _ = call("app_ui_tree", {"filter": "all", "max_depth": 16, "max_nodes": 2048})
    return d.get("tree", {}) if not res.get("isError") else {}


def structures():
    return call("app_control", {"action": "status"})[1].get("view", {}).get("structures", {})


def doc_mode():
    d = call("scene_get", {"scene": "app"})[1]
    for ph in d.get("json", {}).get("physics", []):
        if ph.get("kind") == "struct":
            return ph.get("mode_shown", 1)
    return None


try:
    r = rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                           "clientInfo": {"name": "struct-view-test", "version": "1"}})
    check(r["result"]["serverInfo"]["name"] == "hem", "initialize")

    res, d, _ = call("app_control", {"action": "view", "mode": "structures"})
    check(not res.get("isError") and d["view"]["mode"] == "structures", "view mode structures")
    time.sleep(1)
    s = structures()
    check(s.get("module") == "plate" and s.get("analysis") == "modal",
          "state: the module and its analysis")
    freqs = s.get("frequencies_hz", [])
    check(len(freqs) == 6 and all(a <= b for a, b in zip(freqs, freqs[1:])) and freqs[0] > 0,
          "state: six natural frequencies, lowest first (%s)" % freqs[:3])
    check(s.get("mode_shown") == 1 and doc_mode() == 1, "mode 1 shown, as the scene says")
    check(s.get("shown_axis") == "z" and s.get("unit") == "m",
          "the thinnest axis (z) by default, displacement in metres")
    check(s.get("report", {}).get("u_max_m", 0) > 0, "state: the report's largest displacement")

    # the view's settings through app_control
    res, d, _ = call("app_control", {"action": "view", "struct_quantity": "von_mises",
                                     "struct_axis": "y", "struct_position": 0.15,
                                     "struct_deformed": False, "struct_magnification": 50})
    s = d["view"]["structures"]
    check(not res.get("isError") and s["quantity"] == "von_mises" and s["axis"] == "y" and
          s["deformed"] is False and s["magnification"] == 50 and s["unit"] == "Pa" and
          abs(s["shown_position"] - 0.1575) < 1e-9 and s["shown_magnification"] == 50,
          "quantity, plane, deformed shape and scale set")
    res, d, _ = call("app_control", {"action": "view", "struct_range": [0, 1e6]})
    check(d["view"]["structures"]["shown_range"] == [0, 1e6], "colour range set")
    res, d, _ = call("app_control", {"action": "view", "struct_range": 0,
                                     "struct_magnification": 0, "struct_deformed": True,
                                     "struct_quantity": "uz", "struct_axis": "auto"})
    s = d["view"]["structures"]
    check(s["magnification"] == 0 and s["shown_magnification"] >= 1 and
          s["shown_range"][0] == -s["shown_range"][1], "automatic scale and symmetric range")
    res, _, text = call("app_control", {"action": "view", "struct_quantity": "speed"})
    check(res.get("isError") and "von_mises" in text, "an unknown quantity is refused")

    # the mode shown: an edit of the scene, undone and redone
    res, d, _ = call("app_control", {"action": "view", "struct_mode": 3})
    check(not res.get("isError") and d["view"]["structures"]["mode_shown"] == 3,
          "struct_mode 3: the view shows mode 3")
    check(doc_mode() == 3, "struct_mode 3: the scene's mode_shown is 3")
    res, _, text = call("app_control", {"action": "view", "struct_mode": 9})
    check(res.get("isError") and "6 modes" in text, "a mode that was not found is refused")
    res, d, _ = call("app_control", {"action": "undo"})
    check(doc_mode() == 1 and structures().get("mode_shown") == 1, "undo: mode 1 again")
    res, d, _ = call("app_control", {"action": "redo"})
    check(doc_mode() == 3 and structures().get("mode_shown") == 3, "redo: mode 3 again")

    # the same controls in the UI tree (what a screen reader reads and uses)
    time.sleep(0.5)
    tree = results_tree()
    named = {(n.get("role"), n.get("name")) for n in walk(tree)}
    for role, name in (("combo_box", "Show"), ("combo_box", "Mode"), ("switch", "Deformed shape"),
                       ("text", "Plane position"), ("text", "Deformation scale"),
                       ("button", "Auto"),
                       ("image", "Structures plane")):
        check((role, name) in named, "UI tree: %s '%s'" % (role, name))
    sw = find(tree, lambda n: n.get("role") == "switch" and n.get("name") == "Deformed shape")
    if sw is not None:
        before = structures().get("deformed")
        call("app_ui_act", {"id": sw["id"], "action": "click"})
        check(structures().get("deformed") is (not before),
              "the switch used through the tree changes the view's setting")
        call("app_ui_act", {"id": sw["id"], "action": "click"})
    if not all((r_, n_) in named for r_, n_ in (("combo_box", "Mode"),)):
        print("  nodes: %s" % sorted(n for n in named if n[1])[:80], flush=True)

    res, d, _ = call("app_screenshot", {})
    imgs = [b for b in res.get("content", []) if b.get("type") == "image"]
    check(len(imgs) == 1, "screenshot returned")
    if imgs:
        with open(shot, "wb") as f:
            f.write(base64.b64decode(imgs[0]["data"]))
except Exception as e:  # report and fail
    check(False, "exception: %r" % (e,))
finally:
    p.kill()
    p.wait()

print("%d failure(s)" % len(failures))
if failures:
    print("".join(log[-40:]))
sys.exit(1 if failures else 0)
