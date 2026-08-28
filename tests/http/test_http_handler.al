import http
import time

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
    http.serve("127.0.0.1", 18999, HandleRequest)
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
