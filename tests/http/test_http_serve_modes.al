# Test http.server / Server.serve / Server.stop - SPEC 12.3.3
#
# http.server(host, port, handler) is synchronous: binds and returns a handle.
# Server.serve() is dual-mode: parks the calling coroutine until stop(); a
# never-stopped server parks until process exit. Server.stop() initiates a
# graceful shutdown and returns immediately (idempotent). The old data serve
# modes (route dict / static dir / void default) are implemented with handlers
# (see __RouteHandler / __StaticHandler / __DefaultHandler).
import http
import time
import os
import fs

# --- handler recipes replacing the removed data serve modes (SPEC 12.3.3) ---

# Replicates the old route-dict serve contract: GET/HEAD/DELETE/OPTIONS
# answer the static body; POST/PUT/PATCH echo the request body with the
# X-Test header appended (the contract the route-mode tests assert).
function __RouteHandler(routes) {
    return function(req) {
        if routes.has(req["path"]) {
            m = req["method"]
            if m == "POST" || m == "PUT" || m == "PATCH" {
                result = req["body"]
                xt = req["headers"].get("X-Test", "")
                if xt != "" {
                    result = result + "|X-Test:" + xt
                }
                return result
            }
            return routes[req["path"]]
        }
        return {"status": 404, "body": "Not Found"}
    }
}

function __StaticHandler(rootDir) {
    return function(req) {
        return http.staticFile(req, rootDir)
    }
}

function __DefaultHandler(req) {
    return "Hello from ALang HTTP Server\n"
}

# --- handler recipes: route dict mode via handler (was http.serve dict mode) ---

__srv = http.server("127.0.0.1", 19130, __RouteHandler({"/test": "ok"}))
co { __srv.serve() }
time.sleep(0.2)
result = http.get("http://127.0.0.1:19130/test")
assert(result.body == "ok", "route mode body: '" + result.body + "'")
miss = http.get("http://127.0.0.1:19130/missing")
assert(miss.status == 404, "route mode miss status: " + str(miss.status))

# Port already in use: the constructor throws OSError (EADDRINUSE)
# synchronously. Direct call in main so the throw is catchable here.
try {
    http.server("127.0.0.1", 19130, __RouteHandler({"/test": "dup"}))
    assert(false, "duplicate bind on the same port should throw OSError")
} catch e : OSError {
    assert(true)
}

# --- function handler mode ---

function HandleReq(req) {
    p = req["path"]
    if p == "/hello" {
        return "hello"
    }
    return "default"
}

__srv2 = http.server("127.0.0.1", 19131, HandleReq)
co { __srv2.serve() }
time.sleep(0.2)
r2 = http.get("http://127.0.0.1:19131/hello")
assert(r2.body == "hello", "handler mode body: '" + r2.body + "'")

# --- default mode via handler (was the void arg mode) ---

__srv3 = http.server("127.0.0.1", 19132, __DefaultHandler)
co { __srv3.serve() }
time.sleep(0.2)
r3 = http.get("http://127.0.0.1:19132/")
assert(type(r3).name == "object", "default-mode GET should return a Response, got: " + type(r3).name)
assert(r3.status == 200, "default-mode status: " + str(r3.status))
assert(r3.body == "Hello from ALang HTTP Server\n", "default-mode body: '" + r3.body + "'")

# --- static dir mode via handler + http.staticFile (was the str arg mode) ---

probeFile = "/tmp/al_test_static_probe_" + str(os.pid()) + ".html"
fs.writeFile(probeFile, "static-ok")
__srv4 = http.server("127.0.0.1", 19133, __StaticHandler("/tmp"))
co { __srv4.serve() }
time.sleep(0.2)
r4 = http.get("http://127.0.0.1:19133/" + probeFile.replace("/tmp/", ""))
assert(type(r4).name == "object", "static GET should return a Response, got: " + type(r4).name)
assert(r4.status == 200 && r4.body == "static-ok", "static body: '" + r4.body + "'")
assert(r4.contentType == "text/html", "static contentType: " + r4.contentType)
# traversal attempt must be rejected (404), never served
trav = http.get("http://127.0.0.1:19133/../" + probeFile.replace("/tmp/", ""))
assert(trav.status == 404, "traversal must 404, got " + str(trav.status))
fs.removeFile(probeFile)

# --- Multiple servers on different ports in the same process ---

s5 = http.server("127.0.0.1", 19134, __RouteHandler({"/a": "a"}))
co { s5.serve() }
s6 = http.server("127.0.0.1", 19135, __RouteHandler({"/b": "b"}))
co { s6.serve() }
time.sleep(0.2)
r5 = http.get("http://127.0.0.1:19134/a")
r6 = http.get("http://127.0.0.1:19135/b")
assert(r5.body == "a", "multi-server a: '" + r5.body + "'")
assert(r6.body == "b", "multi-server b: '" + r6.body + "'")

# --- serve on port 0 (OS-assigned) -- impl-defined: may bind or reject ---
try {
    s0 = http.server("127.0.0.1", 0, __RouteHandler({"/test": "ok"}))
    co { s0.serve() }
    s0.stop()
    assert(true)
} catch e {
    assert(true)
}

# --- TypeError on bad args (SPEC 12.3.3) ---
try {
    http.server(42, 19136, HandleReq)
    assert(false, "http.server(42, ...) should throw TypeError")
} catch e : TypeError {
    assert(true)
}
try {
    http.server("127.0.0.1", "notaport", HandleReq)
    assert(false, "http.server(host, str, ...) should throw TypeError")
} catch e : TypeError {
    assert(true)
}
try {
    http.server("127.0.0.1", 19136, "notafunction")
    assert(false, "http.server with a non-function handler should throw TypeError")
} catch e : TypeError {
    assert(true)
}

# --- serve() parks the serve coroutine until stop(); stop() is graceful ---

sv = http.server("127.0.0.1", 19137, __RouteHandler({"/x": "y"}))
sc = co { sv.serve() }
time.sleep(0.2)
assert(type(sc).name == "coro", "co serve should return a coroutine handle")
assert(sc.done == false, "serve coroutine should still be serving (not done)")
rx = http.get("http://127.0.0.1:19137/x")
assert(rx.body == "y", "blocking-serve check body: '" + rx.body + "'")
sv.stop()
rw = sc.wait(5000)
assert(type(rw).name == "void", "serve coroutine result must be void, got: " + type(rw).name)
assert(sc.done == true, "serve coroutine done after stop")
# idempotent stop
sv.stop()
sv.stop()
# serve() on an already-stopped server returns immediately
rs = sv.serve()
assert(type(rs).name == "void", "serve on stopped server returns void")

# --- un-served server: stop() is pure teardown, port is released ---

s8 = http.server("127.0.0.1", 19138, HandleReq)
s8.stop()
s9 = http.server("127.0.0.1", 19138, HandleReq)
co { s9.serve() }
r9 = http.get("http://127.0.0.1:19138/rebound")
assert(r9.body == "default", "rebind after un-served stop: '" + r9.body + "'")
s9.stop()

print("test_http_serve_modes: PASS")
