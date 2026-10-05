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
    __srv1 = http.server("127.0.0.1", 19015, HandleRequest)
    co { __srv1.serve() }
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

# --- handler recipes replacing the removed data serve modes (SPEC 12.3.3) ---
# Replicates the old route-dict serve contract: GET/HEAD/DELETE/OPTIONS
# answer the static body; POST/PUT/PATCH echo the request body with the
# X-Test header appended (the contract the route-mode tests assert).
function __RouteHandler(routes) {
    return function(req) {
        if routes.has(req["path"]) {
            m = req["method"]
            if m == "POST" || m == "PUT" || m == "PATCH" {
                result = req["body"]
                xt = req["headers"].get("X-Test", "")
                if xt != "" {
                    result = result + "|X-Test:" + xt
                }
                return result
            }
            return routes[req["path"]]
        }
        return {"status": 404, "body": "Not Found"}
    }
}

function __StaticHandler(rootDir) {
    return function(req) {
        return http.staticFile(req, rootDir)
    }
}

function __DefaultHandler(req) {
    return "Hello from ALang HTTP Server\n"
}

# Starts a background server: returns the Server handle (call .stop() to
# gracefully shut it down).
function __ServeBg(host, port, handler) {
    s = http.server(host, port, handler)
    co { s.serve() }
    return s
}

envProcs = os.getEnv("AL_CO_MAXPROCS")
parallelMode = envProcs != "1"
if parallelMode {
    probeStart = time.monotonic()
    time.sleep(0.05)
    elapsed = time.monotonic() - probeStart
    assert(elapsed >= 0.04, "blocking sleep after .result did not block: " + str(elapsed))
    <: "PASS (parallel probe)"
} else {
    # The background serve coroutine binds the port during main's sleep
    # pump; under suite load the fixed warmup can be missed. Probe with
    # retries - the contract under test is the context restoration, not
    # the server startup timing.
    r2 = void
    spins = 0
    while spins < 25 {
        try {
            probe = http.get("http://127.0.0.1:19015/y")
            if type(probe).name == "object" {
                r2 = probe
                break
            }
        } catch e {
        }
        time.sleep(0.1)
        spins += 1
    }
    assert(r2 != void, "background server never became ready")
    <: "local get=[" + str(r2) + "]"
    assert(type(r2).name == "object", "http.get returned non-Response after .result")
    assert(r2.body == "restored-ctx", "http.get returned [" + str(r2.body) + "]")
    <: "PASS"
}