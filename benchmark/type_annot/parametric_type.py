# Benchmark: Type annotation - parametric type annotation
from typing import List

def process_list(items: List[int]) -> int:
    sum = 0
    for x in items:
        sum += x
    return sum

def bench_parametric_type():
    arr = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        sum += process_list(arr)
        i += 1
    print(sum)

bench_parametric_type()
