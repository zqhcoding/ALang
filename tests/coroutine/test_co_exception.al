# Test: coroutine with runtime error (div by zero)
function BadCalc(a, b) {
    return a / b
}

c = co BadCalc(10, 0)
# Should throw runtime error propagated to main thread
<: c.result