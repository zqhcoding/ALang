# Benchmark: Micro - compare and conditional jump hot loop
def bench_cmp_jump():
    n = 1000000
    sum = 0
    i = 0
    while i < n:
        if i % 2 == 0:
            sum += 1
        else:
            if i % 3 == 0:
                sum += 2
            else:
                sum += 3
        i += 1
    print(sum)

bench_cmp_jump()
