#!al
# Positive pins: coroutine state matrix and .done/.result
# contracts (13.2).
# - right after co, the coroutine has not completed (.done false)
# - a yielding worker observes "suspended" from the outside (main-yield dance)
# - after .result the state is "done" and .done is true

function Worker() {
    yield
    return 42
}

# .done==false right after co: a trivial worker may already be done before
# the observer reads .done (an idle machine completes it first), so the
# deterministic pin parks the coroutine on a channel that main holds.
gate = channel(0)
function Parked() { return gate.recv() }
cp = co Parked()
# Wait for the park to be observable (the coro passes through running while
# a worker claims it); the loop is bounded by the coro's recv park.
s2 = ""
while s2 != "waiting" {
    s2 = cp.state
    if s2 == "done" {
        assert(false, "coro completed while parked on recv")
    }
}
assert(cp.done == false, ".done is false while parked on recv")
assert(cp.state == "waiting", "parked worker is waiting, got " + cp.state)
gate.send(9)
assert(cp.result == 9, "parked worker result")
assert(cp.done == true, ".done after result is true")

c = co Worker()
# A yielding worker has not completed by the time main's next statement runs
# only in cooperative scheduling; under parallel it may already be done, so
# .done is not pinned here (the parked shape above covers it). The state is
# read once: a disjunction over separate reads watches a moving target (the
# worker can pass through several states during the evaluation) and may match
# none of them although every single read showed a valid state.
stateNow = c.state
assert(stateNow == "ready" || stateNow == "running" || stateNow == "suspended" || stateNow == "waiting" ||
       stateNow == "done",
       "state must be one of the five SPEC states, got " + stateNow)

# deterministic suspended observation: main yields once, handing the worker
# its slice; the worker parks at its yield and main resumes (dance)
# Parallel workers resume yielded coroutines independently; the parked state
# is only deterministic under cooperative single-worker scheduling.
import os
envProcs = os.getEnv("AL_CO_MAXPROCS", "")
parallelMode = envProcs != "1"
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
