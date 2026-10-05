# Regression (issue-class: wg.wait from a pool-thread callback context):
# http chunkCb runs on a BlockingWorkQueue pool thread with no current
# coroutine (E().currentCoro_ == nullptr, nestedNativeDepth_ > 0). wg.wait
# pushed the nullptr `self` into data->waiters BEFORE any self check, and
# the CoroBlock refusal (nested native block) unwound without erasing the
# entry - the null-erasure is itself guarded by `self != nullptr`. The
# next done() walked the stale entry and CoroUnblock(nullptr) dereferenced
# null (SIGSEGV). wg.wait must refuse with a catchable error WITHOUT
# enqueueing, like the channel/mutex self-guards do.

import http
import json
import time

PORT = 8499

__srv = http.server("127.0.0.1", PORT, function(req) {
    return {"body": "ok", "contentType": "text/plain"}
})
co { __srv.serve() }
time.sleep(0.5)

URL = %"http://127.0.0.1:{PORT}/x"
HDRS = {"Content-Type": "application/json"}

wg = waitGroup()
wg.add(1)

sawClass = "none"
try {
    http.post(URL, "{}", HDRS, chunkCb=function(c) {
        # pool-thread context: refusing is the only safe behavior
        r = wg.wait(100)
        return true
    }, timeout=2)
    assert(false, "wg.wait in a callback must refuse, not block")
} catch e {
    sawClass = type(e).name
}

# The chunkCb exception propagates to the http.post caller (callback-throw
# contract); the refusal is the nested-native-block RuntimeError.
assert(sawClass == "RuntimeError", "wg.wait refusal class: " + sawClass)

# The waiter list must be clean: done() walks data->waiters - the stale
# nullptr entry used to crash right here.
wg.done()

# The waitGroup stays usable afterwards.
wg2 = waitGroup()
wg2.add(1)
co function() {
    time.sleep(0.05)
    wg2.done()
}
wg2.wait(5000)

<: "PASS test_http_chunkcb_wg_wait_refusal"
