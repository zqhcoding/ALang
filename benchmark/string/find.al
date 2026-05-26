# Benchmark: String find
function bench_find() {
    s = ""
    i = 0 : int
    while i < 10000 {
        s = s + "a"
        i = i + 1
    }
    s = s + "xyz"
    <: s.find("xyz")
}
bench_find()
