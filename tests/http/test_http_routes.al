import http

routes = {"/hello": "Hello World!", "/about": "About A-Lang"}
srv = http.serve("127.0.0.1", 18998, routes)

function FetchHello() {
    return http.get("http://127.0.0.1:18998/hello")
}
c1 = co FetchHello()
<: c1.result
assert(c1.result == "Hello World!")

function FetchAbout() {
    return http.get("http://127.0.0.1:18998/about")
}
c2 = co FetchAbout()
<: c2.result
assert(c2.result == "About A-Lang")

http.close(srv)
<: "PASS"