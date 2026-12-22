"""Starting a sketch is easy to find (DESIGN.md "Sketcher"; docs/suite/cad.md), through the
agent link and the UI tree, as a screen reader would:

- Modelling turned on (op_call project.capability.set) opens the Design group of the scene
  tree, folded before, with its dashed New sketch row;
- the Sketch tab is there with no sketch open, and its view shows the Start a sketch card: the
  XY, YZ and XZ planes ("New sketch on the XY plane" ...);
- the XY plane makes a sketch on XY and opens it; the card lists it with Edit;
- the scene tree's New sketch row makes one and opens it;
- Insert > New sketch (through the command search) makes one and opens it;
- the Tools tab lists New sketch with nothing selected and with a sketch selected, and its OK
  opens the new sketch;
- MCP parity: op_call sketch.create, then app_control view sketch opens it;
- Modelling turned off: no Sketch tab, no sketch open.

The GUI tests share one preferences folder, so the test starts from a known state (the Scene
panel shown on its Project tab).

usage: agent_sketch_start.py HEM_EXE SCENE [SIZE] [SCALE]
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


token = "sketch-start-token-0123456789abcdef"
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


def status():
    return call("app_control", {"action": "status"})[1]


def view_state():
    return status().get("view", {})


def set_cap(on):
    res, _, _ = call("op_call", {"scene": "app", "op": "project.capability.set",
                                 "params": {"capability": "modelling", "on": on}})
    return not res.get("isError")


def sketches():
    d = call("design_get", {"scene": "app"})[1]
    return d.get("sketches", [])


def design_row():
    return find(lambda n: n.get("role") == "tree_item" and
                (n.get("name") or "").startswith("Design  "), wait=5.0)


def sketch_tab(wait=5.0):
    return find(lambda n: n.get("name") == "Sketch" and
                n.get("role") in ("radio_button", "tab", "button"), wait=wait)


def button(name, wait=10.0):
    return find(lambda n: n.get("role") == "button" and n.get("name") == name, wait=wait)


def tools_row(wait=10.0):
    """New sketch in the Tools tab (its row is named by the tool's title)."""
    return find(lambda n: (n.get("name") or "").startswith("New sketch") and
                n.get("role") in ("button", "list_item", "tree_item"), wait=wait)


def open_id():
    return view_state().get("sketch", "")


try:
    r = rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                           "clientInfo": {"name": "sketch-start-test", "version": "1"}})
    check(r["result"]["serverInfo"]["name"] == "hem", "initialize")
    time.sleep(0.5)
    # a known state: the Scene panel shown, on its Project tab
    show = find(lambda n: n.get("name") == "Show the Scene panel", wait=1.0)
    if show is not None:
        act(show)
        time.sleep(0.5)
    call("app_control", {"action": "layout", "side_tab": "project"})
    time.sleep(0.3)

    # Modelling off, the Design group folded
    if "modelling" in status().get("capabilities", []):
        check(set_cap(False), "Modelling turned off first")
        time.sleep(0.5)
    check("modelling" not in status().get("capabilities", []), "Modelling is off")
    check(sketch_tab(wait=1.0) is None, "no Sketch tab while Modelling is off")
    for group in ("Materials", "Objects", "Sources", "Measurement", "World"):
        n = find(lambda n: n.get("role") == "tree_item" and
                 (n.get("name") or "").startswith(group + "  ") and
                 "expanded" in n.get("states", []), wait=0.0)
        if n is not None:
            act(n, "collapse")
    row = design_row()
    if row is not None and "expanded" in row.get("states", []):
        act(row, "collapse")
        time.sleep(0.5)
    row = design_row()
    check(row is not None and "expanded" not in row.get("states", []),
          "the Design group is folded (%s)" % (row or {}).get("states"))
    # the command search lists Insert > New sketch, marked as Modelling's
    m = call("app_control", {"action": "search", "query": "new sketch"})[1].get("matches", [])
    check(any("New sketch" in x.get("path", "") and x.get("capability_off") == "modelling"
              for x in m), "the command search lists New sketch as Modelling's (%s)" % m)

    # Modelling on: the Design group opens, the Sketch tab is there
    check(set_cap(True), "op_call project.capability.set modelling on")
    row = until(design_row, lambda n: n is not None and "expanded" in n.get("states", []))
    check(row is not None and "expanded" in row.get("states", []),
          "turning Modelling on opens the Design group (%s)" % (row or {}).get("states"))
    check("sketch" in view_state().get("available", []), "the state offers the sketch view")
    check(button("New sketch") is not None, "the Design group has a New sketch row")

    # the Tools tab, nothing selected: New sketch is listed
    call("app_control", {"action": "layout", "side_tab": "tools"})
    check(tools_row() is not None, "the Tools tab lists New sketch with nothing selected")
    call("app_control", {"action": "layout", "side_tab": "project"})
    time.sleep(0.3)

    # the Sketch tab with no sketch open: the empty state
    tab = sketch_tab()
    check(tab is not None, "the Sketch tab is there with no sketch open")
    check(act(tab), "choose the Sketch tab")
    mode = until(lambda: view_state().get("mode"), lambda m: m == "sketch")
    check(mode == "sketch", "the Sketch view is shown (%s)" % mode)
    check(open_id() == "", "no sketch is open")
    check(find(lambda n: n.get("role") == "heading" and n.get("name") == "Start a sketch")
          is not None, "the empty state is the Start a sketch card")
    for plane in ("XY", "YZ", "XZ"):
        check(button("New sketch on the %s plane" % plane) is not None,
              "the %s plane is offered" % plane)

    # the XY plane: a sketch made and opened
    check(act(button("New sketch on the XY plane")), "New sketch on the XY plane")
    sid = until(open_id, lambda v: v != "")
    check(sid != "", "the new sketch is open (%s)" % sid)
    sk = [s for s in sketches() if s.get("id") == sid]
    check(len(sk) == 1 and sk[0].get("plane") == "XY", "it is on XY (%s)" % sk)
    check(view_state().get("mode") == "sketch", "in the Sketch view")
    first = sk[0].get("name") if sk else ""

    # finished, the empty state lists it with Edit
    call("app_control", {"action": "view", "sketch": ""})
    check(until(open_id, lambda v: v == "") == "", "app_control view sketch \"\" finishes it")
    call("app_control", {"action": "view", "mode": "sketch"})
    edit = button("Edit " + first)
    check(edit is not None, "the empty state lists %s with Edit" % first)
    check(act(edit) and until(open_id, lambda v: v == sid) == sid, "Edit opens it")
    call("app_control", {"action": "view", "sketch": ""})
    until(open_id, lambda v: v == "")

    # Insert > New sketch, through the command search
    m = call("app_control", {"action": "search", "query": "new sketch"})[1].get("matches", [])
    k = next((i for i, x in enumerate(m) if x.get("path", "").startswith("Insert") and
              "New sketch" in x.get("path", "")), -1)
    check(k >= 0 and not m[k].get("capability_off"), "Insert > New sketch is in the menus (%s)" % m)
    if k >= 0:
        call("app_control", {"action": "search", "query": "new sketch", "run": k})
    sid2 = until(open_id, lambda v: v not in ("", sid))
    check(sid2 not in ("", sid), "Insert > New sketch made and opened a sketch (%s)" % sid2)
    check(len(sketches()) == 2, "two sketches now")

    # the Tools tab with that sketch selected: New sketch, then OK, opens the new one
    call("app_control", {"action": "layout", "side_tab": "tools"})
    t = tools_row()
    check(t is not None, "the Tools tab lists New sketch with a sketch selected")
    check(act(t), "pick New sketch in the Tools tab")
    ok = button("OK")
    check(ok is not None and act(ok), "OK")
    sid3 = until(open_id, lambda v: v not in ("", sid, sid2))
    check(sid3 not in ("", sid, sid2), "the Tools tab's New sketch opened it (%s)" % sid3)
    call("app_control", {"action": "layout", "side_tab": "project"})

    # the scene tree's New sketch row
    call("app_control", {"action": "view", "sketch": ""})
    until(open_id, lambda v: v == "")
    row = button("New sketch")
    check(row is not None and act(row), "the Design group's New sketch row")
    sid4 = until(open_id, lambda v: v not in ("", sid, sid2, sid3))
    check(sid4 not in ("", sid, sid2, sid3), "the tree's New sketch opened a sketch (%s)" % sid4)

    # MCP parity: op_call sketch.create, then app_control view sketch
    res, d, _ = call("op_call", {"scene": "app", "op": "sketch.create",
                                 "params": {"name": "Side", "plane": "YZ"}})
    check(not res.get("isError"), "op_call sketch.create on YZ")
    res, _, _ = call("app_control", {"action": "view", "sketch": "Side"})
    check(not res.get("isError"), "app_control view sketch Side")
    side = [s for s in sketches() if s.get("name") == "Side"]
    check(side and until(open_id, lambda v: v == side[0].get("id")) == side[0].get("id"),
          "Side is open in the Sketch view")

    # Modelling off: no Sketch tab, nothing open
    check(set_cap(False), "Modelling turned off")
    check(until(open_id, lambda v: v == "") == "", "no sketch stays open")
    check(sketch_tab(wait=1.0) is None or until(lambda: sketch_tab(wait=0.5),
                                                lambda n: n is None) is None,
          "no Sketch tab")
    check(view_state().get("mode") != "sketch", "the view left the Sketch view")
except Exception as e:  # report and fail
    check(False, "exception: %r" % (e,))
finally:
    p.kill()
    p.wait()

print("%d failure(s)" % len(failures))
if failures:
    print("".join(log[-40:]))
    sys.exit(1)
