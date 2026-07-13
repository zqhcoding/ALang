# Benchmark: Slice - array copy via slicing
def bench_slice_copy():
    arr = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20]
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        s = arr[0:10]
        sum += len(s)
        i += 1
    print(sum)

bench_slice_copy()
