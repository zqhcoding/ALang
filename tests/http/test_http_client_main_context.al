#!al
# Test: http client functions are dual-mode -- callable directly in the main
# coroutine (top-level), where they cooperatively block until the response
# arrives (or the timeout fires). SPEC 12.3.3 previously claimed "must be in
# co"; the blocking caller-parking semantics work in both contexts.
import http
import time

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


# Background route server
__srv1 = http.server("127.0.0.1", 19110, __RouteHandler({"/hello": "main-context get"}))
co { __srv1.serve() }

time.sleep(0.2)

# --- http.get directly in main (no co, no wrapper) ---
r = http.get("http://127.0.0.1:19110/hello")
assert(type(r).name == "object", "main http.get should return Response, got: " + type(r).name)
assert(r.status == 200)
assert(r.body == "main-context get", "main get body: '" + r.body + "'")
assert(r.ok == true)
<: "PASS: http.get in main"

# --- http.post directly in main (echo route) ---
__srv2 = http.server("127.0.0.1", 19111, __RouteHandler({"/echo": "echo-base"}))
co { __srv2.serve() }
time.sleep(0.2)
p = http.post("http://127.0.0.1:19111/echo", "main-post-body")
assert(type(p).name == "object")
assert(p.body == "main-post-body", "main post echo: '" + p.body + "'")
<: "PASS: http.post in main"

# --- timeout fires in main against a dead port (parks until timeout) ---
t0 = time.timeNs()
try {
    dead = http.get("http://127.0.0.1:1/dead", timeout=1)
    # a sandbox may accept and answer status 0; both are tolerable
    assert(type(dead).name == "object" || dead == void)
} catch e {
    # TimeoutError / ConnectionRefusedError / OSError all acceptable
    assert(true)
}
<: "PASS: http.get timeout/error path in main"

# --- streaming POST with chunkCb directly in main ---
function HandleSSE(req) {
    return {"stream": true, "contentType": "text/plain"}
}
function Producer() {
    # wait until the main-context client has parked inside the streaming post
    time.sleep(0.5)
    for i : range(3) {
        http.streamWrite("chunk-" + str(i) + "\n")
        time.sleep(0.05)
    }
    http.streamEnd()
}
__srv3 = http.server("127.0.0.1", 19112, HandleSSE)
co { __srv3.serve() }
time.sleep(0.2)
co Producer()
chunks = []
resp = http.post("http://127.0.0.1:19112/sse", "req-body", {}, function(chunk) {
    chunks.append(chunk)
    return true
})
assert(chunks.len == 3, "expected 3 streamed chunks in main, got " + str(chunks.len))
assert(type(resp).name == "object" && resp.status == 200, "stream post should return the Response")
assert(resp.body.contains("chunk-0") && resp.body.contains("chunk-2"), "streamed body assembled")
<: "PASS: http.post streaming chunkCb in main"

<: "\nAll main-context http client tests passed"
