# Regression: ThrowCoroFault (the .result/.wait observer rethrow) rebuilt
# the fault with the 4-arg constructor - dropping the original value slot
# and its typed extension attributes. A coroutine dying from an uncaught
# sys.exit(7) was rethrown at the observer as SystemExit WITHOUT .code, so
# a catch could not inspect the exit code and a rethrow that reached the
# top level exited 0 instead of 7. The observer rethrow must preserve the
# fault's value slot and ext attrs (same contract as the generator fault
# delivery, SPEC 13.9.1).

import sys

function ExitSeven() {
    sys.exit(7)
}

c = co ExitSeven()

caught = false
codeSeen = void
try {
    c.result
    assert(false, "sys.exit fault must rethrow at .result")
} catch e {
    assert(type(e).name == "SystemExit", "fault class preserved: " + type(e).name)
    codeSeen = e.code
    caught = true
}
assert(caught, "SystemExit observed")
assert(codeSeen == 7, "typed attribute .code preserved through .result (got " + str(codeSeen) + ")")

# Idempotent repeat observation keeps the typed shape.
try {
    c.result
    assert(false, "repeat observation must rethrow")
} catch e {
    assert(type(e).name == "SystemExit" && e.code == 7, "repeat observation keeps class + .code")
}

# The same contract through c.wait().
c2 = co ExitSeven()
try {
    c2.wait(2000)
    assert(false, "wait must rethrow the fault")
} catch e {
    assert(type(e).name == "SystemExit" && e.code == 7, "wait rethrow keeps class + .code")
}

<: "PASS test_co_fault_result_typed_attrs"
