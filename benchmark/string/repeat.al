# Benchmark: String repeat
function bench_repeat() {
    s = "abc"
    result = s.repeat(5000)
    <: result.len
}
bench_repeat()
