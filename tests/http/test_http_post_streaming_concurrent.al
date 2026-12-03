import http
import time

# --- handler recipes replacing the removed data serve modes ---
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


# Concurrent streaming http.post requests (client side).
# Verifies the client-side streaming machinery handles multiple in-flight
# streaming POSTs: separate worker threads, separate per-request states, and
# no cross-talk between chunk callbacks. (The server-side SSE streamWrite API
# is single-stream by design, so each request targets its own server.)

chunksA = []
chunksB = []

function HandleRequestA(req) {
    if req["path"] == "/echoA" {
        return "AAAAA"
    }
    return "Fallback"
}
function HandleRequestB(req) {
    if req["path"] == "/echoB" {
        return "BBBBB"
    }
    return "Fallback"
}

function ServeTaskA() {
    __srv1 = http.server("127.0.0.1", 19006, HandleRequestA)
    co { __srv1.serve() }
}
function ServeTaskB() {
    __srv2 = http.server("127.0.0.1", 19007, HandleRequestB)
    co { __srv2.serve() }
}
co ServeTaskA()
co ServeTaskB()
time.sleep(0.3)

function CbA(chunk) {
    chunksA.push(chunk)
    return true
}
function CbB(chunk) {
    chunksB.push(chunk)
    return true
}

function FetchA() {
    return http.post("http://127.0.0.1:19006/echoA", "a", {}, CbA)
}
function FetchB() {
    return http.post("http://127.0.0.1:19007/echoB", "b", {}, CbB)
}

coA = co FetchA()
coB = co FetchB()

rA = coA.result
rB = coB.result

<: "A chunks=" + str(chunksA.len) + " body=[" + str(rA) + "]"
<: "B chunks=" + str(chunksB.len) + " body=[" + str(rB) + "]"

assert(rA.body == "AAAAA", "A returned its own body, got '" + str(rA.body) + "'")
assert(rB.body == "BBBBB", "B returned its own body, got '" + str(rB.body) + "'")
assert(chunksA.len >= 1, "A delivered at least one chunk")
assert(chunksB.len >= 1, "B delivered at least one chunk")
for c : chunksA {
    sc = str(c)
    assert(sc.contains("AAAAA") || sc == "AAAAA", "A chunk has A data")
}
for c : chunksB {
    sc = str(c)
    assert(sc.contains("BBBBB") || sc == "BBBBB", "B chunk has B data")
}

<: "PASS"