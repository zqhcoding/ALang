# Benchmark: Format - string interpolation
def bench_fstr_interpolate():
    n = 100000
    sum = 0
    i = 0
    while i < n:
        s = f"val={i}, dbl={i*2}, half={i//2}"
        sum += len(s)
        i += 1
    print(sum)

bench_fstr_interpolate()
