import net

# Start a simple HTTP server
srv = net.httpServe("127.0.0.1", 18996)

# Fire multiple concurrent HTTP requests — if HTTP is truly async (non-blocking),
# all coroutines will be started before any completes, and they'll interleave.
function Fetch(path) {
    return net.httpGet("http://127.0.0.1:18996" + path)
}

c1 = co Fetch("/")
c2 = co Fetch("/")
c3 = co Fetch("/")

# Access results — all should complete successfully
r1 = c1.result
r2 = c2.result
r3 = c3.result

<: "all three concurrent requests completed"
assert(type(r1) == type("hi"))
assert(type(r2) == type("hi"))
assert(type(r3) == type("hi"))

net.httpClose(srv)
<: "PASS"