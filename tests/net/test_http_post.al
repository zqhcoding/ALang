import net

routes = {"/echo": "Hello from GET"}
srv = net.httpServe("127.0.0.1", 18999, routes)

# Test 1: POST with headers — verify body and headers pass through
function PostWithHeaders() {
    return net.httpPost("http://127.0.0.1:18999/echo", "my_body",
                        {"Content-Type": "text/plain", "X-Test": "hello_world"})
}
c1 = co PostWithHeaders()
<: c1.result
assert(c1.result == "my_body|X-Test:hello_world")

# Test 2: POST without X-Test header — only body echoed
function PostWithoutXTest() {
    return net.httpPost("http://127.0.0.1:18999/echo", "hello", {"Content-Type": "text/plain"})
}
c2 = co PostWithoutXTest()
<: c2.result
assert(c2.result == "hello")

# Test 3: POST without headers dict — only body echoed
function PostNoHeaders() {
    return net.httpPost("http://127.0.0.1:18999/echo", "no_headers")
}
c3 = co PostNoHeaders()
<: c3.result
assert(c3.result == "no_headers")

# Test 4: GET still works (no regression)
function GetEcho() {
    return net.httpGet("http://127.0.0.1:18999/echo")
}
c4 = co GetEcho()
<: c4.result
assert(c4.result == "Hello from GET")

net.httpClose(srv)
<: "PASS"