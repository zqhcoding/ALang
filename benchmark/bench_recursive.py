# Benchmark: Comprehensive Recursion
# Tests 4 recursion patterns against A-Lang benchmark

def hanoi_moves(n):
    if n == 1:
        return 1
    return hanoi_moves(n - 1) + 1 + hanoi_moves(n - 1)

def collatz_steps(n):
    if n == 1:
        return 0
    if n % 2 == 0:
        return 1 + collatz_steps(n // 2)
    return 1 + collatz_steps(3 * n + 1)

def sum_collatz(limit):
    total = 0
    for i in range(1, limit + 1):
        total += collatz_steps(i)
    return total

def gcd(a, b):
    if b == 0:
        return a
    return gcd(b, a % b)

def sum_gcd(limit):
    total = 0
    for i in range(1, limit + 1):
        total += gcd(i * 181 + 7, i * 257 + 11)
    return total

def tree_sum(depth, val):
    if depth == 0:
        return val
    return tree_sum(depth - 1, val * 2 + 1) + tree_sum(depth - 1, val * 3 + 2)

print(f"{hanoi_moves(21)}{sum_collatz(200)}{sum_gcd(1000)}{tree_sum(12, 1)}")
