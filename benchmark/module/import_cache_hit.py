# Benchmark: Module - cross-module function call overhead
def add(a, b):
    return a + b

def multiply(a, b):
    return a * b

def bench_import_cache_hit():
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        sum += add(i, i + 1)
        sum += multiply(i, 2)
        i += 1
    print(sum)

bench_import_cache_hit()
