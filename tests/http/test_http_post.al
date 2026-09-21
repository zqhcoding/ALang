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


routes = {"/echo": "Hello from GET"}
# Background server (co form; no handle, no close)
__srv1 = http.server("127.0.0.1", 18999, __RouteHandler(routes))
co { __srv1.serve() }

# Test 1: POST with headers — verify body and headers pass through
function PostWithHeaders() {
    return http.post("http://127.0.0.1:18999/echo", "my_body",
                        {"Content-Type": "text/plain", "X-Test": "hello_world"})
}
c1 = co PostWithHeaders()
<: c1.result.body
assert(c1.result.body == "my_body|X-Test:hello_world")

# Test 2: POST without X-Test header — only body echoed
function PostWithoutXTest() {
    return http.post("http://127.0.0.1:18999/echo", "hello", {"Content-Type": "text/plain"})
}
c2 = co PostWithoutXTest()
<: c2.result.body
assert(c2.result.body == "hello")

# Test 3: POST without headers dict — only body echoed
function PostNoHeaders() {
    return http.post("http://127.0.0.1:18999/echo", "no_headers")
}
c3 = co PostNoHeaders()
<: c3.result.body
assert(c3.result.body == "no_headers")

# Test 4: GET still works (no regression)
function GetEcho() {
    return http.get("http://127.0.0.1:18999/echo")
}
c4 = co GetEcho()
<: c4.result.body
assert(c4.result.body == "Hello from GET")

<: "PASS"
