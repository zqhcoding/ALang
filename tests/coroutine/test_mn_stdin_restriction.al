#!al
# Parallel runtime restriction probe (SPEC 13.14 v1): worker-coroutine stdin
# reads raise a guiding RuntimeError instead of silently misbehaving, and
# main-coroutine reads keep working. Complements test_co_intrinsic_direct.al,
# which pins the direct-co stdin semantics under the legacy runtime.
import os
import time

envProcs = os.getEnv("AL_MAXPROCS", "")
parallelMode = envProcs != "" && envProcs != "0" && envProcs != "1"

if !parallelMode {
    feedInput("legacy")
    assert(readLine() == "legacy", "single-worker main readLine")
    <: "PASS: stdin unrestricted in single-worker mode"
    exit(0)
}

feedInput("main-ok")
assert(readLine() == "main-ok", "main readLine must work under parallel")

function WorkerRead() {
    return readLine()
}
w = co WorkerRead()
ok = false
try {
    r = w.result
} catch e {
    ok = e.message.find("not supported") >= 0
}
assert(ok, "worker stdin read must raise the guiding restriction")
<: "PASS: stdin restriction probe (parallel)"
