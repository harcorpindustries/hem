"""The app's agent link: an MCP client edits and runs the open scene and takes a screenshot.

usage: agent_smoke.py HEM_EXE SCREENSHOT_PNG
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

exe, shot = sys.argv[1], sys.argv[2]
failures = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        failures.append(what)


token = "smoke-test-token-0123456789"
env = dict(os.environ, HEM_AGENT_TOKEN=token)
p = subprocess.Popen([exe, "--agent-port", "0", "--smoke-test", "1000000", "--size",
                      "1600x900"], stderr=subprocess.PIPE, text=True, env=env)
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
    if res.get("isError"):
        print("tool %s: %s" % (name, res["content"][0]["text"]), flush=True)
    return res, res.get("structuredContent", {})


try:
    r = rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                           "clientInfo": {"name": "agent-smoke", "version": "1"}})
    check(r["result"]["serverInfo"]["name"] == "hem", "initialize")
    names = [t["name"] for t in rpc("tools/list", {})["result"]["tools"]]
    check("app_control" in names and "app_screenshot" in names, "app tools listed")

    res, d = call("scene_get", {"scene": "app"})
    scene = d.get("json", {})
    check("domain" in scene, "read the app's scene")
    n_probes = len(scene.get("probes", []))
    lo, hi = scene["domain"]["min"], scene["domain"]["max"]
    mid = [(a + b) / 2 for a, b in zip(lo, hi)]
    res, d = call("item_add", {"scene": "app", "list": "probes",
                               "item": {"name": "agent_probe", "component": "Ez",
                                        "position": mid}})
    check(not res.get("isError") and d["counts"]["probes"] == n_probes + 1,
          "agent edit reaches the app")
    # one history: the agent's edit is a step of the app's, named for Edit > Undo
    res, d = call("history", {"scene": "app"})
    h = d.get("history", {})
    check(h.get("undo_label") == "Add probe agent_probe" and
          (h.get("steps") or [{}])[-1].get("site") == "mcp" and
          0 < h.get("bytes", 0) <= h.get("budget_bytes", 0), "the app's undo names the agent's step")
    res, d = call("app_control", {"action": "status"})
    check(d.get("undo_label") == "Add probe agent_probe", "the app's state names the undo step")
    res, d = call("app_control", {"action": "view", "mode": "field", "axis": "z",
                                  "component": "E", "position": mid[2]})
    check(d["view"]["component"] == "E" and d["view"]["axis"] == "z", "app view set")
    res, d = call("app_control", {"action": "run"})
    check(d.get("state") == "running", "app runs")
    time.sleep(6)
    res, d = call("app_control", {"action": "pause"})
    check(d.get("state") == "paused" and d.get("step", 0) > 0, "app paused after steps")
    res, d = call("app_screenshot", {})
    imgs = [b for b in res.get("content", []) if b.get("type") == "image"]
    check(len(imgs) == 1, "screenshot returned")
    if imgs:
        with open(shot, "wb") as f:
            f.write(base64.b64decode(imgs[0]["data"]))
    res, d = call("scene_get", {"scene": "app"})
    check(any(pr.get("name") == "agent_probe" for pr in d["json"].get("probes", [])),
          "edit kept in the app's scene")
    res, d = call("app_control", {"action": "timeline", "fraction": 0.5})
    check(d.get("timeline", {}).get("reviewing") is True, "timeline replays a recorded frame")
    res, d = call("app_control", {"action": "timeline", "live": True})
    check(d.get("timeline", {}).get("reviewing") is False, "timeline back to live")
    res, d = call("app_control", {"action": "view", "colormap": "viridis", "log_db": 0,
                                  "show_pml": False})
    check(d["view"]["log_db"] == 0 and d["view"]["show_pml"] is False, "display options set")
    # the commands of the context menus, as tools
    names = [t["name"] for t in rpc("tools/list", {})["result"]["tools"]]
    for name in ("view_visibility", "slice_set", "probe_add_at", "timeline_seek", "log_get",
                 "log_clear", "panel_set"):
        check(name in names, "tool %s listed" % name)
    objs = [o["name"] for o in scene.get("objects", [])]
    if objs:
        res, d = call("view_visibility", {"op": "hide", "object": objs[0]})
        check(d.get("hidden_objects") == [objs[0]], "object hidden in the view")
        res, d = call("view_visibility", {"op": "show_all"})
        check(d.get("hidden_objects") == [], "every object shown again")
    res, d = call("slice_set", {"axis": "x", "position": mid[0]})
    check(d["view"]["axis"] == "x" and
          abs(d["view"]["position_m"] - mid[0]) <= 0.05 * (hi[0] - lo[0]),
          "slice set by position")
    res, d = call("timeline_seek", {"start": True})
    check(d.get("timeline", {}).get("frame") == 0, "timeline back to the start")
    # the loop and markers (DESIGN.md, "Timeline"): set, read back, go round, clear
    res, d = call("timeline_seek", {"fraction": 1.0})
    last_step = d.get("timeline", {}).get("step", 0)
    res, d = call("timeline_seek", {"loop_in": 0, "loop_out": last_step // 2,
                                    "add_marker": last_step // 2, "clear_markers": False})
    tl = d.get("timeline", {})
    check(not res.get("isError") and tl.get("loop", {}).get("on") is True and
          tl["loop"].get("in") == 0 and tl["loop"].get("out") is not None and
          tl["loop"]["out"] <= last_step // 2, "loop set by step")
    check(len(tl.get("markers", [])) == 1, "marker added")
    res, d = call("timeline_seek", {"start": True, "marker": "next"})
    check(d.get("timeline", {}).get("step") == (tl.get("markers") or [None])[0],
          "next marker shown")
    res, d = call("timeline_seek", {"marker": "next"})
    check(res.get("isError") is True, "no marker after the last one: an error")
    res, d = call("timeline_seek", {"clear_loop": True, "clear_markers": True})
    tl = d.get("timeline", {})
    check(tl.get("loop", {}).get("on") is False and tl.get("markers") == [],
          "loop and markers cleared")
    res, d = call("timeline_seek", {"start": True})
    res, d = call("timeline_seek", {"live": True})
    check(d.get("timeline", {}).get("reviewing") is False, "timeline live again")
    res, d = call("probe_add_at", {"position": mid})
    check(not res.get("isError"), "probe added at a point")
    res, d = call("panel_set", {"panel": "log", "state": "collapsed"})
    check(d.get("panels", {}).get("log") == "collapsed", "log collapsed")
    res, d = call("panel_set", {"panel": "log", "state": "open"})
    res, d = call("log_get", {"last": 5})
    check(0 < len(d.get("lines", [])) <= 5, "log lines read")
    before = d.get("count", 0)
    res, d = call("log_clear", {})
    res, d = call("log_get", {})
    check(d.get("count", before) < before, "log cleared")
    # view windows
    res, d = call("window_open", {"kind": "view", "mode": "3d"})
    check(not res.get("isError"), "view window requested")
    time.sleep(2)
    res, d = call("window_list", {})
    wins = d.get("windows", [])
    check(any(w.get("kind") == "view" and w.get("mode") == "3d" for w in wins),
          "view window open")
    res, d = call("window_close", {"all": True})
    time.sleep(2)
    res, d = call("window_list", {})
    check(d.get("windows") == [], "windows closed")
    # the rest of the menus through app_control
    res, d = call("app_control", {"action": "speed", "steps_per_frame": 3})
    check(d.get("speed", {}).get("steps_per_frame") == 3 and
          d["speed"]["auto_speed"] is False, "steps per frame set")
    res, d = call("app_control", {"action": "speed", "auto_speed": True})
    check(d.get("speed", {}).get("auto_speed") is True, "auto speed on")
    res, d = call("app_control", {"action": "view", "effects": False, "scroll_zoom": True})
    check(d["view"]["effects"] is False and d["view"]["scroll_zoom"] is True, "view settings set")
    res, d = call("app_control", {"action": "layout", "focus": True})
    check(d.get("focus") is True, "focus on the working area")
    res, d = call("app_control", {"action": "layout", "focus": False, "reset": True})
    check(d.get("focus") is False and d.get("panels", {}).get("log") == "open", "layout reset")
    res, d = call("app_control", {"action": "apply"})
    check(not res.get("isError") and d.get("edits_pending") is False, "edits applied")
    res, d = call("app_control", {"action": "revert"})
    check(not res.get("isError"), "revert with nothing pending")
    res, d = call("app_control", {"action": "undo"})  # the probe added at a point
    res, d = call("app_control", {"action": "undo"})
    res, d = call("scene_get", {"scene": "app"})
    check(not any(pr.get("name") == "agent_probe" for pr in d["json"].get("probes", [])),
          "undo removes the agent's edit")
    res, d = call("app_control", {"action": "redo"})
    res, d = call("scene_get", {"scene": "app"})
    check(any(pr.get("name") == "agent_probe" for pr in d["json"].get("probes", [])),
          "redo brings it back")
except Exception as e:  # report and fail
    check(False, "exception: %r" % (e,))
finally:
    p.kill()
    p.wait()

print("%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
