"""The app's UI tree over MCP: an agent reads the accessibility tree and drives the app
through it alone, with screen-reader support off.

- app_ui_tree answers with screen-reader support off (--no-screen-reader, or
  HEM_SCREEN_READER=0): no platform adapter starts, the tree is still served;
- a switch of the Simulation panel (Log scale) is found by role and name, clicked with
  app_ui_act, and both the app's state (app_control status) and the tree show the change;
- the value field that appears is set with a number and with text, and stepped;
- changed_since lists the switch; a stale id, an action the control does not take and a
  control behind an open dialog are refused;
- the menu bar is in the tree with every menu, on macOS too (where the menus are in the
  system menu bar);
- Settings opens from the File menu and closes with its Close button, through the tree only;
- the hem://ui/tree resource is read, and a subscriptions/listen stream hears it change.

usage: agent_ui_tree.py HEM_EXE flag|env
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

exe, mode = sys.argv[1], sys.argv[2]
failures = []
MODERN = "2026-07-28"
META = {"io.modelcontextprotocol/protocolVersion": MODERN,
        "io.modelcontextprotocol/clientInfo": {"name": "ui-tree-test", "version": "1"},
        "io.modelcontextprotocol/clientCapabilities": {}}


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        failures.append(what)


token = "ui-tree-test-token-0123456789"
env = dict(os.environ, HEM_AGENT_TOKEN=token)
cmd = [exe, "--agent-port", "0", "--smoke-test", "1000000", "--size", "1600x900"]
if mode == "flag":
    cmd.append("--no-screen-reader")
else:
    env["HEM_SCREEN_READER"] = "0"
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


try:
    r = rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                           "clientInfo": {"name": "ui-tree-test", "version": "1"}})
    check(r["result"]["serverInfo"]["name"] == "hem", "initialize")
    names = [t["name"] for t in rpc("tools/list", {})["result"]["tools"]]
    check("app_ui_tree" in names and "app_ui_act" in names, "UI tree tools listed")
    uris = [x["uri"] for x in rpc("resources/list", {})["result"]["resources"]]
    check("hem://ui/tree" in uris, "hem://ui/tree listed")

    # screen-reader support is off, the tree is served anyway
    check(not any("screen readers:" in line for line in log),
          "no screen-reader adapter started (%s)" % mode)
    res, d, text = call("app_ui_tree", {})
    tree = d.get("tree", {})
    check(not res.get("isError") and tree.get("role") == "window" and tree.get("id") == "n1",
          "default answer: the window's visible tree")
    check(d.get("revision", 0) >= 1 and d.get("shown", 0) <= 150 and "truncated" in d,
          "default answer: a revision, a summary within the default cap")
    check(len(text) < 64000, "default answer fits a model's context (%d bytes)" % len(text))
    check(token not in text, "the link's token is never returned")
    check(find(tree, lambda n: n.get("role") == "pane" and n.get("name") == "Simulation")
          is not None, "the Simulation panel is a pane")

    # the Log scale switch of the Simulation panel (the Display section opened if folded)
    sim = whole("simulation")
    # a control scrolled out of its panel has no node (as for a screen reader), so fold the
    # sections above it and open the Display section, through the tree, until it shows
    def log_switch(tree):
        return find(tree, lambda n: n.get("role") == "switch" and n.get("name") == "Log")

    sw = log_switch(sim)
    for label in ("display settings", "grid details"):
        if sw is not None:
            break
        want = "Show the " if label == "display settings" else "Hide the "
        btn = find(sim, lambda n: n.get("role") == "button" and
                   n.get("name", "").startswith(want + label))
        if btn is not None:
            act(btn["id"], "click")
            sim = whole("simulation")
            sw = log_switch(sim)
    check(sw is not None, "found the Log switch in the Simulation panel")
    if sw is None:
        print("  Simulation panel: %s" % [(n.get("role"), n.get("name"))
                                         for n in walk(sim)], flush=True)
        raise RuntimeError("no Log switch")
    if "checked" in sw.get("states", []):  # start from linear
        act(sw["id"], "click")
    rev0 = call("app_ui_tree", {"filter": "focused"})[1].get("revision", 0)
    before = status()["view"]["log_db"]
    check(before == 0, "the view starts linear")
    res, d, _ = act(sw["id"], "click")
    node = d.get("node") or {}
    check(not res.get("isError") and d.get("done") is True and
          "checked" in node.get("states", []), "click: the switch reports checked")
    check(status()["view"]["log_db"] > 0, "click: the app's view is logarithmic")
    sim = whole("simulation")
    sw2 = find(sim, lambda n: n.get("id") == sw["id"])
    check(sw2 is not None and "checked" in sw2.get("states", []),
          "the tree shows the switch on, under the same id")
    res, d, _ = call("app_ui_tree", {"filter": "changed_since", "since": rev0})
    check(any(n.get("id") == sw["id"] for n in d.get("nodes", [])),
          "changed_since lists the switch")

    # the value field that appears: a number, text, a step
    field = find(sim, lambda n: n.get("role") == "text" and n.get("name") == "Log scale range")
    check(field is not None and field.get("number", {}).get("max") == 120,
          "the log range field is a text field with its value as a number")
    if field is not None:
        res, d, _ = act(field["id"], "set_value", 40)
        check(not res.get("isError") and (d.get("node") or {}).get("number", {})
              .get("value") == 40, "set_value 40: the field reports 40")
        check(status()["view"]["log_db"] == 40, "set_value 40: the app's range is 40 dB")
        res, d, _ = act(field["id"], "set_value", "45 dB")
        check(status()["view"]["log_db"] == 45, "set_value \"45 dB\" as text: 45 dB")
        res, d, _ = act(field["id"], "increment")
        check(status()["view"]["log_db"] > 45, "increment steps the range up")
    res, d, _ = act(sw["id"], "click")
    check(status()["view"]["log_db"] == 0, "click again: linear")

    # refusals
    res, _, text = act("n123456789abcdef", "click")
    check(res.get("isError") and "stale" in text, "a stale id is refused")
    res, _, text = act(sw["id"], "expand")
    check(res.get("isError") and "does not take" in text, "an action the switch lacks: refused")
    res, _, text = call("app_ui_tree", {"root": "no such panel"})
    check(res.get("isError"), "an unknown root is refused")

    # a scene tree group collapses and opens again
    scene = whole("scene")
    grp = find(scene, lambda n: n.get("role") == "tree_item" and
               "collapse" in n.get("actions", []))
    if grp is not None:
        res, d, _ = act(grp["id"], "collapse")
        check("collapsed" in ((d.get("node") or {}).get("states", [])), "collapse a tree group")
        res, d, _ = act(grp["id"], "expand")
        check("expanded" in ((d.get("node") or {}).get("states", [])), "expand it again")

    # Settings from the File menu, then its Close button: through the tree only
    # the same menu bar on every platform: on macOS the menus are in the system menu bar, and
    # the tree still has its titles (they open the menu in the window)
    menus = whole("menu")
    titles = [n.get("name") for n in menus.get("children", []) if n.get("role") == "menu_item"]
    check(menus.get("role") == "menu_bar" and titles == [
        "File", "Edit", "Insert", "Simulation", "View", "Layout", "Display", "Agent", "Help"],
        "the menu bar in the tree has every menu: %s" % titles)
    file_menu = find(menus, lambda n: n.get("role") == "menu_item" and n.get("name") == "File")
    check(file_menu is not None, "the File menu is in the tree")
    if file_menu is not None:
        res, d, _ = act(file_menu["id"], "click")
        check(not res.get("isError"), "File menu opened")
        top = whole()
        item = find(top, lambda n: n.get("role") == "menu_item" and
                    n.get("name", "").startswith("Settings"))
        check(item is not None, "File > Settings in the open menu")
        if item is not None:
            act(item["id"], "click")
            res, d, _ = call("app_ui_tree", {"root": "sheet", "max_depth": 16,
                                             "max_nodes": 2048})
            sheet = d.get("tree", {})
            check(not res.get("isError") and sheet.get("role") == "dialog" and
                  sheet.get("name") == "Settings" and "modal" in sheet.get("states", []),
                  "Settings is open: a modal dialog")
            res, _, text = act(sw["id"], "click")
            check(res.get("isError") and "dialog" in text,
                  "a control behind the dialog is refused")
            close = find(sheet, lambda n: n.get("role") == "button" and
                         n.get("name") == "Close")
            check(close is not None, "Settings has a Close button")
            if close is not None:
                res, d, _ = act(close["id"], "click")
                check(not res.get("isError") and d.get("gone") is True,
                      "Close: the button went away with the sheet")
                res, d, _ = call("app_ui_tree", {"filter": "focused"})
                check("dialog" not in d, "no dialog open after Close")

    # the resource, and a listen stream that hears the tree change
    r = rpc("resources/read", {"uri": "hem://ui/tree"})
    contents = r.get("result", {}).get("contents", [])
    check(len(contents) == 1 and json.loads(contents[0]["text"]).get("tree", {})
          .get("role") == "window", "resources/read hem://ui/tree")
    events, ready = [], threading.Event()
    listen = {"jsonrpc": "2.0", "id": 900, "method": "subscriptions/listen",
              "params": {"_meta": META,
                         "notifications": {"resourceSubscriptions": ["hem://ui/tree"]}}}

    def reader():
        req = urllib.request.Request(url, data=json.dumps(listen).encode(), method="POST")
        hdrs = {"Content-Type": "application/json",
                "Accept": "application/json, text/event-stream",
                "Authorization": "Bearer " + token,
                "MCP-Protocol-Version": MODERN, "Mcp-Method": "subscriptions/listen"}
        for k, v in hdrs.items():
            req.add_header(k, v)
        try:
            with urllib.request.urlopen(req, timeout=60) as resp:
                for raw in resp:
                    line = raw.decode().strip()
                    if line.startswith("data: "):
                        events.append(json.loads(line[6:]))
                        ready.set()
                    if any(e.get("method") == "notifications/resources/updated"
                           for e in events):
                        return
        except Exception as e:  # noqa: BLE001
            events.append({"error": str(e)})
            ready.set()

    t = threading.Thread(target=reader, daemon=True)
    t.start()
    ready.wait(30)
    act(sw["id"], "click")  # a change (the run also changes the time read-outs)
    t.join(30)
    upd = [e for e in events if e.get("method") == "notifications/resources/updated"]
    check(len(upd) >= 1 and upd[0]["params"]["uri"] == "hem://ui/tree",
          "a subscriber hears that the UI tree changed")
    act(sw["id"], "click")
except Exception as e:  # report and fail
    check(False, "exception: %r" % (e,))
finally:
    p.kill()
    p.wait()

print("%d failure(s)" % len(failures))
if failures:
    print("".join(log[-40:]))
sys.exit(1 if failures else 0)
