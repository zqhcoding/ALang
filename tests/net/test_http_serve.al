import net

srv = net.httpServe("127.0.0.1", 18997)
<: type(srv).name

function Fetch() {
    return net.httpGet("http://127.0.0.1:18997/")
}
c = co Fetch()
s = c.result
<: s

assert(type(s) == type("hi"))

net.httpClose(srv)
<: "PASS"