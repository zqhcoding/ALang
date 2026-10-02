#!al
# Guard: two overlapping slow requests on one http.server instance must each
# complete at their own delay (concurrent handler execution). The second
# parked handler currently only proceeds after the first one finishes, so
# with a 3s+3s overlap staggered by 1s the second response arrives ~2s late
# and the server serializes all traffic behind slow handlers. Timing margins
# are generous (pass <= 4.5s for a 3s delay; the serialized shape measures
# >= 5s) and the measured latency is printed on both paths for triage.
import http
import time

function Handler(req) {
    if req["path"] == "/now" {
        return "now"
    }
    time.sleep(3)
    return "slept"
}

function GetSlow() {
    return http.get("http://127.0.0.1:19413/delay", timeout=20)
}

s = http.server("127.0.0.1", 19413, Handler)
co { s.serve() }

a = co GetSlow()
time.sleep(1)
b = co GetSlow()
t0 = time.monotonic()
r2 = b.result
elapsed = time.monotonic() - t0
r1 = a.result
s.stop()
print("second-elapsed=" + str(elapsed))
if elapsed < 4.5 {
    <: "CONCURRENT-DELAY-OK"
} else {
    assert(false, "overlapping handlers serialized: second delay took " + str(elapsed) +
                  "s (expected ~3s)")
}
