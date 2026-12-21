#!al
# Guard: the coroutine table's Park/Wake/CancelWake contract (the
# CoroBlockWithCleanup/CoroBlockWithAbandon/CoroUnblock/CoroUnblockByContext/
# CancelStagedNativeWake consolidation). A park through the status channel
# yields and resumes (yield_probe already pins the happy path); the probes
# here pin the refusal/validation surface: a nested-native park reports
# LANG_EXCEPTION_PENDING with a catchable RuntimeError, flags != 0 and a
# missing ioContext are LANG_INVALID_ARG, and the frame-free Wake accepts a
# context nobody is parked on (delivered with zero woken coroutines).

import api_probe_mod as probe
import gc

# Validation surface (no coroutine interaction).
assert(probe.parkBadFlags() == 1, "flags != 0 on Park is LANG_INVALID_ARG")
assert(probe.wakeNoContext() == 1, "a missing ioContext on Wake is LANG_INVALID_ARG")
assert(probe.wakeFrameFree(12345) == 0, "the frame-free Wake on an unmatched context delivers (nothing parked)")

# Nested-native park refusal: call yield_probe through an ALang callback, so
# the callback runs nested inside a native call and its Park must be refused
# with a catchable RuntimeError.
caught = false
errMsg = ""
try {
    probe.callYielder(function() {
        return probe.parkNestedStatus()
    })
} catch e : RuntimeError {
    caught = true
    errMsg = str(e)
}
assert(caught, "a nested-native park raises a catchable RuntimeError, got: " + errMsg)
assert(errMsg.contains("nested"), "the nested-park refusal names the nested context: " + errMsg)

# The happy path still works: yield_probe parked OUTSIDE a nested call.
assert(probe.yieldProbe() == 777, "the park/resume round trip still returns 777")

<: "PASS native park contract"
