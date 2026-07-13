# Benchmark: Micro - len() call hot loop
function bench_len_call() {
    arr = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
    s = "hello world"
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        sum = sum + arr.len + s.len
        i = i + 1
    }
    <: sum
}
bench_len_call()
