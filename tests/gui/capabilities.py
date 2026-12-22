"""Project capabilities in the app (DESIGN.md "One tool, not a bundle", rule A; PLAN.md 12g.1
to 12g.3), driven over the app's agent link.

mcp     gui.capabilities_mcp: a capability turned off through MCP (op_call
        project.capability.set) is off in the app's state and its view tab is gone from the UI
        tree at once; turned on through the app's own path (the command search, app_control
        search) it is on for MCP (capabilities_get) too; undo through the app restores it.
off     gui.capability_off: a project with every capability on (--capabilities all, a scene with
        heat, flow and the world layer); for each capability in turn, off: none of its view
        tabs, scene-tree groups or rows in the UI tree, none of its commands in the menus (the
        command list marks every one of them off), its content still in the scene; on again:
        all back.
tools   gui.tools_panel: through app_ui_act only, the left panel's Tools tab: an object picked
        in the Project tab gives "1 object selected" and its tools, each a button with its
        one line; picking one opens its settings in the panel (filled from the selection, no
        sheet over the view), Cancel leaves the document unchanged; OK runs it as one undo
        step or says why not in the panel; the tab is kept in the state.
layouts gui.layout_presets: Layout's presets follow the capabilities (a flow project offers
        Results with the Flow view); applying one sets the panels, the tab and the view and
        leaves the scene and its undo steps as they were; a layout of one's own is saved,
        applied and removed by name.
home    gui.capabilities_page: File > Project capabilities opens the page over the working area;
        every capability is a switch named by it with its line; a switch turns one on for MCP
        too; a material with thermal properties gives one suggestion, "Turn on Heat" and "Not
        now", and nothing turns on by itself; Not now keeps it dismissed; a template sets its
        capabilities; Back to design closes the page.
new     gui.new_project: File > New project asks "What are you making?" (each kind of project
        a choice named by it and described by the capabilities it turns on); choosing
        Electronics cooling and Create opens an empty project with exactly Heat, Fluids and
        World on; app_control new_project does the same with a template's id, and refuses one
        that does not exist.
search  gui.search_disabled_tool: with Fluids off, the command search (opened on "flow") lists
        View > Flow dimmed with "Turn on Fluids to use this", for screen readers too; choosing
        it (app_control search run) turns Fluids on in one undo step and shows the Flow view;
        undo turns it off again.

usage: capabilities.py HEM_EXE EXAMPLES_DIR mcp|off|search|tools|layouts|home|new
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

exe, examples, mode = sys.argv[1], sys.argv[2], sys.argv[3]
failures = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        failures.append(what)
    return cond


SCENES = {
    "mcp": ("world/fluid_cylinder.json", []),
    "off": ("world/fluid_heated_plate.json", ["--capabilities", "all"]),
    "tools": ("world/heat_board.json", []),
    "layouts": ("world/fluid_cylinder.json", []),
    "home": ("plane_wave_sphere.json", []),
    "new": ("plane_wave_sphere.json", []),
    "search": ("world/fluid_cylinder.json", ["--capabilities", "none", "--sheet", "palette:flow"]),
}
scene, extra = SCENES[mode]
token = "capabilities-test-token-0123456789"
env = dict(os.environ, HEM_AGENT_TOKEN=token)
cmd = [exe, os.path.join(examples, scene), "--agent-port", "0", "--smoke-test", "1000000",
       "--size", "1600x900", "--no-screen-reader"] + extra
print("$ " + " ".join(cmd), flush=True)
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
t_end = time.time() + 180
while url is None and time.time() < t_end and p.poll() is None:
    time.sleep(0.2)
if not check(url is not None, "app logs the link address"):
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
    with urllib.request.urlopen(req, timeout=180) as resp:
        return json.loads(resp.read().decode())


def call(name, args):
    res = rpc("tools/call", {"name": name, "arguments": args})["result"]
    text = res["content"][0]["text"] if res.get("content") else ""
    if res.get("isError"):
        print("  (%s: %s)" % (name, text[:300]), flush=True)
    return res, res.get("structuredContent", {}), text


def walk(node):
    yield node
    for k in node.get("children", []):
        yield from walk(k)


def tree():
    """The main window's whole tree (every node, the caps at their maximum)."""
    for _ in range(3):  # the tree of the frame after the change
        res, d, _ = call("app_ui_tree", {"filter": "all", "max_depth": 16, "max_nodes": 2048})
    return d.get("tree", {}) if not res.get("isError") else {}


def names(t):
    return [n.get("name", "") for n in walk(t)]


