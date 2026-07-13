# Benchmark: String - trim and count hot loop
def bench_trim_count():
    s = "   hello world hello world hello   "
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        t = s.strip()
        c = s.count("hello")
        sum += len(t) + c
        i += 1
    print(sum)

bench_trim_count()
