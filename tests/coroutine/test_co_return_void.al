# Test: coroutine that returns void (no explicit return)
function do_nothing() {
    x = 42
}

c = co do_nothing()
<: c.done
r = c.result
<: r