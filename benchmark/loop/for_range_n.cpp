// Benchmark: Loop - for-range N
#include <iostream>

int main() {
    int n = 10000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += i;
    }
    std::cout << sum << std::endl;
    return 0;
}
