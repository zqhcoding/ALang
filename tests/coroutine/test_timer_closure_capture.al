# Repro: a method arms a timer (coroutine + sleep) whose callback closure
# dereferences the captured `this` alias (public members only) and calls an
# imported module function. This mirrors the ATUI shape: InputLoop arms a
# flush timer whose closure dereferences the app and posts an event; the
# callback crashes with "TypeError: expected object or string slot for
# CallMethod, got: void".
#
# Expected: observed == "P:tick", exit 0.
# Observed: the callback sees the captured alias as void.

import timer_helper as H
import time

failures = 0

function Check(name, cond) {
    extern failures
    if !cond {
        failures += 1
        <: "FAIL: " + name
    }
    return void
}

class Sched {
    name = ""

    function After(ms, fn) {
        co function() {
            time.sleep(ms / 1000.0)
            fn()
        }
        return void
    }

    function Start(rec) {
        me = this
        me.After(20, function() {
            rec[0] = H.Ping(me.name)
        })
        return void
    }
}

seen = [""]
s = Sched()
s.name = "tick"
s.Start(seen)
time.sleep(0.3)
Check("timer-closure", seen[0] == "P:tick")

if failures > 0 {
    <: "REPRO FAILED"
    exit(1)
}
<: "PASS: timer closure capture verified"
