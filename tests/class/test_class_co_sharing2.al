# Test: class instance shared with coroutine via extern
# Use .result to wait for coroutine completion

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
}

h = co CoSetFlag()
r = h.result

# Main thread checks after coroutine completes
f = _ss.GetFlag()
if f == true {
    <: "PASS: class instance mutation visible from main thread after coroutine"
} else {
    <: "FAIL: class instance mutation NOT visible — instance was copied into coroutine"
}
