import http

routes = {"/hello": "Hello World!", "/about": "About A-Lang"}
srv = http.serve("127.0.0.1", 18998, routes)

function FetchHello() {
    return http.get("http://127.0.0.1:18998/hello")
}
c1 = co FetchHello()
<: c1.result.body
assert(c1.result.body == "Hello World!")

function FetchAbout() {
    return http.get("http://127.0.0.1:18998/about")
}
c2 = co FetchAbout()
<: c2.result.body
assert(c2.result.body == "About A-Lang")

http.close(srv)
<: "PASS"