#!al
# Exceptions raised inside compiled JIT traces record the same call chain as
# the interpreter: the trace exits and the throw happens on the interpreter
# path, so the innermost frames are the throwing function's. Interpreter
# (--jit=disable) and default JIT must both pass with identical frames.

failCount = {"n": 0}
function Check(name, cond) {
    if !cond {
        failCount["n"] = failCount["n"] + 1
        print("FAIL: " + name)
    }
}

function HotDiv(a, b) {
    acc = 0
    i = 0
    while i < 200 {
        acc += a / b
        i += 1
    }
    return acc
}

function Outer() {
    return HotDiv(10, 0)
}

try {
    Outer()
} catch e {
    Check("the chain records every live frame", len(e.stack) >= 3)
    Check("the innermost frame is the hot function", e.stack[0]["codeName"] == "HotDiv")
    Check("the caller frame follows", e.stack[1]["codeName"] == "Outer")
    Check("the module frame is last", e.stack[len(e.stack) - 1]["codeName"] == "<main>")
    Check("traceback() renders the hot function's frame", e.traceback().contains("at HotDiv ("))
}

# A throw of a user value from inside a hot loop records the same shape.
function HotThrow(k) {
    acc = 0
    i = 0
    while i < 200 {
        acc += i
        if i == k {
            throw Exception("hot failure")
        }
        i += 1
    }
    return acc
}
try {
    HotThrow(150)
} catch e2 {
    Check("a user throw inside a hot loop records the throwing function",
          e2.stack[0]["codeName"] == "HotThrow")
}

if failCount["n"] == 0 {
    print("exception stack under jit: PASS")
} else {
    print("exception stack under jit: " + str(failCount["n"]) + " failures")
    assert(false)
}
