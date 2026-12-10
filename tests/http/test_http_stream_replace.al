import http
import time

# --- handler recipes replacing the removed data serve modes ---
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


# Test: multiple SSE streams run CONCURRENTLY (per-request context; the old
# global single-stream behavior - a new stream replacing the previous one -
# is gone). Each request owns its stream handle and the payloads must not
# cross streams.

function HandleRequest(req) {
    path = req["path"]
    st = void
    if path == "/streamA" {
        st = req["stream"]
        co {
            i = 0
            while i < 5 {
                st.write("A" + str(i))
                time.sleep(0.03)
                i = i + 1
            }
            st.end()
        }
        return {"stream": true, "contentType": "text/event-stream; charset=utf-8"}
    }
    if path == "/streamB" {
        st = req["stream"]
        co {
            i = 0
            while i < 5 {
                st.write("B" + str(i))
                time.sleep(0.03)
                i = i + 1
            }
            st.end()
        }
        return {"stream": true, "contentType": "text/event-stream; charset=utf-8"}
    }
    if path == "/normal" {
        return "Normal response"
    }
    return "Fallback"
}

function ServeTask() {
    __srv1 = http.server("127.0.0.1", 19103, HandleRequest)
    co { __srv1.serve() }
}

co ServeTask()
time.sleep(0.2)

# Test 1: Normal response still works
r1 = http.get("http://127.0.0.1:19103/normal")
assert(r1.body == "Normal response", "Normal: '" + r1.body + "'")

# Test 2: two concurrent SSE streams; each client receives exactly its own
# stream's events.
function FetchStreamA() {
    return http.get("http://127.0.0.1:19103/streamA")
}
function FetchStreamB() {
    return http.get("http://127.0.0.1:19103/streamB")
}
coA = co FetchStreamA()
coB = co FetchStreamB()

rA = coA.wait(10000)
rB = coB.wait(10000)

i = 0
while i < 5 {
    assert(rA.body.contains("A" + str(i)), "streamA contains A" + str(i) + ", got [" + rA.body + "]")
    assert(rB.body.contains("B" + str(i)), "streamB contains B" + str(i) + ", got [" + rB.body + "]")
    i = i + 1
}
assert(!rA.body.contains("B0"), "streamA must not receive streamB data")
assert(!rB.body.contains("A0"), "streamB must not receive streamA data")

# Test 3: normal responses still work after concurrent streams
r3 = http.get("http://127.0.0.1:19103/normal")
assert(r3.body == "Normal response", "Normal after streams: '" + r3.body + "'")

<: "PASS"
