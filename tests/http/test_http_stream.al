import http
import time

# Test http.serve streaming (SSE) response support.
# Handler returns {stream: true, contentType: "..."} to start a stream,
# then http.streamWrite sends SSE events, http.streamEnd closes.

function handleRequest(req) {
    path = req["path"]
    if path == "/stream" {
        return {"stream": true, "contentType": "text/event-stream; charset=utf-8"}
    }
    if path == "/normal" {
        return "Normal response"
    }
    return "Fallback"
}

function serveTask() {
    http.serve("127.0.0.1", 19002, handleRequest)
}

co serveTask()
time.sleep(200)

# Test 1: Normal response still works alongside stream support
result1 = http.get("http://127.0.0.1:19002/normal")
assert(result1 == "Normal response", "Normal response: got '" + result1 + "'")

# Test 2: Streaming (SSE) response
# Handler returns {stream:true} → SSE mode. streamWrite sends events,
# streamEnd closes the connection so http.get receives the complete response.
function fetchStream() {
    return http.get("http://127.0.0.1:19002/stream")
}
coStream = co fetchStream()

# Wait for server to process the request and enter stream mode
time.sleep(500)

# Write SSE events (SSEvent wraps as: event: message\ndata: <payload>\n\n)
http.streamWrite("hello")
time.sleep(50)
http.streamWrite("world")
time.sleep(50)
http.streamEnd()

# Wait for the fetch coroutine to complete
time.sleep(300)
result2 = coStream.result

# Verify SSE events were received
assert(result2.len > 0, "Stream response length > 0: got " + str(result2.len))
assert(result2.contains("hello"), "Stream contains 'hello'")
assert(result2.contains("world"), "Stream contains 'world'")

<: "PASS"
