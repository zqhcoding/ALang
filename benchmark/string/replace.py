def bench_replace():
    s = "ab" * 5000
    result = s.replace("a", "aa")
    print(len(result))

bench_replace()
