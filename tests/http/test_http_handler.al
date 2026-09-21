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


function HandleRequest(req) {
    p = req["path"]
    m = req["method"]
    b = req["body"]
    if m == "GET" && p == "/hello" {
        return "Hello World!"
    }
    if m == "POST" && p == "/echo" {
        return "ECHO: " + b
    }
    if m == "GET" {
        return "OK: " + p
    }
    return "Not Found"
}

// Wrap native serve in a regular function for coroutine
function ServeTask() {
    __srv1 = http.server("127.0.0.1", 18999, HandleRequest)
    co { __srv1.serve() }
}

// Start server with handler callback in a coroutine
co ServeTask()

// Wait for server to start
time.sleep(0.1)

// Test GET /hello
result1 = http.get("http://127.0.0.1:18999/hello")
<: result1.body
assert(result1.body == "Hello World!")

// Test GET /other
result2 = http.get("http://127.0.0.1:18999/other")
<: result2.body
assert(result2.body == "OK: /other")

// Test POST /echo
result3 = http.post("http://127.0.0.1:18999/echo", "test body")
<: result3.body
assert(result3.body == "ECHO: test body")

// Test POST without matching path (falls through to "Not Found")
result4 = http.post("http://127.0.0.1:18999/unknown", "")
<: result4.body
assert(result4.body == "Not Found")

<: "PASS"
