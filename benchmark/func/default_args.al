# Benchmark: Function - default arguments
function Compute(a, b=10, c=20) {
    return a + b + c
}

function bench_default_args() {
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        sum = sum + Compute(i)
        i = i + 1
    }
    <: sum
}
bench_default_args()
