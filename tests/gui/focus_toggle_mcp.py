"""Focus on the working area over MCP (UI and MCP parity): in and out with app_control's
layout action, and with the button at the end of the timeline bar through the UI tree
(app_ui_act; the run is started first, so there is a recording and the bar shows),
twice over; app_control status reports the mode and the panels each time.

usage: focus_toggle_mcp.py HEM_EXE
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

exe = sys.argv[1]
failures = []
token = "focus-toggle-test-token-0123456789"


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        failures.append(what)


env = dict(os.environ, HEM_AGENT_TOKEN=token)
p = subprocess.Popen([exe, "--agent-port", "0", "--smoke-test", "1000000", "--size", "1600x900"],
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
    if res.get("isError"):
        print("  (%s: %s)" % (name, text), flush=True)
    return res, res.get("structuredContent", {})


def status():
    return call("app_control", {"action": "status"})[1]


def walk(node):
    yield node
    for k in node.get("children", []):
        yield from walk(k)


def focus_button():
    """The focus button at the end of the timeline bar, by its name (either state)."""
    res, d = call("app_ui_tree", {"filter": "all", "max_depth": 16, "max_nodes": 2048})
    for n in walk(d.get("tree", {})):
        name = n.get("name", "")
        if n.get("role") == "button" and (name.startswith("Focus on the working area") or
                                          name.startswith("Show the panels again")):
            return n
    return None


def settle(want_focus):
    """Wait a few frames for the mode (and the button's name) to follow."""
    st = status()
    for _ in range(40):
        if st.get("focus") == want_focus:
            break
        time.sleep(0.05)
        st = status()
    return st


try:
    rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                       "clientInfo": {"name": "focus-toggle-test", "version": "1"}})
    st = status()
    panels0 = st.get("panels", {})
    check(st.get("focus") is False and panels0, "starts out of the mode, panels %s" % panels0)
    def three(st):
        """The three panels' states (the state lists more of the layout besides)."""
        p = st.get("panels") or {}
        return {k: p.get(k) for k in ("scene", "simulation", "log")}

    hidden = {"scene": "hidden", "simulation": "hidden", "log": "hidden"}
    for rnd in (1, 2):
        call("app_control", {"action": "layout", "focus": True})
        st = settle(True)
        check(st.get("focus") is True and three(st) == hidden,
              "round %d: app_control layout focus=true hides every panel" % rnd)
        call("app_control", {"action": "layout", "focus": False})
        st = settle(False)
        check(st.get("focus") is False and three(st) == three({"panels": panels0}),
              "round %d: app_control layout focus=false brings the panels back" % rnd)
    # the button is on the timeline bar, shown with a recording: run until there is one
    call("app_control", {"action": "run"})
    for _ in range(200):
        if status().get("timeline", {}).get("frames", 0) >= 2 and focus_button() is not None:
            break
        time.sleep(0.1)
    for rnd in (1, 2):
        b = focus_button()
        check(b is not None and b["name"].startswith("Focus on the working area"),
              "round %d: the button is named Focus on the working area" % rnd)
        if b is None:
            break
        call("app_ui_act", {"id": b["id"], "action": "click"})
        st = settle(True)
        check(st.get("focus") is True and three(st) == hidden,
              "round %d: the button enters the mode" % rnd)
        time.sleep(0.2)
        b = focus_button()
        check(b is not None and b["name"].startswith("Show the panels again"),
              "round %d: in the mode the button is named Show the panels again" % rnd)
        if b is None:
            break
        call("app_ui_act", {"id": b["id"], "action": "click"})
        st = settle(False)
        check(st.get("focus") is False and three(st) == three({"panels": panels0}),
              "round %d: the same button leaves the mode, the panels as they were" % rnd)
        time.sleep(0.2)
except Exception as e:  # report and fail
    check(False, "exception: %r" % (e,))
finally:
    p.kill()
    p.wait()

print("%d failure(s)" % len(failures))
if failures:
    print("".join(log[-40:]))
sys.exit(1 if failures else 0)
