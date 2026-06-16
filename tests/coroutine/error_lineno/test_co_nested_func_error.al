# Test 2: error in nested function call inside coroutine
function Div(x, y) {
    return x / y
}

function BadCalc(a, b) {
    return Div(a, b)
}

c = co BadCalc(10, 0)
<: c.result
