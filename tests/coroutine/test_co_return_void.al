# Test: coroutine that returns void (no explicit return)
function DoNothing() {
    x = 42
}

c = co DoNothing()
<: c.done
r = c.result
<: r