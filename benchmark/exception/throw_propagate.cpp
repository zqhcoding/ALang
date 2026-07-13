// Benchmark: Exception - throw propagation through call stack
#include <iostream>
#include <stdexcept>

int level3(int n) {
    if (n < 0) {
        throw std::runtime_error("negative");
    }
    return n;
}

int level2(int n) {
    return level3(n) * 2;
}

int level1(int n) {
    return level2(n) + 1;
}

int main() {
    int n = 100000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        try {
            sum += level1(i);
            sum += level1(-1);
        } catch (const std::exception& e) {
            sum += 1;
        }
    }
    std::cout << sum << std::endl;
    return 0;
}
