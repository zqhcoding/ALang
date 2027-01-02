import http
import sys
import time

# Guard: back-to-back streaming http.post calls from one coroutine stay
# correct. Each call parks on the worker's chunk wakeups; a wakeup left over
# from an earlier call can resume the coroutine while it is parked inside a
# later call, and the resume then runs on the released context of the earlier
# call. The observed faces are a segmentation fault or a bus error while the
# response object is built, a std::bad_alloc raised from the same place, a
# truncated response body when the final chunk wakeup is consumed elsewhere,
# and a failed request. The guard issues 1000 streaming calls without a pause
# and checks the delivered length and the response body length of every one.

bigParts = []
for i : range(20000) {
    bigParts.append("0123456789ABCDEF")
}
bigBody = bigParts.join("")
bodyLen = bigBody.len

function HandleRequest(req) {
    if req["path"] == "/big" {
        return bigBody
    }
    return "Fallback"
}

receivedTotal = 0
function Cb(chunk) {
    extern receivedTotal
    receivedTotal = receivedTotal + chunk.len
    return true
}

iterations = 1000
bad = 0
firstBad = "none"

function Stress() {
    extern bad, firstBad, receivedTotal
    i = 0
    while i < iterations {
        receivedTotal = 0
        r = http.post("http://127.0.0.1:19061/big", "", {}, Cb)
        if receivedTotal != bodyLen || r.body.len != bodyLen {
            bad = bad + 1
            if firstBad == "none" {
                firstBad = %"call {i}: delivered={receivedTotal} body={r.body.len} expect={bodyLen}"
            }
        }
        i += 1
    }
}

srv = http.server("127.0.0.1", 19061, HandleRequest)
co { srv.serve() }
time.sleep(0.3)

c = co Stress()
c.result
assert(bad == 0, "back-to-back streaming http.post calls must each deliver the full body: " + firstBad)
println("PASS: 1000 back-to-back streaming http.post calls each delivered the full body")
