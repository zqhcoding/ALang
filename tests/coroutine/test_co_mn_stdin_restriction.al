#!al
# Parallel stdin contract (SPEC 13.14): worker-coroutine stdin reads are
# fully supported - feedInput from one worker and reads from another are
# serialized by the runtime's stdin lock, and main-coroutine reads keep
# working. Single-worker mode exercises the same paths unrestricted.
import os
import time

envProcs = os.getEnv("AL_CO_MAXPROCS", "")
parallelMode = envProcs != "1"

if !parallelMode {
    feedInput("legacy")
    assert(readLine() == "legacy", "single-worker main readLine")
    <: "PASS: stdin unrestricted in single-worker mode"
    exit(0)
}

# Main-coroutine read still works.
feedInput("main-ok")
assert(readLine() == "main-ok", "main readLine must work under parallel")

# Worker-coroutine read: feed from main, read on a worker.
function WorkerRead() {
    return readLine()
}
feedInput("worker-ok")
w = co WorkerRead()
assert(w.result == "worker-ok", "worker readLine got: " + str(w.result))

# Concurrent workers reading feedInput data: every line is consumed exactly
# once across workers (queue FIFO + runtime stdin lock). WHICH worker gets
# which line is scheduling-dependent (park order), so the assertion is the
# multiset of consumed lines, not a worker-to-line pairing.
got = []
lines = atomic(0)
function Reader(idx) {
    extern got
    v = readLine()
    got.append(v)
    lines.add(1)
}
feedInput("L0")
feedInput("L1")
feedInput("L2")
rs = []
for k : range(3) {
    rs.push(co Reader(k))
}
for k : range(3) {
    rs[k].wait(5000)
}
assert(lines.get() == 3, "cross-worker lines consumed: " + str(lines.get()))
for want : ["L0", "L1", "L2"] {
    seen = false
    for v : got {
        if v == want {
            seen = true
        }
    }
    assert(seen, "line missing from consumption: " + want + " got=" + got.toString())
}
<: "PASS: stdin reads on workers and main (parallel)"
