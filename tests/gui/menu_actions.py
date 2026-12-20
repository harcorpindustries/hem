"""Menu items picked from the menus do what they say (regression: before 1.13 the menu
actions numbered past 100 ran into the Open recent range, so these did nothing).

Through the UI tree only, as a person picks them: View > Structures shows the Structures view,
View > 3D then View > Orthographic switches the 3D view to orthographic, View > Ground grid
turns the grid off and on. Each is checked
in the app's state.

usage: menu_actions.py HEM_EXE SCENE
Standard library only. Needs a display (CI: xvfb).
"""
import json
import os
import re
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request

exe, scene = sys.argv[1], sys.argv[2]
failures = []
MODERN = "2026-07-28"
META = {"io.modelcontextprotocol/protocolVersion": MODERN,
        "io.modelcontextprotocol/clientInfo": {"name": "ui-tree-test", "version": "1"},
        "io.modelcontextprotocol/clientCapabilities": {}}


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        failures.append(what)


token = "menu-actions-test-token-0123456789"
env = dict(os.environ, HEM_AGENT_TOKEN=token)
cmd = [exe, scene, "--agent-port", "0", "--smoke-test", "1000000", "--size", "1600x900",
       "--no-screen-reader"]
p = subprocess.Popen(cmd, stderr=subprocess.PIPE, text=True, env=env)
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


def post(body, headers=None, timeout=120):
    req = urllib.request.Request(url, data=json.dumps(body).encode(), method="POST")
    req.add_header("Content-Type", "application/json")
    req.add_header("Accept", "application/json")
    req.add_header("Authorization", "Bearer " + token)
    for k, v in (headers or {}).items():
        req.add_header(k, v)
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return json.loads(resp.read().decode())


def rpc(method, params=None):
    next_id[0] += 1
    body = {"jsonrpc": "2.0", "id": next_id[0], "method": method}
    if params is not None:
        body["params"] = params
    return post(body)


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


def whole(root=None, window=None):
    """Every node under root, as a tree (filter all, the caps at their maximum)."""
    args = {"filter": "all", "max_depth": 16, "max_nodes": 2048}
    if root:
        args["root"] = root
    if window is not None:
        args["window"] = window
    res, d, _ = call("app_ui_tree", args)
    return d.get("tree", {}) if not res.get("isError") else {}


def status():
    return call("app_control", {"action": "status"})[1]


def act(node_id, action, value=None):
    args = {"id": node_id, "action": action}
    if value is not None:
        args["value"] = value
    return call("app_ui_act", args)




def pick(menu, item_prefix):
    """Open `menu` from the menu bar and click the item whose name starts with item_prefix."""
    bar = whole("menu")
    title = find(bar, lambda n: n.get("role") == "menu_item" and n.get("name") == menu)
    if title is None:
        return False
    act(title["id"], "click")
    item = find(whole(), lambda n: n.get("role") in ("menu_item", "radio_menu_item",
                                                       "check_menu_item") and
                n.get("name", "").startswith(item_prefix))
    if item is None:
        print("  (no item %s > %s)" % (menu, item_prefix), flush=True)
        return False
    res, _, _ = act(item["id"], "click")
    return not res.get("isError")


try:
    rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                       "clientInfo": {"name": "menu-actions-test", "version": "1"}})
    check(pick("View", "Structures"), "View > Structures picked")
    check(status().get("view", {}).get("mode") == "structures", "the Structures view shows")
    check(pick("View", "3D"), "View > 3D picked")
    check(status().get("view", {}).get("mode") == "3d", "the 3D view shows")
    before = status().get("view", {}).get("camera", {}).get("projection")
    check(pick("View", "Orthographic"), "View > Orthographic picked")
    after = status().get("view", {}).get("camera", {}).get("projection")
    check(before != after and after in ("orthographic", "perspective"),
          "Orthographic switches the projection (%s -> %s)" % (before, after))
    g0 = status().get("view", {}).get("camera", {}).get("grid")
    check(pick("View", "Ground grid"), "View > Ground grid picked")
    g1 = status().get("view", {}).get("camera", {}).get("grid")
    check(g0 is not None and g1 == (not g0), "Ground grid toggles the grid (%s -> %s)" % (g0, g1))
    pick("View", "Ground grid")  # as it was (kept in the preferences)
finally:
    p.kill()
    p.wait(timeout=30)

if failures:
    print("%d check(s) failed" % len(failures))
    print("".join(log[-30:]))
    sys.exit(1)
print("all checks passed")
