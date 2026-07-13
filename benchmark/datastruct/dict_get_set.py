# Benchmark: Data structure - dict get/set
def bench_dict_get_set():
    n = 100000
    sum = 0
    i = 0
    while i < n:
        d = {}
        j = 0
        while j < 100:
            d[j] = j * 2
            j += 1
        j = 0
        while j < 100:
            sum += d[j]
            j += 1
        i += 1
    print(sum)

bench_dict_get_set()
