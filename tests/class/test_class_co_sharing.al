# Test: does a coroutine see module-level class instance as shared or copied?
# A-Lang copies primitives into coroutine scope, but objects (dicts, class instances)
# should be shared by reference. This test verifies that.

import time

class SharedState {
    state = {"flag": false}
    method SetFlag() {
        state["flag"] = true
    }
    method GetFlag() {
        return state["flag"]
    }
}

_ss = SharedState()

function CoSetFlag() {
    extern _ss
    _ss.SetFlag()
    time.sleep(10)
}

h = co CoSetFlag()
time.sleep(50)

# Main thread checks if it sees the mutation
f = _ss.GetFlag()
if f {
    <: "PASS: class instance is shared by reference with coroutine"
} else {
    <: "FAIL: class instance was copied into coroutine — mutation not visible"
}
