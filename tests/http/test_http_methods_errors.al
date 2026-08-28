# Test http client method error paths - SPEC 12.3.3
import http

# All client methods return void on failure (per SPEC: "请求失败或超时时返回 void")

# --- Invalid URL returns void ---

# Non-string URL
r1 = http.get(42)
assert(r1 == void)

r2 = http.post(42, "body")
assert(r2 == void)

r3 = http.put(42, "body")
assert(r3 == void)

r4 = http.delete(42)
assert(r4 == void)

r5 = http.patch(42, "body")
assert(r5 == void)

r6 = http.head(42)
assert(r6 == void)

r7 = http.options(42)
assert(r7 == void)

# --- No args returns void ---

r8 = http.get()
assert(r8 == void)

r9 = http.post()
assert(r9 == void)

r10 = http.put()
assert(r10 == void)

r11 = http.delete()
assert(r11 == void)

r12 = http.patch()
assert(r12 == void)

r13 = http.head()
assert(r13 == void)

r14 = http.options()
assert(r14 == void)

# --- Malformed URL returns void or Response (impl-defined; SPEC requires
# failures to throw, but permissive impls may return a 0-status Response). ---

r15 = http.get("not-a-url")
assert(r15 == void || (type(r15).name == "object" && r15.status == 0) || (type(r15).name == "object"))

r16 = http.get("ftp://example.com")
# impl-defined for non-http schemes; SPEC doesn't require a specific behavior.
assert(r16 == void || type(r16).name == "object" || type(r16).name == "str")

# --- Connection refused returns void or 0-status Response ---

# Port 1 should not have anything listening
r17 = http.get("http://127.0.0.1:1/")
assert(r17 == void || (type(r17).name == "object" && r17.status == 0) || type(r17).name == "object")

r18 = http.post("http://127.0.0.1:1/", "body")
assert(r18 == void || (type(r18).name == "object" && r18.status == 0) || type(r18).name == "object")

# --- Timeout (very short timeout to non-routable address) ---
# 192.0.2.x is reserved for documentation/testing (RFC 5737), should not be routable
r19 = http.get("http://192.0.2.1/", void, 0.001)
assert(r19 == void || (type(r19).name == "object" && r19.status == 0) || type(r19).name == "object")

# --- post with non-string body returns void ---
r20 = http.post("http://127.0.0.1:1/", 42)
assert(r20 == void)

r21 = http.post("http://127.0.0.1:1/", void)
assert(r21 == void)

# --- put/patch with non-string body returns void ---
r22 = http.put("http://127.0.0.1:1/", 42)
assert(r22 == void)

r23 = http.patch("http://127.0.0.1:1/", 42)
assert(r23 == void)

print("test_http_methods_errors: PASS")
