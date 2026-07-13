# Benchmark: Micro - string subscript (char access) hot loop
function bench_str_subscript() {
    s = "abcdefghij"
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        c = s[i % 10]
        if c == "a" {
            sum = sum + 1
        } else {
            sum = sum + 2
        }
        i = i + 1
    }
    <: sum
}
bench_str_subscript()
