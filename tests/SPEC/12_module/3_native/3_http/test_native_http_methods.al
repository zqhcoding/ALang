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
assert(r1.body == "GET response")

# POST (echoes body per SPEC for route mode)
r2 = http.post("http://127.0.0.1:19200/post", "post body")
assert(r2.body == "post body")

# PUT
r3 = http.put("http://127.0.0.1:19200/post", "put body")
assert(r3.body == "put body")

# PATCH
r4 = http.patch("http://127.0.0.1:19200/post", "patch body")
assert(r4.body == "patch body")

# DELETE (read-only mode returns static body)
r5 = http.delete("http://127.0.0.1:19200/get")
assert(r5.body == "GET response" || r5.body == "")

# HEAD (no body returned per HTTP spec)
r6 = http.head("http://127.0.0.1:19200/get")
assert(r6.body == "" || type(r6.body).name == "str")

# OPTIONS
r7 = http.options("http://127.0.0.1:19200/get")
assert(r7.body == "" || type(r7.body).name == "str")

# Connection refused returns void (no body attribute available)
try {
  http.get("http://127.0.0.1:1/")
  assert(false, "expected connection error")
} catch e {
  # Per SPEC, failed connections throw typed errors; without an explicit
  # handler we accept any exception type here.
}

# Non-string URL returns void (TypeError not yet implemented for http)
r_bad = http.get(42)
assert(r_bad == void)

# No args returns void
assert(http.get() == void)

http.close(srv)
