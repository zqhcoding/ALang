// Benchmark: Heavy computation (nested loops + arithmetic)
#include <iostream>

int main() {
    int n = 500;
    double result = 0.0;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < n; j++) {
            result += (i * j) / (i + j + 1.0);
        }
    }
    std::cout << result << std::endl;
    return 0;
}