// Benchmark: Exception - try/catch in hot loop
#include <iostream>
#include <stdexcept>

int riskyCompute(int n) {
    if (n % 100 == 0) {
        throw std::runtime_error("divisible by 100");
    }
    return n * 2;
}

int main() {
    int n = 1000000;
    long sum = 0;
    for (int i = 1; i < n; i++) {
        try {
            sum += riskyCompute(i);
        } catch (const std::exception& e) {
            sum += 1;
        }
    }
    std::cout << sum << std::endl;
    return 0;
}
