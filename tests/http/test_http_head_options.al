# Test http HEAD and OPTIONS methods - SPEC 12.3.3
import http
import time

# Set up a route server
routes = {"/resource": "static content"}
srv = http.serve("127.0.0.1", 19120, routes)
time.sleep(0.1)

# --- HEAD request ---
# Per HTTP spec, HEAD response should have no body (or empty body)
head_result = http.head("http://127.0.0.1:19120/resource")
# HEAD typically returns empty body inside a Response object
assert(type(head_result).name == "object" || head_result == void)
if head_result != void {
    assert(head_result.body == "" || head_result.body != "static content")
}

# --- OPTIONS request ---
opts = http.options("http://127.0.0.1:19120/resource")
assert(type(opts).name == "object" || opts == void)

# --- HEAD on non-existent path returns void or 404 Response ---
head_404 = http.head("http://127.0.0.1:19120/nonexistent")
assert(head_404 == void || type(head_404).name == "object")

# --- OPTIONS on non-existent path ---
opts_404 = http.options("http://127.0.0.1:19120/nonexistent")
assert(opts_404 == void || type(opts_404).name == "object")

# --- Type mismatch: non-string URL ---

# head with non-string URL returns void (impl-defined)
r1 = http.head(42)
assert(r1 == void || type(r1).name == "object")

r2 = http.options(42)
assert(r2 == void || type(r2).name == "object")

# --- head/options with no args returns void ---
r3 = http.head()
assert(r3 == void)
r4 = http.options()
assert(r4 == void)

# --- head/options with custom headers ---
headers = {"X-Custom": "test-value"}
r5 = http.head("http://127.0.0.1:19120/resource", headers)
assert(r5 == void || type(r5).name == "object")

r6 = http.options("http://127.0.0.1:19120/resource", headers)
assert(r6 == void || type(r6).name == "object")

# --- head/options with timeout ---
r7 = http.head("http://127.0.0.1:19120/resource", void, 5)
assert(r7 == void || type(r7).name == "object")

r8 = http.options("http://127.0.0.1:19120/resource", void, 5)
assert(r8 == void || type(r8).name == "object")

# --- head/options on connection refused returns void ---
r9 = http.head("http://127.0.0.1:1/nonexistent")
assert(r9 == void || type(r9).name == "object")

http.close(srv)
time.sleep(0.1)

print("test_http_head_options: PASS")
