import http
import time

# Streaming http.post with a large response body.
# Verifies the full body is reassembled across many chunks and the chunk
# callback receives the complete content (in whatever chunk sizes the parser
# delivers).

bigBody = ""
for i : range(20000) {
    bigBody = bigBody + "0123456789ABCDEF"
}

function HandleRequest(req) {
    path = req["path"]
    if path == "/big" {
        return bigBody
    }
    return "Fallback"
}

function ServeTask() {
    http.serve("127.0.0.1", 19008, HandleRequest)
}
co ServeTask()
time.sleep(0.3)

receivedChunks = 0
receivedTotal = 0
function Cb(chunk) {
    extern receivedChunks
    extern receivedTotal
    receivedChunks = receivedChunks + 1
    receivedTotal = receivedTotal + chunk.len
    return true
}

function Fetch() {
    return http.post("http://127.0.0.1:19008/big", "", {}, Cb)
}
coFetch = co Fetch()
result = coFetch.result

<: "expected len=" + str(bigBody.len) + " got len=" + str(result.body.len)
<: "chunks=" + str(receivedChunks) + " total delivered=" + str(receivedTotal)

assert(result.body.len == bigBody.len, "full body length matches, got " + str(result.body.len))
assert(result.body == bigBody, "full body content matches")
assert(receivedTotal == bigBody.len, "callback received the complete body")
assert(receivedChunks >= 1, "received at least one chunk")

<: "PASS"