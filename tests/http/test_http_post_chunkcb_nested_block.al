# BUG REPRO: a blocking call inside a streaming chunkCb corrupted the VM
#
# Description:
#   http.post(url, body, headers, chunkCb) blocks the calling coroutine and
#   resumes it per chunk. The chunk callback runs via nested ALang execution
#   (CallFunctionAndReturn) on the caller's stack WHILE the outer native call
#   is still in flight. The coroutine has a single wait slot (retryPc +
#   coroNativeContext); any block inside the callback (time.sleep, an
#   input read, a cooperative-stdout park under write contention) overwrote
#   that slot, so the next stream wakeup re-dispatched the WRONG instruction
#   with a FOREIGN context.
#
#   Observed (before the fix):
#   - "not enough slots for CallMethodImm. stack size: 0" RuntimeErrors with
#     garbage exception locations; the streaming coroutine faulted and was
#     freed while the stream state still held its raw pointer; later chunk
#     wakeups then wrote into freed memory (SIGSEGV in release builds,
#     container-overflow under ASan at VM::CoroUnblock / StdoutWritableCallback).
#     Reproducer: freeloop pty scenario "type during a pinned stream" - 3/3
#     crashes, 0 without typing.
#   - Root cause: CoroUnblock unconditionally transitioned any WAITING
#     coroutine to READY, hijacking foreign waits; and blocking inside a
#     nested native invocation was silently allowed.
#
#   Fix under test:
#   1. CoroUnblock delivers only to a matching pending wait (state WAITING and
#      io_context equal to the unwrapped coroNativeContext); foreign/stale
#      wakeups are rejected (return 1) and the http module re-posts them.
#   2. Blocking inside a nested native invocation throws a clear RuntimeError
#      instead of corrupting the wait slot.
#   3. The cooperative-stdout parks degrade to a synchronous wait when nested
#      (write contention inside a callback must not corrupt or throw).
#
# Covered scenarios:
#   1. chunkCb writing output while sibling coroutines spam writes (stdout
#      ownership contention): stream completes, every chunk delivered, VM alive.
#   2. chunkCb calling time.sleep (deterministic nested block): http.post
#      raises the clear "nested native call" RuntimeError - no crash, no
#      silent corruption - and the VM keeps serving requests afterwards.
#
# Self-contained: stdlib only (http/json/time); mock server runs in-process.

import http
import json
import time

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


PORT = 8471
CHUNKS = 40
PASS = 0
FAIL = 0

function check(name, cond) {
    extern PASS
    extern FAIL
    if cond {
        PASS = PASS + 1
        <: "  PASS: " + name + "\n"
    } else {
        FAIL = FAIL + 1
        <: "  FAIL: " + name + "\n"
    }
}

__srv = http.server("127.0.0.1", PORT, function(req) {
    return {"stream": true, "contentType": "text/event-stream"}
})
co { __srv.serve() }

function Producer() {
    # The client connects at ~0.4s (main sleeps 0.4 before each request); the
    # first chunk must be written after that or it has no stream to land on.
    time.sleep(0.6)
    i = 0
    while i < CHUNKS {
        http.streamWrite("data: n=" + str(i) + " payload\n\n")
        time.sleep(0.02)
        i = i + 1
    }
    http.streamWrite("data: [DONE]\n\n")
    http.streamEnd()
}

# --- Case 1: stdout write contention inside chunkCb (nested stdout park) ---
# Sibling coroutines spam writes while the chunkCb writes its own output, so
# the two contend for the cooperative-stdout ownership.
spamOn = {"v": true}
function SpamWriter(w) {
    i = 0
    while spamOn["v"] {
        <: "spam" + str(w) + "-" + str(i) + " filler text to widen the write window\n"
        i = i + 1
    }
}

co Producer()
time.sleep(0.4)
co SpamWriter(1)
co SpamWriter(2)
co SpamWriter(3)

got = ""
contended = http.post("http://127.0.0.1:" + str(PORT) + "/x", "{}", {"Content-Type": "application/json"},
                      chunkCb=function(c) {
    extern got
    got = got + c
    <: "."  # nested-context write; under contention this must spin, not corrupt
    return true
}, timeout=10)
spamOn["v"] = false
time.sleep(0.3)

check("contention: http.post returned a Response", contended != void && type(contended).name == "object")
check("contention: chunkCb saw the first chunk", got.contains("n=0"))
check("contention: chunkCb saw the last chunk", got.contains("n=" + str(CHUNKS - 1)))
check("contention: full body delivered through chunkCb", got.contains("[DONE]"))
if !got.contains("[DONE]") {
    tailStart = got.len - 80
    if tailStart < 0 { tailStart = 0 }
    <: %"    observed got len={got.len} head={got.slice(0, 60)} tail={got.slice(tailStart)}\n"
}

# --- Case 2: time.sleep inside chunkCb = deterministic nested block ---
# Before the fix this corrupted the wait slot (stack underflow, faulted
# coroutine, UAF). Now it must raise the clear nested-yield error.
co Producer()
time.sleep(0.4)
sleepErr = ""
try {
    http.post("http://127.0.0.1:" + str(PORT) + "/x", "{}", {"Content-Type": "application/json"},
              chunkCb=function(c) {
        time.sleep(0.005)
        return true
    }, timeout=10)
} catch e {
    sleepErr = str(e)
}
check("nested block: http.post raised the clear nested-yield error", sleepErr.contains("nested native call"))
if sleepErr != "" && !sleepErr.contains("nested native call") {
    <: %"    observed error: {sleepErr}\n"
}
if sleepErr == "" {
    <: "    observed: no error at all (the nested block was silently allowed)\n"
}

# --- Case 3: the VM is still healthy after both scenarios ---
co Producer()
time.sleep(0.4)
r3 = http.post("http://127.0.0.1:" + str(PORT) + "/x", "{}", {"Content-Type": "application/json"},
               chunkCb=function(c) {
    return true
}, timeout=10)
check("VM healthy afterwards: streamed request returns Response", r3 != void && type(r3).name == "object")

<: %"\n{str(PASS)} passed, {str(FAIL)} failed\n"
if FAIL > 0 {
    <: "FAIL\n"
    exit(1)
}
<: "PASS\n"
