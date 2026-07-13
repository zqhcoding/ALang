// Benchmark: Builtin - range iteration
#include <iostream>

int main() {
    int n = 10000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < 100; j++) {
            sum += j;
        }
    }
    std::cout << sum << std::endl;
    return 0;
}
