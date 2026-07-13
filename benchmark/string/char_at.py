# Benchmark: String - char access via subscript
def bench_char_at():
    s = "abcdefghijklmnopqrstuvwxyz"
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        j = 0
        while j < 26:
            c = s[j]
            if c == 'a':
                sum += 1
            else:
                sum += 2
            j += 1
        i += 1
    print(sum)

bench_char_at()
