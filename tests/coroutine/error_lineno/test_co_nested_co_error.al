# Test 3: nested coroutine (A spawns B, B errors, error propagates)
function Inner(x, y) {
    return x / y
}

function Outer(a, b) {
    c2 = co Inner(a, b)
    return c2.result
}

c = co Outer(10, 0)
<: c.result
