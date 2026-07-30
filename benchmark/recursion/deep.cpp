// Benchmark: Comprehensive Recursion
// Tests 4 recursion patterns against A-Lang benchmark
#include <iostream>

int hanoi_moves(int n) {
  if (n == 1) {
    return 1;
  }
  return hanoi_moves(n - 1) + 1 + hanoi_moves(n - 1);
}

int collatz_steps(int n) {
  if (n == 1) {
    return 0;
  }
  if (n % 2 == 0) {
    return 1 + collatz_steps(n / 2);
  }
  return 1 + collatz_steps(3 * n + 1);
}

int sum_collatz(int limit) {
  int total = 0;
  for (int i = 1; i <= limit; ++i) {
    total += collatz_steps(i);
  }
  return total;
}

int gcd(int a, int b) {
  if (b == 0) {
    return a;
  }
  return gcd(b, a % b);
}

int sum_gcd(int limit) {
  int total = 0;
  for (int i = 1; i <= limit; ++i) {
    total += gcd(i * 181 + 7, i * 257 + 11);
  }
  return total;
}

long tree_sum(int depth, int val) {
  if (depth == 0) {
    return val;
  }
  return tree_sum(depth - 1, val * 2 + 1) + tree_sum(depth - 1, val * 3 + 2);
}

int main() {
  std::cout << hanoi_moves(21) << sum_collatz(200) << sum_gcd(1000) << tree_sum(12, 1) << std::endl;
  return 0;
}
