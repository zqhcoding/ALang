import http

routes = {"/echo": "Hello from GET"}
# Background server (co form; no handle, no close)
co http.serve("127.0.0.1", 18999, routes)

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
