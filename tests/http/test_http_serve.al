import http

srv = http.serve("127.0.0.1", 18997)
<: type(srv).name

function Fetch() {
    return http.get("http://127.0.0.1:18997/")
}
c = co Fetch()
s = c.result
<: s

assert(type(s) == type("hi"))

http.close(srv)
<: "PASS"