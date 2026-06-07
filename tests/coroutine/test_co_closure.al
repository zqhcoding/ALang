# Test: coroutine with closure (captures outer variable)
function MakeCounter(n) {
    count = 0
    function step() {
        count = count + 1
        return count + n
    }
    return step
}

fn = MakeCounter(10)
c = co fn()
<: c.result