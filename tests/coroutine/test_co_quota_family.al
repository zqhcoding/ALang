#!al
# Coroutine quota family: failed spawns give the quota unit back, the
# ceiling still fires for genuinely live coroutines, and the method-form
# spawn of an attribute-held function releases the receiver slot (the
# receiver becomes collectible after the spawn loop).

import capability
import gc
import time

done = [0]

# ---- 1. Failed spawns must not permanently burn the quota ------------------
assert(capability.setQuota("coroutines", 4) == void, "coroutine ceiling lowered")

function takesTwo(a, b) {
    return a + b
}
function genFn() {
    yield 1
}
class Empty {
}
callees = [5]
genBox = [genFn]
emptyBox = [Empty()]
emptyBox[0].nope = 1
holder = Empty()
holder.fn = function(a) {
    done[0] = done[0] + 1
    return a + 1
}

failCount = 0
# arity-too-many (dynamic call site)
try {
    h = co takesTwo(1, 2, 3)
    h.wait()
    assert(false, "arity-too-many spawn must throw")
} catch e {
    failCount = failCount + 1
}
# missing required argument
try {
    h = co takesTwo(1)
    h.wait()
    assert(false, "missing-argument spawn must throw")
} catch e {
    failCount = failCount + 1
}
# generator callee
try {
    h = co genBox[0]()
    h.wait()
    assert(false, "generator spawn must throw")
} catch e {
    failCount = failCount + 1
}
# non-function callee
try {
    h = co callees[0]()
    h.wait()
    assert(false, "non-function spawn must throw")
} catch e {
    failCount = failCount + 1
}
# missing method
try {
    h = co emptyBox[0].missingMethod()
    h.wait()
    assert(false, "missing-method spawn must throw")
} catch e {
    failCount = failCount + 1
}
assert(failCount == 5, "five failing spawn shapes recorded, got: " + str(failCount))

# The eight-ish failures above released their units: four live spawns must
# still be accepted (a leaked unit would refuse them with
# BudgetExceededError).
handles = []
i = 0
while i < 4 {
    handles.append(co function() {
        time.sleep(0.15)
    })
    i = i + 1
}
# Completion is observed per handle: a shared counter incremented by
# concurrent sleepers is a read-modify-write race under the documented
# unsynchronized-concurrency contract, not a scheduler signal.
i = 0
while i < 4 {
    try {
        handles[i].wait(10000)
    } catch e : TimeoutError {
        assert(false, "post-failure sleeper " + str(i) + " did not complete")
    }
    i = i + 1
}

# ---- 2. The ceiling still fires for genuinely live coroutines --------------
done[0] = 0
i = 0
while i < 4 {
    handles.append(co function() {
        time.sleep(0.25)
    })
    i = i + 1
}
threw = false
try {
    h = co function() {
        done[0] = done[0] + 1
    }
    h.wait()
} catch e : BudgetExceededError {
    threw = true
}
assert(threw, "the fifth live spawn must hit the ceiling")
i = 4
while i < 8 {
    try {
        handles[i].wait(10000)
    } catch e : TimeoutError {
        assert(false, "ceiling sleeper " + str(i) + " did not complete")
    }
    i = i + 1
}
# Freed by completion: a fresh spawn is accepted again.
h = co function() {
    done[0] = done[0] + 1
}
h.wait()
assert(done[0] == 1, "post-completion spawn accepted")

# ---- 3. Method-form spawn of an attr-held function releases the receiver ---
# `co holder.fn(i)` resolves to a plain function (no 'this' in argNames);
# the receiver slot the compiler pushed must still be popped, or the
# receiver object stays pinned by the leaked operand slot and the weakref
# never dies.
w = weakref(holder)
done[0] = 0
i = 0
while i < 50 {
    h = co holder.fn(i)
    try {
        h.wait(10000)
    } catch e : TimeoutError {
        assert(false, "method-form spawn " + str(i) + " did not complete")
    }
    assert(done[0] == i + 1, "method-form spawn " + str(i) + " side effect recorded")
    i = i + 1
}
holder = 0
gc.collect("full")
gc.collect("full")
assert(w.get() == void, "receiver collectible after method-form spawns")
print("PASS coroutine quota family")
