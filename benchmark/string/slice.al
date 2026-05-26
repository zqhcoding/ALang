# Benchmark: String slice
function bench_slice() {
    s = ""
    i = 0 : int
    while i < 1000 {
        s = s + "abcdefghij"
        i = i + 1
    }
    result = s[::2]
    <: result.len
}
bench_slice()
