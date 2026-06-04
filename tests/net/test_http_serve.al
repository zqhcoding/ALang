import net

srv = net.http_serve("127.0.0.1", 18997)
<: type(srv).name

s = net.http_get("http://127.0.0.1:18997/")
<: s

assert(type(s) == type("hi"))

net.http_close(srv)
<: "PASS"
