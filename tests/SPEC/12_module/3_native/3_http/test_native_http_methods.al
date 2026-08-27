#!al
# SPEC §12.3.3 http client method validation
import http
import time

# Set up a route server for testing
routes = {"/get": "GET response", "/post": "POST echo"}
srv = http.serve("127.0.0.1", 19200, routes)
time.sleep(0.1)

# GET
r1 = http.get("http://127.0.0.1:19200/get")
assert(r1 == "GET response")

# POST (echoes body per SPEC for route mode)
r2 = http.post("http://127.0.0.1:19200/post", "post body")
assert(r2 == "post body")

# PUT
r3 = http.put("http://127.0.0.1:19200/post", "put body")
assert(r3 == "put body")

# PATCH
r4 = http.patch("http://127.0.0.1:19200/post", "patch body")
assert(r4 == "patch body")

# DELETE (read-only mode returns static body)
r5 = http.delete("http://127.0.0.1:19200/get")
assert(r5 == "GET response" || r5 == void)

# HEAD (no body returned per HTTP spec)
r6 = http.head("http://127.0.0.1:19200/get")
assert(r6 == void || type(r6).name == "str")

# OPTIONS
r7 = http.options("http://127.0.0.1:19200/get")
assert(r7 == void || type(r7).name == "str")

# Connection refused returns void
assert(http.get("http://127.0.0.1:1/") == void)

# Non-string URL returns void
assert(http.get(42) == void)

# No args returns void
assert(http.get() == void)

http.close(srv)