def status():
    return call("app_control", {"action": "status"})[1]


def set_cap(cap, on):
    res, d, _ = call("op_call", {"scene": "app", "op": "project.capability.set",
                                 "params": {"capability": cap, "on": on}})
    return not res.get("isError")


def caps_mcp():
    return {c["id"]: c["on"] for c in call("capabilities_get", {"scene": "app"})[1].get(
        "capabilities", [])}


def search(query):
    res, d, text = call("app_control", {"action": "search", "query": query})
    try:
        return json.loads(text).get("matches", []) if not res.get("isError") else []
    except ValueError:
        return d.get("matches", [])


# what each capability shows: view tabs (exact node names), and words of tree rows it owns
SHOWS = {
    "physics.em": {"tabs": ["Far field", "S-parameters"], "search": "far field"},
    "physics.particles": {"tabs": ["Photons"], "search": "photons"},
    "physics.acoustics": {"tabs": ["Sound"], "search": "sound"},
    "physics.fluid": {"tabs": ["Flow"], "rows": ["·  fluid"], "search": "flow"},
    "physics.structures": {"tabs": ["Structures"], "search": "structures"},
    "physics.heat": {"rows": ["·  heat"]},
    "world": {"rows": ["Environment"]},
}


def present(t, cap):
    """What of cap is in the tree: its tabs (radio nodes) and rows."""
    s = SHOWS[cap]
    found = []
    for n in walk(t):
        nm = n.get("name", "")
        if nm in s.get("tabs", []) and n.get("role") in ("radio_button", "tab", "button"):
            found.append(nm)
        for w in s.get("rows", []):
            if w in nm or nm.startswith(w):
                found.append(nm)
    return found


