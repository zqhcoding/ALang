# Test: coroutine class method mutation visibility
# Blocker test for OOP refactoring — spinner coroutine needs to
# share mutable state with main thread via class instance reference.
# A-Lang copies primitives into coroutines but shares objects by reference.
# Class instances are objects, so `this` inside a coroutine method
# should reference the same object as the module-level singleton.

import time

class CoroutineState {
    # Dict for coroutine-safe sharing (same pattern as status.al)
    state = {"flag": false, "count": 0}
    num = 0

    method IsDone() {
        return state["flag"]
    }
    method GetCount() {
        return state["count"]
    }
    method Run() {
        state["flag"] = false
        i = 0
        while i < 5 {
            state["count"] = state["count"] + 1
            num = num + 1
            i = i + 1
            time.sleep(10)
        }
        state["flag"] = true
    }
}

cs = CoroutineState()
handle = co cs.Run()

# Wait for coroutine to finish
while !cs.IsDone() {
    time.sleep(20)
}

c = cs.GetCount()
assert(c == 5, "main thread should see coroutine's dict mutations: count=" + str(c))

n = cs.num
# Note: num is a primitive on the class instance. Coroutines copy module-level
# primitives, but `this.num` inside a method accesses the instance attribute.
# If the coroutine gets a copy of `this`, num won't be updated.
# If `this` is shared by reference, num should be 5.
assert(n == 5, "main thread should see coroutine's primitive attr mutations: num=" + str(n))

<: "All coroutine class mutation tests passed."
