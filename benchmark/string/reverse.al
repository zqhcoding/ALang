# Benchmark: String reverse
function bench_reverse() {
    s = ""
    i = 0 : int
    while i < 1000 {
        s = s + "abcdefghij"
        i = i + 1
    }
    result = s.reverse()
    <: result.len
}
bench_reverse()
