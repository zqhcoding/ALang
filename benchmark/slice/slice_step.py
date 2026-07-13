# Benchmark: Slice - string step slicing
def bench_slice_step():
    s = "abcdefghijklmnopqrstuvwxyz"
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        sub = s[0:26:2]
        sum += len(sub)
        i += 1
    print(sum)

bench_slice_step()
