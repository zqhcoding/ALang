function inner(x) {
    return x * 2
}

function outer(a) {
    return inner(a) + inner(a + 1)
}

c = co outer(10)
<: c.result
