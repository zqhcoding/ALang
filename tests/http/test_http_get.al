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


# Start HTTP server on port 18997 in the background.
# http.serve via co parks the serve coroutine; no handle is returned
# (http.close was removed -- server lives until process exit).
__srv1 = http.server("127.0.0.1", 18995, __DefaultHandler)
co { __srv1.serve() }

# Async HTTP GET via coroutine (tests non-blocking I/O path)
function Fetch() {
    return http.get("http://127.0.0.1:18995/")
}
c = co Fetch()
resp = c.result
<: resp.body
assert(type(resp).name == "object")
assert(resp.body == "Hello from ALang HTTP Server\n")
assert(resp.ok == true)
assert(resp.status == 200)

<: "PASS"
