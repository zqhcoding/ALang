# waitAll / waitAny combinator contract pins (SPEC 13.2.5 / 13.2.6) plus
# handle .wait() edge semantics (13.2.4). Deterministic by construction:
# gated coroutines (atomic spin on yield) so completion order is commanded,
# never raced. Excluded here (known defect, see reviews/issues/):
# - waitAll on a pure-int list silently returns [] (intMode blindness)
# - waitAny on a pure-int list misreports "non-empty list" ValueError
function Ok(v) {
    return v
}
function Boom() {
    throw Exception("combinator-fault")
}
import time

function Gated(gate, out) {
    while gate.get() == 0 {
        yield
    }
    return out
}

# --- waitAll ---
r = waitAll([])
assert(type(r).name == "list" && r.len == 0, "waitAll empty list -> empty list")

a = co Ok(11)
b = co Ok(22)
rs = waitAll([b, a])
assert(rs.len == 2 && rs[0] == 22 && rs[1] == 11, "waitAll results follow input order")

# DONE fast path: already-joined coros
rs2 = waitAll([a, b])
assert(rs2[0] == 11 && rs2[1] == 22, "waitAll over done coros")

# timeout: TimeoutError, children NOT cancelled, late results still delivered
ga = atomic(0)
slow = co Gated(ga, 77)
timedOut = false
try {
    waitAll([slow], 40)
    assert(false, "waitAll must time out")
} catch e {
    timedOut = true
    assert(type(e).name == "TimeoutError", "timeout class: " + type(e).name)
}
assert(timedOut, "waitAll timed out")
assert(slow.done == false, "waitAll timeout must not cancel the child")
ga.set(1)
assert(slow.result == 77, "child completes after waitAll timeout")

# non-handle elements must throw TypeError (string / bool validated)
try {
    waitAll(["x"])
    assert(false, "waitAll str element must throw")
} catch e {
    assert(type(e).name == "TypeError", "str element: " + type(e).name)
}
try {
    waitAll([true])
    assert(false, "waitAll bool element must throw")
} catch e {
    assert(type(e).name == "TypeError", "bool element: " + type(e).name)
}

# --- waitAny ---
try {
    waitAny([])
    assert(false, "waitAny empty list must throw")
} catch e {
    assert(type(e).name == "ValueError", "waitAny empty: " + type(e).name)
}

# first-done index, commanded by gates
ga2 = atomic(0)
gb2 = atomic(0)
wa = co Gated(ga2, 1)
wb = co Gated(gb2, 1)
ga2.set(1)
idx = waitAny([wa, wb])
assert(idx == 0, "waitAny returns the completed child's index, got " + str(idx))
assert(wb.done == false, "waitAny does not touch the other child")
gb2.set(1)
waitAll([wa, wb])

# waitAny timeout
gc = atomic(0)
wc = co Gated(gc, 1)
try {
    waitAny([wc], 40)
    assert(false, "waitAny must time out")
} catch e {
    assert(type(e).name == "TimeoutError", "waitAny timeout class: " + type(e).name)
}
assert(wc.done == false, "waitAny timeout leaves the child running")
gc.set(1)
assert(wc.result == 1, "gated child finishes after waitAny timeout")

# faulting children observed via waitAll and waitAny. Pins here are
# parallel-runtime only (the suite default): the single-worker runtime's
# fault delivery is position-sensitive and can classify an in-observation
# fault as unobserved (process fatal) - tracked in reviews/issues/. In the
# covered runtime the rethrow is catchable and idempotent; class/message form
# diverges by runtime (single-worker preserves the original exception per
# SPEC 27.5.1, parallel wraps as RuntimeError per 13.2.1 - same issue). The
# faulted child is listed FIRST: a fault floating at a scheduling point
# before its observation kills a single-worker process by design (SPEC
# 13.6/13.14 defer only in parallel).
import os
if os.getEnv("AL_CO_MAXPROCS", "") != "1" {
    f = co Boom()
    g = co Ok(3)
    try {
        waitAll([f, g])
        assert(false, "waitAll must rethrow a faulted child")
    } catch e {
        assert(type(e).name == "RuntimeError" || type(e).name == "Exception", "fault class: " + type(e).name)
    }
    try {
        waitAll([f, g])
        assert(false, "waitAll fault rethrow must be idempotent")
    } catch e {
        assert(type(e).name == "RuntimeError" || type(e).name == "Exception", "fault class on repeat: " + type(e).name)
    }
    # waitAny: returns the faulted child's index (no interception, SPEC 13.2.6)
    q = co Boom()
    qi = waitAny([q])
    assert(qi == 0, "waitAny over a faulted child returns its index")
    try {
        q.result
        assert(false, "faulted child .result must rethrow")
    } catch e {
        assert(type(e).name == "RuntimeError" || type(e).name == "Exception", "fault via result: " + type(e).name)
    }
}

# --- handle .wait edges ---
# wait(0) on an incomplete coro -> TimeoutError, child unaffected
gd = atomic(0)
wd = co Gated(gd, 5)
try {
    wd.wait(0)
    assert(false, "wait(0) on a running coro must time out")
} catch e {
    assert(type(e).name == "TimeoutError", "wait(0) class: " + type(e).name)
}
gd.set(1)
assert(wd.wait(3000) == 5, "wait after timeout still delivers")

# argument validation
we = co Ok(1)
try {
    we.wait("x")
    assert(false, "wait non-int timeout must throw")
} catch e {
    assert(type(e).name == "TypeError", "wait non-int: " + type(e).name)
}
try {
    we.cancel(1)
    assert(false, "cancel with args must throw")
} catch e {
    assert(type(e).name == "TypeError", "cancel with args: " + type(e).name)
}
assert(we.result == 1, "validated coro still finishes")

<: "PASS audit wait combinators"
