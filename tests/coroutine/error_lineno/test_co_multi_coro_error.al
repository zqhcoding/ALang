# Test 4: multiple coroutines in readyQueue, one errors
function Good(x, y) {
    return x + y
}

function Bad(x, y) {
    z = 0
    return x / z
}

c1 = co Good(1, 2)
c2 = co Bad(10, 0)
<: c2.result
