# Benchmark: Exception - throw propagation through call stack
def level3(n):
    if n < 0:
        raise ValueError("negative")
    return n

def level2(n):
    return level3(n) * 2

def level1(n):
    return level2(n) + 1

def bench_throw_propagate():
    n = 100000
    sum = 0
    i = 0
    while i < n:
        try:
            sum += level1(i)
            sum += level1(-1)
        except Exception:
            sum += 1
        i += 1
    print(sum)

bench_throw_propagate()
