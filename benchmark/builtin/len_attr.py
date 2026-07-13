# Benchmark: Builtin - len attribute on various types
def bench_len_attr():
    arr = [1, 2, 3, 4, 5]
    s = "hello world"
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        sum += len(arr)
        sum += len(s)
        i += 1
    print(sum)

bench_len_attr()
