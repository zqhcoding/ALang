# Benchmark: Loop - simple while loop with arithmetic
def bench_while_simple():
    n = 2000000
    sum = 0
    i = 0
    while i < n:
        sum += i * 2 - 1
        i += 1
    print(sum)

bench_while_simple()
