# Regression (fault attrs through coScope.wait): a scope child dying from an
# uncaught sys.exit(7) is rethrown at sc.wait via ThrowCoroFault - which
# rebuilt the fault with the 4-arg constructor, dropping the original value
# slot and its typed extension attributes. The catch could not inspect
# .code, and a rethrow reaching the top level exited 0 instead of 7. The
# observer rethrow must preserve the fault's ext attrs (same contract as
# the generator fault delivery, SPEC 13.9.1 / 13.13.3).

import sys

sc = coScope()

function ExitSeven() {
    sys.exit(7)
}

sc.run(ExitSeven)

caught = false
codeSeen = void
try {
    res = sc.wait(3000)
    assert(false, "scope child fault must rethrow at sc.wait")
} catch e {
    assert(type(e).name == "SystemExit", "fault class preserved: " + type(e).name)
    codeSeen = e.code
    caught = true
}
assert(caught, "SystemExit observed at sc.wait")
assert(codeSeen == 7, "typed attribute .code preserved through sc.wait (got " + str(codeSeen) + ")")

<: "PASS test_co_fault_result_scope_wait_attrs"
