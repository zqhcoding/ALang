# Repro: a closure whose creating method has RETURNED loses its captured
# `this` alias (and captured locals) when the closure is later invoked from
# another coroutine (the ATUI timer shape: After stores the callback in a
# heap; a TimerLoop coroutine invokes it after the arming method returned).
#
# Case A (creator still alive at fire time): works.
# Case B (creator returned before fire): the callback crashes / reads void.
#
# Expected: both cases observe "P:tick".
# Observed: case B leaves the record empty (fault inside the coroutine).

import timer_helper as H
import time

HEAP = []
failures = 0

function Check(name, cond) {
    extern failures
    if !cond {
        failures += 1
        <: "FAIL: " + name
    }
    return void
}

function After(ms, fn) {
    HEAP.append({"at": time.monotonicMs() + ms, "fn": fn})
    return void
}

function TimerLoop() {
    while true {
        time.sleep(0.005)
        i = 0
        while i < len(HEAP) {
            t = HEAP[i]
            if time.monotonicMs() >= t["at"] {
                t["fn"]()
                HEAP.remove(t)
            }
            i += 1
        }
    }
}

class App2 {
    name = ""

    function Arm(ms, rec) {
        me = this
        return After(ms, function() {
            try {
                rec[0] = H.Ping(me.name)
            } catch e {
                rec[0] = "ERR:" + str(e)
            }
        })
    }
}

seenA = [""]
a = App2()
a.name = "tick"
a.Arm(20, seenA)
# case A: the creator stays alive (busy loop) until the timer fires
deadline = time.monotonicMs() + 300
while time.monotonicMs() < deadline {
    time.sleep(0.01)
}
Check("caseA-creator-alive", seenA[0] == "P:tick")

seenB = [""]
b = App2()
b.name = "tock"
b.Arm(20, seenB)
# case B: the creator returns immediately (this function returns; the timer
# fires later from the TimerLoop coroutine)
time.sleep(0.3)
Check("caseB-creator-returned", seenB[0] == "P:tick")

if failures > 0 {
    <: "REPRO FAILED: " + str(failures) + " check(s) failed"
    exit(1)
}
<: "PASS: timer heap closure verified"
