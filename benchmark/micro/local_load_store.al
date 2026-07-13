# Benchmark: Micro - local variable load/store hot loop
function bench_local_load_store() {
    n = 1000000 : int
    a = 1 : int
    b = 2 : int
    c = 3 : int
    d = 4 : int
    e = 5 : int
    i = 0 : int
    while i < n {
        t = a
        a = b
        b = c
        c = d
        d = e
        e = t
        i = i + 1
    }
    <: a + b + c + d + e
}
bench_local_load_store()
