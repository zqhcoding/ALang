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


function HandleRequest(req) {
    p = req["path"]
    b = req["body"]
    if p == "/echo" {
        return "ECHO: " + b
    }
    return "OK: " + p
}

# Test 1: Static route mode — serve and close
routes = {"/hello": "Hello World!"}
# Test 1: Static route mode -- background server (co form; no handle)
__srv1 = http.server("127.0.0.1", 19104, __RouteHandler(routes))
co { __srv1.serve() }
r1 = http.get("http://127.0.0.1:19104/hello")
assert(r1.body == "Hello World!", "Route server: '" + r1.body + "'")

# Test 2: Callback mode -- direct co serve (no wrapper function needed)
__srv2 = http.server("127.0.0.1", 19105, HandleRequest)
co { __srv2.serve() }
time.sleep(0.2)

r2 = http.get("http://127.0.0.1:19105/echo")
assert(r2.body == "ECHO: ", "Callback server GET: '" + r2.body + "'")

r3 = http.post("http://127.0.0.1:19105/echo", "test_data")
assert(r3.body == "ECHO: test_data", "Callback server POST: '" + r3.body + "'")

# Thread-safe test: fire multiple concurrent requests
function Fetch(idx) {
    return http.get("http://127.0.0.1:19105/echo")
}
c1 = co Fetch(1)
c2 = co Fetch(2)
c3 = co Fetch(3)
r4 = c1.result
r5 = c2.result
r6 = c3.result
<: "concurrent OK"

# The background server lives until process exit (http.close was removed;
# coroutine cleanup runs at VM shutdown).

<: "PASS"
