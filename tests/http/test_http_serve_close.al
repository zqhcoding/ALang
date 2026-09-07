# Test http.serve and http.close - SPEC 12.3.3
# All serve modes return a closeable handle except handler mode (never
# returns; its server dies with the process), so we exercise close on the
# ptr-returning variants.
import http
import time

# --- serve with route dict (sync, no coroutine needed) ---

srv1 = http.serve("127.0.0.1", 19130, {"/test": "ok"})
assert(srv1 != void)
time.sleep(0.1)
result = http.get("http://127.0.0.1:19130/test")
assert(result.body == "ok")
http.close(srv1)
time.sleep(0.1)

# After close, requests fail with a typed network error (SPEC §12.3.3)
try {
    http.get("http://127.0.0.1:19130/test")
    assert(false, "request after close should fail")
} catch e : ConnectionRefusedError {
    assert(true)
} catch e : OSError {
    assert(true)
}
time.sleep(0.1)

# --- serve with function handler (must be wrapped in coroutine) ---

function HandleReq(req) {
    p = req["path"]
    if p == "/hello" {
        return "hello"
    }
    return "default"
}

function ServeTask() {
    http.serve("127.0.0.1", 19131, HandleReq)
}

co ServeTask()
time.sleep(0.2)
r2 = http.get("http://127.0.0.1:19131/hello")
assert(r2.body == "hello")

# (cannot easily close the coroutine-started server; let it exit)

# --- serve with no arg (default mode) ---

srv3 = http.serve("127.0.0.1", 19132)
time.sleep(0.1)
r3 = http.get("http://127.0.0.1:19132/")
# Default mode returns "Hello from A-Lang HTTP Server" (SPEC §12.3.3)
assert(type(r3).name == "object", "default-mode GET should return a Response, got: " + type(r3).name)
http.close(srv3)
time.sleep(0.1)

# --- serve with string arg (static dir mode) ---

srv4 = http.serve("127.0.0.1", 19133, "/tmp")
time.sleep(0.1)
# Request to /tmp dir (may return directory listing or 404 — both a Response)
r4 = http.get("http://127.0.0.1:19133/")
assert(type(r4).name == "object", "static-dir GET should return a Response, got: " + type(r4).name)
http.close(srv4)
time.sleep(0.1)

# --- Multiple servers on different ports ---

srv5 = http.serve("127.0.0.1", 19134, {"/a": "a"})
srv6 = http.serve("127.0.0.1", 19135, {"/b": "b"})
time.sleep(0.1)
r5 = http.get("http://127.0.0.1:19134/a")
r6 = http.get("http://127.0.0.1:19135/b")
assert(r5.body == "a")
assert(r6.body == "b")
http.close(srv5)
http.close(srv6)
time.sleep(0.1)

# --- serve on port 0 (OS-assigned) — impl-defined ---
try {
    srv0 = http.serve("127.0.0.1", 0, {"/test": "ok"})
    if srv0 != void {
        http.close(srv0)
    }
} catch e {
    assert(true)
}

print("test_http_serve_close: PASS")
