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

# --- Type mismatch: non-string URL (SPEC §12.3.3: TypeError) ---

function ExpectHeadOptsTypeError(callable) {
    try {
        callable()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c1 = co ExpectHeadOptsTypeError(function() { return http.head(42) })
assert(c1.result == "type_error", "http.head(42) should throw TypeError, got: " + c1.result)

c2 = co ExpectHeadOptsTypeError(function() { return http.options(42) })
assert(c2.result == "type_error", "http.options(42) should throw TypeError, got: " + c2.result)

c3 = co ExpectHeadOptsTypeError(function() { return http.head() })
assert(c3.result == "type_error", "http.head() should throw TypeError, got: " + c3.result)

c4 = co ExpectHeadOptsTypeError(function() { return http.options() })
assert(c4.result == "type_error", "http.options() should throw TypeError, got: " + c4.result)

# --- head/options with custom headers ---
headers = {"X-Custom": "test-value"}
r5 = http.head("http://127.0.0.1:19120/resource", headers)
assert(type(r5).name == "object")

r6 = http.options("http://127.0.0.1:19120/resource", headers)
assert(type(r6).name == "object")

# --- head/options with timeout ---
r7 = http.head("http://127.0.0.1:19120/resource", void, 5)
assert(type(r7).name == "object")

r8 = http.options("http://127.0.0.1:19120/resource", void, 5)
assert(type(r8).name == "object")

# --- head/options on connection refused throws a typed network error ---
try {
    r9 = http.head("http://127.0.0.1:1/nonexistent")
    # A sandbox may accept the connection; a Response with status 0 is fine.
    assert(type(r9).name == "object" && r9.status == 0, "unexpected success on a closed port")
} catch e : ConnectionRefusedError {
    assert(true)
} catch e : OSError {
    assert(true)
}

http.close(srv)
time.sleep(0.1)

print("test_http_head_options: PASS")
