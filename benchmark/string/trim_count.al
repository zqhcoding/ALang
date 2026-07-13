# Benchmark: String - trim and count hot loop
function bench_trim_count() {
    s = "   hello world hello world hello   "
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        t = s.trim()
        c = s.count("hello")
        sum = sum + t.len + c
        i = i + 1
    }
    <: sum
}
bench_trim_count()
