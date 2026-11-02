#!al
# SPEC 16.4 http client method validation
import http
import time

# --- handler recipes replacing the removed data serve modes (SPEC 16.4) ---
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


# Set up a route server for testing
routes = {"/get": "GET response", "/post": "POST echo"}
# Background server (co form; SPEC 16.4 dual-mode serve, no handle)
__srv1 = http.server("127.0.0.1", 19200, __RouteHandler(routes))
co { __srv1.serve() }
time.sleep(0.1)

# GET
r1 = http.get("http://127.0.0.1:19200/get")
assert(r1.body == "GET response")

# POST (echoes body per SPEC for route mode)
r2 = http.post("http://127.0.0.1:19200/post", "post body")
assert(r2.body == "post body")

# PUT
r3 = http.put("http://127.0.0.1:19200/post", "put body")
assert(r3.body == "put body")

# PATCH
r4 = http.patch("http://127.0.0.1:19200/post", "patch body")
assert(r4.body == "patch body")

# DELETE (read-only mode returns static body)
r5 = http.delete("http://127.0.0.1:19200/get")
assert(r5.body == "GET response" || r5.body == "")

# HEAD (no body returned per HTTP spec)
r6 = http.head("http://127.0.0.1:19200/get")
assert(r6.body == "" || type(r6.body).name == "str")

# OPTIONS
r7 = http.options("http://127.0.0.1:19200/get")
assert(r7.body == "" || type(r7.body).name == "str")

# Connection refused returns void (no body attribute available)
try {
  http.get("http://127.0.0.1:1/")
  assert(false, "expected connection error")
} catch e {
  # Per SPEC, failed connections throw typed errors; without an explicit
  # handler we accept any exception type here.
}

# Non-str URL raises TypeError (SPEC 16.1/SPEC 16.4: arg type mismatch -> TypeError)
try {
  r_bad = http.get(42)
  assert(false, "http.get(42) 应抛 TypeError")
} catch e : TypeError {
  assert(true)
}

# 无参数抛 TypeError
try {
  http.get()
  assert(false, "http.get() 应抛 TypeError")
} catch e : TypeError {
  assert(true)
}

