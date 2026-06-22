# Bug reproduction: co keyword cannot call class instance methods.
#
# Expected: h = co inst.Run() starts a coroutine on the instance method.
# Actual: runtime error "object has no attribute 'Run'" — the co keyword
# only supports calling module-level functions, not class instance methods.
#
# The equivalent module-level function call (co ModuleWrapper()) works.
# This means class methods cannot be directly used as coroutine entry points.
# Workaround: use a module-level wrapper function with extern to call
# the instance method.

import time

class CoTestClass {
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
    method IsDone() { return state["done"] }
    method GetCount() { return state["count"] }
}

_inst = CoTestClass()

# Test 1: co on instance method — this SHOULD work but currently fails
# Expected: coroutine starts, Run() executes on the instance
# Actual: "object has no attribute 'Run'" error
try {
    h = co _inst.Run()
    h.result
    assert(_inst.IsDone() == true, "co instance method should complete")
    assert(_inst.GetCount() == 5, "co instance method should mutate state")
    <: "PASS: co instance.Method() works"
} catch e {
    <: "FAIL: co instance.Method() error: " + e
    <: "BUG: co keyword cannot call class instance methods"
}

# Test 2: co on module-level wrapper — this works as expected
function WrapperRun() {
    extern _inst
    _inst.Run()
}

# Reset state for second test
_inst.state = {"done": false, "count": 0}
h2 = co WrapperRun()
h2.result
assert(_inst.IsDone() == true, "module wrapper coroutine should complete")
assert(_inst.GetCount() == 5, "module wrapper coroutine should mutate state")
<: "PASS: co on module-level wrapper works (workaround confirmed)"
