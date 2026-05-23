# Benchmark: String concatenation in loop
function bench_string() {
    s = ""
    i = 0 : int
    while i < 10000 {
        s = s + "a"
        i = i + 1
    }
    <: 10000
}
bench_string()