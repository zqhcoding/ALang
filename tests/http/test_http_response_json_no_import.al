#!al
# Guard: http Response.json() works without the user importing json. The
# http module owns its json dependency and loads it on demand; previously
# the call silently returned void when json was never imported.
import http

function Handler(req) {
    return {
        "status": 200,
        "headers": {"Content-Type": "application/json"},
        "body": "{\"k\": 7, \"tags\": [\"a\", \"b\"]}"
    }
}

srv = http.server("127.0.0.1", 18976, Handler)
co { srv.serve() }
co { sleepMs = 0 }
time = 0
# The serve coroutine needs a dispatch cycle before the client connects.
r = void
for i : range(50) {
    try {
        r = http.get("http://127.0.0.1:18976/data.json")
        break
    } catch e {
        if !e.message.contains("Connection refused") && !e.message.contains("refused") {
            throw e
        }
    }
}
assert(r != void, "server came up")
payload = r.json()
assert(type(payload).name == "dict", "parsed body is a dict, got " + type(payload).name)
assert(payload["k"] == 7, "json body parsed without importing json, got " + str(payload["k"]))
assert(payload["tags"][1] == "b", "nested arrays survive the parse")

<: "test_http_response_json_no_import: PASS"
