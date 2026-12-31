# Benchmark: Micro - string equality compare hot loop (local vs constant)
def bench_str_equal():
    n = 1000000
    s = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ab"
    tag = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ab"
    hits = 0
    i = 0
    while i < n:
        if s == tag:
            hits += 1
        i += 1
    print(hits)

bench_str_equal()
