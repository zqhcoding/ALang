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

# Starts a background server: returns the Server handle (call .stop() to
# gracefully shut it down).
function __ServeBg(host, port, handler) {
    s = http.server(host, port, handler)
    co { s.serve() }
    return s
}


received = []

function HandleRequest(req) {
    path = req["path"]
    if path == "/stream" {
        st = req["stream"]
        co {
            st.write("aaa")
            time.sleep(0.05)
            st.write("bbb")
            time.sleep(0.05)
            st.write("ccc")
            st.end()
        }
        return {"stream": true, "contentType": "text/plain"}
    }
    if path == "/stream2" {
        st = req["stream"]
        co {
            st.write("hello")
            time.sleep(0.05)
            st.write("world")
            st.end()
        }
        return {"stream": true, "contentType": "text/plain"}
    }
    return "Echo: " + req["body"]
}

function ServeTask() {
    __srv1 = http.server("127.0.0.1", 19005, HandleRequest)
    co { __srv1.serve() }
}
co ServeTask()
time.sleep(0.3)

# --- Test 1: abort contract ---
# chunkCb returns false on the 2nd chunk -> stream aborted early
aborted = false
function AbortCb(chunk) {
    received.push(chunk)
    if received.len == 2 {
        return false
    }
    return true
}

function FetchAbort() {
    result = http.post("http://127.0.0.1:19005/stream", "x", {}, AbortCb)
    return result
}
coAbort = co FetchAbort()

r1 = coAbort.wait(10000)
<: "abort test: received=" + str(received.len) + " result=[" + str(r1) + "]"
assert(received.len >= 2, "abort: received at least 2 chunks")
assert(received.len < 4, "abort: did not receive all chunks (stopped early)")
# Abort returns the partial Response (spec sec.12.3.3): status 200, body limited
# to the chunks delivered before the abort ("aaa" + "bbb", never "ccc").
assert(type(r1).name == "object", "abort: expected a Response, got " + type(r1).name)
assert(r1.status == 200, "abort: expected status 200, got " + str(r1.status))
assert(r1.body.contains("aaa") && r1.body.contains("bbb"), "abort: body should contain delivered chunks")
assert(!r1.body.contains("ccc"), "abort: body must not contain the undelivered chunk")

# --- Test 2: non-streaming backward compat ---
received2 = []
function OkCb(chunk) {
    received2.push(chunk)
    return true
}
function FetchOk() {
    result = http.post("http://127.0.0.1:19005/stream2", "x", {}, OkCb)
    return result
}

coOk = co FetchOk()
r2 = coOk.wait(10000)
<: "ok test: chunks=" + str(received2.len) + " result=[" + str(r2) + "]"
assert(received2.len >= 2, "ok: received chunks")
assert(r2.body.contains("hello"), "ok: body contains hello")
assert(r2.body.contains("world"), "ok: body contains world")
isObj = (type(r2).name == "object")
assert(isObj, "ok: returned a Response, got " + type(r2).name)

# --- Test 3: error case (connection refused) throws ConnectionRefusedError ---
# SPEC 12.3.3: transport failures before any response head throw the mapped
# typed exception (never a silent void).
function FetchErr() {
    result = http.post("http://127.0.0.1:19999/nope", "x", {}, OkCb)
    return result
}
coErr = co FetchErr()
threw = false
try {
    r3 = coErr.result
} catch e : ConnectionRefusedError {
    threw = true
}
assert(threw, "err: connection refused must throw ConnectionRefusedError (SPEC 12.3.3)")

<: "PASS"