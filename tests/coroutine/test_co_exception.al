# Test: coroutine with runtime error (div by zero)
function bad_calc(a, b) {
    return a / b
}

c = co bad_calc(10, 0)
# Should throw runtime error propagated to main thread
<: c.result