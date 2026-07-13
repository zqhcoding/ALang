# Benchmark: Type annotation - annotation check overhead
def add(a: int, b: int) -> int:
    return a + b

def bench_annot_check():
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        sum += add(i, i + 1)
        i += 1
    print(sum)

bench_annot_check()
