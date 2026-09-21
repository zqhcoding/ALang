import http
import time
import fs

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


# Repro for: http.serve (handler-function form) deadlocks the VM when the
# handler performs async native I/O such as fs.readFile.
#
# Symptom (broken): the POST to the handler never completes; the server never
# responds. If no timeout were set, the VM would hang forever.
# Expected (fixed): the handler returns the file contents and the client POST
# receives them.
#
# The client uses an explicit timeout so the test fails cleanly (with a
# diagnostic) instead of hanging when the bug is present.

response = fs.readFile("tests/http/test_http_serve_handler_fsread.al")

function HandleRequest(req) {
    p = req["path"]
    if p == "/read" {
        # Handler does async native I/O (fs.readFile dispatches to a background
        # worker and yields the coroutine).
        return fs.readFile("tests/http/test_http_serve_handler_fsread.al")
    }
    return "Fallback"
}

function ServeTask() {
    __srv1 = http.server("127.0.0.1", 19015, HandleRequest)
    co { __srv1.serve() }
}

co ServeTask()
time.sleep(0.3)

function DoPost() {
    return http.post("http://127.0.0.1:19015/read", "x", {}, timeout=2)
}

c = co DoPost()
r = c.result

if r == void {
    <: "FAIL: POST to handler with fs.readFile returned void (server deadlocked, timeout fired)"
    exit(1)
}

if r.body != response {
    <: "FAIL: POST returned unexpected body len=" + str(len(r.body))
    exit(1)
}

<: "PASS"
exit(0)
