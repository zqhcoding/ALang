# Benchmark: Loop - for-range N (validates T9 range specialization)
function bench_for_range_n() {
    n = 10000 : int
    sum = 0 : int
    for i : range(n) {
        sum = sum + i
    }
    <: sum
}
bench_for_range_n()
