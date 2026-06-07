import net

srv = net.httpServe("127.0.0.1", 18997)
<: type(srv).name

s = net.httpGet("http://127.0.0.1:18997/")
<: s

assert(type(s) == type("hi"))

net.httpClose(srv)
<: "PASS"
