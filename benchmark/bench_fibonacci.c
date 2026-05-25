// Benchmark: Recursion (fibonacci n=999)
#include <stdio.h>

long fibonacci(int n) {
  if (n <= 1) return n;
  return fibonacci(n - 1) + fibonacci(n - 2);
}

int main() {
  printf("%ld\n", fibonacci(999));
  return 0;
}