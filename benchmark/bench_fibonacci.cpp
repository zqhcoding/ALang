// Benchmark: Recursion (fibonacci n=999)
#include <iostream>

long fibonacci(int n) {
  if (n <= 1) return n;
  return fibonacci(n - 1) + fibonacci(n - 2);
}

int main() {
  std::cout << fibonacci(999) << std::endl;
  return 0;
}