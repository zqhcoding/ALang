def bench_concat():
    s = ""
    for i in range(10000):
        s = s + "a"
    print(len(s))

bench_concat()
