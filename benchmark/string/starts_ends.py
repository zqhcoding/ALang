# Benchmark: String - startsWith/endsWith hot loop
def bench_starts_ends():
    s = "hello world foo bar baz"
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        if s.startswith("hello"):
            sum += 1
        if s.endswith("baz"):
            sum += 2
        i += 1
    print(sum)

bench_starts_ends()
