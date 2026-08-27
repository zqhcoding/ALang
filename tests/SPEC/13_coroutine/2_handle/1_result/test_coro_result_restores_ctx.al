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

# Now a blocking native call must still block properly.
r2 = http.get("http://127.0.0.1:19015/y")
<: "local get=[" + str(r2) + "]"
assert(type(r2).name == "str" || type(r2).name == "string", "http.get returned non-string after .result")
assert(r2 == "restored-ctx", "http.get returned [" + str(r2) + "]")

<: "PASS"