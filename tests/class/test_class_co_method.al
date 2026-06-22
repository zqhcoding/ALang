# Test: can co be called on a class instance method?
# If this fails, SpinnerRun must remain as module-level function
# calling the singleton instance methods.

import time

class CoTest {
    state = {"done": false}
    method Run() {
        state["done"] = false
        time.sleep(50)
        state["done"] = true
    }
}

ct = CoTest()

# Test 1: direct co on instance method
h = co ct.Run()
while !ct.state["done"] {
    time.sleep(20)
}
assert(ct.state["done"] == true, "co on instance method should work")

<: "co instance method test passed."
