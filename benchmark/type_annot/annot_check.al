# Benchmark: Type annotation - annotation check overhead
function Add(a : int, b : int) : int {
    return a + b
}

function bench_annot_check() {
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        sum = sum + Add(i, i + 1)
        i = i + 1
    }
    <: sum
}
bench_annot_check()
