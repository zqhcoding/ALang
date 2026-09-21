import http
import time
import json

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

# Starts a background server: returns the Server handle (call .stop() to
# gracefully shut it down).
function __ServeBg(host, port, handler) {
    s = http.server(host, port, handler)
    co { s.serve() }
    return s
}


# Regression: chunkCb returning false must stop the stream IMMEDIATELY.
# A server that bursts multiple chunks before the resume drains must NOT
# deliver trailing queued chunks to chunkCb after the abort.

function Handle(req) {
    if req["path"] == "/burst" {
        return {"stream": true, "contentType": "text/event-stream"}
    }
    return "ok"
}

function ServeTask() {
    __srv1 = http.server("127.0.0.1", 19016, Handle)
    co { __srv1.serve() }
}
co ServeTask()
time.sleep(0.3)

# Shared dict so the chunkCb (running inside the co Fetch() coroutine, where
# module-level vars are COPIED) can mutate a value the main scope observes.
_state = {"count": 0}
function Cb(chunk) {
    extern _state
    _state["count"] = _state["count"] + 1
    # Abort on the very first chunk.
    return false
}

function Fetch() {
    return http.post("http://127.0.0.1:19016/burst", "", {}, Cb)
}

# Start the fetch — server enters stream mode.
fetchCo = co Fetch()
# Wait for the server to process the request and enter stream mode.
time.sleep(0.4)

# Burst-write 4 chunks in immediate succession (no sleeps between) so they
# are all queued before the VM's resume path drains them.
http.streamWrite("first\n")
http.streamWrite("second\n")
http.streamWrite("third\n")
http.streamWrite("fourth\n")
http.streamEnd()

# Let the fetch coroutine finish (the abort resume builds the partial Response).
time.sleep(0.4)
result = fetchCo.result

callCount = _state["count"]
<: "callCount=" + str(callCount) + " result=[" + str(result) + "]"

# chunkCb must have been called EXACTLY once (no trailing bursts delivered).
assert(callCount == 1, "chunkCb called " + str(callCount) + " times after abort (expected 1)")
# Abort returns the partial Response (spec sec.12.3.3): status 200, body from the
# delivered chunk(s). The four burst writes may coalesce into one TCP segment,
# so the first (only) callback invocation may already carry later frames --
# only "first" is guaranteed to be in the body.
assert(type(result).name == "object", "aborted stream should return a Response, got " + type(result).name)
assert(result.status == 200, "aborted stream status should be 200, got " + str(result.status))
assert(result.body.contains("first"), "aborted Response body should contain the delivered chunk")

<: "PASS"