# Benchmark: Data structure - set membership test
def bench_set_member():
    s = set()
    i = 0
    while i < 1000:
        s.add(i)
        i += 1
    n = 100000
    sum = 0
    i = 0
    while i < n:
        j = 0
        while j < 1000:
            if j in s:
                sum += 1
            j += 1
        i += 1
    print(sum)

bench_set_member()
