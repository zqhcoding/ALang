# Benchmark: Slice - multi-return value destructuring
function PairReturn(a, b) {
    return a, b
}

function bench_multi_assign() {
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        x, y = PairReturn(i, i + 1)
        sum = sum + x + y
        i = i + 1
    }
    <: sum
}
bench_multi_assign()
