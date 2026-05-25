# Benchmark: Mutual Recursion (cross-function calls)
def mutual2_f(k, n):
    if n <= 0: return 0
    return mutual2_f((k + 1) % 2, n - 1) + 1

def mutual3_f(k, n):
    if n <= 0: return 0
    return mutual3_f((k + 1) % 3, n - 1) + 1

def mutual4_f(k, n):
    if n <= 0: return 0
    return mutual4_f((k + 1) % 4, n - 1) + 1

def mutual5_f(k, n):
    if n <= 0: return 0
    return mutual5_f((k + 1) % 5, n - 1) + 1

def mutual10_f(k, n):
    if n <= 0: return 0
    return mutual10_f((k + 1) % 10, n - 1) + 1

r2 = 0
for _ in range(5000):
    r2 += mutual2_f(0, 20)

r3 = 0
for _ in range(3333):
    r3 += mutual3_f(0, 20)

r4 = 0
for _ in range(2500):
    r4 += mutual4_f(0, 20)

r5 = 0
for _ in range(2000):
    r5 += mutual5_f(0, 20)

r10 = 0
for _ in range(1000):
    r10 += mutual10_f(0, 20)

print(f"{r2}{r3}{r4}{r5}{r10}", end="")
