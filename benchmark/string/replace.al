# Benchmark: String replace
function bench_replace() {
    s = ""
    i = 0 : int
    while i < 5000 {
        s = s + "ab"
        i = i + 1
    }
    result = s.replace("a", "aa")
    <: result.len
}
bench_replace()
