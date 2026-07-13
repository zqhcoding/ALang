# Benchmark: Builtin - range iteration
function bench_range_iter() {
    n = 10000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        for j : range(100) {
            sum = sum + j
        }
        i = i + 1
    }
    <: sum
}
bench_range_iter()
