import http

# Start HTTP server on port 18997
srv = http.serve("127.0.0.1", 18997)
assert(srv != void)

# Async HTTP GET via coroutine (tests non-blocking I/O path)
function Fetch() {
    return http.get("http://127.0.0.1:18997/")
}
c = co Fetch()
resp = c.result
<: resp.body
assert(type(resp).name == "object")
assert(resp.body == "Hello from A-Lang HTTP Server\n")
assert(resp.ok == true)
assert(resp.status == 200)

http.close(srv)
<: "PASS"