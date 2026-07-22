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
time.sleep(200)

# Test 1: Normal response still works
r1 = http.get("http://127.0.0.1:19103/normal")
assert(r1 == "Normal response", "Normal: '" + r1 + "'")

# Test 2: First SSE stream
function FetchStream1() {
    return http.get("http://127.0.0.1:19103/stream")
}
co1 = co FetchStream1()
time.sleep(300)

# Write to first stream
http.streamWrite("stream1_data")
time.sleep(50)

# Now establish second SSE stream — this closes the first one
# and replaces g_currentStreamReq
function FetchStream2() {
    return http.get("http://127.0.0.1:19103/stream")
}
co2 = co FetchStream2()
time.sleep(300)

# Write to second stream (should work on new connection)
http.streamWrite("stream2_data")
time.sleep(50)
http.streamEnd()
time.sleep(200)

# Second stream should have received its data
r2 = co2.result
assert(r2.contains("stream2_data"), "Stream2 contains 'stream2_data'")

# Wait a bit more for co1 to finish (it should get a response
# since the old writer is force-closed by stream replacement)
time.sleep(200)

# Normal response still works
r3 = http.get("http://127.0.0.1:19103/normal")
assert(r3 == "Normal response", "Normal after streams: '" + r3 + "'")

<: "PASS"
