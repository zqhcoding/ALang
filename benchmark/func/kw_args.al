# Benchmark: Function - keyword arguments
function Compute(a, b, c) {
    return a + b * 2 + c * 3
}

function bench_kw_args() {
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        sum = sum + Compute(a=i, b=i, c=i)
        i = i + 1
    }
    <: sum
}
bench_kw_args()
