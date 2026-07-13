# Benchmark: Micro - local variable load/store hot loop
def bench_local_load_store():
    n = 1000000
    a = 1
    b = 2
    c = 3
    d = 4
    e = 5
    i = 0
    while i < n:
        t = a
        a = b
        b = c
        c = d
        d = e
        e = t
        i += 1
    print(a + b + c + d + e)

bench_local_load_store()
