def bench_split():
    s = "a," * 5000 + "a"
    parts = s.split(",")
    print(len(parts))

bench_split()
