import net

routes = {"/hello": "Hello World!", "/about": "About A-Lang"}
srv = net.httpServe("127.0.0.1", 18998, routes)

s = net.httpGet("http://127.0.0.1:18998/hello")
<: s
assert(s == "Hello World!")

s2 = net.httpGet("http://127.0.0.1:18998/about")
<: s2
assert(s2 == "About A-Lang")

net.httpClose(srv)
<: "PASS"