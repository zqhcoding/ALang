# Benchmark: Heavy computation (nested loops + arithmetic)
function bench_heavy() {
    n = 500 : int
    result = 0.0 : float
    i = 0 : int
    while i < n {
        j = 0 : int
        while j < n {
            result = result + (i * j) / (i + j + 1.0)
            j = j + 1
        }
        i = i + 1
    }
    <: result
}
bench_heavy()