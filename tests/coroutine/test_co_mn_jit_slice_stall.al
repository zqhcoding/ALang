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

# Always-on regression guard: the poisoned-trace wedge had two shapes - a
# closure without its exit condition (fixed by the IR_GUARD_CMP closure gate)
# and a closure over a pc gap left by a mid-loop coro migration (the body
# spliced out; fixed by the recorder's pc-contiguity check). 8/8 CHAOS and
# 12/12 CHAOS+STRESS pass. See design/co_mn_parallel_runtime.md section 8.

bus = {"keys": [], "n": 0, "done": false}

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
