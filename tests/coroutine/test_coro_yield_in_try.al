#!al
# Positive pins: yield inside try/catch inside a coroutine -- the coroutine
# suspends inside the protected region, resumes, and completes normally
# (SPEC 13.9: yield is a statement valid inside if/while bodies). The
# suspended state is observed with the deterministic main-yield dance.

function W() {
    try {
        yield
        resumed = true
    } catch e {
        resumed = false
    }
    if (resumed) {
        return 7
    }
    return -1
}

c = co W()
# hand the worker its slice deterministically: it parks at the yield inside try
import os
envProcs = os.getEnv("AL_MAXPROCS", "")
parallelMode = envProcs != "" && envProcs != "0" && envProcs != "1"
yield
if !parallelMode {
    assert(c.state == "suspended", "yield inside try suspends, got " + c.state)
}
r = c.result
assert(r == 7, "execution resumes after the yield inside try, got " + str(r))
assert(c.state == "done", "terminal state")

# yield inside a while inside try, with a counter
function Looper(n) {
    total = 0
    try {
        i = 0
        while (i < n) {
            i += 1
            total += i
            if (i < n) {
                yield
            }
        }
    } catch e {
        total = -100
    }
    return total
}

c2 = co Looper(3)
yield
if !parallelMode {
    assert(c2.state == "suspended", "loop yield suspends")
}
r2 = c2.result
assert(r2 == 6, "loop completes across yields, got " + str(r2))

<: "PASS: yield inside try"
