# Test: coroutine calling another function (multi-frame stack)
function helper(x) {
    return x * 3
}

function compute(n) {
    a = helper(n)
    b = helper(n + 1)
    return a + b
}

c = co compute(5)
<: c.result