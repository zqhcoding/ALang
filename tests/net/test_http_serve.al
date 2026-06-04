import net

// Start HTTP server on port 18997
srv = net.http_serve("127.0.0.1", 18997)
<: type(srv).name

// Make self-request to the server
s = net.http_get("http://127.0.0.1:18997/")
<: s

// Double-check: type is string
assert(type(s) == type("hi"))
<: "PASS"
