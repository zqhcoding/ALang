import http

# http.serve is dual-mode full-blocking: called via co it parks the serve
# coroutine and serves in the background; the server lives until process exit
# (http.close was removed -- no server handle).
co http.serve("127.0.0.1", 18998, {"/hello": "Hello World!", "/about": "About ALang"})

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
assert(c2.result.body == "About ALang")

<: "PASS"
