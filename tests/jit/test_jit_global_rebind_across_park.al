#!al
# Guard: a module global rebound by another coroutine while the main coroutine
# parks inside a compiled trace must be read at its new value on every later
# iteration. The recovery path used to re-consume one pre-rebind value.
gVal = 7
chA = channel(0)
chB = channel(0)
function Flipper() {
    chA.recv()
    extern gVal
    gVal = 1.5
    chB.send(1)
}
function coroGlobalLoop(n) {
    total = 0.0
    i = 0
    while i < n {
        total = total + gVal
        if i == 1500 {
            chA.send(1)
            chB.recv()
        }
        i += 1
    }
    return total
}
flipper = co Flipper()
t = coroGlobalLoop(3000)
r = flipper.wait(3000)
expected = 1501.0 * 7.0 + 1499.0 * 1.5
assert(t == expected, "rebind replay skewed the total: " + str(t))
println("PASS jit cross-coroutine rebind")
