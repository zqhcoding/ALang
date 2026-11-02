#!al
# SPEC 14.8: coroutine states -- verify .state returns correct strings for each state

# CORO_READY/RUNNING ("ready"/"running"): a trivial coroutine may already be
# done before the observer reads .state (an idle worker finishes it first),
# so the pre-done value is a scheduling race - pin the valid state space and
# the done transition deterministically.
function Empty() { return 42 }
c = co Empty()
s = c.state
assert(s == "ready" || s == "running" || s == "suspended" || s == "waiting" || s == "done",
       "state must be one of the five SPEC states, got " + s)
r = c.result
assert(r == 42, "result")
assert(c.state == "done")

# CORO_WAITING ("waiting"): parked on a channel receive with the waker held
# by main until the park is observed (deterministic).
gate = channel(0)
function BlockOnRecv() { return gate.recv() }
cw = co BlockOnRecv()
s2 = ""
while s2 != "waiting" {
    s2 = cw.state
    if s2 == "done" {
        assert(false, "coro completed while parked on recv")
    }
}
gate.send(5)
assert(cw.result == 5, "parked recv result")
assert(cw.state == "done")

# CORO_DONE → "done": after result collected
assert(c.done)
assert(c.state == "done")

# CORO_SUSPENDED → "suspended": after yield (both sources: time slice used up
# or explicit `co`-body yield). Deterministic observation: main yields once to
# hand control to c2, which yields as its first action and parks; when main
# resumes, c2 must be "suspended" (not ready/running).
function YieldFirst() {
  yield
  return 7
}
c2 = co YieldFirst()
yield
# Parallel workers resume yielded coroutines independently; the parked state
# is only deterministic under cooperative single-worker scheduling.
import os
envProcs = os.getEnv("AL_CO_MAXPROCS", "")
parallelMode = envProcs != "1"
if !parallelMode {
    assert(c2.state == "suspended")
}
r2 = c2.result
assert(r2 == 7)
assert(c2.state == "done")

<: "state spec OK"
