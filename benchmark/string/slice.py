def bench_slice():
    s = "abcdefghij" * 1000
    result = s[::2]
    print(len(result))

bench_slice()
