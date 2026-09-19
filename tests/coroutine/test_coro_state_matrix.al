#!al
# Positive pins: coroutine state matrix (SPEC 13.2.3/13.8) and .done/.result
# contracts (13.2).
# - right after co, the coroutine has not completed (.done false)
# - a yielding worker observes "suspended" from the outside (main-yield dance)
# - after .result the state is "done" and .done is true

function Worker() {
    yield
    return 42
}

c = co Worker()
assert(c.done == false, ".done is false right after creation")

# deterministic suspended observation: main yields once, handing the worker
# its slice; the worker parks at its yield and main resumes (SPEC 13.8 dance)
# Parallel workers resume yielded coroutines independently; the parked state
# is only deterministic under cooperative single-worker scheduling.
import os
envProcs = os.getEnv("AL_MAXPROCS", "")
parallelMode = envProcs != "" && envProcs != "0" && envProcs != "1"
yield
if !parallelMode {
    assert(c.state == "suspended", "yielding worker is suspended while main runs, got " + c.state)
}

r = c.result
assert(r == 42, "result value")
assert(c.state == "done", "state after .result is done, got " + c.state)
assert(c.done == true, ".done after .result is true")

# a plain (non-yielding) worker goes straight to done
function Quick() {
    return 7
}
c2 = co Quick()
r2 = c2.result
assert(r2 == 7, "quick worker result")
assert(c2.state == "done" && c2.done == true, "quick worker terminal state")

<: "PASS: coroutine state matrix"
