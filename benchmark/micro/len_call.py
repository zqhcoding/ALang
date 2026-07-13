# Benchmark: Micro - len() call hot loop
def bench_len_call():
    arr = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
    s = "hello world"
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        sum += len(arr) + len(s)
        i += 1
    print(sum)

bench_len_call()
