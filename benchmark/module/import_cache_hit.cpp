// Benchmark: Module - cross-module function call overhead
#include <iostream>

static inline int add(int a, int b) { return a + b; }
static inline int multiply(int a, int b) { return a * b; }

int main() {
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += add(i, i + 1);
        sum += multiply(i, 2);
    }
    std::cout << sum << std::endl;
    return 0;
}
