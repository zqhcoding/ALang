# Benchmark: Micro - string subscript (char access) hot loop
def bench_str_subscript():
    s = "abcdefghij"
    n = 1000000
    sum = 0
    i = 0
    slen = len(s)
    while i < n:
        c = s[i % slen]
        if c == 'a':
            sum += 1
        else:
            sum += 2
        i += 1
    print(sum)

bench_str_subscript()
