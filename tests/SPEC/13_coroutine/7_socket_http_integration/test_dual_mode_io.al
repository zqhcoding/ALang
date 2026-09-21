#!al
# SPEC §13.7: dual-mode blocking I/O semantics -- same function, blocking
# behavior decided by the calling context (main coroutine vs co).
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


# --- Setup: background route server (co serve parks the serve coroutine) ---
__srv1 = http.server("127.0.0.1", 19140, __RouteHandler({"/hello": "dual-mode-ok"}))
co { __srv1.serve() }
time.sleep(0.2)

# --- Claim 1: main coroutine cooperatively blocks until the response ---
r = http.get("http://127.0.0.1:19140/hello")
assert(type(r).name == "object", "main-context http.get should return Response, got: " + type(r).name)
assert(r.body == "dual-mode-ok", "main get body: '" + r.body + "'")

# --- Claim 2: co context yields; main coroutine keeps running meanwhile ---
progress = 0
function Fetch() {
    return http.get("http://127.0.0.1:19140/hello")
}
function Bump() {
    extern progress
    for i : range(20) {
        progress = progress + 1
        time.sleep(0.001)
    }
}
cf = co Fetch()
cb = co Bump()
bumped = cb.result
assert(progress >= 20, "sibling co should progress while fetch co is parked, got " + str(progress))
resp = cf.result
assert(resp.body == "dual-mode-ok", "co fetch body: '" + resp.body + "'")

# --- Claim 3: serve is 全阻塞 in co (never completes) while main continues ---
__srv2 = http.server("127.0.0.1", 19141, __RouteHandler({"/x": "y"}))
sv = co { __srv2.serve() }
time.sleep(0.2)
assert(type(sv).name == "coro", "co http.serve returns a coroutine handle")
assert(sv.done == false, "serve coroutine stays WAITING (never completes)")
rx = http.get("http://127.0.0.1:19141/x")
assert(rx.body == "y", "background serve should answer while main continues")

<: "PASS: §13.7 dual-mode blocking I/O semantics"
