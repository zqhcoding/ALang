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


# Start a simple HTTP server in the background (co: parks the serve coroutine)
__srv1 = http.server("127.0.0.1", 18996, __DefaultHandler)
co { __srv1.serve() }

# Fire multiple concurrent HTTP requests — if HTTP is truly async (non-blocking),
# all coroutines will be started before any completes, and they'll interleave.
function Fetch(path) {
    return http.get("http://127.0.0.1:18996" + path)
}

c1 = co Fetch("/")
c2 = co Fetch("/")
c3 = co Fetch("/")

# Access results — all should complete successfully
r1 = c1.result
r2 = c2.result
r3 = c3.result

<: "all three concurrent requests completed"
assert(type(r1).name == "object")
assert(type(r2).name == "object")
assert(type(r3).name == "object")

<: "PASS"
