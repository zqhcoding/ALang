# Test: coroutine with closure (captures outer variable)
function make_counter(n) {
    count = 0
    function step() {
        count = count + 1
        return count + n
    }
    return step
}

fn = make_counter(10)
c = co fn()
<: c.result