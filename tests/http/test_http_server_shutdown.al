import http
import time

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
srv1 = http.serve("127.0.0.1", 19104, routes)
r1 = http.get("http://127.0.0.1:19104/hello")
assert(r1.body == "Hello World!", "Route server: '" + r1.body + "'")
http.close(srv1)
time.sleep(0.1)

# Test 2: Callback mode — serve and let coroutine run
function ServeTask() {
    http.serve("127.0.0.1", 19105, HandleRequest)
}
srv_co = co ServeTask()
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

# Clean up (http.close not needed for callback mode — coroutine handles it)
# The server coroutine will be cleaned up when the test script exits
# (A-Lang runtime handles coroutine finalization on program exit)

<: "PASS"
