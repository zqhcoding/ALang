import http
import time

# Concurrent streaming http.post requests (client side).
# Verifies the client-side streaming machinery handles multiple in-flight
# streaming POSTs: separate worker threads, separate per-request states, and
# no cross-talk between chunk callbacks. (The server-side SSE streamWrite API
# is single-stream by design, so each request targets its own server.)

chunksA = []
chunksB = []

function HandleRequestA(req) {
    if req["path"] == "/echoA" {
        return "AAAAA"
    }
    return "Fallback"
}
function HandleRequestB(req) {
    if req["path"] == "/echoB" {
        return "BBBBB"
    }
    return "Fallback"
}

function ServeTaskA() {
    http.serve("127.0.0.1", 19006, HandleRequestA)
}
function ServeTaskB() {
    http.serve("127.0.0.1", 19007, HandleRequestB)
}
co ServeTaskA()
co ServeTaskB()
time.sleep(0.3)

function CbA(chunk) {
    chunksA.push(chunk)
    return true
}
function CbB(chunk) {
    chunksB.push(chunk)
    return true
}

function FetchA() {
    return http.post("http://127.0.0.1:19006/echoA", "a", {}, CbA)
}
function FetchB() {
    return http.post("http://127.0.0.1:19007/echoB", "b", {}, CbB)
}

coA = co FetchA()
coB = co FetchB()

rA = coA.result
rB = coB.result

<: "A chunks=" + str(chunksA.len) + " body=[" + str(rA) + "]"
<: "B chunks=" + str(chunksB.len) + " body=[" + str(rB) + "]"

assert(rA.body == "AAAAA", "A returned its own body, got '" + str(rA.body) + "'")
assert(rB.body == "BBBBB", "B returned its own body, got '" + str(rB.body) + "'")
assert(chunksA.len >= 1, "A delivered at least one chunk")
assert(chunksB.len >= 1, "B delivered at least one chunk")
for c : chunksA {
    assert(c.contains("AAAAA") || c == "AAAAA", "A chunk has A data")
}
for c : chunksB {
    assert(c.contains("BBBBB") || c == "BBBBB", "B chunk has B data")
}

<: "PASS"