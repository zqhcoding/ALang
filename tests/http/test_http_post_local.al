# Bug: http.post returns void when body is a dict (JSON object).
# http.get and http.post with string body work fine.
# This blocks all dict-based API calls to local servers.

import http
import json
import time
import fs

PASS = 0
FAIL = 0

function check(name, cond) {
    extern PASS
    extern FAIL
    if cond {
        PASS = PASS + 1
        <:
 "  PASS: " + name + "\n"
    } else {
        FAIL = FAIL + 1
        <:
 "  FAIL: " + name + "\n"
    }
}

# Write mock response to /tmp (static file server serves from here)
mockResp = json.stringify({
    "choices": [{"message": {"content": "mock ok"}, "finish_reason": "stop"}],
    "usage": {"prompt_tokens": 10, "completion_tokens": 5, "total_tokens": 15}
})
fs.writeFile("/tmp/test_http_post_local_mock.txt", mockResp)

# Start static file server (2-arg form: non-blocking, returns handle)
srv = http.serve("127.0.0.1", 8440, "/tmp")
time.sleep(0.5)

URL = "http://127.0.0.1:8440/test_http_post_local_mock.txt"

# --- Test 1: http.get (control — should work) ---
<: "=== Test 1: http.get (control) ===\n"
r1 = http.get(URL, timeout=5)
check("http.get returns non-void", r1 != void)
if r1 != void {
    check("http.get returns mock response", r1.contains("mock ok"))
}

# --- Test 2: http.post with string body (should work) ---
<: "\n=== Test 2: http.post with string body ===\n"
r2 = http.post(URL, "raw string body", {"Content-Type": "text/plain"}, timeout=5)
check("http.post string body returns non-void", r2 != void)

# --- Test 3: http.post with dict body (BUG: returns void) ---
<: "\n=== Test 3: http.post with dict body (BUG) ===\n"
r3 = http.post(URL, {"model": "m", "msg": "hi"}, {"Content-Type": "application/json"}, timeout=5)
check("http.post dict body returns non-void (known bug)", r3 != void)

# --- Test 4: http.post with json.stringify body (workaround) ---
<: "\n=== Test 4: http.post with json.stringify body ===\n"
payload = json.stringify({"model": "m", "msg": "hi"})
r4 = http.post(URL, payload, {"Content-Type": "application/json"}, timeout=5)
check("http.post json.stringify body returns non-void", r4 != void)

http.close(srv)

# Summary
<:
 "\n=== Summary ===\n"
<:
 "passed: " + str(PASS) + "  failed: " + str(FAIL) + "\n"
if FAIL > 0 {
    exit(1)
}
