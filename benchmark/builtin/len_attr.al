# Benchmark: Builtin - len attribute on various types
function bench_len_attr() {
    arr = [1, 2, 3, 4, 5]
    s = "hello world"
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        sum = sum + arr.len
        sum = sum + s.len
        i = i + 1
    }
    <: sum
}
bench_len_attr()
