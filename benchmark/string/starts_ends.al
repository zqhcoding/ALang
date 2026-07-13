# Benchmark: String - startsWith/endsWith hot loop
function bench_starts_ends() {
    s = "hello world foo bar baz"
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        if s.startsWith("hello") {
            sum = sum + 1
        }
        if s.endsWith("baz") {
            sum = sum + 2
        }
        i = i + 1
    }
    <: sum
}
bench_starts_ends()
