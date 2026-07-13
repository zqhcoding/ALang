# Benchmark: Micro - float binary operations hot loop
def bench_binop_float():
    n = 1000000
    a = 0.0
    b = 0.0
    c = 0.0
    d = 0.0
    i = 0
    while i < n:
        a += 1.5
        b -= 0.5
        c += 2.0 * 3.14
        d += i / 3.0
        i += 1
    print(f"{a + b + c + d:.6f}")

bench_binop_float()
