import http
import time

# Streaming http.post error handling:
# 1. Non-200 status: full body still streamed and returned.
# 2. Empty body: no chunks, returns an empty string.
# 3. chunkCb raising an exception: propagates to the .result caller.
# 4. Connection refused: returns void.

function HandleRequest(req) {
    path = req["path"]
    if path == "/err500" {
        return {"status": 500, "body": "server oops", "contentType": "text/plain"}
    }
    if path == "/empty" {
        return {"status": 204, "body": ""}
    }
    return {"status": 200, "body": "ok"}
}

function ServeTask() {
    http.serve("127.0.0.1", 19013, HandleRequest)
}
co ServeTask()
time.sleep(0.3)

# --- 1. Non-200 status: body still streamed and returned ---
chunks500 = 0
body500 = ""
function Cb500(chunk) {
    extern chunks500
    extern body500
    chunks500 = chunks500 + 1
    body500 = body500 + chunk
    return true
}
function Fetch500() {
    return http.post("http://127.0.0.1:19013/err500", "", {}, Cb500)
}
r500 = (co Fetch500()).result
<: "500: chunks=" + str(chunks500) + " result=[" + str(r500) + "]"
assert(chunks500 >= 1, "500 error body delivered chunks")
assert(r500.body == "server oops", "500 full body returned, got [" + str(r500.body) + "]")
assert(body500 == "server oops", "500 reassembled chunks equal body")

# --- 2. Empty body: no chunks, empty string result ---
chunksEmpty = 0
function CbEmpty(chunk) {
    extern chunksEmpty
    chunksEmpty = chunksEmpty + 1
    return true
}
function FetchEmpty() {
    return http.post("http://127.0.0.1:19013/empty", "", {}, CbEmpty)
}
rEmpty = (co FetchEmpty()).result
<: "empty: chunks=" + str(chunksEmpty) + " result=[" + str(rEmpty) + "]"
assert(chunksEmpty == 0, "empty body delivered no chunks")
assert(type(rEmpty).name == "object", "empty body returns a Response")
assert(rEmpty.body == "", "empty body returns empty string")

# --- 3. chunkCb raising: exception propagates to caller ---
thrown = false
function CbThrow(chunk) {
    throw "boom from chunkCb"
    return true
}
function FetchThrow() {
    return http.post("http://127.0.0.1:19013/ok", "", {}, CbThrow)
}
try {
    rt = (co FetchThrow()).result
    <: "throw test: no exception, result=[" + str(rt) + "]"
} catch e {
    thrown = true
    <: "throw test caught: [" + str(e) + "]"
}
assert(thrown, "chunkCb exception propagated to caller")

# --- 4. Connection refused: typed exception (SPEC 12.3.3) ---
function FetchRefused() {
    return http.post("http://127.0.0.1:59999/nothing", "", {}, Cb500)
}
refusedThrew = false
try {
    rRefused = (co FetchRefused()).result
} catch e : ConnectionRefusedError {
    refusedThrew = true
}
assert(refusedThrew, "connection refused must throw ConnectionRefusedError (SPEC 12.3.3)")

<: "PASS"
