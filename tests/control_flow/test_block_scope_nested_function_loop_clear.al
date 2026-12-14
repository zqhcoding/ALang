#!al
# A1: a loop-body binding captured by a nested function survives the loop's
# exit clears. The clear-at-loop-exit must not release a slot the closure
# captured: the closure extends the binding's lifetime.
function MakeCounter() {
    n = 0
    result = void
    i = 0
    while i < 3 {
        n = n + i
        step = i
        result = function() { return step }
        i = i + 1
    }
    return result
}
b = MakeCounter()
assert(b() == 2, "the captured loop-body binding keeps its last value")

# Module level: the same shape, the closure created in the last iteration
# still reads its captured value after the loop ends.
keeper = void
k = 0
while k < 3 {
    slotVal = k * 10
    keeper = function() { return slotVal }
    k = k + 1
}
assert(keeper() == 20, "module-level loop-body capture survives the exit clear")

<: "PASS block scope nested function loop clear"
