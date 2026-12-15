#!al
# A coroutine or generator that dies from an uncaught exception carries the
# FAULTING coroutine's call chain: observing the fault (.result, .wait,
# next()) raises with e.stack recording the frames inside the failed body,
# not the observation site.

failCount = {"n": 0}
function Check(name, cond) {
    if !cond {
        failCount["n"] = failCount["n"] + 1
        print("FAIL: " + name)
    }
}

# ---- a coroutine fault observed through .wait
function Boom() {
    return 10 / 0
}
h = co Boom()
try {
    r = h.wait(2000)
} catch e {
    Check("the fault carries the faulting frames", len(e.stack) >= 2)
    Check("the innermost frame is inside the coroutine body", e.stack[0]["codeName"] == "Boom")
    Check("the faulting frame names its line", e.stack[0]["lineno"] > 0)
    Check("traceback() renders the faulting chain", e.traceback().contains("at Boom ("))
}

# ---- the same fault observed through .result (idempotent redelivery)
h2 = co Boom()
try {
    _ = h2.result
} catch e2 {
    Check("a .result observation records the same chain", e2.stack[0]["codeName"] == "Boom")
}

# ---- a generator fault observed through next()
function Gen() {
    yield 1
    return 10 / 0
}
g = Gen()
_ = next(g)
try {
    _ = next(g)
} catch e3 {
    Check("the generator fault carries the body's frames", len(e3.stack) >= 2)
    Check("the innermost frame is the generator body", e3.stack[0]["codeName"] == "Gen")
}

# ---- a generator fault inside a for-in loop (the loop consumes the body)
function Gen2() {
    yield 1
    throw ValueError("body failure")
}
acc = 0
try {
    for v : Gen2() {
        acc += v
    }
} catch e4 {
    Check("a for-in over a failing generator records the body frame", e4.stack[0]["codeName"] == "Gen2")
    Check("the body fault keeps its type", type(e4).name == "ValueError")
}

if failCount["n"] == 0 {
    print("coroutine fault stack: PASS")
} else {
    print("coroutine fault stack: " + str(failCount["n"]) + " failures")
    assert(false)
}
