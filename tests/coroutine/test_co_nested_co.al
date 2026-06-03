# Test: coroutine spawning another coroutine (nested co)
function inner(n) {
    return n * 2
}

function outer(n) {
    c = co inner(n)
    return c.result
}

c = co outer(5)
<: c.result