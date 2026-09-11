# Test 7: check coroutine state after error
function BadCalc(a, b) {
    return a / b
}

c = co BadCalc(10, 0)
try {
    <: c.result
} catch e {
    <: "caught: " + str(e)
}
<: c.done
