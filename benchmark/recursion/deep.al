# Benchmark: Comprehensive Recursion
# Tests 4 recursion patterns:
#   1. Tower of Hanoi (dual recursion)
#   2. Collatz steps sum (loop + linear recursion)
#   3. GCD sum (loop + tail recursion with modulo)
#   4. Binary tree sum (binary recursion)

function hanoi_moves(n) {
    if n == 1 { return 1 }
    return hanoi_moves(n - 1) + 1 + hanoi_moves(n - 1)
}

function collatz_steps(n) {
    if n == 1 { return 0 }
    if n % 2 == 0 { return 1 + collatz_steps(n / 2) }
    return 1 + collatz_steps(3 * n + 1)
}

function sum_collatz(limit) {
    total = 0 : int
    i = 1 : int
    while i <= limit {
        total = total + collatz_steps(i)
        i = i + 1
    }
    return total
}

function gcd(a, b) {
    if b == 0 { return a }
    return gcd(b, a % b)
}

function sum_gcd(limit) {
    total = 0 : int
    i = 1 : int
    while i <= limit {
        total = total + gcd(i * 181 + 7, i * 257 + 11)
        i = i + 1
    }
    return total
}

function tree_sum(depth, val) {
    if depth == 0 { return val }
    return tree_sum(depth - 1, val * 2 + 1) + tree_sum(depth - 1, val * 3 + 2)
}

h = hanoi_moves(21) : int
sc = sum_collatz(200) : int
sg = sum_gcd(1000) : int
ts = tree_sum(12, 1) : int
<: f"{h}{sc}{sg}{ts}"
