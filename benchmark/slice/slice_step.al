# Benchmark: Slice - string step slicing
function bench_slice_step() {
    s = "abcdefghijklmnopqrstuvwxyz"
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        sub = s[0:26:2]
        sum = sum + sub.len
        i = i + 1
    }
    <: sum
}
bench_slice_step()
