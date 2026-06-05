import net

routes = {"/hello": "Hello World!", "/about": "About A-Lang"}
srv = net.http_serve("127.0.0.1", 18998, routes)

s = net.http_get("http://127.0.0.1:18998/hello")
<: s
assert(s == "Hello World!")

s2 = net.http_get("http://127.0.0.1:18998/about")
<: s2
assert(s2 == "About A-Lang")

net.http_close(srv)
<: "PASS"