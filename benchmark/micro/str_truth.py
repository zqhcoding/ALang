# Benchmark: Micro - string truthiness in conditionals
def bench_str_truth():
    n = 1000000
    s = "hello world this is a non-empty test string"
    count = 0
    i = 0
    while i < n:
        if s:
            count += 1
        i += 1
    print(count)

bench_str_truth()
