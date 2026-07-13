# Benchmark: Micro - float binary operations hot loop
function bench_binop_float() {
    n = 1000000 : int
    a = 0.0
    b = 0.0
    c = 0.0
    d = 0.0
    i = 0 : int
    while i < n {
        a = a + 1.5
        b = b - 0.5
        c = c + 2.0 * 3.14
        d = d + (i / 3.0)
        i = i + 1
    }
    <: a + b + c + d
}
bench_binop_float()
