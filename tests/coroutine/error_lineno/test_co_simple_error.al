# Test 1: simple error inside coroutine - check error line number
function BadCalc(a, b) {
    x = 10
    y = 20
    return a / b
}

c = co BadCalc(10, 0)
<: c.result
