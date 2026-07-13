// Benchmark: Loop - simple while loop with arithmetic
#include <iostream>

int main() {
    int n = 2000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += i * 2 - 1;
    }
    std::cout << sum << std::endl;
    return 0;
}
