# Test: coroutine with closure (captures outer variable)
function MakeCounter(n) {
    count = 0
    function step() {
        extern count
        count = count + 1
        return count + n
    }
    return step
}

fn = MakeCounter(10)
c = co fn()
<: c.result