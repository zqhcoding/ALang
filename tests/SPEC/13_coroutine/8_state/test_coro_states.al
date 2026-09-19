#!al
# SPEC §13.8: 协程状态 — verify .state returns correct strings for each state

# CORO_READY → "ready": coroutine created but not yet run
function Empty() { return 42 }
c = co Empty()
s = c.state
assert(s == "ready" || s == "running")
r = c.result
assert(c.state == "done")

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
envProcs = os.getEnv("AL_MAXPROCS", "")
parallelMode = envProcs != "" && envProcs != "0" && envProcs != "1"
if !parallelMode {
    assert(c2.state == "suspended")
}
r2 = c2.result
assert(r2 == 7)
assert(c2.state == "done")

<: "state spec OK"
