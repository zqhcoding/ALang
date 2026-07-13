# Benchmark: Exception - try/catch in hot loop
def risky_compute(n):
    if n % 100 == 0:
        raise ValueError("divisible by 100")
    return n * 2

def bench_try_catch_hot():
    n = 1000000
    sum = 0
    i = 1
    while i < n:
        try:
            sum += risky_compute(i)
        except Exception:
            sum += 1
        i += 1
    print(sum)

bench_try_catch_hot()
