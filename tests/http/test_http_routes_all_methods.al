import http

# Static route mode: dict-based routes
# After fix #9, all 7 methods are registered for each route path
routes = {
    "/resource": "static content",
    "/echo": "echo base"
}
# Background server (co form; no handle)
co http.serve("127.0.0.1", 19102, routes)

# Read methods return the static body string
r1 = http.get("http://127.0.0.1:19102/resource")
assert(r1.body == "static content", "GET resource: '" + r1.body + "'")

r2 = http.get("http://127.0.0.1:19102/echo")
assert(r2.body == "echo base", "GET echo: '" + r2.body + "'")

# POST echoes body
r3 = http.post("http://127.0.0.1:19102/echo", "post_data")
assert(r3.body == "post_data", "POST echo: '" + r3.body + "'")

# PUT echoes body (same handler as POST)
r4 = http.put("http://127.0.0.1:19102/echo", "put_data")
assert(r4.body == "put_data", "PUT echo: '" + r4.body + "'")

# PATCH echoes body
r5 = http.patch("http://127.0.0.1:19102/echo", "patch_data")
assert(r5.body == "patch_data", "PATCH echo: '" + r5.body + "'")

# DELETE returns static body (read-only handler)
r6 = http.delete("http://127.0.0.1:19102/resource")
assert(r6.body == "static content", "DELETE resource: '" + r6.body + "'")

# HEAD returns void/empty (HTTP spec: no body in HEAD response)
r7 = http.head("http://127.0.0.1:19102/resource")
<: "HEAD returned typ=" + str(type(r7).name)

# OPTIONS returns static body
r8 = http.options("http://127.0.0.1:19102/resource")
assert(r8.body == "static content", "OPTIONS resource: '" + r8.body + "'")

# Verify POST on non-echo route returns body (no echo for write methods without matching handler)
# Actually with all methods registered, POST on /resource echoes body since it's registered via registerEcho
r9 = http.post("http://127.0.0.1:19102/resource", "posted")
assert(r9.body == "posted", "POST on resource echoes: '" + r9.body + "'")

<: "PASS"
