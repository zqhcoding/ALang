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


# Streaming http.post with a large response body.
# Verifies the full body is reassembled across many chunks and the chunk
# callback receives the complete content (in whatever chunk sizes the parser
# delivers).

# The 320KB body is assembled through list.join, not repeated `s = s + x`
# concatenation: the quadratic-append fixture cost (~3 min under the ASan
# build for 20000 grows) starved the 240s suite budget before the streaming
# fetch ever ran. join builds the same body in ~200 ms on every build, so
# the assertions below stay byte-identical.
bigParts = []
for i : range(20000) {
    bigParts.append("0123456789ABCDEF")
}
bigBody = bigParts.join("")

function HandleRequest(req) {
    path = req["path"]
    if path == "/big" {
        return bigBody
    }
    return "Fallback"
}

function ServeTask() {
    __srv1 = http.server("127.0.0.1", 19008, HandleRequest)
    co { __srv1.serve() }
}
co ServeTask()
time.sleep(0.3)

receivedChunks = 0
receivedTotal = 0
function Cb(chunk) {
    extern receivedChunks
    extern receivedTotal
    receivedChunks = receivedChunks + 1
    receivedTotal = receivedTotal + chunk.len
    return true
}

function Fetch() {
    return http.post("http://127.0.0.1:19008/big", "", {}, Cb)
}
coFetch = co Fetch()
result = coFetch.result

<: "expected len=" + str(bigBody.len) + " got len=" + str(result.body.len)
<: "chunks=" + str(receivedChunks) + " total delivered=" + str(receivedTotal)

assert(result.body.len == bigBody.len, "full body length matches, got " + str(result.body.len))
assert(result.body == bigBody, "full body content matches")
assert(receivedTotal == bigBody.len, "callback received the complete body")
assert(receivedChunks >= 1, "received at least one chunk")

<: "PASS"