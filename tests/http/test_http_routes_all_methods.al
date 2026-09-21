import http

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


# Static route mode: dict-based routes
# After fix #9, all 7 methods are registered for each route path
routes = {
    "/resource": "static content",
    "/echo": "echo base"
}
# Background server (co form; no handle)
__srv1 = http.server("127.0.0.1", 19102, __RouteHandler(routes))
co { __srv1.serve() }

# Read methods return the static body string
r1 = http.get("http://127.0.0.1:19102/resource")
assert(r1.body == "static content", "GET resource: '" + r1.body + "'")

r2 = http.get("http://127.0.0.1:19102/echo")
assert(r2.body == "echo base", "GET echo: '" + r2.body + "'")

# POST echoes body
r3 = http.post("http://127.0.0.1:19102/echo", "post_data")
assert(r3.body == "post_data", "POST echo: '" + r3.body + "'")

# PUT echoes body (same handler as POST)
r4 = http.put("http://127.0.0.1:19102/echo", "put_data")
assert(r4.body == "put_data", "PUT echo: '" + r4.body + "'")

# PATCH echoes body
r5 = http.patch("http://127.0.0.1:19102/echo", "patch_data")
assert(r5.body == "patch_data", "PATCH echo: '" + r5.body + "'")

# DELETE returns static body (read-only handler)
r6 = http.delete("http://127.0.0.1:19102/resource")
assert(r6.body == "static content", "DELETE resource: '" + r6.body + "'")

# HEAD returns void/empty (HTTP spec: no body in HEAD response)
r7 = http.head("http://127.0.0.1:19102/resource")
<: "HEAD returned typ=" + str(type(r7).name)

# OPTIONS returns static body
r8 = http.options("http://127.0.0.1:19102/resource")
assert(r8.body == "static content", "OPTIONS resource: '" + r8.body + "'")

# Verify POST on non-echo route returns body (no echo for write methods without matching handler)
# Actually with all methods registered, POST on /resource echoes body since it's registered via registerEcho
r9 = http.post("http://127.0.0.1:19102/resource", "posted")
assert(r9.body == "posted", "POST on resource echoes: '" + r9.body + "'")

<: "PASS"
