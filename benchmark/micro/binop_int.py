# Benchmark: Micro - integer binary operations hot loop
def bench_binop_int():
    n = 1000000
    a = 0
    b = 0
    c = 0
    d = 0
    e = 0
    i = 0
    while i < n:
        a += i
        b -= i
        c += i * 2
        d += i % 7
        e += i // 3
        i += 1
    print(a + b + c + d + e)

bench_binop_int()
