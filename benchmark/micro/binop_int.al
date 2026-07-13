# Benchmark: Micro - integer binary operations hot loop
function bench_binop_int() {
    n = 1000000 : int
    a = 0 : int
    b = 0 : int
    c = 0 : int
    d = 0 : int
    e = 0 : int
    i = 0 : int
    while i < n {
        a = a + i
        b = b - i
        c = c + i * 2
        d = d + i % 7
        e = e + int(i / 3)
        i = i + 1
    }
    <: a + b + c + d + e
}
bench_binop_int()
