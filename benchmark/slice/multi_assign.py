# Benchmark: Slice - multi-return value destructuring
def pair_return(a, b):
    return a, b

def bench_multi_assign():
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        x, y = pair_return(i, i + 1)
        sum += x + y
        i += 1
    print(sum)

bench_multi_assign()
