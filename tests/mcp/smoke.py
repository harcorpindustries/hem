"""Smoke test of the hem-mcp program: stdio framing and the HTTP transport.

usage: smoke.py HEM_MCP OUT_DIR
Standard library only.
"""
import json
import os
import re
import socket
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request

exe, out_dir = sys.argv[1], sys.argv[2]
os.makedirs(out_dir, exist_ok=True)
failures = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        failures.append(what)


def stdio():
    p = subprocess.Popen([exe, "--backend", "cpu", "--out-dir", out_dir], stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, bufsize=1)
    next_id = [0]

    def send(method, params=None, notify=False):
        msg = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            msg["params"] = params
        if not notify:
            next_id[0] += 1
            msg["id"] = next_id[0]
        p.stdin.write(json.dumps(msg) + "\n")
        p.stdin.flush()
        if notify:
            return None
        while True:
            line = p.stdout.readline()
            if not line:
                raise RuntimeError("hem-mcp closed stdout")
            m = json.loads(line)  # every line must be one JSON message
            if m.get("id") == next_id[0] and "method" not in m:
                return m

    def call(name, args):
        r = send("tools/call", {"name": name, "arguments": args})
        res = r.get("result", {})
        return res, res.get("structuredContent", {})

    r = send("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                            "clientInfo": {"name": "smoke", "version": "1"}})
    check(r["result"]["serverInfo"]["name"] == "hem", "stdio: initialize")
    send("notifications/initialized", notify=True)
    tools = send("tools/list", {})["result"]["tools"]
    check(len(tools) >= 30, "stdio: %d tools" % len(tools))
    res, d = call("scene_open", {"example": "dipole_freespace"})
    check(not res.get("isError") and d.get("scene") == "s1", "stdio: open example")
    res, d = call("run", {"steps": 40})
    check(d.get("state") == "paused" and d.get("steps_done") == 40, "stdio: run 40 steps")
    res, d = call("field_slice", {"component": "E", "file": "smoke_slice.png"})
    kinds = [b["type"] for b in res.get("content", [])]
    check("image" in kinds and "resource_link" in kinds, "stdio: field picture and file link")
    check(os.path.isfile(d.get("image", {}).get("file", "")), "stdio: picture file written")
    p.stdin.close()
    code = p.wait(timeout=120)
    check(code == 0, "stdio: clean exit on end of input (%d)" % code)


def http():
    p = subprocess.Popen([exe, "--backend", "cpu", "--out-dir", out_dir, "--http", "0",
                          "--token", "secret-token"], stderr=subprocess.PIPE, text=True)
    port = None
    t_end = time.time() + 60
    while time.time() < t_end and port is None:
        line = p.stderr.readline()
        m = re.search(r"127\.0\.0\.1:(\d+)/mcp", line)
        if m:
            port = int(m.group(1))
    # keep draining the log so the server never blocks on a full pipe
    threading.Thread(target=lambda: [None for _ in p.stderr], daemon=True).start()
    check(port is not None, "http: listening")
    if port is None:
        p.kill()
        return
    url = "http://127.0.0.1:%d/mcp" % port

    def post(body, accept="application/json, text/event-stream", token="secret-token", origin=None, host=None):
        req = urllib.request.Request(url, data=json.dumps(body).encode(), method="POST")
        req.add_header("Content-Type", "application/json")
        req.add_header("Accept", accept)
        if token:
            req.add_header("Authorization", "Bearer " + token)
        if origin:
            req.add_header("Origin", origin)
        if host:
            req.add_header("Host", host)
        try:
            with urllib.request.urlopen(req, timeout=120) as resp:
                return resp.status, resp.headers.get("Content-Type", ""), resp.read().decode()
        except urllib.error.HTTPError as e:
            return e.code, "", ""

    init = {"jsonrpc": "2.0", "id": 1, "method": "initialize",
            "params": {"protocolVersion": "2025-06-18", "capabilities": {},
                       "clientInfo": {"name": "smoke", "version": "1"}}}
    status, ctype, body = post(init)
    check(status == 200 and "text/event-stream" in ctype, "http: event stream answer")
    events = [json.loads(l[6:]) for l in body.splitlines() if l.startswith("data: ")]
    check(len(events) == 1 and events[0]["result"]["serverInfo"]["name"] == "hem",
          "http: initialize over SSE")
    status, ctype, body = post({"jsonrpc": "2.0", "id": 2, "method": "ping"},
                               accept="application/json")
    check(status == 200 and json.loads(body).get("id") == 2, "http: plain JSON answer")
    status, _, _ = post({"jsonrpc": "2.0", "method": "notifications/initialized"})
    check(status == 202, "http: notification accepted (202)")
    status, _, _ = post({"jsonrpc": "2.0", "id": 3, "method": "ping"}, token="wrong")
    check(status == 401, "http: wrong token refused")
    status, _, _ = post({"jsonrpc": "2.0", "id": 40, "method": "ping"},
                        host="evil.example:%d" % port)
    check(status == 403, "http: foreign Host refused (DNS rebinding)")
    # Content-Length as the last header must still be read
    raw = json.dumps({"jsonrpc": "2.0", "id": 41, "method": "ping"}).encode()
    with socket.create_connection(("127.0.0.1", port), timeout=30) as sk:
        sk.sendall(b"POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                   b"Authorization: Bearer secret-token\r\nAccept: application/json\r\n"
                   b"Content-Type: application/json\r\nContent-Length: %d\r\n\r\n" % len(raw)
                   + raw)
        reply = b""
        while True:
            chunk = sk.recv(65536)
            if not chunk:
                break
            reply += chunk
    check(reply.startswith(b"HTTP/1.1 200") and b'"id":41' in reply,
          "http: Content-Length as the last header")
    status, _, _ = post({"jsonrpc": "2.0", "id": 4, "method": "ping"},
                        origin="http://evil.example")
    check(status == 403, "http: foreign origin refused")
    run = {"jsonrpc": "2.0", "id": 5, "method": "tools/call",
           "params": {"name": "scene_open", "arguments": {"example": "pec_cavity"}}}
    status, _, body = post(run)
    events = [json.loads(l[6:]) for l in body.splitlines() if l.startswith("data: ")]
    check(status == 200 and events and events[-1]["result"]["structuredContent"]["scene"] == "s1",
          "http: tool call")
    run = {"jsonrpc": "2.0", "id": 6, "method": "tools/call",
           "params": {"name": "run", "arguments": {}, "_meta": {"progressToken": 7}}}
    status, _, body = post(run)
    events = [json.loads(l[6:]) for l in body.splitlines() if l.startswith("data: ")]
    progress = [e for e in events if e.get("method") == "notifications/progress"]
    check(status == 200 and progress and events[-1].get("id") == 6
          and events[-1]["result"]["structuredContent"]["state"] == "done",
          "http: run streams progress, then the result")
    p.kill()
    p.wait()


def http_default_token():
    """Without --token the server makes one up, prints it and refuses requests without it."""
    p = subprocess.Popen([exe, "--backend", "cpu", "--out-dir", out_dir, "--http", "0"],
                         stderr=subprocess.PIPE, text=True)
    port = tok = None
    t_end = time.time() + 60
    while time.time() < t_end and (port is None or tok is None):
        line = p.stderr.readline()
        if not line:
            break
        m = re.search(r"token ([0-9a-f]{32})", line)
        if m:
            tok = m.group(1)
        m = re.search(r"127\.0\.0\.1:(\d+)/mcp", line)
        if m:
            port = int(m.group(1))
    threading.Thread(target=lambda: [None for _ in p.stderr], daemon=True).start()
    check(port is not None and tok is not None, "http: a token is made up and printed")
    if port is not None:
        url = "http://127.0.0.1:%d/mcp" % port
        body = json.dumps({"jsonrpc": "2.0", "id": 1, "method": "ping"}).encode()
        req = urllib.request.Request(url, data=body, method="POST")
        req.add_header("Content-Type", "application/json")
        req.add_header("Accept", "application/json")
        try:
            urllib.request.urlopen(req, timeout=30)
            code = 200
        except urllib.error.HTTPError as e:
            code = e.code
        check(code == 401, "http: no token refused by default")
    p.kill()
    p.wait()


stdio()
http()
http_default_token()
print("%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
