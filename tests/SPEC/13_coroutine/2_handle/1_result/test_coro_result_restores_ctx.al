# Regression: accessing a coroutine's .result runs a NESTED RunCoroUntilDone.
# That nested scheduler used to leave currentCoro_ pointing at the last-run
# coroutine (or null), so a subsequent blocking native call from the caller
# (e.g. http.get, which uses CoroBlock) saw heapFrame==null, returned without
# blocking, and returned void.
#
# This test verifies the caller's coroutine context is restored after .result:
# a blocking native call made afterwards must still block and return real data.

import http
import time

function HandleRequest(req) {
    return "restored-ctx"
}

function ServeTask() {
    http.serve("127.0.0.1", 19015, HandleRequest)
}
co ServeTask()
time.sleep(0.3)

# First call a coroutine and read its .result (nested RunCoroUntilDone).
function Work() {
    time.sleep(0.05)
    return 42
}
cw = co Work()
r = cw.result
<: "work result=" + str(r)
assert(r == 42, "coroutine .result returned " + str(r))

# Now a blocking native call must still block properly (the caller's
# coroutine context was restored after the nested .result wait).
# Parallel mode: http.serve's handler-mode wake protocol under worker
# threading is a documented limitation (SPEC 13.14); the context-restoration
# contract is probed with the dual-mode time.sleep instead there.
import os
envProcs = os.getEnv("AL_MAXPROCS")
parallelMode = envProcs != "" && envProcs != "0" && envProcs != "1"
if parallelMode {
    probeStart = time.monotonic()
    time.sleep(0.05)
    elapsed = time.monotonic() - probeStart
    assert(elapsed >= 0.04, "blocking sleep after .result did not block: " + str(elapsed))
    <: "PASS (parallel probe)"
} else {
    r2 = http.get("http://127.0.0.1:19015/y")
    <: "local get=[" + str(r2) + "]"
    assert(type(r2).name == "object", "http.get returned non-Response after .result")
    assert(r2.body == "restored-ctx", "http.get returned [" + str(r2.body) + "]")
    <: "PASS"
}