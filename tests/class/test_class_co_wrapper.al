# Test: coroutine sharing via module-level wrapper calling singleton method
# This is the pattern we'll use: SpinnerRun stays module-level,
# but calls _spinner.Run() internally.

import time

class CoTest {
    state = {"done": false, "count": 0}
    method Run() {
        state["done"] = false
        i = 0
        while i < 5 {
            state["count"] = state["count"] + 1
            i = i + 1
            time.sleep(10)
        }
        state["done"] = true
    }
    method IsDone() {
        return state["done"]
    }
    method GetCount() {
        return state["count"]
    }
}

_ct = CoTest()

# Module-level wrapper — this is what co calls
function RunWrapper() {
    extern _ct
    _ct.Run()
}

h = co RunWrapper()

# Wait for completion
while !_ct.IsDone() {
    time.sleep(20)
}

c = _ct.GetCount()
assert(c == 5, "main thread should see coroutine mutations via wrapper: count=" + str(c))

<: "coroutine wrapper pattern test passed."
