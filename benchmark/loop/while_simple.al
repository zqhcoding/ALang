# Benchmark: Loop - simple while loop with arithmetic
function bench_while_simple() {
    n = 2000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        sum = sum + i * 2 - 1
        i = i + 1
    }
    <: sum
}
bench_while_simple()
