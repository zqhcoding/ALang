# Test http.serve dual-mode semantics - SPEC 12.3.3
# http.serve is dual-mode FULL-BLOCKING in every arg mode (fn/str/dict/void):
# - top-level (main coroutine): parks main and serves until the process exits
# - co context: parks the serve coroutine and serves in the background
# There is no server handle and http.close no longer exists (removed with the
# ptr-returning form); servers live until process exit.
import http
import time

# --- route dict mode via co (background) ---

co http.serve("127.0.0.1", 19130, {"/test": "ok"})
time.sleep(0.2)
result = http.get("http://127.0.0.1:19130/test")
assert(result.body == "ok", "route mode body: '" + result.body + "'")

# Port already in use: the second serve throws OSError (EADDRINUSE) in the
# calling context. Direct call in main so the throw is catchable here.
try {
    http.serve("127.0.0.1", 19130, {"/test": "dup"})
    assert(false, "duplicate serve on the same port should throw OSError")
} catch e : OSError {
    assert(true)
}

# --- function handler mode via co (background) ---

function HandleReq(req) {
    p = req["path"]
    if p == "/hello" {
        return "hello"
    }
    return "default"
}

co http.serve("127.0.0.1", 19131, HandleReq)
time.sleep(0.2)
r2 = http.get("http://127.0.0.1:19131/hello")
assert(r2.body == "hello", "handler mode body: '" + r2.body + "'")

# --- default mode (no arg) via co ---

co http.serve("127.0.0.1", 19132)
time.sleep(0.2)
r3 = http.get("http://127.0.0.1:19132/")
# Default mode returns "Hello from ALang HTTP Server" (SPEC section 12.3.3)
assert(type(r3).name == "object", "default-mode GET should return a Response, got: " + type(r3).name)
assert(r3.status == 200, "default-mode status: " + str(r3.status))

# --- static dir mode via co ---

co http.serve("127.0.0.1", 19133, "/tmp")
time.sleep(0.2)
# Request to /tmp dir (may return directory listing or 404 - both a Response)
r4 = http.get("http://127.0.0.1:19133/")
assert(type(r4).name == "object", "static-dir GET should return a Response, got: " + type(r4).name)

# --- Multiple servers on different ports in the same process ---

co http.serve("127.0.0.1", 19134, {"/a": "a"})
co http.serve("127.0.0.1", 19135, {"/b": "b"})
time.sleep(0.2)
r5 = http.get("http://127.0.0.1:19134/a")
r6 = http.get("http://127.0.0.1:19135/b")
assert(r5.body == "a", "multi-server a: '" + r5.body + "'")
assert(r6.body == "b", "multi-server b: '" + r6.body + "'")

# --- serve on port 0 (OS-assigned) -- impl-defined: may bind or reject ---
try {
    co http.serve("127.0.0.1", 0, {"/test": "ok"})
    assert(true)
} catch e {
    assert(true)
}

# --- TypeError on bad args (SPEC 12.3.3) ---
try {
    http.serve(42, 19136)
    assert(false, "http.serve(42, ...) should throw TypeError")
} catch e : TypeError {
    assert(true)
}
try {
    http.serve("127.0.0.1", "notaport")
    assert(false, "http.serve(host, str) should throw TypeError")
} catch e : TypeError {
    assert(true)
}

# --- serve is full-blocking: co serve returns a coroutine handle and the
# calling coroutine continues; the serve coroutine stays WAITING forever ---
sv = co http.serve("127.0.0.1", 19137, {"/x": "y"})
time.sleep(0.2)
assert(type(sv).name == "coro", "co http.serve should return a coroutine handle")
assert(sv.done == false, "serve coroutine should still be serving (not done)")
rx = http.get("http://127.0.0.1:19137/x")
assert(rx.body == "y", "blocking-serve check body: '" + rx.body + "'")

print("test_http_serve_modes: PASS")
