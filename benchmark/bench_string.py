# Benchmark: String concatenation in loop
def bench_string():
    s = ""
    i = 0
    while i < 10000:
        s = s + "a"
        i = i + 1
    print(len(s))

bench_string()