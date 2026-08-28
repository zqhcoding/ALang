import http

srv = http.serve("127.0.0.1", 18997)
<: type(srv).name

function Fetch() {
    return http.get("http://127.0.0.1:18997/")
}
c = co Fetch()
s = c.result
<: s.body

assert(type(s).name == "object")

http.close(srv)
<: "PASS"