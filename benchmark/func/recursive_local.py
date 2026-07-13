# Benchmark: Function - local recursion (sum of digits)
def sum_digits(n):
    if n == 0:
        return 0
    return (n % 10) + sum_digits(n // 10)

def bench_recursive_local():
    n = 1000000
    sum = 0
    i = 1
    while i < n:
        sum += sum_digits(i)
        i += 1
    print(sum)

bench_recursive_local()
