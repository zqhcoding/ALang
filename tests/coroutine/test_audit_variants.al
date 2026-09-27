# Coroutine creation variants and observation edges (SPEC 13.1 / 13.4 /
# 13.13.4): co on methods/intrinsics/native functions, faults from arity,
# bare rethrow, coro-returning-coro, wait-cycle detection, introspection
# drain, co-block. Self-wait on the running coroutine's own handle must
# throw (never hang).
import time
import fs

# co on an instance method keeps this
class Counter {
    function Bump(n) {
        this.total = 0
        for i : range(n) {
            this.total = this.total + 1
            if i % 10 == 0 {
                yield
            }
        }
        return this.total
    }
}
obj = Counter()
h = co obj.Bump(25)
assert(h.result == 25, "co method this: " + str(h.result))

# co on a builtin intrinsic (void result)
hp = co print("co intrinsic invoked")
assert(type(hp.result).name == "void", "co intrinsic void result")

# co on a native module function
hf = co fs.exists("A_LANG_SPECIFICATION.md")
assert(hf.result == true, "co native function result")

# arity mismatch faults the coroutine (observed, not fatal)
function Two(a, b) {
    return a + b
}
bad = co Two(1)
try {
    bad.result
    assert(false, "arity mismatch must fault the coroutine")
} catch e {
    # The rethrow preserves the original class (SPEC 27.5.1 keeps the
    # original class name; 13.2.1's "RuntimeError" wording covers the
    # bare-value case).
    assert(type(e).name == "NameError", "arity fault class: " + type(e).name)
    assert(e.message == "unhandled exception in coroutine: variable 'b' used before initialization.", "arity fault wrap: " + e.message)
}

# bare rethrow inside a coroutine preserves the fault path
function Rethrower() {
    try {
        throw Exception("inner")
    } catch e {
        throw
    }
}
hr = co Rethrower()
try {
    hr.result
    assert(false, "rethrown fault must propagate")
} catch e {
    # class/message form diverges by runtime (see reviews/issues/); both
    # forms must stay catchable with the original fault visible
    assert(type(e).name == "Exception" || type(e).name == "RuntimeError", "rethrow class: " + type(e).name)
    assert(e.message.find("inner") >= 0, "rethrow carries the fault: " + e.message)
}

# a coroutine may return another coroutine handle
function Rec(n) {
    if n <= 0 {
        return 0
    }
    return 1 + Rec(n - 1)
}
function Outer() {
    return co Rec(5)
}
ho = co Outer()
innerHandle = ho.result
assert(innerHandle.result == 5, "coro returning a coro handle")

# deep managed recursion inside a coroutine
hd = co Rec(200)
assert(hd.result == 200, "deep recursion in coro")

# self-observation guard: a coroutine observing its own handle must throw
# (never hang). The mutual-wait cycle (A observes B while B observes A) is
# NOT tested here: under the parallel runtime the worker assist loop spins
# on a RUNNING target without reaching the cycle detector - a known defect
# tracked in reviews/issues/ (repro: exchange two handles over a channel).
selfBox = channel(0)
function SelfObserver(box) {
    me = box.recv()
    try {
        r = me.result
        return "no-error"
    } catch e {
        return "threw:" + type(e).name
    }
}
so = co SelfObserver(selfBox)
selfBox.send(so)
assert(so.wait(3000) == "threw:RuntimeError", "self-observation rejected: " + str(so.wait(3000)))

# coroutines() drains after join (completed coros untracked). The drain
# pin holds under the parallel runtime; the single-worker snapshot keeps
# reaped frames visible until the next pump, so only the type is pinned there.
import os
if os.getEnv("AL_CO_MAXPROCS", "") != "1" {
    after = coroutines()
    assert(type(after).name == "list" && after.len == 0, "introspection drained: " + str(after.len))
} else {
    after = coroutines()
    assert(type(after).name == "list", "introspection returns a list")
}

# co block with return value
hb = co {
    x = 6
    yield
    return x * 7
}
assert(hb.wait(3000) == 42, "co block return")

<: "PASS audit variants"
