// Benchmark: Type annotation - annotation check overhead
#include <iostream>

int add(int a, int b) {
    return a + b;
}

int main() {
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += add(i, i + 1);
    }
    std::cout << sum << std::endl;
    return 0;
}
