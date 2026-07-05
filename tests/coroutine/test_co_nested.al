function Inner(x) {
    return x * 2
}

function Outer(a) {
    return Inner(a) + Inner(a + 1)
}

c = co Outer(10)
<: c.result
