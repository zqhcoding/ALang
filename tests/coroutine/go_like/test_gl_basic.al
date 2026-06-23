#!al
# Go-like: co fn() starts a coroutine like go fn()

function Add(a, b) {
    return a + b
}

c1 = co Add(1, 2)
c2 = co Add(3, 4)
c3 = co Add(5, 6)
<: c1.result
<: c2.result
<: c3.result