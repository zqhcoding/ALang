# Benchmark: Loop - for-range N
def bench_for_range_n():
    n = 10000
    sum = 0
    for i in range(n):
        sum += i
    print(sum)

bench_for_range_n()
