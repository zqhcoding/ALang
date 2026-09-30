# Stress repro mirroring the downstream ATUI crash shape: a method creates a
# large batch of stored closures (key bindings), then arms timer callbacks
# created in the SAME scope; the creator method returns and a TimerLoop
# coroutine later invokes the timers. Two App lifecycles run back to back.
# Each timer callback must observe its own captured alias/index binding and
# the module-symbol binding. Loop-variable late binding (one binding per
# scope, SPEC 6.5 / stage-5 A4 pin) is avoided via per-closure factory calls.

import timer_helper as H
import time

HEAP = []
ERRS = []
failures = 0

function After(ms, fn) {
    HEAP.append({"at": time.monotonicMs() + ms, "fn": fn})
    return void
}

function TimerLoop() {
    while true {
        time.sleep(0.002)
        i = 0
        while i < len(HEAP) {
            t = HEAP[i]
            if time.monotonicMs() >= t["at"] {
                try {
                    t["fn"]()
                } catch e {
                    ERRS.append(type(e).name + "|" + e.message + "|ln" + str(e.lineno))
                }
                HEAP.remove(t)
            }
            i += 1
        }
    }
}

co TimerLoop()

class KeyMap {
    name = ""
    bound = 0

    function MakeBind(sink, idx) {
        me = this
        tag = "k" + str(idx)
        return function() {
            sink.append(H.Ping(tag) + "|" + me.name + "|" + str(me.bound))
        }
    }

    function BindAll(n, sink) {
        i = 0
        while i < n {
            keymap[i] = MakeBind(sink, i)
            me = this
            me.bound = me.bound + 1
            i += 1
        }
        return void
    }

    function ArmTimers(n, sink) {
        i = 0
        while i < n {
            idx = 100 + i
            fn = MakeBind(sink, idx)
            After(10 + i * 2, fn)
            i += 1
        }
        return void
    }
}

results = []

# Lifecycle 1
app1 = KeyMap()
app1.name = "app1"
app1.keymap = {}
app1.BindAll(43, results)
app1.ArmTimers(5, results)
# Lifecycle 2 starts while lifecycle 1 timers are still pending
app2 = KeyMap()
app2.name = "app2"
app2.keymap = {}
app2.BindAll(43, results)
app2.ArmTimers(5, results)

time.sleep(0.5)

if len(ERRS) > 0 {
    for x : ERRS {
        <: "TIMERLOOP-ERR: " + x
    }
    failures += 1
}

# The 10 timer results land first (timers fire within ~30ms, stored bindings
# never fire). app1's five timers write first, then app2's five.
if len(results) != 10 {
    <: "FAIL: results len=" + str(len(results)) + " want 10"
    failures += 1
}

# Firing order across the two apps is not pinned (parallel scheduling may
# run app2's timers before app1's): verify the multiset of results.
seenK = {}
j = 0
while j < len(results) {
    r = results[j]
    okShape = r.startsWith("P:k1") && (r.endsWith("|app1|43") || r.endsWith("|app2|43"))
    if !okShape {
        <: "FAIL: results[" + str(j) + "]=" + r
        failures += 1
    } else {
        key = r
        c = seenK.get(key, 0)
        seenK[key] = c + 1
    }
    j += 1
}
t = 0
while t < 5 {
    tag = "P:k" + str(100 + t)
    a = seenK.get(tag + "|app1|43", 0)
    b = seenK.get(tag + "|app2|43", 0)
    if a != 1 || b != 1 {
        <: "FAIL: timer result " + tag + " app1=" + str(a) + " app2=" + str(b) + " want 1/1"
        failures += 1
    }
    t += 1
}

if failures > 0 {
    <: "REPRO FAILED: " + str(failures)
    exit(1)
}
<: "PASS: timer closure stress verified"
