# Benchmark: Builtin - type() call in hot loop
def bench_type_call():
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        t1 = type(i)
        t2 = type("hello")
        t3 = type(3.14)
        if t1 == t2:
            sum += 1
        else:
            sum += 2
        i += 1
    print(sum)

bench_type_call()
