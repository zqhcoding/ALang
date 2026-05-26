# Benchmark: Loop performance (integer iteration)
def bench_loop():
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        sum = sum + i
        i = i + 1
    print(sum)

bench_loop()