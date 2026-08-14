import http
import time

# Backward compatibility for http.post:
# 1. 3-arg call (no chunk callback) still returns the full body.
# 2. 4th arg that is not a function is ignored (behaves like 3-arg).
# 3. 3-arg and 4-arg (chunkCb) calls return identical bodies.

function HandleRequest(req) {
    return "hello backward compat"
}

function ServeTask() {
    http.serve("127.0.0.1", 19014, HandleRequest)
}
co ServeTask()
time.sleep(300)

# --- 1. Plain 3-arg post ---
r1 = http.post("http://127.0.0.1:19014/a", "req", {})
<: "3-arg: [" + str(r1) + "]"
assert(type(r1).name == "str" || type(r1).name == "string", "3-arg returns string")
assert(r1 == "hello backward compat", "3-arg returns full body, got [" + str(r1) + "]")

# --- 2. 4th arg not a function is ignored ---
r2 = http.post("http://127.0.0.1:19014/b", "req", {}, "not-a-function")
<: "4th-not-func: [" + str(r2) + "]"
assert(type(r2).name == "str" || type(r2).name == "string", "non-function 4th arg returns string")
assert(r2 == "hello backward compat", "non-function 4th arg returns full body")

# --- 3. 3-arg and streaming 4-arg return identical bodies ---
chunks = 0
function Cb(chunk) {
    extern chunks
    chunks = chunks + 1
    return true
}
function FetchCb() {
    return http.post("http://127.0.0.1:19014/c", "req", {}, Cb)
}
r3 = (co FetchCb()).result
<: "4-arg: [" + str(r3) + "] chunks=" + str(chunks)
assert(type(r3).name == "str" || type(r3).name == "string", "4-arg returns string")
assert(r3 == "hello backward compat", "4-arg returns full body")
assert(chunks >= 1, "4-arg delivered chunks")

# Headers still work with the streaming overload.
headers = {"X-Test": "backwards"}
function FetchHdr() {
    return http.post("http://127.0.0.1:19014/d", "req", headers, Cb)
}
r4 = (co FetchHdr()).result
assert(r4 == "hello backward compat", "4-arg with headers returns full body")

<: "PASS"