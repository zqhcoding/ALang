# Benchmark: Builtin - int<->str conversion
def bench_conv_int_str():
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        s = str(i)
        sum += len(s)
        i += 1
    print(sum)

bench_conv_int_str()
