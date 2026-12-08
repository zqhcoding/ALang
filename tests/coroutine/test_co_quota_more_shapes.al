#!al
# Coroutine quota family, second batch: the remaining failing spawn shapes
# (graph callee, annotated-parameter type mismatch) must release their quota
# units exactly like the five shapes pinned in test_co_quota_family.al, so a
# ceiling-bound host can keep spawning after failures.
import capability
import time

done = [0]

function plain(a : int) {
    done[0] = done[0] + 1
    return a
}

class NotAGraph {
}

graphHolder = [void]
notGraphHolder = [NotAGraph()]

assert(capability.setQuota("coroutines", 2) == void, "coroutine ceiling lowered")

# ---- 1. Graph callee: 'co' refuses it and must not burn the unit ----------
failCount = 0
try {
    h = co notGraphHolder[0]()
    h.wait()
    assert(false, "graph-callee spawn must throw")
} catch e {
    failCount = failCount + 1
}

# ---- 2. Annotated-parameter type mismatch ---------------------------------
try {
    h = co plain("not-an-int")
    h.wait()
    assert(false, "annotated-param mismatch spawn must throw")
} catch e {
    failCount = failCount + 1
}
assert(failCount == 2, "two failing spawn shapes recorded, got: " + str(failCount))

# ---- 3. The units are intact: the ceiling accepts two live spawns ---------
handles = []
i = 0
while i < 2 {
    handles.append(co plain(i))
    i = i + 1
}
i = 0
while i < 2 {
    try {
        assert(handles[i].wait(10000) == i, %"post-failure spawn " + str(i) + " returned wrong value")
    } catch e : TimeoutError {
        assert(false, "post-failure spawn " + str(i) + " did not complete")
    }
    i = i + 1
}

# ---- 4. The ceiling still fires for genuinely live coroutines -------------
function sleeper() {
    time.sleep(0.25)
    return 0
}
i = 0
while i < 2 {
    handles.append(co sleeper())
    i = i + 1
}
threw = false
try {
    h = co plain(99)
    h.wait(10000)
} catch e : BudgetExceededError {
    threw = true
}
assert(threw, "the third live spawn must hit the ceiling")
i = 2
while i < 4 {
    try {
        handles[i].wait(10000)
    } catch e : TimeoutError {
        assert(false, "ceiling sleeper " + str(i) + " did not complete")
    }
    i = i + 1
}

h = co plain(7)
assert(h.wait(10000) == 7, "post-completion spawn accepted again")

<: "PASS: coroutine quota second-batch shapes release their units"
