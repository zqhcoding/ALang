import http

# http.serve default mode (no arg): serves "Hello from ALang HTTP Server" on /.
# Via co the server runs in the background; there is no handle (http.close
# was removed -- server lives until process exit).
co http.serve("127.0.0.1", 18997)

function Fetch() {
    return http.get("http://127.0.0.1:18997/")
}
c = co Fetch()
s = c.result
<: s.body

assert(type(s).name == "object")
<: "PASS"
