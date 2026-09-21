# Bug: http.post returns void when body is a dict (JSON object).
# http.get and http.post with string body work fine.
# This blocks all dict-based API calls to local servers.

import http
import json
import time
import fs

# --- handler recipes replacing the removed data serve modes (SPEC 12.3.3) ---
# Replicates the old route-dict serve contract: GET/HEAD/DELETE/OPTIONS
# answer the static body; POST/PUT/PATCH echo the request body with the
# X-Test header appended (the contract the route-mode tests assert).
function __RouteHandler(routes) {
    return function(req) {
        if routes.has(req["path"]) {
            m = req["method"]
            if m == "POST" || m == "PUT" || m == "PATCH" {
                result = req["body"]
                xt = req["headers"].get("X-Test", "")
                if xt != "" {
                    result = result + "|X-Test:" + xt
                }
                return result
            }
            return routes[req["path"]]
        }
        return {"status": 404, "body": "Not Found"}
    }
}

function __StaticHandler(rootDir) {
    return function(req) {
        return http.staticFile(req, rootDir)
    }
}

function __DefaultHandler(req) {
    return "Hello from ALang HTTP Server\n"
}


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

# Start static file server (co form: parks the serve coroutine in the background;
# no handle -- http.close was removed, the server lives until process exit)
__srv1 = http.server("127.0.0.1", 8440, __StaticHandler("/tmp"))
co { __srv1.serve() }
time.sleep(0.5)

URL = "http://127.0.0.1:8440/test_http_post_local_mock.txt"

# --- Test 1: http.get (control — should work) ---
<: "=== Test 1: http.get (control) ===\n"
r1 = http.get(URL, timeout=5)
check("http.get returns Response object", r1 != void && type(r1).name == "object")
if r1 != void {
    check("http.get body returns mock response", r1.body.contains("mock ok"))
}

# --- Test 2: http.post with string body (should work) ---
<: "\n=== Test 2: http.post with string body ===\n"
r2 = http.post(URL, "raw string body", {"Content-Type": "text/plain"}, timeout=5)
check("http.post string body returns Response", r2 != void && type(r2).name == "object")

# --- Test 3: http.post with dict body (SPEC §12.3.3: body must be str) ---
# Non-string body throws TypeError; JSON-encode at the call site with
# json.stringify (see Test 4).
<: "\n=== Test 3: http.post with dict body throws TypeError ===\n"
try {
    r3 = http.post(URL, {"model": "m", "msg": "hi"}, {"Content-Type": "application/json"}, timeout=5)
    check("http.post dict body should throw TypeError", false)
} catch e : TypeError {
    check("http.post dict body throws TypeError", true)
}

# --- Test 4: http.post with json.stringify body (workaround) ---
<: "\n=== Test 4: http.post with json.stringify body ===\n"
payload = json.stringify({"model": "m", "msg": "hi"})
r4 = http.post(URL, payload, {"Content-Type": "application/json"}, timeout=5)
check("http.post json.stringify body returns Response", r4 != void && type(r4).name == "object")


# Summary
<:
 "\n=== Summary ===\n"
<:
 "passed: " + str(PASS) + "  failed: " + str(FAIL) + "\n"
if FAIL > 0 {
    exit(1)
}
