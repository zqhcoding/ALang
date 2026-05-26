# Benchmark: String concatenation
function bench_concat() {
    s = ""
    i = 0 : int
    while i < 10000 {
        s = s + "a"
        i = i + 1
    }
    <: s.len
}
bench_concat()
