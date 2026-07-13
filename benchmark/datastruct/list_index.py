# Benchmark: Data structure - list index access
def bench_list_index():
    arr = []
    i = 0
    while i < 1000:
        arr.append(i)
        i += 1
    n = 100000
    sum = 0
    i = 0
    while i < n:
        j = 0
        while j < 1000:
            sum += arr[j]
            j += 1
        i += 1
    print(sum)

bench_list_index()
