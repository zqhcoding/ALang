def bench_reverse():
    s = "abcdefghij" * 1000
    result = s[::-1]
    print(len(result))

bench_reverse()
