# Benchmark: Builtin - range iteration
def bench_range_iter():
    n = 10000
    sum = 0
    i = 0
    while i < n:
        for j in range(100):
            sum += j
        i += 1
    print(sum)

bench_range_iter()
