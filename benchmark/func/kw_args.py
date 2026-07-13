# Benchmark: Function - keyword arguments
def compute(a, b, c):
    return a + b * 2 + c * 3

def bench_kw_args():
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        sum += compute(a=i, b=i, c=i)
        i += 1
    print(sum)

bench_kw_args()
