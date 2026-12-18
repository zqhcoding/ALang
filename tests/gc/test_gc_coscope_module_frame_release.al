# Test: module-top-level coScope.run leaves no operand-stack residue.
#
# HandleScopeMethod("run") reused SpawnCoroFromStack for the spawn; the spawn
# pushes the coroutine handle slot (the `co` instruction's expression value)
# onto the caller's operand stack, but the method-call contract consumes
# [obj, args...] and pushes the method's own result. The stray slot shifted
# the pop accounting, so one receiver copy survived at the operand-stack
# bottom. A module top-level frame lives to process exit, and the scope
# object held through that stale slot never became collectable (module
# variables, weakrefs and explicit collects all reported it alive).
#
# The guard drives the method form (scope.run at module top level AND inside
# a function frame) and the plain `co` spawn as a control. After the scope
# variable is cleared and the heap churned, every weakref upgrade must return
# void.
import gc
import time

function churn() {
    k = 0
    while k < 20000 {
        t = {"a": k}
        k += 1
    }
}

function settleAndAssertGone(w, label) {
    churn()
    time.sleep(0.05)
    churn()
    gc.collect("full")
    gc.collect("full")
    assert(w.get() == void, label + ": scope object still retained after the variable was cleared")
    <: label + ": released\n"
}

scope = coScope()
w = weakref(scope)
scope.run(function() { return 1 })
scope.wait()
scope = void
settleAndAssertGone(w, "module-top-level scope.run")

function runInFn() {
    s = coScope()
    wf = weakref(s)
    s.run(function() { return 2 })
    s.wait()
    s = void
    return wf
}
wf = runInFn()
settleAndAssertGone(wf, "in-function scope.run")

function coTarget() {
    return 3
}
coHandle = co(coTarget())
coHandle.wait()
coHandle = void
churn()
time.sleep(0.05)
gc.collect("full")
<: "co-form control done\n"
