import http
import time

# Streaming POST with a GC-heavy chunk callback: every chunk appends fresh
# objects to module-level lists (allocation churn) while AL_GC_THRESHOLD=1
# (see the .env) forces frequent collection rounds. Guards the event-loop
# marshaling design: the ALang chunkCb runs on the VM thread between
# CoroBlock yields, so the mark phase never overlaps its mutations. A
# regression that moves the callback onto a pool thread (the pre-marshaling
# design) reintroduces the unsafepointed-mutation window that
# tests/ut/safepoint_pool covers at the C++ level.

sinks = []
n = 0
while n < 8 {
    sinks.append([])
    n = n + 1
}

function HandleRequest(req) {
    if req["path"] == "/stream" {
        st = req["stream"]
        co {
            k = 0
            while k < 60 {
                st.write("chunk-payload-" + str(k))
                time.sleep(0.01)
                k = k + 1
            }
            st.end()
        }
        return {"stream": true, "contentType": "text/plain"}
    }
    return "Echo: " + req["body"]
}

__srv = http.server("127.0.0.1", 19079, HandleRequest)
co { __srv.serve() }
time.sleep(0.3)

got = 0
function ChurnCb(chunk) {
    extern got
    got = got + 1
    i = 0
    while i < 40 {
        sinks[got % 8].append([got, i, %"c{got}-{i}"])
        i = i + 1
    }
    return true
}

function Fetch() {
    return http.post("http://127.0.0.1:19079/stream", "x", {}, ChurnCb)
}

coF = co Fetch()
r = coF.wait(30000)

assert(type(r).name == "object", "expected a Response, got " + type(r).name)
assert(r.status == 200, "status 200, got " + str(r.status))
assert(got >= 50, "chunks delivered to the callback: " + str(got))
total = sinks[0].len + sinks[1].len + sinks[2].len + sinks[3].len
assert(total >= got, "sink lists grew with the churn allocations")

# Let one more GC round sweep the churn allocations before exit.
time.sleep(0.25)
<: "gc-churn streaming ok: chunks=" + str(got) + " sinkTotal=" + str(total)
