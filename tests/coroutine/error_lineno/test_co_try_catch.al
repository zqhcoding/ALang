# Test 6: try/catch in main thread wraps .result
function BadCalc(a, b) {
    return a / b
}

c = co BadCalc(10, 0)
try {
    <: c.result
} catch e {
    <: "caught: " + str(e)
}
