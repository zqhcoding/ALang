# Benchmark: Data structure - list append and pop
def bench_list_append_pop():
    n = 100000
    sum = 0
    i = 0
    while i < n:
        arr = []
        j = 0
        while j < 100:
            arr.append(j)
            j += 1
        while len(arr) > 0:
            sum += arr.pop()
        i += 1
    print(sum)

bench_list_append_pop()
