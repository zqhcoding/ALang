# Benchmark: Function - default arguments
def compute(a, b=10, c=20):
    return a + b + c

def bench_default_args():
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        sum += compute(i)
        i += 1
    print(sum)

bench_default_args()