try:
    rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                       "clientInfo": {"name": "capabilities-test", "version": "1"}})
    if mode == "mcp":
        st = status()
        check("physics.fluid" in st.get("capabilities", []), "Fluids is on (the scene uses it)")
        check("flow" in st.get("view", {}).get("available", []), "the Flow view is offered")
        check("physics.em" not in st.get("capabilities", []),
              "Electromagnetics is off (a flow scene has none of it)")
        t = tree()
        check("Flow" in names(t), "the Flow tab is in the UI tree")
        check("Far field" not in names(t), "no Far field tab")
        # MCP -> app
        check(set_cap("physics.fluid", False), "op_call turns Fluids off")
        st = status()
        check("physics.fluid" not in st.get("capabilities", []),
              "the app's state has Fluids off at once")
        check("flow" not in st.get("view", {}).get("available", []), "no Flow view offered")
        check("Flow" not in names(tree()), "the Flow tab is gone from the UI tree")
        res, _, text = call("app_control", {"action": "view", "mode": "flow"})
        check(res.get("isError") and "Fluids" in text, "asking for the Flow view names Fluids")
        res, _, text = call("op_call", {"scene": "app", "op": "fluid.setup",
                                        "params": {"region": "fluid"}})
        check(res.get("isError") and "Fluids is turned off" in text,
              "an operator of Fluids is refused, naming it")
        sc = call("scene_get", {"scene": "app"})[1]
        scene_text = json.dumps(sc)
        check("fluid" in scene_text, "the flow module is still in the scene (off hides)")
        # app -> MCP: the command search's Flow row turns Fluids on
        rows = search("view flow")
        k = next((i for i, r in enumerate(rows) if r.get("path", "") == "View \u203a Flow"), None)
        check(k is not None and rows[k].get("capability_off") == "physics.fluid" and
              rows[k].get("hint") == "Turn on Fluids to use this",
              "the search lists View > Flow with 'Turn on Fluids to use this'")
        if k is not None:
            call("app_control", {"action": "search", "query": "view flow", "run": k})
        check(caps_mcp().get("physics.fluid") is True, "MCP sees Fluids on")
        check(status().get("view", {}).get("mode") == "flow", "the app shows the Flow view")
        # app undo -> MCP
        call("app_control", {"action": "undo"})
        check(caps_mcp().get("physics.fluid") is False, "undo in the app: MCP sees Fluids off")
        check(status().get("view", {}).get("mode") != "flow", "and the Flow view is gone")
        call("app_control", {"action": "redo"})
        check(caps_mcp().get("physics.fluid") is True, "redo: Fluids on again")
    elif mode == "off":
        st = status()
        for cap in SHOWS:
            check(cap in st.get("capabilities", []), "%s is on to start" % cap)
        t0 = tree()
        scene0 = json.dumps(call("scene_get", {"scene": "app"})[1].get("json", {}),
                            sort_keys=True)
        for cap, s in SHOWS.items():
            before = present(t0, cap)
            if not before:  # a row scrolled out of the panel has no node, as for a reader
                print("note %s: nothing of it in view to start; checking it stays so" % cap)
            if s.get("tabs"):
                check(all(x in before for x in s["tabs"]), "%s: its view tabs show while on" % cap)
            check(set_cap(cap, False), "%s: turned off through MCP" % cap)
            t = tree()
            left = present(t, cap)
            check(not left, "%s off: nothing of it in the UI tree (left: %s)" % (cap, left))
            if "search" in s:
                rows = [r for r in search(s["search"]) if any(
                    r.get("path", "").endswith(x) for x in s.get("tabs", [])) and
                    not r.get("path", "").startswith("File")]  # not File > Capabilities
                check(rows and all(r.get("capability_off") == cap for r in rows),
                      "%s off: its views are in no menu, only in the search, marked off" % cap)
            check(set_cap(cap, True), "%s: turned on again" % cap)
            back = present(tree(), cap)
            check(sorted(back) == sorted(before), "%s on: all back (%s)" % (cap, back))
        scene1 = json.dumps(call("scene_get", {"scene": "app"})[1].get("json", {}),
                            sort_keys=True)
        check(scene0 == scene1, "the scene is as it was after every capability went off and on")
        shot = os.path.join(os.environ.get("HEM_SHOT_DIR", "."), "capability_heat_only.png")
        for cap in ("physics.fluid", "world", "physics.em", "physics.particles",
                    "physics.acoustics", "physics.structures"):
            set_cap(cap, False)
        res, _, _ = call("app_screenshot", {})
        check(not res.get("isError"), "a screenshot of the heat-only project")
        for c in res.get("content", []):
            if c.get("type") == "image":
                import base64
                with open(shot, "wb") as f:
                    f.write(base64.b64decode(c["data"]))
                print("screenshot: %s" % shot, flush=True)
    elif mode == "layouts":
        st = status()
        pan = st.get("panels", {})
        check(pan.get("presets") == ["Simulate", "Model", "Results"],
              "the presets offered: %s" % pan.get("presets"))
        scene0 = json.dumps(call("scene_get", {"scene": "app"})[1].get("json", {}),
                            sort_keys=True)
        undo0 = st.get("can_undo")
        res, _, _ = call("app_control", {"action": "layout", "preset": "Results"})
        st = status()
        check(not res.get("isError") and st.get("view", {}).get("mode") == "flow",
              "Results shows the Flow view")
        check(st.get("panels", {}).get("scene") == "collapsed" and
              st.get("panels", {}).get("layout") == "Results", "and folds the scene tree")
        call("app_control", {"action": "layout", "preset": "Model"})
        st = status()
        check(st.get("view", {}).get("mode") == "3d" and
              st.get("panels", {}).get("side_tab") == "tools", "Model: 3D and the Tools tab")
        scene1 = json.dumps(call("scene_get", {"scene": "app"})[1].get("json", {}),
                            sort_keys=True)
        check(scene0 == scene1 and st.get("can_undo") == undo0,
              "a preset changes no document data and adds no undo step")
        res, _, _ = call("app_control", {"action": "layout", "save_as": "Review"})
        check(not res.get("isError") and "Review" in status().get("panels", {}).get("yours", []),
              "a layout of one's own is saved by name")
        call("app_control", {"action": "layout", "preset": "Simulate"})
        call("app_control", {"action": "layout", "preset": "Review"})
        check(status().get("view", {}).get("mode") == "3d", "and applied by name")
        call("app_control", {"action": "layout", "remove": "Review"})
        check("Review" not in status().get("panels", {}).get("yours", []), "and removed")
        res, _, text = call("app_control", {"action": "layout", "preset": "Nonsense"})
        check(res.get("isError"), "an unknown layout is refused")
    elif mode == "tools":
        def node(t, pred):
            return next((n for n in walk(t) if pred(n)), None)

        def act(n, action="click"):
            return call("app_ui_act", {"id": n["id"], "action": action})

        t = tree()
        tab = node(t, lambda n: n.get("name") == "Tools" and n.get("role") in ("radio_button", "tab"))
        check(tab is not None, "the left panel has a Tools tab")
        proj = node(t, lambda n: n.get("name") == "Project" and n.get("role") in ("radio_button", "tab"))
        check(proj is not None, "and a Project tab")
        check(node(t, lambda n: n.get("name") in ("Library", "Tasks")) is None,
              "no Library or Tasks tab while they have nothing to show")
        sc = call("scene_get", {"scene": "app"})[1].get("json", {})
        obj = (sc.get("objects") or [{}])[0].get("name", "")
        mats = node(t, lambda n: n.get("role") == "tree_item" and
                    n.get("name", "").startswith("Materials"))
        if mats:  # fold the materials so the objects are in view (a row out of view has no node)
            act(mats)
            t = tree()
        row = node(t, lambda n: n.get("role") == "tree_item" and n.get("name", "").startswith(obj))
        check(bool(obj) and row is not None, "the object %s is in the Project tab" % obj)
        if row:
            act(row)
        if tab:
            act(tab)
        st = status()
        check(st.get("panels", {}).get("side_tab") == "tools", "the Tools tab is shown")
        t = tree()
        check("1 object selected" in " ".join(names(t)), "its first section: 1 object selected")
        heat = node(t, lambda n: n.get("name") == "Rename object" and n.get("role") == "button")
        check(heat is not None and heat.get("description", "").startswith("Rename an object"),
              "Rename object is a button with its one line")
        before = json.dumps(call("scene_get", {"scene": "app"})[1].get("json", {}),
                            sort_keys=True)
        if heat:
            act(heat)
        st = status()
        tool = st.get("tool", {})
        check(tool.get("op") == "entity.rename", "picking it opens its settings (%s)" % tool)
        check(tool.get("params", {}).get("entity") == obj, "filled from the selection")
        check(st.get("sheet") == 0, "no sheet over the view")
        t = tree()
        ok = node(t, lambda n: n.get("name") == "OK" and n.get("role") == "button")
        cancel = node(t, lambda n: n.get("name") == "Cancel" and n.get("role") == "button")
        check(ok is not None and cancel is not None, "the settings have OK and Cancel")
        if cancel:
            act(cancel)
        st = status()
        check("tool" not in st, "Cancel closes the tool")
        after = json.dumps(call("scene_get", {"scene": "app"})[1].get("json", {}),
                           sort_keys=True)
        check(before == after, "Cancel leaves the document unchanged")
        undo0 = st.get("can_undo")
        if heat:
            act(node(tree(), lambda n: n.get("name") == "Rename object" and
                     n.get("role") == "button"))
            ok = node(tree(), lambda n: n.get("name") == "OK" and n.get("role") == "button")
            if ok:
                act(ok)
            st = status()
            tool = st.get("tool")
            check(tool is None or tool.get("error"),
                  "OK runs it, or says why not in the panel (%s)" % tool)
            if tool is None:
                check(st.get("can_undo") is True, "one undo step (before: %s)" % undo0)
    elif mode == "home":
        def node(t, pred):
            return next((n for n in walk(t) if pred(n)), None)

        res, _, _ = call("app_control", {"action": "layout", "capabilities_page": True})
        check(status().get("panels", {}).get("capabilities_page") is True, "the page is open")
        t = tree()
        # (the Further group sits lower on the page: a row out of view has no node)
        for title in ("Modelling", "Electronics", "Electromagnetics", "Heat", "Fluids"):
            sw = node(t, lambda n, x=title: n.get("name") == x and n.get("role") == "switch")
            check(sw is not None, "a switch for %s" % title)
        sw = node(t, lambda n: n.get("name") == "Acoustics" and n.get("role") == "switch")
        if sw:
            call("app_ui_act", {"id": sw["id"], "action": "click"})
        check(caps_mcp().get("physics.acoustics") is True, "the Acoustics switch turns it on")
        mat = (call("scene_get", {"scene": "app"})[1].get("json", {}).get("materials") or
               [{}])[-1].get("name", "")
        res, _, _ = call("material_physics", {"scene": "app", "material": mat,
                                              "set": {"thermal": {"conductivity": 200}}})
        check(not res.get("isError"), "a material gets thermal properties (%s)" % mat)
        sg = call("capabilities_get", {"scene": "app"})[1].get("suggestions", [])
        check(len(sg) == 1 and sg[0].get("capability") == "physics.heat",
              "one suggestion: Heat (%s)" % sg)
        check(caps_mcp().get("physics.heat") is False, "nothing turns on by itself")
        t = tree()
        on = node(t, lambda n: n.get("name") == "Turn on Heat" and n.get("role") == "button")
        no = node(t, lambda n: n.get("name") == "Not now" and n.get("role") == "button")
        check(on is not None and no is not None, "the page shows Turn on Heat and Not now")
        if no:
            call("app_ui_act", {"id": no["id"], "action": "click"})
        check(call("capabilities_get", {"scene": "app"})[1].get("suggestions") == [],
              "Not now: the suggestion stays dismissed")
        check(caps_mcp().get("physics.heat") is False, "and Heat stays off")
        res, _, _ = call("op_call", {"scene": "app", "op": "project.template.apply",
                                     "params": {"template": "cooling"}})
        c = caps_mcp()
        check(c.get("physics.heat") and c.get("physics.fluid") and c.get("world") and
              not c.get("physics.acoustics"), "a template sets its capabilities")
        t = tree()
        back = node(t, lambda n: n.get("name") == "Back to design" and n.get("role") == "button")
        if back:
            call("app_ui_act", {"id": back["id"], "action": "click"})
        check(status().get("panels", {}).get("capabilities_page") is False,
              "Back to design closes the page")
    elif mode == "new":
        def node(t, pred):
            return next((n for n in walk(t) if pred(n)), None)

        def act(n):
            return call("app_ui_act", {"id": n["id"], "action": "click"})

        bar = tree()
        file_menu = node(bar, lambda n: n.get("role") == "menu_item" and n.get("name") == "File")
        if file_menu:
            act(file_menu)
        item = node(tree(), lambda n: n.get("role") == "menu_item" and
                    n.get("name", "").startswith("New project"))
        check(item is not None, "File > New project is in the File menu")
        if item:
            act(item)
        t = tree()
        dlg = node(t, lambda n: n.get("role") == "dialog")
        check(dlg is not None and dlg.get("name") == "What are you making?",
              "the question opens (%s)" % (dlg or {}).get("name"))
        cool = node(t, lambda n: n.get("role") == "radio_button" and
                    n.get("name") == "Electronics cooling")
        check(cool is not None and "Heat" in cool.get("description", "") and
              "Fluids" in cool.get("description", ""),
              "Electronics cooling is a choice that names its capabilities")
        if cool:
            act(cool)
        create = node(tree(), lambda n: n.get("role") == "button" and n.get("name") == "Create")
        if create:
            act(create)
        st = status()
        check(sorted(st.get("capabilities", [])) ==
              ["core", "physics.fluid", "physics.heat", "world"],
              "the new project has Heat, Fluids and World on (%s)" % st.get("capabilities"))
        check(st.get("scene_name") == "Untitled project", "an empty project (%s)"
              % st.get("scene_name"))
        res, _, _ = call("app_control", {"action": "new_project", "template": "antenna"})
        st = status()
        check(not res.get("isError") and
              sorted(st.get("capabilities", [])) == ["core", "physics.em"],
              "app_control new_project with a template (%s)" % st.get("capabilities"))
        res, _, _ = call("app_control", {"action": "new_project", "template": "spaceship"})
        check(res.get("isError"), "an unknown template is refused")
    else:  # search
        st = status()
        check("physics.fluid" not in st.get("capabilities", []), "Fluids is off (--capabilities none)")
        t = tree()
        row = next((n for n in walk(t) if n.get("name", "") == "View \u203a Flow" and
                    "Turn on Fluids to use this" in n.get("description", "")), None)
        check(row is not None, "the open search lists View > Flow with its hint, for screen "
                               "readers too")
        rows = search("flow")
        k = next((i for i, r in enumerate(rows) if r.get("path", "") == "View \u203a Flow"), None)
        check(k is not None and rows[k].get("hint") == "Turn on Fluids to use this",
              "app_control search lists it with the hint")
        undo0 = st.get("can_undo")
        if k is not None:
            res, _, _ = call("app_control", {"action": "search", "query": "flow", "run": k})
            check(not res.get("isError"), "choosing it runs")
        st = status()
        check("physics.fluid" in st.get("capabilities", []), "Fluids is on")
        check(st.get("view", {}).get("mode") == "flow", "the Flow view is shown")
        check(st.get("can_undo") is True, "turning it on is an undo step (before: %s)" % undo0)
        call("app_control", {"action": "undo"})
        st = status()
        check("physics.fluid" not in st.get("capabilities", []), "undo turns Fluids off again")
        check(st.get("view", {}).get("mode") != "flow", "and the view goes back")
finally:
    p.kill()
    p.wait(timeout=30)

if failures:
    print("%d check(s) failed" % len(failures))
    print("".join(log[-30:]))
    sys.exit(1)
print("all checks passed")
