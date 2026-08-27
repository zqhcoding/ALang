import http
import time
import json

# Regression: chunkCb returning false must stop the stream IMMEDIATELY.
# A server that bursts multiple chunks before the resume drains must NOT
# deliver trailing queued chunks to chunkCb after the abort.

function Handle(req) {
    if req["path"] == "/burst" {
        return {"stream": true, "contentType": "text/event-stream"}
    }
    return "ok"
}

function ServeTask() {
    http.serve("127.0.0.1", 19016, Handle)
}
co ServeTask()
time.sleep(0.3)

# Shared dict so the chunkCb (running inside the co Fetch() coroutine, where
# module-level vars are COPIED) can mutate a value the main scope observes.
_state = {"count": 0}
function Cb(chunk) {
    extern _state
    _state["count"] = _state["count"] + 1
    # Abort on the very first chunk.
    return false
}

function Fetch() {
    return http.post("http://127.0.0.1:19016/burst", "", {}, Cb)
}

# Start the fetch — server enters stream mode.
fetchCo = co Fetch()
# Wait for the server to process the request and enter stream mode.
time.sleep(0.4)

# Burst-write 4 chunks in immediate succession (no sleeps between) so they
# are all queued before the VM's resume path drains them.
http.streamWrite("first\n")
http.streamWrite("second\n")
http.streamWrite("third\n")
http.streamWrite("fourth\n")
http.streamEnd()

# Let the fetch coroutine finish (abort path returns void quickly).
time.sleep(0.4)
result = fetchCo.result

callCount = _state["count"]
<: "callCount=" + str(callCount) + " result=[" + str(result) + "]"

# chunkCb must have been called EXACTLY once (no trailing bursts delivered).
assert(callCount == 1, "chunkCb called " + str(callCount) + " times after abort (expected 1)")
# Abort path returns void.
assert(type(result).name == "void", "aborted stream should return void, got " + type(result).name)

<: "PASS"