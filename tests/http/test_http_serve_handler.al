# Test: http.serve handler mode with co (non-blocking pattern)
# Verifies handler mode works correctly when wrapped in co.

import http
import json
import time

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

# Starts a background server: returns the Server handle (call .stop() to
# gracefully shut it down).
function __ServeBg(host, port, handler) {
    s = http.server(host, port, handler)
    co { s.serve() }
    return s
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

# --- Mock LLM Handler ---
function MockLLMHandler(req) {
    m = req["method"]
    p = req["path"]
    b = req["body"]

    # POST /v1/chat/completions — return tool_call response
    if m == "POST" && p == "/v1/chat/completions" {
        # Parse body to verify it's valid JSON
        parsed = json.parse(b)
        if parsed == void {
            return {"status": 400, "body": json.stringify({"error": "invalid json"})}
        }

        # Return a tool_call response (like qwen3 would)
        resp = {
            "id": "mock-001",
            "choices": [{
                "message": {
                    "role": "assistant",
                    "content": "",
                    "tool_calls": [{
                        "id": "call_001",
                        "type": "function",
                        "function": {
                            "name": "Bash",
                            "arguments": "{\"command\": \"echo hello\"}"
                        }
                    }]
                },
                "finish_reason": "tool_calls"
            }],
            "usage": {
                "prompt_tokens": 100,
                "completion_tokens": 20,
                "total_tokens": 120
            }
        }
        return {"body": json.stringify(resp), "contentType": "application/json"}
    }

    # GET /v1/models — list models
    if m == "GET" && p == "/v1/models" {
        resp = {
            "data": [{"id": "mock-model", "object": "model"}]
        }
        return {"body": json.stringify(resp), "contentType": "application/json"}
    }

    return {"status": 404, "body": "Not Found"}
}

# --- Start mock server with co ---
function ServeMock() {
    __srv1 = http.server("127.0.0.1", 18990, MockLLMHandler)
    co { __srv1.serve() }
}

co ServeMock()
time.sleep(0.2)

# --- Test 1: GET /v1/models (control) ---
<: "=== Test 1: GET /v1/models ===\n"
r1 = http.get("http://127.0.0.1:18990/v1/models", timeout=5)
check("GET returns Response", r1 != void && type(r1).name == "object")
if r1 != void {
    parsed = json.parse(r1.body)
    check("GET returns valid JSON", parsed != void)
    if parsed != void {
        check("GET has data field", parsed.has("data"))
    }
}

# --- Test 2: POST with string body (like lama does) ---
<: "\n=== Test 2: POST with string body ===\n"
payload = json.stringify({
    "model": "mock-model",
    "messages": [{"role": "user", "content": "test"}],
    "stream": false,
    "tools": [{"type": "function", "function": {"name": "Bash", "parameters": {}}}]
})
r2 = http.post("http://127.0.0.1:18990/v1/chat/completions", payload, {"Content-Type": "application/json"}, timeout=5)
check("POST string body returns Response", r2 != void && type(r2).name == "object")
if r2 != void {
    parsed2 = json.parse(r2.body)
    check("POST returns valid JSON", parsed2 != void)
    if parsed2 != void {
        check("POST has choices", parsed2.has("choices"))
        choices = parsed2["choices"]
        if choices.len > 0 {
            msg = choices[0]["message"]
            check("POST has tool_calls", msg.has("tool_calls"))
            tc = msg["tool_calls"]
            if tc.len > 0 {
                check("tool_call has function name", tc[0]["function"]["name"] == "Bash")
            }
        }
    }
}

# --- Test 3: POST with dict body (SPEC §12.3.3: body must be str → TypeError) ---
<: "\n=== Test 3: POST with dict body throws TypeError ===\n"
try {
    r3 = http.post("http://127.0.0.1:18990/v1/chat/completions", {"model": "m"}, {"Content-Type": "application/json"}, timeout=5)
    check("POST dict body should throw TypeError", false)
} catch e : TypeError {
    check("POST dict body throws TypeError", true)
}

# --- Test 4: Verify mock state persistence ---
<: "\n=== Test 4: Multiple sequential requests ===\n"
for i : range(3) {
    r = http.post("http://127.0.0.1:18990/v1/chat/completions", json.stringify({"model": "m", "messages": []}), {"Content-Type": "application/json"}, timeout=5)
    check("Sequential request " + str(i) + " returns Response", r != void && type(r).name == "object")
}

# --- Summary ---
<:
 "\n=== Summary ===\n"
<:
 "passed: " + str(PASS) + "  failed: " + str(FAIL) + "\n"
if FAIL > 0 {
    exit(1)
}
<: "PASS\n"
