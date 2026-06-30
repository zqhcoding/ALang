import http

# Start HTTP server on port 18997
srv = http.serve("127.0.0.1", 18997)
assert(srv != void)

# Async HTTP GET via coroutine (tests non-blocking I/O path)
function Fetch() {
    return http.get("http://127.0.0.1:18997/")
}
c = co Fetch()
result = c.result
<: result
assert(type(result) == type("hi"))
assert(result == "Hello from A-Lang HTTP Server\n")

http.close(srv)
<: "PASS"