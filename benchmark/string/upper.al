# Benchmark: String upper
function bench_upper() {
    s = ""
    i = 0 : int
    while i < 10000 {
        s = s + "a"
        i = i + 1
    }
    result = s.upper()
    <: result.len
}
bench_upper()
