import net

routes = {"/hello": "Hello World!", "/about": "About A-Lang"}
srv = net.httpServe("127.0.0.1", 18998, routes)

function FetchHello() {
    return net.httpGet("http://127.0.0.1:18998/hello")
}
c1 = co FetchHello()
<: c1.result
assert(c1.result == "Hello World!")

function FetchAbout() {
    return net.httpGet("http://127.0.0.1:18998/about")
}
c2 = co FetchAbout()
<: c2.result
assert(c2.result == "About A-Lang")

net.httpClose(srv)
<: "PASS"