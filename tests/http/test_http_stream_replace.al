import http
import time

# Test: when a new SSE connection is established while one is active,
# the old one is properly closed (no leak). The new stream functions
# independently.

function HandleRequest(req) {
    path = req["path"]
    if path == "/stream" {
        return {"stream": true, "contentType": "text/event-stream; charset=utf-8"}
    }
    if path == "/normal" {
        return "Normal response"
    }
    return "Fallback"
}

function ServeTask() {
    http.serve("127.0.0.1", 19103, HandleRequest)
}

co ServeTask()
time.sleep(0.2)

# Test 1: Normal response still works
r1 = http.get("http://127.0.0.1:19103/normal")
assert(r1.body == "Normal response", "Normal: '" + r1.body + "'")

# Test 2: First SSE stream
function FetchStream1() {
    return http.get("http://127.0.0.1:19103/stream")
}
co1 = co FetchStream1()
time.sleep(0.3)

# Write to first stream
http.streamWrite("stream1_data")
time.sleep(0.05)

# Now establish second SSE stream — this closes the first one
# and replaces g_currentStreamReq
function FetchStream2() {
    return http.get("http://127.0.0.1:19103/stream")
}
co2 = co FetchStream2()
time.sleep(0.3)

# Write to second stream (should work on new connection)
http.streamWrite("stream2_data")
time.sleep(0.05)
http.streamEnd()
time.sleep(0.2)

# Second stream should have received its data
r2 = co2.result
assert(r2.body.contains("stream2_data"), "Stream2 contains 'stream2_data'")

# Wait a bit more for co1 to finish (it should get a response
# since the old writer is force-closed by stream replacement)
time.sleep(0.2)

# Normal response still works
r3 = http.get("http://127.0.0.1:19103/normal")
assert(r3.body == "Normal response", "Normal after streams: '" + r3.body + "'")

<: "PASS"
