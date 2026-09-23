#!al
# JIT slice-end stall repro: a worker coroutine whose body contains a JIT-hot
# busy loop (no sleeps) intermittently VANISHES from the scheduler after a
# compiled-trace slice - the coroutine stops mid-loop (n frozen at 5..103 of
# 200) and never re-enqueues. AL_JIT=0 makes it 8/8 clean, pinning the bug to
# the compiled-trace slice-exit path, not the container or scheduler locks.
#
# OPT-IN repro (AL_CO_MN_CHAOS=on): the failure is probabilistic and would flake
# the suite; commit as a guarded repro until the trace slice-end enqueue is
# fixed. See design/co_mn_parallel_runtime.md bug board.
import time
import os

# OPT-IN (AL_CO_MN_CHAOS=on): the JIT closure-gate fix removed the poisoned-
# trace wedge (5/5 under stress), but a rare ~1/10 timeout still occurs in
# normal timing - the residual stall belongs to the spawn-chain wake family.
# Convert to always-on once that family is fixed. See
# design/co_mn_parallel_runtime.md section 8.
if os.getEnv("AL_CO_MN_CHAOS") != "on" {
    <: "SKIP (opt-in via AL_CO_MN_CHAOS=on): JIT trace slice-end stall repro"
    exit(0)
}

bus = {"keys": [], "n": 0, "done": false}

function Writer() {
    extern bus
    i = 0
    while i < 200 {
        bus["keys"].append("k" + str(i))
        bus["n"] = bus["n"] + 1
        j = 0
        while j < 2000 {
            j = j + 1
        }
        i = i + 1
    }
    bus["done"] = true
}

co Writer()
t = time.timeMs()
while !bus["done"] {
    if time.timeMs() - t > 10000 {
        <: "STALL: writer stuck, n=" + str(bus["n"]) + " len=" + str(bus["keys"].len)
        exit(1)
    }
    time.sleep(0.01)
}
<: "PASS n=" + str(bus["n"])
