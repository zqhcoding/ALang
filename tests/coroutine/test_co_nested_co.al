# Test: coroutine spawning another coroutine (nested co)
function Inner(n) {
    return n * 2
}

function Outer(n) {
    c = co Inner(n)
    return c.result
}

c = co Outer(5)
<: c.result