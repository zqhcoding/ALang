# Benchmark: Heavy computation (nested loops + arithmetic)
def bench_heavy():
    n = 500
    result = 0.0
    i = 0
    while i < n:
        j = 0
        while j < n:
            result = result + (i * j) / (i + j + 1.0)
            j = j + 1
        i = i + 1
    print(result)

bench_heavy()