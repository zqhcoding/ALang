# Benchmark: Loop - for-array sum
def bench_for_array_sum():
    arr = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20]
    n = 100000
    total = 0
    i = 0
    while i < n:
        s = 0
        for x in arr:
            s += x
        total += s
        i += 1
    print(total)

bench_for_array_sum()
