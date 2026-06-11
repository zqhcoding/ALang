import net

routes = {"/echo": "Hello from GET"}
srv = net.httpServe("127.0.0.1", 18999, routes)

# Test 1: POST with headers — verify body and headers pass through
s = net.httpPost("http://127.0.0.1:18999/echo", "my_body",
                 {"Content-Type": "text/plain", "X-Test": "hello_world"})
<: s
assert(s == "my_body|X-Test:hello_world")

# Test 2: POST without X-Test header — only body echoed
s2 = net.httpPost("http://127.0.0.1:18999/echo", "hello", {"Content-Type": "text/plain"})
<: s2
assert(s2 == "hello")

# Test 3: POST without headers dict — only body echoed
s3 = net.httpPost("http://127.0.0.1:18999/echo", "no_headers")
<: s3
assert(s3 == "no_headers")

# Test 4: GET still works (no regression)
g = net.httpGet("http://127.0.0.1:18999/echo")
<: g
assert(g == "Hello from GET")

net.httpClose(srv)
<: "PASS"