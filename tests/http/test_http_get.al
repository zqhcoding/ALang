import http

# Start HTTP server on port 18997 in the background.
# http.serve via co parks the serve coroutine; no handle is returned
# (http.close was removed -- server lives until process exit).
co http.serve("127.0.0.1", 18995)

# Async HTTP GET via coroutine (tests non-blocking I/O path)
function Fetch() {
    return http.get("http://127.0.0.1:18995/")
}
c = co Fetch()
resp = c.result
<: resp.body
assert(type(resp).name == "object")
assert(resp.body == "Hello from ALang HTTP Server\n")
assert(resp.ok == true)
assert(resp.status == 200)

<: "PASS"
