# Benchmark: Function - closure capture and invocation
function MakeAdder(n) {
    return function _(x) {
        return x + n
    }
}

function bench_closure_capture() {
    add5 = MakeAdder(5)
    add10 = MakeAdder(10)
    add20 = MakeAdder(20)
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        sum = sum + add5(i) + add10(i) + add20(i)
        i = i + 1
    }
    <: sum
}
bench_closure_capture()
