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


# Backward compatibility for http.post:
# 1. 3-arg call (no chunk callback) still returns the full body.
# 2. 4th arg that is not a function is ignored (behaves like 3-arg).
# 3. 3-arg and 4-arg (chunkCb) calls return identical bodies.

function HandleRequest(req) {
    return "hello backward compat"
}

function ServeTask() {
    __srv1 = http.server("127.0.0.1", 19014, HandleRequest)
    co { __srv1.serve() }
}
co ServeTask()
time.sleep(0.3)

# --- 1. Plain 3-arg post ---
r1 = http.post("http://127.0.0.1:19014/a", "req", {})
<: "3-arg: [" + str(r1) + "]"
assert(type(r1).name == "object", "3-arg returns Response")
assert(r1.body == "hello backward compat", "3-arg returns full body, got [" + str(r1.body) + "]")

# --- 2. 4th arg not a function is ignored ---
r2 = http.post("http://127.0.0.1:19014/b", "req", {}, "not-a-function")
<: "4th-not-func: [" + str(r2) + "]"
assert(type(r2).name == "object", "non-function 4th arg returns Response")
assert(r2.body == "hello backward compat", "non-function 4th arg returns full body")

# --- 3. 3-arg and streaming 4-arg return identical bodies ---
chunks = 0
function Cb(chunk) {
    extern chunks
    chunks = chunks + 1
    return true
}
function FetchCb() {
    return http.post("http://127.0.0.1:19014/c", "req", {}, Cb)
}
r3 = (co FetchCb()).result
<: "4-arg: [" + str(r3) + "] chunks=" + str(chunks)
assert(type(r3).name == "object", "4-arg returns Response")
assert(r3.body == "hello backward compat", "4-arg returns full body")
assert(chunks >= 1, "4-arg delivered chunks")

# Headers still work with the streaming overload.
headers = {"X-Test": "backwards"}
function FetchHdr() {
    return http.post("http://127.0.0.1:19014/d", "req", headers, Cb)
}
r4 = (co FetchHdr()).result
assert(r4.body == "hello backward compat", "4-arg with headers returns full body")

<: "PASS"