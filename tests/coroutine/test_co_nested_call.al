# Test: coroutine calling another function (multi-frame stack)
function Helper(x) {
    return x * 3
}

function Compute(n) {
    a = Helper(n)
    b = Helper(n + 1)
    return a + b
}

c = co Compute(5)
<: c.result