# Benchmark: String split
function bench_split() {
    s = ""
    i = 0 : int
    while i < 5000 {
        s = s + "a,"
        i = i + 1
    }
    s = s + "a"
    parts = s.split(",")
    <: parts.len
}
bench_split()
